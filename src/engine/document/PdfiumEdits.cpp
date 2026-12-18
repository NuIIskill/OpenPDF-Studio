#include "engine/document/PdfiumEdits.hpp"

#include "engine/document/PdfiumFormParts.hpp"
#include "engine/document/PdfiumImages.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/document/PdfiumScanInk.hpp"
#include "engine/document/PdfiumText.hpp"
#include "engine/document/PdfiumTextCut.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/edit/TextLayout.hpp"

#include <fpdf_annot.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_text.h>

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace {

QRectF objectBoundsQt(FPDF_PAGEOBJECT obj, const PdfiumPageSpace &space)
{
    float left = 0, bottom = 0, right = 0, top = 0;
    if (!FPDFPageObj_GetBounds(obj, &left, &bottom, &right, &top)) return {};
    return space.toView(left, bottom, right, top);
}

FS_RECTF pdfRect(const QRectF &view, const PdfiumPageSpace &space)
{
    const QRectF r = space.toPdf(view);
    FS_RECTF rect {};
    rect.left   = static_cast<float>(r.left());
    rect.right  = static_cast<float>(r.right());
    rect.bottom = static_cast<float>(r.top());
    rect.top    = static_cast<float>(r.bottom());
    return rect;
}

QList<QRectF> eraseAreas(const EditSession::Edit &edit)
{
    if (!edit.eraseRects.isEmpty()) return edit.eraseRects;
    return { edit.pdfBounds };
}

// Where a text object stands: at its middle, or a word of a scan's invisible
// text at its start, as an OCR layer may stretch a word far over the ones after it.
QPointF standOf(FPDF_PAGEOBJECT obj, const QRectF &bounds, const PdfiumPageSpace &space, FPDF_TEXTPAGE textPage)
{
    if (!textPage || space.quarterTurns() != 0 || FPDFTextObj_GetTextRenderMode(obj) != FPDF_TEXTRENDERMODE_INVISIBLE
            || PdfiumText::objectText(obj, textPage).trimmed().contains(u' '))
        return bounds.center();
    return QPointF(bounds.left() + qMin(bounds.width(), bounds.height()) / 2.0, bounds.center().y());
}

QList<FPDF_PAGEOBJECT> textObjectsIn(FPDF_PAGE page, const QList<QRectF> &areas,
                                     const PdfiumPageSpace &space, FPDF_TEXTPAGE textPage = nullptr,
                                     QHash<FPDF_PAGEOBJECT, QPointF> *stands = nullptr)
{
    QList<FPDF_PAGEOBJECT> out;
    const int count = FPDFPage_CountObjects(page);
    for (int i = 0; i < count; ++i) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, i);
        if (!obj || FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_TEXT) continue;
        const QRectF bounds = objectBoundsQt(obj, space);
        if (bounds.isEmpty()) continue;
        const QPointF at = standOf(obj, bounds, space, textPage);
        for (const QRectF &area : areas)
            if (area.contains(at)) {
                out.append(obj);
                if (stands) stands->insert(obj, at);
                break;
            }
    }
    return out;
}

using ScanInk = PdfiumText::Typeset::ScanInk;

struct Blank {
    int                    edit { -1 };
    QRectF                 area;
    QList<FPDF_PAGEOBJECT> objects;
    PdfiumText::Origin     origin;
};

// The blank whose objects a text edit replaces: the one at its source, or
// the one it overlaps most.
const Blank *blankOf(const QList<Blank> &blanks, const EditSession::Edit &edit)
{
    if (edit.sourceRect.isNull() || (edit.sourcePage >= 0 && edit.sourcePage != edit.page))
        return nullptr;
    const Blank *best = nullptr;
    double bestOverlap = 0.0;
    for (const Blank &b : blanks) {
        if (!b.origin.font) continue;
        if (b.area == edit.sourceRect) return &b;
        const QRectF hit = b.area.intersected(edit.sourceRect);
        const double area = hit.width() * hit.height();
        if (area > bestOverlap) { bestOverlap = area; best = &b; }
    }
    return best;
}

void insertImage(FPDF_DOCUMENT doc, FPDF_PAGE page,
                 const EditSession::ImageEdit &edit, const PdfiumPageSpace &space)
{
    if (edit.image.isNull()) return;

    const QImage src = edit.image.convertToFormat(QImage::Format_ARGB32);
    FPDF_BITMAP bitmap = FPDFBitmap_Create(src.width(), src.height(), 1);
    if (!bitmap) return;

    auto *dst = static_cast<unsigned char *>(FPDFBitmap_GetBuffer(bitmap));
    const int stride = FPDFBitmap_GetStride(bitmap);
    for (int y = 0; y < src.height(); ++y)
        memcpy(dst + static_cast<size_t>(y) * stride, src.constScanLine(y),
               static_cast<size_t>(src.bytesPerLine()));

    FPDF_PAGEOBJECT obj = FPDFPageObj_NewImageObj(doc);
    if (!obj) { FPDFBitmap_Destroy(bitmap); return; }
    FPDFImageObj_SetBitmap(&page, 1, obj, bitmap);

    const QRectF &b = edit.pdfBounds;
    const QPointF across = space.rightward() * b.width(), up = space.upward() * b.height();
    const QPointF origin = space.toPdf(b.bottomLeft());
    FPDFImageObj_SetMatrix(obj, across.x(), across.y(), up.x(), up.y(), origin.x(), origin.y());
    FPDFPage_InsertObject(page, obj);
    FPDFBitmap_Destroy(bitmap);
}

void insertDrawStroke(FPDF_PAGE page, const EditSession::DrawStroke &stroke,
                      const PdfiumPageSpace &space)
{
    if (stroke.points.isEmpty()) return;

    const QPointF first = space.toPdf(stroke.points.first());
    FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(static_cast<float>(first.x()),
                                                     static_cast<float>(first.y()));
    if (!path) return;

    if (stroke.points.size() == 1) {
        const QPointF dot = space.toPdf(stroke.points.first() + QPointF(0.01, 0.0));
        FPDFPath_LineTo(path, static_cast<float>(dot.x()), static_cast<float>(dot.y()));
    } else {
        for (int i = 1; i < stroke.points.size(); ++i) {
            const QPointF point = space.toPdf(stroke.points.at(i));
            FPDFPath_LineTo(path, static_cast<float>(point.x()), static_cast<float>(point.y()));
        }
    }

    const QColor color = stroke.color;
    FPDFPageObj_SetStrokeColor(path, color.red(), color.green(), color.blue(),
                               color.alpha());
    FPDFPageObj_SetStrokeWidth(path, static_cast<float>(stroke.widthPt));
    FPDFPageObj_SetLineCap(path, FPDF_LINECAP_ROUND);
    FPDFPageObj_SetLineJoin(path, FPDF_LINEJOIN_ROUND);
    FPDFPath_SetDrawMode(path, FPDF_FILLMODE_NONE, true);
    FPDFPage_InsertObject(page, path);
}

QString uriOf(FPDF_DOCUMENT doc, FPDF_ANNOTATION annot)
{
    const FPDF_LINK link = FPDFAnnot_GetLink(annot);
    const FPDF_ACTION action = link ? FPDFLink_GetAction(link) : nullptr;
    if (!action || FPDFAction_GetType(action) != PDFACTION_URI) return {};
    const unsigned long bytes = FPDFAction_GetURIPath(doc, action, nullptr, 0);
    if (bytes <= 1) return {};
    std::vector<char> buffer(bytes, 0);
    if (FPDFAction_GetURIPath(doc, action, buffer.data(), bytes) <= 1) return {};
    return QString::fromUtf8(buffer.data());
}

QRectF annotationBounds(FPDF_ANNOTATION annot, const PdfiumPageSpace &space)
{
    FS_RECTF rect {};
    if (!FPDFAnnot_GetRect(annot, &rect)) return {};
    return space.toView(rect.left, rect.bottom, rect.right, rect.top);
}

bool sameBounds(const QRectF &a, const QRectF &b)
{
    constexpr double tolerance = 0.5;
    return std::abs(a.left() - b.left()) <= tolerance
        && std::abs(a.top() - b.top()) <= tolerance
        && std::abs(a.right() - b.right()) <= tolerance
        && std::abs(a.bottom() - b.bottom()) <= tolerance;
}

void setAnnotationRect(FPDF_ANNOTATION annot, const QRectF &bounds, const PdfiumPageSpace &space)
{
    const FS_RECTF rect = pdfRect(bounds, space);
    FPDFAnnot_SetRect(annot, &rect);
}

void appendLinkQuadPoints(FPDF_ANNOTATION annot, const QList<QRectF> &rects,
                          const PdfiumPageSpace &space)
{
    for (const QRectF &rect : rects) {
        const QPointF p1 = space.toPdf(rect.topLeft()), p2 = space.toPdf(rect.topRight());
        const QPointF p3 = space.toPdf(rect.bottomLeft()), p4 = space.toPdf(rect.bottomRight());
        FS_QUADPOINTSF quad {};
        quad.x1 = static_cast<float>(p1.x()); quad.y1 = static_cast<float>(p1.y());
        quad.x2 = static_cast<float>(p2.x()); quad.y2 = static_cast<float>(p2.y());
        quad.x3 = static_cast<float>(p3.x()); quad.y3 = static_cast<float>(p3.y());
        quad.x4 = static_cast<float>(p4.x()); quad.y4 = static_cast<float>(p4.y());
        FPDFAnnot_AppendAttachmentPoints(annot, &quad);
    }
}

QString pageObjectMarkName(FPDF_PAGEOBJECTMARK mark)
{
    unsigned long bytes = 0;
    if (!mark || !FPDFPageObjMark_GetName(mark, nullptr, 0, &bytes) || bytes <= 2)
        return {};
    std::vector<unsigned short> buffer(bytes / 2 + 1, 0);
    if (!FPDFPageObjMark_GetName(mark, buffer.data(), bytes, &bytes)) return {};
    return QString::fromUtf16(reinterpret_cast<const char16_t *>(buffer.data()));
}

FPDF_PAGEOBJECTMARK linkStyleMark(FPDF_PAGEOBJECT object)
{
    const int count = FPDFPageObj_CountMarks(object);
    for (int i = 0; i < count; ++i)
        if (pageObjectMarkName(
                FPDFPageObj_GetMark(object, static_cast<unsigned long>(i)))
                == QLatin1String("OpenPDFLinkStyle"))
            return FPDFPageObj_GetMark(object, static_cast<unsigned long>(i));
    return nullptr;
}

FPDF_PAGEOBJECTMARK markLinkStyle(FPDF_DOCUMENT doc, FPDF_PAGEOBJECT object,
                                  bool rememberFill)
{
    if (!object) return nullptr;
    if (FPDF_PAGEOBJECTMARK existing = linkStyleMark(object)) return existing;
    FPDF_PAGEOBJECTMARK mark = FPDFPageObj_AddMark(object, "OpenPDFLinkStyle");
    if (!mark || !rememberFill) return mark;

    unsigned int r = 0, g = 0, b = 0, a = 255;
    FPDFPageObj_GetFillColor(object, &r, &g, &b, &a);
    FPDFPageObjMark_SetIntParam(doc, object, mark, "R", static_cast<int>(r));
    FPDFPageObjMark_SetIntParam(doc, object, mark, "G", static_cast<int>(g));
    FPDFPageObjMark_SetIntParam(doc, object, mark, "B", static_cast<int>(b));
    FPDFPageObjMark_SetIntParam(doc, object, mark, "A", static_cast<int>(a));
    return mark;
}

FPDF_PAGEOBJECT blueUnderline(FPDF_DOCUMENT doc, const QRectF &rect,
                              const PdfiumPageSpace &space)
{
    const QPointF from = space.toPdf(QPointF(rect.left(), rect.bottom() - 0.8));
    const QPointF to   = space.toPdf(QPointF(rect.right(), rect.bottom() - 0.8));
    FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(static_cast<float>(from.x()),
                                                     static_cast<float>(from.y()));
    if (!path) return nullptr;
    FPDFPath_LineTo(path, static_cast<float>(to.x()), static_cast<float>(to.y()));
    FPDFPageObj_SetStrokeColor(path, 0, 102, 204, 255);
    FPDFPageObj_SetStrokeWidth(path, 0.7f);
    FPDFPath_SetDrawMode(path, FPDF_FILLMODE_NONE, true);
    markLinkStyle(doc, path, false);
    return path;
}

bool centerIn(const QRectF &box, const QList<QRectF> &rects)
{
    for (const QRectF &rect : rects)
        if (rect.contains(box.center())) return true;
    return false;
}

void colorLinkedText(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex,
                     const EditSession &session, const PdfiumPageSpace &space)
{
    QList<QRectF> rects;
    for (const EditSession::LinkEdit &edit : session.linkEdits()) {
        if (edit.page != pageIndex || edit.existing || edit.removed || !edit.colorText)
            continue;
        rects += edit.textRects.isEmpty() ? QList<QRectF>{ edit.pdfBounds }
                                         : edit.textRects;
    }
    if (rects.isEmpty()) return;

    std::vector<FPDF_PAGEOBJECT> objects;

    FPDF_TEXTPAGE textPage = FPDFText_LoadPage(page);
    if (!textPage) return;
    const int count = FPDFText_CountChars(textPage);
    objects.reserve(count > 0 ? static_cast<size_t>(count) : 0);
    for (int i = 0; i < count; ++i) {
        double left = 0, right = 0, bottom = 0, top = 0;
        if (!FPDFText_GetCharBox(textPage, i, &left, &right, &bottom, &top)) continue;
        const QRectF box = space.toView(left, bottom, right, top);
        if (!centerIn(box, rects)) continue;

        FPDF_PAGEOBJECT object = FPDFText_GetTextObject(textPage, i);
        if (object && std::find(objects.begin(), objects.end(), object) == objects.end())
            objects.push_back(object);
    }
    FPDFText_ClosePage(textPage);

    for (FPDF_PAGEOBJECT object : objects) {
        markLinkStyle(doc, object, true);
        FPDFPageObj_SetFillColor(object, 0, 102, 204, 255);
    }
    for (const QRectF &rect : rects)
        if (FPDF_PAGEOBJECT underline = blueUnderline(doc, rect, space))
            FPDFPage_InsertObject(page, underline);
}

void removeLinkStyle(FPDF_DOCUMENT doc, FPDF_PAGE page, const QList<QRectF> &rects,
                     const PdfiumPageSpace &space)
{
    Q_UNUSED(doc)
    std::vector<FPDF_PAGEOBJECT> removed;
    const int count = FPDFPage_CountObjects(page);
    for (int i = 0; i < count; ++i) {
        FPDF_PAGEOBJECT object = FPDFPage_GetObject(page, i);
        FPDF_PAGEOBJECTMARK mark = object ? linkStyleMark(object) : nullptr;
        if (!mark) continue;
        const QRectF bounds = objectBoundsQt(object, space);
        if (!rects.isEmpty() && !centerIn(bounds, rects)) {
            bool overlaps = false;
            for (const QRectF &rect : rects)
                if (rect.intersects(bounds)) { overlaps = true; break; }
            if (!overlaps) continue;
        }
        if (FPDFPageObj_GetType(object) == FPDF_PAGEOBJ_TEXT) {
            int r = 0, g = 0, b = 0, a = 255;
            FPDFPageObjMark_GetParamIntValue(mark, "R", &r);
            FPDFPageObjMark_GetParamIntValue(mark, "G", &g);
            FPDFPageObjMark_GetParamIntValue(mark, "B", &b);
            FPDFPageObjMark_GetParamIntValue(mark, "A", &a);
            FPDFPageObj_SetFillColor(object, r, g, b, a);
            FPDFPageObj_RemoveMark(object, mark);
        } else if (FPDFPage_RemoveObject(page, object)) {
            removed.push_back(object);
        }
    }
    for (FPDF_PAGEOBJECT object : removed) FPDFPageObj_Destroy(object);
}

void applyLinkEdits(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex,
                    const EditSession &session, const PdfiumPageSpace &space)
{
    for (const EditSession::LinkEdit &edit : session.linkEdits()) {
        if (edit.page != pageIndex || !edit.existing) continue;

        if (edit.removed && edit.colorText)
            removeLinkStyle(doc, page,
                edit.textRects.isEmpty() ? QList<QRectF>{ edit.pdfBounds }
                                         : edit.textRects,
                space);

        const int count = FPDFPage_GetAnnotCount(page);
        for (int i = 0; i < count; ++i) {
            FPDF_ANNOTATION annot = FPDFPage_GetAnnot(page, i);
            if (!annot) continue;
            const bool match = FPDFAnnot_GetSubtype(annot) == FPDF_ANNOT_LINK
                && uriOf(doc, annot) == edit.originalUrl
                && sameBounds(annotationBounds(annot, space), edit.originalBounds);
            if (!match) {
                FPDFPage_CloseAnnot(annot);
                continue;
            }
            if (edit.removed) {
                FPDFPage_CloseAnnot(annot);
                FPDFPage_RemoveAnnot(page, i);
            } else {
                setAnnotationRect(annot, edit.pdfBounds, space);
                FPDFAnnot_SetURI(annot, edit.url.toUtf8().constData());
                FPDFPage_CloseAnnot(annot);
            }
            break;
        }
    }

    for (const EditSession::LinkEdit &edit : session.linkEdits()) {
        if (edit.page != pageIndex || edit.existing || edit.removed) continue;
        FPDF_ANNOTATION annot = FPDFPage_CreateAnnot(page, FPDF_ANNOT_LINK);
        if (!annot) continue;
        setAnnotationRect(annot, edit.pdfBounds, space);
        appendLinkQuadPoints(annot, edit.textRects, space);
        FPDFAnnot_SetBorder(annot, 0.0f, 0.0f, 0.0f);
        FPDFAnnot_SetURI(annot, edit.url.toUtf8().constData());
        FPDFPage_CloseAnnot(annot);
    }
}

}

namespace {

// What of a page's edits is read while the original objects are all still there.
struct Reading {
    QList<Blank>                                      blanks;
    QHash<FPDF_PAGEOBJECT, QPointF>                   stands;
    QHash<int, std::shared_ptr<PdfiumText::Typeset>>  plans;
    PdfiumTextCut::Again                              remainders;
};

Reading readPage(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex, const QList<EditSession::Edit> &edits,
                 const PdfiumPageSpace &space, const QHash<int, FPDF_PAGE> *sourcePages,
                 PdfiumFormParts &parts)
{
    Reading read;
    const auto onPage = [pageIndex](const EditSession::Edit &e) {
        return e.page == pageIndex && e.formField.isEmpty();
    };
    FPDF_TEXTPAGE textPage = nullptr;
    for (const EditSession::Edit &e : edits)
        if (onPage(e) && !textPage) textPage = FPDFText_LoadPage(page);
    for (int i = 0; i < edits.size(); ++i) {
        const EditSession::Edit &e = edits.at(i);
        if (!onPage(e) || !e.newText.isNull()) continue;
        Blank b;
        b.edit    = i;
        b.area    = e.pdfBounds;
        b.objects = textObjectsIn(page, eraseAreas(e), space, textPage, &read.stands);
        // A scan's text layer is invisible; what is written there takes nothing of it.
        if (!e.scanned) b.origin = PdfiumText::originOf(b.objects, textPage);
        read.blanks.append(b);
    }
    QList<int> reset;
    for (const int i : EditSession::settingOrder(edits)) {
        const EditSession::Edit &e = edits.at(i);
        if (!onPage(e) || e.newText.isEmpty()) continue;
        const Blank *blank = blankOf(read.blanks, e);
        // A copy over one that is set anew is set anew too, so it stays over it.
        const bool keep = std::none_of(reset.cbegin(), reset.cend(), [&](int under) { return EditSession::copiesOfOne(edits.at(under), e); });
        const auto plan = std::make_shared<PdfiumText::Typeset>(
            doc, page, textPage, e, blank ? &blank->origin : nullptr, true, sourcePages, keep, &parts);
        read.plans.insert(i, plan);
        if (!e.layers.isEmpty() && !plan->untouched()) reset.append(i);
    }
    // What of a cut object lies outside every erased area is set again in
    // place, in the object's own style, by a plan that keeps no object.
    if (textPage && !read.blanks.isEmpty()) {
        QList<QRectF> areas;
        for (const Blank &b : std::as_const(read.blanks)) areas += eraseAreas(edits.at(b.edit));
        read.remainders = PdfiumTextCut::setAgain(doc, page, textPage, pageIndex,
                                                  PdfiumTextCut::cut(textPage, areas, space, PdfiumTextCut::Inside::Centre),
                                                  std::numeric_limits<double>::max(), sourcePages, &parts);
    }
    if (textPage) FPDFText_ClosePage(textPage);
    return read;
}

// A scan's areas cleared of their ink, and those whose pixels cannot be read, which are painted over.
struct Cleared {
    QList<PdfiumScanInk::Piece> pieces;
    QList<QRectF>               flat;
    QColor                      paper;
};

}

void PdfiumEdits::applyToPage(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex, const QString &path,
                              const EditSession &session, const QHash<int, FPDF_PAGE> *sourcePages,
                              PdfiumScanInk::Cache *ink, QHash<QList<int>, FPDF_PAGEOBJECT> *moved)
{
    if (!doc || !page) return;
    const PdfiumPageSpace space(page);
    const QList<EditSession::Edit> &edits = session.edits();

    // Images are found by their place among the original objects, so they go first.
    std::vector<FPDF_PAGEOBJECT> removed;
    PdfiumFormParts parts(page, path, pageIndex);
    QList<EditSession::ImageChange> imageChanges;
    for (const EditSession::ImageChange &c : session.imageChanges())
        if (c.page == pageIndex) imageChanges.append(c);
    if (!imageChanges.isEmpty()) PdfiumImages::apply(doc, page, imageChanges, parts, removed, moved);

    // Text an edit takes out of a form is set on the page, where it can be taken out alone.
    QList<QRectF> erased;
    for (const EditSession::Edit &e : edits)
        if (e.page == pageIndex && e.formField.isEmpty() && e.newText.isNull() && !e.scanned)
            erased += eraseAreas(e);
    parts.hoistText(erased, space, removed);

    Reading read = readPage(doc, page, pageIndex, edits, space, sourcePages, parts);
    const QList<Blank> &blanks = read.blanks;
    const auto &plans = read.plans;

    // A scan's blank leaves the words its edit keeps: their pixels and their text layer.
    const auto keptBy = [&](const Blank &b, bool words) {
        const EditSession::Edit &e = edits.at(b.edit);
        QList<ScanInk> kept;
        if (!e.scanned || e.eraseRects.isEmpty()) return kept;
        for (auto it = plans.cbegin(); it != plans.cend(); ++it) {
            const EditSession::Edit &t = edits.at(it.key());
            if (t.scanned && t.eraseRects == e.eraseRects) kept += it.value()->keptOnScan(words);
        }
        return kept;
    };
    // A scan's pixels are read while the page is still the scan. Those of a page
    // whose images the session changed are not the open document's and are not kept.
    PdfiumScanInk::Cache *const pixels = imageChanges.isEmpty() ? ink : nullptr;
    const bool layered = PdfiumScanInk::layered(page);
    QHash<int, PdfiumScanInk::Edited> scans;
    for (auto it = plans.cbegin(); it != plans.cend(); ++it)
        scans.insert(it.key(), PdfiumScanInk::edited(page, pageIndex, edits.at(it.key()), *it.value(), layered, pixels));
    QList<Cleared> covers;
    for (const Blank &b : std::as_const(blanks)) {
        const EditSession::Edit &e = edits.at(b.edit);
        if (!e.scanned) continue;
        Cleared c;
        c.paper  = e.bgColor;
        c.pieces = PdfiumScanInk::cleared(page, pageIndex, PdfiumScanInk::withoutKept(eraseAreas(e), keptBy(b, false)), &c.flat, pixels);
        covers.append(c);
    }
    for (const Blank &b : blanks) {
        QList<FPDF_PAGEOBJECT> doomed = b.objects;
        for (auto it = plans.cbegin(); it != plans.cend(); ++it) {
            const EditSession::Edit &t = edits.at(it.key());
            if (!t.originalLines.isEmpty() && !t.scanned && t.sourceRect == b.area && it.value()->anchored())
                for (const QList<FPDF_PAGEOBJECT> replaced = it.value()->replaces(b.objects, space); FPDF_PAGEOBJECT obj : b.objects)
                    if (!replaced.contains(obj)) doomed.removeOne(obj);
        }
        if (const QList<ScanInk> kept = keptBy(b, true); !kept.isEmpty())
            doomed.removeIf([&](FPDF_PAGEOBJECT obj) {
                return PdfiumScanInk::inKept(read.stands.value(obj, objectBoundsQt(obj, space).center()), kept);
            });
        for (FPDF_PAGEOBJECT obj : doomed)
            if (FPDFPage_RemoveObject(page, obj)) removed.push_back(obj);
    }
    for (FPDF_PAGEOBJECT obj : std::as_const(read.remainders.cut))
        if (std::find(removed.cbegin(), removed.cend(), obj) == removed.cend()
                && FPDFPage_RemoveObject(page, obj))
            removed.push_back(obj);
    for (const Cleared &c : std::as_const(covers)) {
        PdfiumScanInk::paintOver(page, c.flat, c.paper, space);
        PdfiumScanInk::insert(doc, page, c.pieces, space);
    }
    for (const auto &rest : read.remainders.lines) rest->insertInto(page, space);
    // A box's fill lies under its text, also under the letters that are a scan's ink.
    for (const int i : EditSession::settingOrder(edits))
        if (const auto plan = plans.value(i)) {
            plan->insertInto(page, space);
            PdfiumScanInk::insert(doc, page, scans.value(i).moved, space);
            PdfiumScanInk::print(doc, page, plan->printed(), scans.value(i).look, edits.at(i).bgColor, space);
        }

    for (const EditSession::ImageEdit &ie : session.imageEdits())
        if (ie.page == pageIndex) insertImage(doc, page, ie, space);

    for (const EditSession::DrawStroke &stroke : session.drawStrokes())
        if (stroke.page == pageIndex) insertDrawStroke(page, stroke, space);

    colorLinkedText(doc, page, pageIndex, session, space);
    applyLinkEdits(doc, page, pageIndex, session, space);

    for (FPDF_PAGEOBJECT obj : removed) FPDFPageObj_Destroy(obj);
}

namespace {

void setAnnotationString(FPDF_ANNOTATION annotation, const char *key,
                         const QString &value)
{
    const std::u16string utf16 = value.toStdU16String();
    FPDFAnnot_SetStringValue(annotation, key,
        reinterpret_cast<FPDF_WIDESTRING>(utf16.c_str()));
}

QString noteString(FPDF_ANNOTATION annotation, const char *key)
{
    const unsigned long bytes = FPDFAnnot_GetStringValue(annotation, key, nullptr, 0);
    if (bytes <= sizeof(char16_t)) return {};
    std::vector<char16_t> buffer((bytes + sizeof(char16_t) - 1) / sizeof(char16_t));
    const unsigned long written = FPDFAnnot_GetStringValue(
        annotation, key, reinterpret_cast<FPDF_WCHAR *>(buffer.data()), bytes);
    if (written <= sizeof(char16_t)) return {};
    return QString::fromUtf16(buffer.data(),
        static_cast<qsizetype>(written / sizeof(char16_t) - 1));
}

bool sameNoteBounds(const QRectF &a, const QRectF &b)
{
    return qAbs(a.left() - b.left()) < 0.5
        && qAbs(a.top() - b.top()) < 0.5
        && qAbs(a.width() - b.width()) < 0.5
        && qAbs(a.height() - b.height()) < 0.5;
}

bool isNote(FPDF_ANNOTATION annotation, const EditSession::NoteEdit &edit,
            const PdfiumPageSpace &space)
{
    const int subtype = FPDFAnnot_GetSubtype(annotation);
    if (subtype != (edit.textRects.isEmpty() ? FPDF_ANNOT_TEXT : FPDF_ANNOT_HIGHLIGHT))
        return false;
    if (!edit.originalId.isEmpty()) return noteString(annotation, "NM") == edit.originalId;
    return noteString(annotation, "Contents") == edit.originalText
        && sameNoteBounds(annotationBounds(annotation, space), edit.originalBounds);
}

void setNoteStrings(FPDF_ANNOTATION annotation, const EditSession::NoteEdit &edit)
{
    setAnnotationString(annotation, "NM", edit.id);
    setAnnotationString(annotation, "T", edit.title);
    setAnnotationString(annotation, "Contents", edit.text);
    setAnnotationString(annotation, "OpenPDFPinned",
                        edit.pinned ? QStringLiteral("1") : QStringLiteral("0"));
}

}

namespace {

// The style an edit's text falls back to: that of the text it replaces.
PdfiumText::Origin originFor(FPDF_PAGE page, FPDF_TEXTPAGE textPage, const EditSession::Edit &edit)
{
    PdfiumText::Origin origin;
    if (!edit.scanned && !edit.sourceRect.isNull()
            && (edit.sourcePage < 0 || edit.sourcePage == edit.page)) {
        const QList<QRectF> areas = edit.eraseRects.isEmpty() ? QList<QRectF>{ edit.sourceRect }
                                                              : edit.eraseRects;
        origin = PdfiumText::originOf(textObjectsIn(page, areas, PdfiumPageSpace(page)),
                                      textPage);
    }
    return origin;
}

}

TextLayout::Metrics PdfiumEdits::metrics(FPDF_DOCUMENT doc, FPDF_PAGE page,
                                         FPDF_TEXTPAGE textPage, const EditSession::Edit &edit)
{
    if (!doc || !page) return {};
    const PdfiumText::Origin origin = originFor(page, textPage, edit);
    const PdfiumText::Typeset typeset(doc, page, textPage, edit,
                                      origin.font ? &origin : nullptr, false);
    return typeset.metrics();
}

QList<TextLayout::OriginalLine> PdfiumEdits::laidLines(FPDF_DOCUMENT doc, FPDF_PAGE page,
                                                       FPDF_TEXTPAGE textPage,
                                                       const EditSession::Edit &edit,
                                                       QList<QList<TextLayout::Source>> *sources,
                                                       QList<QList<TextLayout::Mark>> *marks)
{
    if (!doc || !page || edit.newText.isEmpty()) return {};
    const PdfiumText::Origin origin = originFor(page, textPage, edit);
    const PdfiumText::Typeset typeset(doc, page, textPage, edit,
                                      origin.font ? &origin : nullptr, true);
    return typeset.laidLines(sources, marks);
}

void PdfiumEdits::textAlone(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex,
                            const QList<EditSession::Edit> &edits, PdfiumScanInk::Cache *ink, bool lifted)
{
    // The page then holds the edits' text and nothing else: every line set
    // where it goes, also those that would stay the original objects. Lifted, a
    // scan's letters that would stay its own pixels come along as their ink, to be
    // carried over a page that has them blanked.
    if (!doc || !page) return;
    FPDF_TEXTPAGE textPage = FPDFText_LoadPage(page);
    const PdfiumPageSpace space(page);
    const bool layered = PdfiumScanInk::layered(page);
    std::vector<std::unique_ptr<PdfiumText::Typeset>> plans;
    QList<PdfiumScanInk::Edited> scans;
    QList<Cleared> covers;
    for (const int i : EditSession::settingOrder(edits)) {
        const EditSession::Edit &e = edits.at(i);
        if (e.newText.isEmpty() || !e.formField.isEmpty()) continue;
        const PdfiumText::Origin origin = originFor(page, textPage, e);
        plans.push_back(std::make_unique<PdfiumText::Typeset>(
            doc, page, textPage, e, origin.font ? &origin : nullptr, true, nullptr, false));
        if (lifted) plans.back()->liftFromScan();
        scans.append(PdfiumScanInk::edited(page, pageIndex, e, *plans.back(), layered, ink));
        // The page under the text of a scan is drawn without its blank, so the
        // text brings the cover of what it replaces.
        if (!e.scanned || lifted) continue;
        Cleared c;
        c.paper  = e.bgColor;
        c.pieces = PdfiumScanInk::cleared(page, pageIndex, PdfiumScanInk::withoutKept(eraseAreas(e), plans.back()->keptOnScan()),
                                          &c.flat, ink);
        covers.append(c);
    }
    // From the front: PDFium looks each object up from there, so this stays linear.
    while (FPDFPage_CountObjects(page) > 0) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(page, 0);
        if (!FPDFPage_RemoveObject(page, obj)) break;
        FPDFPageObj_Destroy(obj);
    }
    for (const Cleared &c : std::as_const(covers)) {
        PdfiumScanInk::paintOver(page, c.flat, c.paper, space);
        PdfiumScanInk::insert(doc, page, c.pieces, space);
    }
    for (size_t i = 0; i < plans.size(); ++i) {
        plans[i]->insertInto(page, space);
        PdfiumScanInk::insert(doc, page, scans.at(qsizetype(i)).moved, space);
        PdfiumScanInk::print(doc, page, plans[i]->printed(), scans.at(qsizetype(i)).look, plans[i]->paper(), space);
    }
    plans.clear();
    if (textPage) FPDFText_ClosePage(textPage);
}

void PdfiumEdits::applyNoteEdits(FPDF_PAGE page, int pageIndex,
                                 const EditSession &session)
{
    if (!page) return;
    const PdfiumPageSpace space(page);

    for (const EditSession::NoteEdit &edit : session.noteEdits()) {
        if (edit.page != pageIndex || !edit.existing) continue;

        const int count = FPDFPage_GetAnnotCount(page);
        for (int i = 0; i < count; ++i) {
            FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page, i);
            if (!annotation) continue;
            if (!isNote(annotation, edit, space)) {
                FPDFPage_CloseAnnot(annotation);
                continue;
            }
            if (edit.removed) {
                FPDFPage_CloseAnnot(annotation);
                FPDFPage_RemoveAnnot(page, i);
            } else {
                // A highlight's rectangle follows its text, not the marker shown beside it.
                if (edit.textRects.isEmpty()) setAnnotationRect(annotation, edit.pdfBounds, space);
                setNoteStrings(annotation, edit);
                if (edit.color.isValid() && edit.color != edit.originalColor) {
                    FPDFAnnot_SetColor(annotation, FPDFANNOT_COLORTYPE_Color, edit.color.red(),
                                       edit.color.green(), edit.color.blue(), 255);
                    // A drawn icon keeps the old color; without one every reader draws it anew.
                    FPDFAnnot_SetAP(annotation, FPDF_ANNOT_APPEARANCEMODE_NORMAL, nullptr);
                }
                FPDFPage_CloseAnnot(annotation);
            }
            break;
        }
    }

    for (const EditSession::NoteEdit &edit : session.noteEdits()) {
        if (edit.page != pageIndex || edit.existing || edit.removed) continue;
        const bool highlight = !edit.textRects.isEmpty();
        FPDF_ANNOTATION annotation = FPDFPage_CreateAnnot(
            page, highlight ? FPDF_ANNOT_HIGHLIGHT : FPDF_ANNOT_TEXT);
        if (!annotation) continue;
        if (highlight) {
            QRectF bounds;
            for (const QRectF &rect : edit.textRects) bounds = bounds.united(rect);
            setAnnotationRect(annotation, bounds, space);
            appendLinkQuadPoints(annotation, edit.textRects, space);
            setAnnotationString(annotation, "OpenPDFNote", QStringLiteral("1"));
        } else {
            setAnnotationRect(annotation, edit.pdfBounds, space);
        }
        const QColor color = edit.color.isValid() ? edit.color : QColor(255, 204, 0);
        FPDFAnnot_SetColor(annotation, FPDFANNOT_COLORTYPE_Color, color.red(), color.green(),
                           color.blue(), 255);
        setNoteStrings(annotation, edit);
        FPDFPage_CloseAnnot(annotation);
    }
}

void PdfiumEdits::showNoteHighlights(FPDF_PAGE page, int pageIndex, const EditSession *session)
{
    // The preview hides a highlight the session removes; the flag lives only in
    // the open document, the writer starts from the file.
    if (!page) return;
    const PdfiumPageSpace space(page);
    const int count = FPDFPage_GetAnnotCount(page);
    for (int i = 0; i < count; ++i) {
        FPDF_ANNOTATION annotation = FPDFPage_GetAnnot(page, i);
        if (!annotation) continue;
        if (FPDFAnnot_GetSubtype(annotation) == FPDF_ANNOT_HIGHLIGHT) {
            bool hide = false;
            if (session)
                for (const EditSession::NoteEdit &edit : session->noteEdits())
                    if (edit.page == pageIndex && edit.existing && edit.removed
                            && !edit.textRects.isEmpty() && isNote(annotation, edit, space)) {
                        hide = true;
                        break;
                    }
            const bool ours = noteString(annotation, "OpenPDFHidden") == QLatin1String("1");
            const int flags = FPDFAnnot_GetFlags(annotation);
            if (hide && !(flags & FPDF_ANNOT_FLAG_HIDDEN)) {
                FPDFAnnot_SetFlags(annotation, flags | FPDF_ANNOT_FLAG_HIDDEN);
                setAnnotationString(annotation, "OpenPDFHidden", QStringLiteral("1"));
            } else if (!hide && ours) {
                FPDFAnnot_SetFlags(annotation, flags & ~FPDF_ANNOT_FLAG_HIDDEN);
                setAnnotationString(annotation, "OpenPDFHidden", QStringLiteral("0"));
            }
        }
        FPDFPage_CloseAnnot(annotation);
    }
}
