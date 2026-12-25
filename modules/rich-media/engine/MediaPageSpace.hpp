// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#pragma once

#include <QTransform>

#include <optional>

class QPDFPageObjectHelper;

/// The page as shown, in points from its top left corner, against PDF user space.
namespace MediaPageSpace {

int quarterTurns(QPDFPageObjectHelper &page);

std::optional<QTransform> fromUserSpace(QPDFPageObjectHelper &page);

}
