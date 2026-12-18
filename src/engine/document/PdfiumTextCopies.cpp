#include "engine/document/PdfiumTextCopies.hpp"

#include "engine/document/PdfiumFormParts.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/document/PdfiumTextRules.hpp"

#include <fpdf_edit.h>
#include <fpdf_text.h>

#include <QSet>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

constexpr int kMaxDepth = 8;

// PDFium leaves a text object out that repeats one of the five before it.
constexpr int kLookedBack = 5;

constexpr double kOnSpot = 0.1;

struct TextObject {
    FPDF_PAGEOBJECT object { nullptr };
    FPDF_PAGEOBJECT form { nullptr };
    QTransform      matrix;
    QPointF         at;
    QSizeF          ink;
    double          size { 0.0 };
};

bool invisible(FPDF_PAGEOBJECT object)
{
    return FPDFTextObj_GetTextRenderMode(object) == FPDF_TEXTRENDERMODE_INVISIBLE;
}

double strokeOf(FPDF_PAGEOBJECT object)
{
    const int mode = FPDFTextObj_GetTextRenderMode(object);
    float width = 0.f;
    if (mode != FPDF_TEXTRENDERMODE_STROKE && mode != FPDF_TEXTRENDERMODE_FILL_STROKE) return 0.0;
    return FPDFPageObj_GetStrokeWidth(object, &width) ? width : 0.0;
}

// The same text in the same shape, set off by less than a letter.
bool repeats(const TextObject &a, const TextObject &b)
{
    if (std::abs(a.size - b.size) > 1e-3) return false;
    const double reach = std::hypot(a.matrix.m21(), a.matrix.m22()) * a.size;
    const double tolerance = 1e-3 * qMax(1.0, std::hypot(a.matrix.m11(), a.matrix.m12()));
    if (std::abs(a.matrix.m11() - b.matrix.m11()) > tolerance || std::abs(a.matrix.m12() - b.matrix.m12()) > tolerance
            || std::abs(a.matrix.m21() - b.matrix.m21()) > tolerance || std::abs(a.matrix.m22() - b.matrix.m22()) > tolerance)
        return false;
    const QPointF by = b.at - a.at;
    if (std::hypot(by.x(), by.y()) > reach) return false;
    const double stroked = strokeOf(a.object) + strokeOf(b.object) + 0.2;
    return std::abs(a.ink.width() - b.ink.width()) <= stroked && std::abs(a.ink.height() - b.ink.height()) <= stroked;
}

}

PdfiumTextCopies::PdfiumTextCopies(FPDF_PAGE page, FPDF_TEXTPAGE textPage)
{
    if (!page || !textPage) return;
    const PdfiumPageSpace space(page);
    for (int i = 0, n = FPDFText_CountChars(textPage); i < n; ++i) {
        Glyph g;
        g.index  = i;
        g.code   = FPDFText_GetUnicode(textPage, i);
        g.object = FPDFText_GetTextObject(textPage, i);
        double l = 0, r = 0, b = 0, t = 0, x = 0, y = 0;
        if (!g.object || FPDFText_IsGenerated(textPage, i) == 1 || !FPDFText_GetCharBox(textPage, i, &l, &r, &b, &t)
                || !FPDFText_GetCharOrigin(textPage, i, &x, &y))
            continue;
        g.size   = PdfiumTextRules::effectiveFontSize(textPage, i);
        g.box    = space.toView(l, b, r, t);
        g.origin = space.toView(x, y);
        m_glyphs.push_back(g);
    }
    std::sort(m_glyphs.begin(), m_glyphs.end(), [](const Glyph &a, const Glyph &b) { return a.origin.x() < b.origin.x(); });
    for (size_t i = 0; i < m_glyphs.size(); ++i) m_glyphOf.insert(m_glyphs[i].index, int(i));
    findTwins(page);
}

void PdfiumTextCopies::findTwins(FPDF_PAGE page)
{
    const PdfiumPageSpace space(page);
    std::vector<TextObject> texts;
    const std::function<void(FPDF_PAGEOBJECT, FPDF_PAGEOBJECT, const QTransform &, int)> take =
        [&](FPDF_PAGEOBJECT object, FPDF_PAGEOBJECT form, const QTransform &toPage, int depth) {
        const int type = object ? FPDFPageObj_GetType(object) : FPDF_PAGEOBJ_UNKNOWN;
        if (type == FPDF_PAGEOBJ_FORM && depth < kMaxDepth) {
            const QTransform inside = PdfiumFormParts::matrixOf(object) * toPage;
            for (int i = 0, n = FPDFFormObj_CountObjects(object); i < n; ++i)
                take(FPDFFormObj_GetObject(object, static_cast<unsigned long>(i)), object, inside, depth + 1);
        } else if (type == FPDF_PAGEOBJ_TEXT) {
            TextObject text;
            text.object = object;
            text.form   = form;
            text.matrix = PdfiumFormParts::matrixOf(object) * toPage;
            text.at     = space.toView(text.matrix.dx(), text.matrix.dy());
            float size = 0.f, l = 0.f, b = 0.f, r = 0.f, t = 0.f;
            if (FPDFTextObj_GetFontSize(object, &size)) text.size = size;
            if (FPDFPageObj_GetBounds(object, &l, &b, &r, &t))
                text.ink = toPage.mapRect(QRectF(QPointF(l, b), QPointF(r, t))).size();
            m_order.insert(object, int(texts.size()));
            texts.push_back(text);
        }
    };
    for (int i = 0, n = FPDFPage_CountObjects(page); i < n; ++i) take(FPDFPage_GetObject(page, i), nullptr, {}, 0);

    QSet<FPDF_PAGEOBJECT> seen;
    for (const Glyph &g : m_glyphs) seen.insert(g.object);
    std::vector<Copy> baseOf(texts.size());
    for (size_t k = 0; k < texts.size(); ++k) {
        baseOf[k] = { texts[k].object, {} };
        if (seen.contains(texts[k].object)) continue;
        baseOf[k] = {};
        for (int back = 0, j = int(k) - 1; j >= 0 && back < kLookedBack; --j) {
            if (texts[size_t(j)].form != texts[k].form) continue;
            ++back;
            const Copy &base = baseOf[size_t(j)];
            if (!base.object || !repeats(texts[size_t(j)], texts[k])) continue;
            baseOf[k] = { base.object, base.by + texts[k].at - texts[size_t(j)].at };
            if (invisible(texts[k].object) == invisible(base.object))
                m_twins[base.object].append({ texts[k].object, baseOf[k].by });
            break;
        }
    }
}

QList<PdfiumTextCopies::Copy> PdfiumTextCopies::bottomFirst(QList<Copy> copies) const
{
    std::stable_sort(copies.begin(), copies.end(), [this](const Copy &a, const Copy &b) { return isBelow(a.object, b.object); });
    return copies;
}

// The copies all of the object's letters are drawn by.
QList<PdfiumTextCopies::Copy> PdfiumTextCopies::drawnWith(FPDF_PAGEOBJECT object) const
{
    QList<Copy> fewest;
    for (const Glyph &g : m_glyphs) {
        if (g.object != object || QChar::isSpace(g.code)) continue;
        const QList<Copy> drawn = at(g.index);
        if (fewest.isEmpty() || drawn.size() < fewest.size()) fewest = drawn;
    }
    return fewest;
}

bool PdfiumTextCopies::any() const
{
    if (!m_twins.isEmpty()) return true;
    for (size_t i = 0; i < m_glyphs.size(); ++i)
        for (size_t k = i + 1; k < m_glyphs.size() && m_glyphs[k].origin.x() - m_glyphs[i].origin.x() < kOnSpot; ++k)
            if (m_glyphs[k].code == m_glyphs[i].code && m_glyphs[k].object != m_glyphs[i].object
                    && std::abs(m_glyphs[k].origin.y() - m_glyphs[i].origin.y()) < kOnSpot)
                return true;
    return false;
}

// How many copies lie exactly over each other there, or 1 where one is set off or none is seen.
int PdfiumTextCopies::onSpot(int character) const
{
    const QList<Copy> drawn = at(character);
    if (drawn.isEmpty() || invisible(drawn.first().object)) return 1;
    for (const Copy &copy : drawn)
        if ((copy.by - drawn.first().by).manhattanLength() > kOnSpot) return 1;
    return int(drawn.size());
}

// The copies at these places of the stack, counted from the bottom; none given means all of them.
QList<PdfiumTextCopies::Copy> PdfiumTextCopies::of(const QList<Copy> &drawn, const QList<int> &layers)
{
    QList<Copy> out;
    for (const int layer : layers) {
        if (layer < 0 || layer >= drawn.size()) return drawn;
        out.append(drawn.at(layer));
    }
    return out.isEmpty() ? drawn : out;
}

// The object and the copies of it the text page leaves out.
QList<PdfiumTextCopies::Copy> PdfiumTextCopies::withTwins(FPDF_PAGEOBJECT object) const
{
    return bottomFirst(QList<Copy> { { object, {} } } + m_twins.value(object));
}

// Every object that draws the character there, the bottom one first, with how far it is set off.
QList<PdfiumTextCopies::Copy> PdfiumTextCopies::at(int character) const
{
    const auto found = m_glyphOf.constFind(character);
    if (found == m_glyphOf.cend()) return {};
    const Glyph &own = m_glyphs[size_t(*found)];
    QList<Copy> out { { own.object, {} } };
    const auto look = [&](int step) {
        for (int i = *found + step; i >= 0 && i < int(m_glyphs.size()); i += step) {
            const Glyph &g = m_glyphs[size_t(i)];
            if (std::abs(g.origin.x() - own.origin.x()) > own.box.width() + own.box.height()) return;
            if (g.code != own.code || std::abs(g.size - own.size) > own.size * 0.02
                    || !PdfiumTextRules::sameGlyph(g.box, own.box) || invisible(g.object) != invisible(own.object)
                    || std::any_of(out.cbegin(), out.cend(), [&g](const Copy &c) { return c.object == g.object; }))
                continue;
            out.append({ g.object, g.origin - own.origin });
        }
    };
    look(-1);
    look(1);
    for (const Copy &copy : QList<Copy>(out))
        for (const Copy &twin : m_twins.value(copy.object)) out.append({ twin.object, copy.by + twin.by });
    return out.size() > 1 ? bottomFirst(out) : out;
}
