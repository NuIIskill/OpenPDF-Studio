#pragma once

#include "engine/document/PdfiumScanInk.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/edit/TextLayout.hpp"

#include <fpdfview.h>

#include <QHash>
#include <QString>

/// Applies session edits to a PDFium page object list.
namespace PdfiumEdits {

void applyToPage(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex, const QString &path,
                 const EditSession &session, const QHash<int, FPDF_PAGE> *sourcePages = nullptr,
                 PdfiumScanInk::Cache *ink = nullptr,
                 QHash<QList<int>, FPDF_PAGEOBJECT> *moved = nullptr);

void applyNoteEdits(FPDF_PAGE page, int pageIndex, const EditSession &session);

void showNoteHighlights(FPDF_PAGE page, int pageIndex, const EditSession *session);

TextLayout::Metrics metrics(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_TEXTPAGE textPage,
                            const EditSession::Edit &edit);

void textAlone(FPDF_DOCUMENT doc, FPDF_PAGE page, int pageIndex, const QList<EditSession::Edit> &edits,
               PdfiumScanInk::Cache *ink = nullptr, bool lifted = false);

QList<TextLayout::OriginalLine> laidLines(FPDF_DOCUMENT doc, FPDF_PAGE page, FPDF_TEXTPAGE textPage,
                                          const EditSession::Edit &edit,
                                          QList<QList<TextLayout::Source>> *sources,
                                          QList<QList<TextLayout::Mark>> *marks = nullptr);

}
