#pragma once

#include "engine/export/DocxExporter.hpp"

#include <QImage>
#include <QList>
#include <QPainter>
#include <QRectF>
#include <QtMath>

/// What the parts of the DOCX layout share: the page render, colour distance and the table detection.
namespace DocxLayoutParts {

/// Provides opaque pixel access and PDF-point conversion for a page render.
class Raster
{
public:
    Raster() = default;
    Raster(const QImage &src, qreal scale) : m_scale(scale)
    {
        if (src.isNull()) return;
        m_img = QImage(src.size(), QImage::Format_RGB32);
        m_img.fill(Qt::white);
        QPainter p(&m_img);
        p.drawImage(0, 0, src);
        p.end();
    }

    bool  isNull() const { return m_img.isNull(); }
    int   width()  const { return m_img.width(); }
    int   height() const { return m_img.height(); }
    qreal scale()  const { return m_scale; }

    QRgb at(int x, int y) const
    {
        if (x < 0 || y < 0 || x >= m_img.width() || y >= m_img.height())
            return qRgb(255, 255, 255);
        return m_img.pixel(x, y);
    }

    QRect toPx(const QRectF &pt) const
    {
        return QRect(QPoint(qFloor(pt.left()   * m_scale), qFloor(pt.top()    * m_scale)),
                     QPoint(qCeil (pt.right()  * m_scale), qCeil (pt.bottom() * m_scale)))
               .intersected(m_img.rect());
    }

    QRectF toPt(const QRect &px) const
    {
        return QRectF(px.left() / m_scale, px.top() / m_scale,
                      px.width() / m_scale, px.height() / m_scale);
    }

    QImage crop(const QRect &px) const { return m_img.copy(px.intersected(m_img.rect())); }

private:
    QImage m_img;
    qreal  m_scale { 1.0 };
};

inline int colorDist(QRgb a, QRgb b)
{
    return qAbs(qRed(a)   - qRed(b))
         + qAbs(qGreen(a) - qGreen(b))
         + qAbs(qBlue(a)  - qBlue(b));
}

inline double fontSizeOf(const ContentItem &item)
{
    return item.fontSizePt > 0.0 ? item.fontSizePt
                                 : qMax(6.0, item.bounds.height() * 0.9);
}

struct RawTable {
    QList<ContentItem> items;
    QRectF bounds;

    bool   measured { false };
};

QList<RawTable> seedTables(const QList<ContentItem> &cells);
void absorbRows(RawTable &table, const QList<ContentItem> &pool, QList<bool> &taken);
void refineTableExtent(const Raster &erased, QRgb paper, RawTable &table, const QRectF &pageText);
DocxBlock buildTableBlock(const RawTable &raw, const Raster &erased, QRgb paper);

}
