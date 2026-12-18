#pragma once

#include <fpdfview.h>

#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>

#include <vector>

/// The text objects of a page that draw the same text over itself, as for a glow, a shadow or a bolder look.
class PdfiumTextCopies
{
public:
    struct Copy {
        FPDF_PAGEOBJECT object { nullptr };
        QPointF         by;
    };

    PdfiumTextCopies(FPDF_PAGE page, FPDF_TEXTPAGE textPage);

    bool any() const;
    QList<Copy> at(int character) const;
    QList<Copy> drawnWith(FPDF_PAGEOBJECT object) const;
    int onSpot(int character) const;
    QList<Copy> withTwins(FPDF_PAGEOBJECT object) const;
    bool isBelow(FPDF_PAGEOBJECT a, FPDF_PAGEOBJECT b) const { return m_order.value(a) < m_order.value(b); }
    static QList<Copy> of(const QList<Copy> &drawn, const QList<int> &layers);

private:
    struct Glyph {
        int             index { 0 };
        uint            code { 0 };
        double          size { 0.0 };
        QPointF         origin;
        QRectF          box;
        FPDF_PAGEOBJECT object { nullptr };
    };

    void findTwins(FPDF_PAGE page);
    QList<Copy> bottomFirst(QList<Copy> copies) const;

    std::vector<Glyph>                  m_glyphs;
    QHash<int, int>                     m_glyphOf;
    QHash<FPDF_PAGEOBJECT, int>         m_order;
    QHash<FPDF_PAGEOBJECT, QList<Copy>> m_twins;
};
