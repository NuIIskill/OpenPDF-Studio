// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/engine/MediaPageSpace.hpp"

#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <algorithm>

int MediaPageSpace::quarterTurns(QPDFPageObjectHelper &page)
{
    QPDFObjectHandle rotate = page.getAttribute("/Rotate", false);
    const int degrees = rotate.isInteger() ? static_cast<int>(rotate.getIntValue()) : 0;
    return ((degrees / 90) % 4 + 4) % 4;
}

std::optional<QTransform> MediaPageSpace::fromUserSpace(QPDFPageObjectHelper &page)
{
    QPDFObjectHandle mediaBox = page.getMediaBox();
    QPDFObjectHandle cropBox  = page.getCropBox();
    if (!cropBox.isRectangle()) cropBox = mediaBox;
    if (!cropBox.isRectangle()) return std::nullopt;
    if (!mediaBox.isRectangle()) mediaBox = cropBox;

    const auto media = mediaBox.getArrayAsRectangle();
    const auto crop  = cropBox.getArrayAsRectangle();
    const double left   = std::max(std::min(media.llx, media.urx), std::min(crop.llx, crop.urx));
    const double right  = std::min(std::max(media.llx, media.urx), std::max(crop.llx, crop.urx));
    const double bottom = std::max(std::min(media.lly, media.ury), std::min(crop.lly, crop.ury));
    const double top    = std::min(std::max(media.lly, media.ury), std::max(crop.lly, crop.ury));
    const double width = right - left, height = top - bottom;
    if (width <= 0.0 || height <= 0.0) return std::nullopt;

    const QTransform upright(1, 0, 0, -1, -left, top);
    switch (quarterTurns(page)) {
    case 1:  return upright * QTransform(0, 1, -1, 0, height, 0);
    case 2:  return upright * QTransform(-1, 0, 0, -1, width, height);
    case 3:  return upright * QTransform(0, -1, 1, 0, 0, width);
    default: return upright;
    }
}
