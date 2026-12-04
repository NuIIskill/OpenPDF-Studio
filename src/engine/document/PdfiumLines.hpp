#pragma once

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>

/// A character as PDFium reports it, with what the line builder worked out about it.
struct PdfiumChar {
    QRectF  box;
    QString ch;
    int    index { 0 };
    double fontSize { 0.0 };

    double baseline { 0.0 };
    double originX  { 0.0 };
    double endX     { 0.0 };
    const void *object { nullptr };
    double trackGap { 0.0 };
    bool   generated { false };
    bool   turned { false };
    int    turn { 0 };
    int    row { 0 };
    double written { 0.0 };
    double level { 0.0 };
    double slope { 0.0 };
    bool   askew { false };
    bool   ligated { false };
    const void *hiddenWord { nullptr };
};

/// A line of text built from the characters of a page.
struct PdfiumLine {
    QRectF  rect;
    QString text;
    double  baseline { 0.0 };
    QList<double> charX;
    QList<QPointF> charIn;
    QList<double> charRise;
    QList<bool>   objectStart;
    double  endX { 0.0 };
    const void *lastObject { nullptr };
    int     turn { 0 };
    QRectF  shown;

    void append(const PdfiumChar &c)
    {
        for (int k = 0; k < c.ch.size(); ++k) {
            charX.append(c.originX);
            charIn.append(c.box.isEmpty() ? QPointF(c.originX + 0.5, c.baseline - 1.0) : c.box.center());
            charRise.append(baseline - c.written);
            objectStart.append(k == 0 && (charX.size() == 1 || c.object != lastObject));
        }
        lastObject = c.object;
        text += c.ch;
    }
};
