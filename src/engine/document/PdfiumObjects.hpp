#pragma once

#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/edit/EditSession.hpp"

#include <fpdf_edit.h>

#include <QColor>
#include <QPointF>
#include <QtMath>

#include <cmath>

/// Changes to a PDFium page object that the text writers share.
namespace PdfiumObjects {

inline void rotateObject(FPDF_PAGEOBJECT object, const EditSession::Edit &edit,
                  const PdfiumPageSpace &space)
{
    if (!object || qFuzzyIsNull(edit.box.rotationDeg)) return;
    const double a = qDegreesToRadians(-edit.box.rotationDeg);
    const double cs = std::cos(a), sn = std::sin(a);
    const QPointF center = space.toPdf(edit.pdfBounds.center());
    FPDFPageObj_Transform(object, cs, sn, -sn, cs,
                          center.x() - cs * center.x() + sn * center.y(),
                          center.y() - sn * center.x() - cs * center.y());
}

inline void setColor(FPDF_PAGEOBJECT object, const QColor &color, double opacity, bool stroke)
{
    const unsigned alpha = unsigned(qRound(color.alpha() * qBound(0.0, opacity, 1.0)));
    if (stroke) FPDFPageObj_SetStrokeColor(object, color.red(), color.green(), color.blue(), alpha);
    else        FPDFPageObj_SetFillColor(object, color.red(), color.green(), color.blue(), alpha);
}

}
