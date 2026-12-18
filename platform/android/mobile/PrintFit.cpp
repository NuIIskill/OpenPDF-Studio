#include "PrintFit.hpp"

#include "engine/document/PdfiumLock.hpp"

#include <QFile>
#include <QRectF>
#include <QTransform>

#include <fpdf_annot.h>
#include <fpdf_edit.h>
#include <fpdf_flatten.h>
#include <fpdf_save.h>
#include <fpdf_transformpage.h>
#include <fpdfview.h>

#include <memory>

namespace {

struct Closer {
    void operator()(FPDF_DOCUMENT doc) const { FPDF_CloseDocument(doc); }
    void operator()(FPDF_PAGE page) const { FPDF_ClosePage(page); }
};
using Doc  = std::unique_ptr<std::remove_pointer_t<FPDF_DOCUMENT>, Closer>;
using Page = std::unique_ptr<std::remove_pointer_t<FPDF_PAGE>, Closer>;

Doc load(const QString &path, const QString &password)
{
    const QByteArray word = password.toUtf8();
    return Doc(FPDF_LoadDocument(path.toUtf8().constData(), word.isEmpty() ? nullptr : word.constData()));
}

struct Sink : FPDF_FILEWRITE
{
    explicit Sink(const QString &path) : FPDF_FILEWRITE{ 1, &Sink::put }, file(path) {}
    static int put(FPDF_FILEWRITE *self, const void *data, unsigned long size)
    {
        return static_cast<Sink *>(self)->file.write(static_cast<const char *>(data), size)
               == qint64(size);
    }
    QFile file;
};

// What is seen on the page is printed, as on the desktop.
bool flatten(FPDF_PAGE page)
{
    if (FPDFPage_GetAnnotCount(page) == 0) return true;
    // Marks without a picture of their own get one when they are drawn for the first time.
    if (FPDF_BITMAP dot = FPDFBitmap_Create(1, 1, 0)) {
        FPDF_RenderPageBitmap(dot, page, 0, 0, 1, 1, 0, FPDF_ANNOT);
        FPDFBitmap_Destroy(dot);
    }
    return FPDFPage_Flatten(page, FLAT_NORMALDISPLAY) != FLATTEN_FAIL;
}

double fitting(const QSizeF &size, const QSizeF &room)
{
    return qMin(room.width() / size.width(), room.height() / size.height());
}

// From the page's own coordinates to those of the page turned by quarters, its corner at 0, 0.
QTransform turned(const QRectF &box, int quarters)
{
    switch (quarters % 4) {
    case 1:  return { 0, -1, 1, 0, -box.top(), box.right() };
    case 2:  return { -1, 0, 0, -1, box.right(), box.bottom() };
    case 3:  return { 0, 1, -1, 0, box.bottom(), -box.left() };
    default: return { 1, 0, 0, 1, -box.left(), -box.top() };
    }
}

bool lay(FPDF_PAGE page, const QSizeF &paper, const QMarginsF &margins)
{
    FS_RECTF bounds;
    if (!FPDF_GetPageBoundingBox(page, &bounds)) return false;
    // Up is up here: the rect's top is the lower edge.
    const QRectF box(QPointF(bounds.left, bounds.bottom), QPointF(bounds.right, bounds.top));
    if (box.isEmpty()) return false;

    int quarters = FPDFPage_GetRotation(page);
    QSizeF shown = quarters % 2 ? box.size().transposed() : box.size();
    const QSizeF room(paper.width() - margins.left() - margins.right(),
                      paper.height() - margins.top() - margins.bottom());
    if (room.isEmpty()) return false;
    if (quarters == 0 && qAbs(shown.width() - room.width()) < 1.5 && qAbs(shown.height() - room.height()) < 1.5
            && margins.isNull())
        return true;
    if (fitting(shown.transposed(), room) > fitting(shown, room) * 1.05) {
        ++quarters;
        shown.transpose();
    }

    const double scale = fitting(shown, room);
    const QRectF place(margins.left() + (room.width() - shown.width() * scale) / 2,
                       margins.bottom() + (room.height() - shown.height() * scale) / 2,
                       shown.width() * scale, shown.height() * scale);
    const QTransform to = turned(box, quarters) * QTransform::fromScale(scale, scale)
                        * QTransform::fromTranslate(place.left(), place.top());
    const FS_MATRIX matrix { float(to.m11()), float(to.m12()), float(to.m21()),
                             float(to.m22()), float(to.dx()), float(to.dy()) };
    // Of a cropped page only the part it shows.
    const FS_RECTF clip { float(place.left()), float(place.bottom()), float(place.right()), float(place.top()) };
    if (!FPDFPage_TransFormWithClip(page, &matrix, &clip)) return false;
    FPDFPage_SetRotation(page, 0);
    FPDFPage_SetMediaBox(page, 0, 0, float(paper.width()), float(paper.height()));
    FPDFPage_SetCropBox(page, 0, 0, float(paper.width()), float(paper.height()));
    return true;
}

}

QSizeF PrintFit::firstPage(const QString &pdf, const QString &password)
{
    PdfiumLock lock;
    const Doc doc = load(pdf, password);
    FS_SIZEF size {};
    if (doc) FPDF_GetPageSizeByIndexF(doc.get(), 0, &size);
    return { size.width, size.height };
}

bool PrintFit::write(const QString &pdf, const QString &password, const QString &out,
                     const QSizeF &paper, const QMarginsF &margins)
{
    PdfiumLock lock;
    const Doc doc = load(pdf, password);
    if (!doc) return false;
    for (int i = 0; i < FPDF_GetPageCount(doc.get()); ++i) {
        if (const Page page(FPDF_LoadPage(doc.get(), i)); !page || !flatten(page.get())) return false;
        // Flattening changes the file, the page has to be read again.
        const Page page(FPDF_LoadPage(doc.get(), i));
        if (!page || !lay(page.get(), paper, margins)) return false;
        PdfiumLock::yieldToOthers();
    }
    Sink sink(out);
    return sink.file.open(QIODevice::WriteOnly)
        && FPDF_SaveAsCopy(doc.get(), &sink, FPDF_REMOVE_SECURITY) && sink.file.flush();
}
