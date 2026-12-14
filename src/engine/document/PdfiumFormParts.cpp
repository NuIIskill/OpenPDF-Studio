#include "engine/document/PdfiumFormParts.hpp"

#include "engine/document/PdfiumPageSpace.hpp"

#include <fpdf_edit.h>
#include <fpdf_transformpage.h>

#include <functional>
#include <utility>

namespace {

constexpr int kMaxDepth = 8;

// Whether the form or anything in it is drawn with a blend mode, an opacity or as a group.
bool transparent(FPDF_PAGEOBJECT form, int depth = 0)
{
    if (FPDFPageObj_HasTransparency(form)) return true;
    if (depth >= kMaxDepth) return false;
    for (int i = 0, n = FPDFFormObj_CountObjects(form); i < n; ++i) {
        FPDF_PAGEOBJECT kid = FPDFFormObj_GetObject(form, static_cast<unsigned long>(i));
        if (!kid) continue;
        if (FPDFPageObj_GetType(kid) == FPDF_PAGEOBJ_FORM ? transparent(kid, depth + 1)
                                                          : FPDFPageObj_HasTransparency(kid))
            return true;
    }
    return false;
}

// Takes the object's opacity times the factor, out of 255.
void fade(FPDF_PAGEOBJECT object, unsigned int factor)
{
    unsigned int r = 0, g = 0, b = 0, a = 255;
    // A picture that is no stencil has no colour, only its opacity.
    if (FPDFPageObj_GetFillColor(object, &r, &g, &b, &a) || FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_IMAGE)
        FPDFPageObj_SetFillColor(object, r, g, b, (a * factor + 127) / 255);
    a = 255;
    if (FPDFPageObj_GetStrokeColor(object, &r, &g, &b, &a))
        FPDFPageObj_SetStrokeColor(object, r, g, b, (a * factor + 127) / 255);
}

}

PdfiumFormParts::PdfiumFormParts(FPDF_PAGE page, const QString &path, int pageIndex)
    : m_page(page), m_path(path), m_pageIndex(pageIndex)
{
    for (int i = 0, n = page ? FPDFPage_CountObjects(page) : 0; i < n; ++i)
        m_untouched.append(FPDFPage_GetObject(page, i));
}

QTransform PdfiumFormParts::matrixOf(FPDF_PAGEOBJECT object)
{
    FS_MATRIX m {};
    if (!FPDFPageObj_GetMatrix(object, &m)) return {};
    return QTransform(m.a, m.b, m.c, m.d, m.e, m.f);
}

int PdfiumFormParts::indexOnPage(FPDF_PAGE page, FPDF_PAGEOBJECT object)
{
    for (int i = 0, n = FPDFPage_CountObjects(page); i < n; ++i)
        if (FPDFPage_GetObject(page, i) == object) return i;
    return -1;
}

void PdfiumFormParts::transform(FPDF_PAGEOBJECT object, const QTransform &t)
{
    FPDFPageObj_Transform(object, t.m11(), t.m12(), t.m21(), t.m22(), t.dx(), t.dy());
    FPDFPageObj_TransformClipPath(object, t.m11(), t.m12(), t.m21(), t.m22(), t.dx(), t.dy());
}

const OriginalContent::Blends &PdfiumFormParts::read()
{
    if (!m_read)
        m_read = m_path.isEmpty() ? OriginalContent::Blends() : OriginalContent::blends(m_path, m_pageIndex);
    return *m_read;
}

QList<int> PdfiumFormParts::placeOf(FPDF_PAGEOBJECT object)
{
    if (const auto it = m_places.constFind(object); it != m_places.cend()) return *it;
    const int i = m_untouched.indexOf(object);
    if (i < 0 || read().counts.value({}, -1) != int(m_untouched.size())) return {};
    return { i };
}

QByteArray PdfiumFormParts::blendOf(FPDF_PAGEOBJECT object)
{
    if (!object || !FPDFPageObj_HasTransparency(object)) return {};
    if (const auto it = m_given.constFind(object); it != m_given.cend()) return *it;
    const QList<int> place = placeOf(object);
    return place.isEmpty() ? QByteArray() : read().modes.value(place);
}

void PdfiumFormParts::dissolve(FPDF_PAGEOBJECT form, std::vector<FPDF_PAGEOBJECT> &removed)
{
    const int at = indexOnPage(m_page, form);
    if (at < 0) return;
    const QTransform placed = matrixOf(form);
    std::vector<FPDF_PAGEOBJECT> kids;
    for (int i = 0, n = FPDFFormObj_CountObjects(form); i < n; ++i)
        kids.push_back(FPDFFormObj_GetObject(form, static_cast<unsigned long>(i)));
    // The file is read only where a blend mode could be lost.
    const bool blended = !m_path.isEmpty() && transparent(form);
    const QList<int> place = blended ? placeOf(form) : QList<int>();
    const QByteArray mode = blended ? blendOf(form) : QByteArray();
    const bool counted = !place.isEmpty() && read().counts.value(place, -1) == int(kids.size());
    // A group's parts start opaque and take on the opacity it is drawn with; those
    // of another form took it on when they were read, but not what was faded since.
    unsigned int factor = m_faded.value(form, 255);
    if (blended && !place.isEmpty() && read().groups.contains(place)) {
        unsigned int r = 0, g = 0, b = 0, a = 255;
        if (FPDFPageObj_GetFillColor(form, &r, &g, &b, &a)) factor = a;
    }
    for (FPDF_PAGEOBJECT kid : kids) FPDFFormObj_RemoveObject(form, kid);
    if (FPDFPage_RemoveObject(m_page, form)) removed.push_back(form);
    int index = at;
    for (int i = 0; i < int(kids.size()); ++i) {
        FPDF_PAGEOBJECT kid = kids[size_t(i)];
        QByteArray own;
        if (counted) {
            m_places.insert(kid, place + QList<int> { i });
            own = read().modes.value(place + QList<int> { i });
        }
        if (const QByteArray kept = own.isEmpty() ? mode : own; !kept.isEmpty()) {
            FPDFPageObj_SetBlendMode(kid, kept.constData());
            m_given.insert(kid, kept);
        }
        if (factor < 255) {
            fade(kid, factor);
            m_faded.insert(kid, factor);
        }
        transform(kid, placed);
        FPDFPage_InsertObjectAtIndex(m_page, kid, index++);
    }
}

bool PdfiumFormParts::hoist(FPDF_PAGEOBJECT object, const QList<FPDF_PAGEOBJECT> &forms,
                            std::vector<FPDF_PAGEOBJECT> &removed)
{
    for (int round = 0; round <= forms.size(); ++round) {
        if (indexOnPage(m_page, object) >= 0) return true;
        for (FPDF_PAGEOBJECT form : forms)
            if (indexOnPage(m_page, form) >= 0) { dissolve(form, removed); break; }
    }
    return indexOnPage(m_page, object) >= 0;
}

void PdfiumFormParts::hoistText(const QList<QRectF> &areas, const PdfiumPageSpace &space,
                                std::vector<FPDF_PAGEOBJECT> &removed)
{
    if (areas.isEmpty() || !m_page) return;
    QList<std::pair<FPDF_PAGEOBJECT, QList<FPDF_PAGEOBJECT>>> found;
    QList<FPDF_PAGEOBJECT> chain;
    const std::function<void(FPDF_PAGEOBJECT, const QTransform &)> walk =
        [&](FPDF_PAGEOBJECT form, const QTransform &toPage) {
        for (int i = 0, n = FPDFFormObj_CountObjects(form); i < n; ++i) {
            FPDF_PAGEOBJECT obj = FPDFFormObj_GetObject(form, static_cast<unsigned long>(i));
            const int type = obj ? FPDFPageObj_GetType(obj) : FPDF_PAGEOBJ_UNKNOWN;
            if (type == FPDF_PAGEOBJ_FORM && chain.size() < kMaxDepth) {
                chain.append(obj);
                walk(obj, matrixOf(obj) * toPage);
                chain.removeLast();
            } else if (type == FPDF_PAGEOBJ_TEXT) {
                float left = 0, bottom = 0, right = 0, top = 0;
                if (!FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top)) continue;
                const QPointF centre = toPage.map(QPointF((left + right) / 2.0, (bottom + top) / 2.0));
                const QPointF at = space.toView(centre.x(), centre.y());
                for (const QRectF &area : areas)
                    if (area.contains(at)) { found.append({ obj, chain }); break; }
            }
        }
    };
    for (int i = 0, n = FPDFPage_CountObjects(m_page); i < n; ++i) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(m_page, i);
        if (!obj || FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_FORM) continue;
        chain = { obj };
        walk(obj, matrixOf(obj));
    }
    for (const auto &[text, forms] : std::as_const(found)) hoist(text, forms, removed);
}
