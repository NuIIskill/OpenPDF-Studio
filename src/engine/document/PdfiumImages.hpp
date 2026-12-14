#pragma once

#include "engine/edit/EditSession.hpp"

#include <fpdfview.h>

#include <QHash>
#include <QImage>
#include <QList>
#include <QRect>
#include <QRectF>

#include <vector>

class PdfiumFormParts;

/// Finds, extracts and removes the image objects of a PDFium page.
namespace PdfiumImages {

struct Found {
    QList<int>      key;
    QRectF          visible;
    FPDF_PAGEOBJECT object { nullptr };
    QRectF          bounds;
    bool            margined { false };
};

QList<Found> find(FPDF_PAGE page);

void markPart(FPDF_DOCUMENT doc, FPDF_PAGEOBJECT image, const QRect &part);

QImage extract(FPDF_DOCUMENT doc, FPDF_PAGE page, const Found &found);

void apply(FPDF_DOCUMENT doc, FPDF_PAGE page, const QList<EditSession::ImageChange> &changes,
           PdfiumFormParts &parts, std::vector<FPDF_PAGEOBJECT> &removed,
           QHash<QList<int>, FPDF_PAGEOBJECT> *moved = nullptr);

void shift(FPDF_PAGE page, FPDF_PAGEOBJECT object, const QRectF &from, const QRectF &to);

}
