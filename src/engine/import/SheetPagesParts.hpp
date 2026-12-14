#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QList>
#include <QRect>
#include <QSizeF>
#include <QString>

#include <memory>

class DocumentBuilder;

/// What the page layout of a sheet and the drawing of its texts share.
namespace SheetPagesParts {

/// Text widths in points, measured on fonts of a thousand pixels that no screen's resolution alters.
class Measure
{
public:
    explicit Measure(const QFont &base) : m_base(base) {}

    QString family(const QString &family);
    double  width(const Spreadsheet::Font &font, double sizePt, const QString &text);
    double  lineHeight(const Spreadsheet::Font &font, double sizePt);

private:
    const QFontMetricsF &metrics(const Spreadsheet::Font &font);

    QFont m_base;
    QHash<QString, QString> m_families;
    QHash<QString, std::shared_ptr<QFontMetricsF>> m_metrics;
};

/// The merged areas of a sheet, found by any of their cells.
class Merges
{
public:
    explicit Merges(const Spreadsheet::Sheet &sheet);
    const QRect *areaOf(int row, int column) const;

private:
    QHash<quint64, int> m_cells;
    QList<QRect>        m_areas;
};

/// One printed page: its rows and columns and where their edges lie on it, in points.
struct Page {
    const Spreadsheet::Sheet *sheet { nullptr };
    QList<int>    rows;
    QList<int>    columns;
    QList<double> ys;
    QList<double> xs;
    QSizeF        paperPt;
    double        scale  { 1.0 };
    int           number { 1 };
    int           total  { 1 };
};

void addTexts(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges,
              Measure &measure, DocumentBuilder &builder);
void addBands(const Spreadsheet::Workbook &book, const Page &page, const QString &fileName,
              Measure &measure, DocumentBuilder &builder);

}
