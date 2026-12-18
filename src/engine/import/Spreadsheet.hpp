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
    int     lift      { 0 };   // 1 superscript, -1 subscript
    QColor  color;

    bool operator==(const Font &) const = default;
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
    int     turn   { 0 };       // degrees counterclockwise
    bool    stacked { false };
};

/// A stretch of a cell's text in a font of its own, or in the cell's without one.
struct Run {
    qsizetype           start { 0 };
    std::optional<Font> font;
};

struct Cell {
    enum class Kind { Empty, Number, Text, Boolean, Error };

    Kind    kind { Kind::Empty };
    double  number { 0.0 };
    QString text;
    int     look { 0 };
    QList<Run> runs;
};

/// The texts of a header or footer, as Excel codes them (&L, &C, &R, &P ...).
struct Bands {
    QString header, footer;
    QString firstHeader, firstFooter;
    QString evenHeader, evenFooter;
    bool    firstDiffers { false };
    bool    evenDiffers  { false };
    bool    scaleWithSheet { true };
};

struct PageSetup {
    QSizeF    paperPt;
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
    QHash<int, QHash<int, Cell>> rows;
    QHash<int, double> columnWidthsPt;
    QSet<int>          hiddenColumns;
    double             defaultColumnPt { 48.0 };
    QHash<int, double> rowHeightsPt;
    QSet<int>          hiddenRows;
    QHash<int, int>    rowLooks;
    QHash<int, int>    columnLooks;
    double             defaultRowPt { 15.0 };
    bool               rowsFitText { true };
    bool               rowsHiddenUnlessListed { false };
    QSet<int>          listedRows;
    QList<QRect>       merged;
    bool               hasDrawings { false };
    QSet<int>          rowBreaks;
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

    int lookAt(int row, int column) const
    {
        if (const Cell *own = cell(row, column)) return own->look;
        return rowLooks.value(row, columnLooks.value(column, 0));
    }
};

struct Workbook {
    QList<Font>  fonts;
    QList<Look>  looks;
    QList<Sheet> sheets;
    bool         date1904 { false };
};

}
