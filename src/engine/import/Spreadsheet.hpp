#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QMarginsF>
#include <QRect>
#include <QSet>
#include <QSizeF>
#include <QString>

#include <optional>

/// A workbook as an .xlsx holds it: its sheets with their cells, the looks of
/// the cells and how each sheet is printed.
namespace Spreadsheet {

struct Font {
    QString family { QStringLiteral("Calibri") };
    double  sizePt { 11.0 };
    bool    bold      { false };
    bool    italic    { false };
    bool    underline { false };
    bool    strikeOut { false };
    QColor  color;
};

struct Edge {
    double widthPt { 0.0 };
    QColor color;
    bool   doubled { false };

    bool operator==(const Edge &) const = default;
};

/// One entry of the cell formats: what a cell that names it looks like.
struct Look {
    enum class Across { General, Left, Center, Right, Fill, Justify, CenterAcross, Distributed };
    enum class Down { Bottom, Center, Top };

    int     font { 0 };
    QColor  fill;
    Edge    left, right, top, bottom;
    QString numberFormat;
    Across  across { Across::General };
    Down    down   { Down::Bottom };
    bool    wrap   { false };
    bool    shrink { false };
    int     indent { 0 };
};

struct Cell {
    enum class Kind { Empty, Number, Text, Boolean, Error };

    Kind    kind { Kind::Empty };
    double  number { 0.0 };
    QString text;
    int     look { 0 };
};

/// The texts of a header or footer, as Excel codes them (&L, &C, &R, &P ...).
struct Bands {
    QString header, footer;
    QString firstHeader, firstFooter;
    QString evenHeader, evenFooter;
    bool    firstDiffers { false };
    bool    evenDiffers  { false };
};

struct PageSetup {
    QSizeF    paperPt;   // upright
    bool      landscape { false };
    QMarginsF marginsPt { 50.4, 54.0, 50.4, 54.0 };
    double    headerPt { 21.6 };
    double    footerPt { 21.6 };
    int       scale { 100 };
    bool      fitToPage { false };
    int       fitWidth  { 1 };
    int       fitHeight { 1 };
    bool      gridLines { false };
    bool      centerAcross { false };
    bool      centerDown   { false };
    bool      overThenDown { false };
    std::optional<int> firstPageNumber;
    Bands     bands;
};

struct Sheet {
    QString name;
    // By row, then column, both counted from zero.
    QHash<int, QHash<int, Cell>> rows;
    QHash<int, double> columnWidthsPt;
    QSet<int>          hiddenColumns;
    double             defaultColumnPt { 48.0 };
    QHash<int, double> rowHeightsPt;
    QSet<int>          hiddenRows;
    double             defaultRowPt { 15.0 };
    bool               rowsHiddenUnlessListed { false };
    QList<QRect>       merged;     // x is the column, y the row
    QSet<int>          rowBreaks;  // a page begins at these rows
    QSet<int>          columnBreaks;
    std::optional<QRect> printArea;
    std::optional<std::pair<int, int>> titleRows;
    std::optional<std::pair<int, int>> titleColumns;
    PageSetup          page;

    const Cell *cell(int row, int column) const
    {
        const auto line = rows.constFind(row);
        if (line == rows.cend()) return nullptr;
        const auto found = line->constFind(column);
        return found == line->cend() ? nullptr : &*found;
    }
};

struct Workbook {
    QList<Font>  fonts;
    QList<Look>  looks;
    QList<Sheet> sheets;
    bool         date1904 { false };
};

}
