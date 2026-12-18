#include "engine/document/PdfiumBackend.hpp"

#include "engine/document/PdfiumFormParts.hpp"
#include "engine/document/PdfiumLock.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/document/PdfiumTextCopies.hpp"

#include <fpdf_edit.h>
#include <fpdf_text.h>

#include <vector>

QList<PdfBackend::TextCopy> PdfiumBackend::textCopies(int page, const QRectF &area) const
{
    // The bottom copy first, as the first letter in the area is drawn.
    PdfiumLock lock;
    QList<TextCopy> out;
    FPDF_PAGE pg = m_doc ? FPDF_LoadPage(m_doc, page) : nullptr;
    if (!pg) return out;
    // Out of its form a copy has the look the form gives it.
    const PdfiumPageSpace space(pg);
    PdfiumFormParts parts(pg, m_path, page);
    std::vector<FPDF_PAGEOBJECT> removed;
    parts.hoistText({ area }, space, removed);
    if (FPDF_TEXTPAGE text = FPDFText_LoadPage(pg)) {
        int letter = -1;
        for (int i = 0, n = FPDFText_CountChars(text); i < n && letter < 0; ++i) {
            double left = 0, right = 0, bottom = 0, top = 0;
            if (!QChar::isSpace(FPDFText_GetUnicode(text, i)) && FPDFText_GetCharBox(text, i, &left, &right, &bottom, &top)
                    && area.contains(space.toView(left, bottom, right, top).center()))
                letter = i;
        }
        for (const PdfiumTextCopies::Copy &copy : PdfiumTextCopies(pg, text).at(letter)) {
            TextCopy look { parts.blendOf(copy.object), {} };
            if (look.blend.isEmpty()) look.blend = QByteArrayLiteral("Normal");
            unsigned int r = 0, g = 0, b = 0, a = 255;
            const bool edge = FPDFTextObj_GetTextRenderMode(copy.object) == FPDF_TEXTRENDERMODE_STROKE;
            if (edge ? FPDFPageObj_GetStrokeColor(copy.object, &r, &g, &b, &a)
                     : FPDFPageObj_GetFillColor(copy.object, &r, &g, &b, &a))
                look.color = QColor(int(r), int(g), int(b), int(a));
            out.append(look);
        }
        FPDFText_ClosePage(text);
    }
    for (FPDF_PAGEOBJECT object : removed) FPDFPageObj_Destroy(object);
    FPDF_ClosePage(pg);
    return out;
}
