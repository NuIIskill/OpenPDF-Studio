#pragma once

#include "engine/edit/TextLayout.hpp"

#include <fpdfview.h>

#include <QHash>
#include <QList>
#include <QRectF>
#include <QSet>

#include <memory>
#include <vector>

class PdfiumFormParts;
class PdfiumPageSpace;

namespace PdfiumText { class Typeset; }

/// The text objects that areas take characters out of, and what of them lies outside.
namespace PdfiumTextCut {

enum class Inside { Centre, Touching };

struct Rest {
    TextLayout::OriginalLine line;
    FPDF_PAGEOBJECT          object { nullptr };
};

struct Result {
    QList<FPDF_PAGEOBJECT> cut;
    QList<FPDF_PAGEOBJECT> whole;
    QList<FPDF_PAGEOBJECT> turned;
    QSet<FPDF_PAGEOBJECT>  seen;
    QList<Rest>            rest;
};

Result cut(FPDF_TEXTPAGE textPage, const QList<QRectF> &areas, const PdfiumPageSpace &space,
           Inside inside);

struct Again {
    QList<FPDF_PAGEOBJECT>                            cut;
    std::vector<std::shared_ptr<PdfiumText::Typeset>> lines;
};

Again setAgain(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_TEXTPAGE textPage, int pageIndex,
               const Result &taken, double reach, const QHash<int, FPDF_PAGE> *sourcePages = nullptr,
               PdfiumFormParts *parts = nullptr);

}
