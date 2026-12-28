#pragma once

#include "PdfiumCopy.hpp"

/// PdfiumPart for a page of a PdfiumCopy.
namespace PdfiumCopyPart {

struct Frame {
    QRect  area;
    QPoint part;
};

Frame  frameFor(const PdfiumCopy::Calls &calls, FPDF_PAGE page, const QRect &part, const QSize &pagePx);
QImage cut(const PdfiumCopy::Calls &calls, FPDF_BITMAP bitmap, const Frame &frame, const QSize &part);

}
