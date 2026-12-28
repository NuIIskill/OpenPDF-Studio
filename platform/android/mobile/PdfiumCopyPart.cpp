#include "PdfiumCopyPart.hpp"

#include <QList>
#include <QSize>

namespace { thread_local const PdfiumCopy::Calls *t_calls = nullptr; }

// The engine's own code once more, with its calls sent to the copy, so both cut alike.
#define PdfiumPart                     PdfiumPartOfCopy
#define FPDFBitmap_GetBuffer           t_calls->FPDFBitmap_GetBuffer
#define FPDFBitmap_GetFormat           t_calls->FPDFBitmap_GetFormat
#define FPDFBitmap_GetStride           t_calls->FPDFBitmap_GetStride
#define FPDFPage_CountObjects          t_calls->FPDFPage_CountObjects
#define FPDFPage_GetObject             t_calls->FPDFPage_GetObject
#define FPDFPageObj_GetType            t_calls->FPDFPageObj_GetType
#define FPDFFormObj_CountObjects       t_calls->FPDFFormObj_CountObjects
#define FPDFFormObj_GetObject          t_calls->FPDFFormObj_GetObject
#define FPDFImageObj_GetImagePixelSize t_calls->FPDFImageObj_GetImagePixelSize
#include "engine/document/PdfiumPart.cpp"

PdfiumCopyPart::Frame PdfiumCopyPart::frameFor(const PdfiumCopy::Calls &calls, FPDF_PAGE page,
                                               const QRect &part, const QSize &pagePx)
{
    t_calls = &calls;
    const PdfiumPartOfCopy::Frame frame = PdfiumPartOfCopy::frameFor(page, part, pagePx);
    return { frame.area, frame.part };
}

QImage PdfiumCopyPart::cut(const PdfiumCopy::Calls &calls, FPDF_BITMAP bitmap, const Frame &frame,
                           const QSize &part)
{
    t_calls = &calls;
    return PdfiumPartOfCopy::cut(bitmap, { frame.area, frame.part }, part);
}
