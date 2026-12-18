#include "engine/import/SheetPages.hpp"

#include "engine/import/DocumentBuilder.hpp"
#include "engine/import/SheetPagesParts.hpp"

#include <QCoreApplication>
#include <QMap>
#include <QPoint>
#include <QSet>
#include <QTextDocument>

#include <algorithm>
#include <climits>
#include <cmath>
#include <optional>

using Spreadsheet::Edge;
using Spreadsheet::Look;
using Spreadsheet::Sheet;
using SheetPagesParts::Merges;
using SheetPagesParts::Page;

namespace {

QString tr(const char *text) { return QCoreApplication::translate("DocumentImport", text); }

constexpr int MaxPages = 5000;

/// The visible rows or columns of a printed range with their sizes in points.
struct Lines {
    QList<int>    index;
    QList<double> size;

    double total() const
    {
        double sum = 0.0;
        for (double one : size) sum += one;
        return sum;
    }
};

struct Band {
    int first { 0 };
    int last  { 0 };
};

struct SheetPlan {
    const Sheet *sheet { nullptr };
    Lines rows, columns, titleRows, titleColumns;
    int   titleRowLast { -1 }, titleColumnLast { -1 };
    double scale { 1.0 };
    QSizeF paperPt;
    SheetPagesParts::RowOffsets offsets;
    QList<Band> rowBands, columnBands;
    QSet<QPoint> shown;   // column band and row band of every page that is not blank
};

bool rowHidden(const Sheet &sheet, int row)
{
    return sheet.hiddenRows.contains(row)
        || (sheet.rowsHiddenUnlessListed && !sheet.listedRows.contains(row));
}

bool bordered(const Look &look)
{
    return look.left.widthPt > 0.0 || look.right.widthPt > 0.0 || look.top.widthPt > 0.0 || look.bottom.widthPt > 0.0;
}

/// The rows and columns a set of cells spans.
struct Extent {
    int top { INT_MAX }, left { INT_MAX }, bottom { -1 }, right { -1 };

    void add(int row, int column)
    {
        top    = qMin(top, row);
        bottom = qMax(bottom, row);
        left   = qMin(left, column);
        right  = qMax(right, column);
    }
    bool isEmpty() const { return bottom < 0; }
    QRect rect() const { return QRect(QPoint(left, top), QPoint(right, bottom)); }
};

// Every cell with a value or a fill or border, as Excel prints a sheet without
// a print area, and the columns a row's last text runs into.
std::optional<QRect> usedRange(const Spreadsheet::Workbook &book, const Sheet &sheet, const Merges &merges,
                               SheetPagesParts::Measure &measure)
{
    Extent filled, used;
    for (auto row = sheet.rows.cbegin(); row != sheet.rows.cend(); ++row) {
        int last = -1;
        for (auto cell = row->cbegin(); cell != row->cend(); ++cell) {
            const Look look = book.looks.value(cell->look);
            const bool empty = cell->kind == Spreadsheet::Cell::Kind::Empty
                            || (cell->kind == Spreadsheet::Cell::Kind::Text && cell->text.isEmpty());
            if (!empty || bordered(look)) used.add(row.key(), cell.key());
            else if (look.fill.isValid()) filled.add(row.key(), cell.key());
            if (!empty) last = qMax(last, cell.key());
        }
        if (last >= 0) used.add(row.key(), SheetPagesParts::reachOf(book, sheet, merges, measure, row.key(), last));
    }
    if (filled.isEmpty() && used.isEmpty()) return {};
    if (used.isEmpty()) return filled.rect();
    QRect range = used.rect();
    // A fill running on far past everything else is the sheet's background, not a part to print.
    constexpr int BackgroundRows = 84, BackgroundColumns = 26;
    if (!filled.isEmpty()) {
        range.setTop(qMin(range.top(), filled.top));
        range.setLeft(qMin(range.left(), filled.left));
        if (filled.bottom <= used.bottom + BackgroundRows)   range.setBottom(qMax(range.bottom(), filled.bottom));
        if (filled.right <= used.right + BackgroundColumns)  range.setRight(qMax(range.right(), filled.right));
    }
    for (const QRect &area : sheet.merged)
        if (range.contains(area.topLeft())) range = range.united(area);
    return range;
}

Lines rowLines(const Spreadsheet::Workbook &book, const Sheet &sheet, const Merges &merges,
               SheetPagesParts::Measure &measure, int first, int last)
{
    Lines lines;
    for (int row = qMax(0, first); row <= last; ++row) {
        if (rowHidden(sheet, row)) continue;
        const auto given = sheet.rowHeightsPt.constFind(row);
        const double height = given != sheet.rowHeightsPt.cend() ? *given
                            : sheet.rowsFitText ? SheetPagesParts::fittedRowPt(book, sheet, merges, measure, row)
                                                : sheet.defaultRowPt;
        if (height <= 0.0) continue;
        lines.index.append(row);
        lines.size.append(height);
    }
    return lines;
}

Lines columnLines(const Sheet &sheet, int first, int last)
{
    Lines lines;
    for (int column = qMax(0, first); column <= last; ++column) {
        const double width = sheet.columnWidthsPt.value(column, sheet.defaultColumnPt);
        if (sheet.hiddenColumns.contains(column) || width <= 0.0) continue;
        lines.index.append(column);
        lines.size.append(width);
    }
    return lines;
}

// Runs of lines that fit in the room, a page each; titles take their room
// from every page that does not hold them itself.
QList<Band> bandsOf(const Lines &lines, double room, const Lines &titles, int titleLast,
                    const QSet<int> *breaks)
{
    QList<Band> bands;
    const double titleRoom = titles.total();
    int start = 0;
    double used = 0.0;
    for (int i = 0; i < lines.index.size(); ++i) {
        const double free = room - (lines.index[start] > titleLast ? titleRoom : 0.0);
        const bool forced = breaks && i > start && breaks->contains(lines.index[i]);
        if (i > start && (forced || used + lines.size[i] > free + 0.01)) {
            bands.append({ start, i - 1 });
            start = i;
            used = 0.0;
        }
        used += lines.size[i];
    }
    if (!lines.index.isEmpty()) bands.append({ start, int(lines.index.size()) - 1 });
    return bands;
}

// For every line the band it lies in.
QList<int> bandNumbers(const QList<Band> &bands)
{
    QList<int> numbers;
    for (int n = 0; n < bands.size(); ++n)
        numbers.resize(bands[n].last + 1, n);
    return numbers;
}

// The pages with a value, a fill or a border on them, or a text running in from the one before.
QSet<QPoint> shownPages(const Spreadsheet::Workbook &book, const SheetPlan &plan, const Merges &merges,
                        SheetPagesParts::Measure &measure)
{
    using Spreadsheet::Cell;
    const Sheet &sheet = *plan.sheet;
    const QList<int> rowBand = bandNumbers(plan.rowBands), columnBand = bandNumbers(plan.columnBands);
    const auto from = [](const QList<int> &index, int line) {
        return int(std::lower_bound(index.cbegin(), index.cend(), line) - index.cbegin());
    };
    QSet<QPoint> shown;
    const auto mark = [&](const QRect &area) {
        const int top = from(plan.rows.index, area.top()), bottom = from(plan.rows.index, area.bottom() + 1) - 1;
        const int left = from(plan.columns.index, area.left()), right = from(plan.columns.index, area.right() + 1) - 1;
        if (top > bottom || left > right) return;
        for (int y = rowBand[top]; y <= rowBand[bottom]; ++y)
            for (int x = columnBand[left]; x <= columnBand[right]; ++x) shown.insert({ x, y });
    };
    const auto hasValue = [](const Cell &cell) {
        return cell.kind != Cell::Kind::Empty && (cell.kind != Cell::Kind::Text || !cell.text.isEmpty());
    };
    for (auto row = sheet.rows.cbegin(); row != sheet.rows.cend(); ++row) {
        QHash<int, int> lastValues;
        for (auto cell = row->cbegin(); cell != row->cend(); ++cell) {
            const Look look = book.looks.value(cell->look);
            const bool value = hasValue(*cell);
            if (value || look.fill.isValid() || bordered(look)) mark(QRect(cell.key(), row.key(), 1, 1));
            if (const int at = from(plan.columns.index, cell.key()); value && at < columnBand.size()) {
                int &last = lastValues[columnBand[at]];
                last = qMax(last, cell.key());
            }
        }
        for (int column : std::as_const(lastValues)) {
            const int reach = SheetPagesParts::reachOf(book, sheet, merges, measure, row.key(), column);
            mark(QRect(QPoint(column, row.key()), QPoint(reach, row.key())));
        }
    }
    for (const QRect &area : sheet.merged)
        if (const Cell *cell = sheet.cell(area.top(), area.left()); cell && hasValue(*cell)) mark(area);
    return shown;
}

double scaleOf(const Spreadsheet::PageSetup &setup, const SheetPlan &plan, double width, double height)
{
    if (!setup.fitToPage) return setup.scale / 100.0;
    double scale = 1.0;
    const double across = plan.columns.total(), down = plan.rows.total();
    if (setup.fitWidth > 0 && across > 0.0) scale = qMin(scale, width * setup.fitWidth / across);
    if (setup.fitHeight > 0 && down > 0.0) scale = qMin(scale, height * setup.fitHeight / down);
    return qBound(0.1, std::floor(scale * 100.0) / 100.0, 1.0);
}

QSizeF paperOf(const Sheet &sheet)
{
    const QSizeF paper = sheet.page.paperPt.isEmpty() ? QSizeF(595.0, 842.0) : sheet.page.paperPt;
    return sheet.page.landscape ? paper.transposed() : paper;
}

std::optional<SheetPlan> planOf(const Spreadsheet::Workbook &book, const Sheet &sheet,
                                SheetPagesParts::Measure &measure)
{
    const QSizeF paper = paperOf(sheet);
    const Merges merges(sheet);
    const std::optional<QRect> range = sheet.printArea ? sheet.printArea : usedRange(book, sheet, merges, measure);
    if (!range) return {};
    SheetPlan plan;
    plan.sheet   = &sheet;
    plan.paperPt = paper;
    plan.rows    = rowLines(book, sheet, merges, measure, range->top(), range->bottom());
    plan.columns = columnLines(sheet, range->left(), range->right());
    if (plan.rows.index.isEmpty() || plan.columns.index.isEmpty()) return {};
    if (sheet.titleRows) {
        plan.titleRows = rowLines(book, sheet, merges, measure, sheet.titleRows->first, sheet.titleRows->second);
        plan.titleRowLast = sheet.titleRows->second;
    }
    if (sheet.titleColumns) {
        plan.titleColumns = columnLines(sheet, sheet.titleColumns->first, sheet.titleColumns->second);
        plan.titleColumnLast = sheet.titleColumns->second;
    }
    QMap<int, double> heights;
    for (const Lines *lines : { &plan.titleRows, &plan.rows })
        for (int i = 0; i < lines->index.size(); ++i) heights.insert(lines->index[i], lines->size[i]);
    for (auto row = heights.cbegin(); row != heights.cend(); ++row) plan.offsets.add(row.key(), row.value());
    const QMarginsF &margins = sheet.page.marginsPt;
    const double width  = qMax(36.0, paper.width() - margins.left() - margins.right());
    const double height = qMax(36.0, paper.height() - margins.top() - margins.bottom());
    plan.scale = scaleOf(sheet.page, plan, width, height);
    const bool breaks = !sheet.page.fitToPage;
    plan.columnBands = bandsOf(plan.columns, width / plan.scale, plan.titleColumns, plan.titleColumnLast,
                               breaks ? &sheet.columnBreaks : nullptr);
    plan.rowBands = bandsOf(plan.rows, height / plan.scale, plan.titleRows, plan.titleRowLast,
                            breaks ? &sheet.rowBreaks : nullptr);
    plan.shown = shownPages(book, plan, merges, measure);
    if (plan.shown.isEmpty() && !sheet.hasDrawings) return {};
    return plan;
}

void lay(const Lines &lines, const Band &band, const Lines &titles, int titleLast,
         QList<int> &indices, QList<double> &sizes)
{
    if (!titles.index.isEmpty() && lines.index[band.first] > titleLast) {
        indices += titles.index;
        sizes   += titles.size;
    }
    indices += lines.index.mid(band.first, band.last - band.first + 1);
    sizes   += lines.size.mid(band.first, band.last - band.first + 1);
}

QList<double> edgesOf(const QList<double> &sizes, double start, double scale)
{
    QList<double> edges { start };
    for (double size : sizes) edges.append(edges.last() + size * scale);
    return edges;
}

Page pageOf(const SheetPlan &plan, const Band &rows, const Band &columns)
{
    const QSizeF &paper = plan.paperPt;
    Page page;
    page.offsets = &plan.offsets;
    page.sheet   = plan.sheet;
    page.paperPt = paper;
    page.scale   = plan.scale;
    QList<double> heights, widths;
    lay(plan.rows, rows, plan.titleRows, plan.titleRowLast, page.rows, heights);
    lay(plan.columns, columns, plan.titleColumns, plan.titleColumnLast, page.columns, widths);

    const Spreadsheet::PageSetup &setup = plan.sheet->page;
    const QMarginsF &margins = setup.marginsPt;
    double left = margins.left(), top = margins.top();
    page.xs = edgesOf(widths, left, plan.scale);
    page.ys = edgesOf(heights, top, plan.scale);
    if (setup.centerAcross)
        left += qMax(0.0, (paper.width() - margins.left() - margins.right() - (page.xs.last() - page.xs.first())) / 2.0);
    if (setup.centerDown)
        top += qMax(0.0, (paper.height() - margins.top() - margins.bottom() - (page.ys.last() - page.ys.first())) / 2.0);
    page.xs = edgesOf(widths, left, plan.scale);
    page.ys = edgesOf(heights, top, plan.scale);
    return page;
}

const Look &lookAt(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges, int row, int column)
{
    static const Look none;
    if (const QRect *area = merges.areaOf(row, column)) {
        row = area->top();
        column = area->left();
    }
    const int look = page.sheet->lookAt(row, column);
    return look >= 0 && look < book.looks.size() ? book.looks[look] : none;
}

void addRect(DocumentBuilder &builder, const QRectF &rect, const QColor &color)
{
    DocumentBuilder::Decoration decoration;
    decoration.pageRectPt = rect;
    decoration.fill = color.isValid() ? color : QColor(Qt::black);
    builder.addDecoration(decoration);
}

void addFills(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges, DocumentBuilder &builder)
{
    const int columns = int(page.columns.size());
    for (int j = 0; j < page.rows.size(); ++j) {
        QColor run;
        int start = 0;
        for (int i = 0; i <= columns; ++i) {
            const QColor color = i < columns ? lookAt(book, page, merges, page.rows[j], page.columns[i]).fill : QColor();
            if (i > 0 && color == run) continue;
            if (run.isValid())
                addRect(builder, QRectF(page.xs[start], page.ys[j], page.xs[i] - page.xs[start],
                                        page.ys[j + 1] - page.ys[j]), run);
            run = color;
            start = i;
        }
    }
}

const Edge &stronger(const Edge &a, const Edge &b) { return b.widthPt > a.widthPt ? b : a; }

/// The border lines of a page: along each row edge per column, along each column edge per row.
struct Rules {
    QList<Edge> across;   // (rows + 1) x columns
    QList<Edge> down;     // (columns + 1) x rows
};

Rules rulesOf(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges)
{
    const int rows = int(page.rows.size()), columns = int(page.columns.size());
    Rules rules { QList<Edge>((rows + 1) * columns), QList<Edge>((columns + 1) * rows) };
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < columns; ++i) {
            const int index = page.sheet->lookAt(page.rows[j], page.columns[i]);
            if (index < 0 || index >= book.looks.size()) continue;
            const Look &look = book.looks[index];
            Edge &top = rules.across[j * columns + i], &bottom = rules.across[(j + 1) * columns + i];
            Edge &left = rules.down[i * rows + j], &right = rules.down[(i + 1) * rows + j];
            top = stronger(top, look.top);
            bottom = stronger(bottom, look.bottom);
            left = stronger(left, look.left);
            right = stronger(right, look.right);
        }
    // Printed grid lines stand wherever there is neither a border nor a filled cell.
    if (page.sheet->page.gridLines) {
        Edge grid;
        grid.widthPt = 0.25;
        grid.color   = QColor(0x80, 0x80, 0x80);
        const auto filled = [&](int j, int i) {
            return j >= 0 && j < rows && i >= 0 && i < columns
                && lookAt(book, page, merges, page.rows[j], page.columns[i]).fill.isValid();
        };
        for (int j = 0; j <= rows; ++j)
            for (int i = 0; i < columns; ++i)
                if (Edge &edge = rules.across[j * columns + i]; edge.widthPt <= 0.0 && !filled(j - 1, i) && !filled(j, i))
                    edge = grid;
        for (int i = 0; i <= columns; ++i)
            for (int j = 0; j < rows; ++j)
                if (Edge &edge = rules.down[i * rows + j]; edge.widthPt <= 0.0 && !filled(j, i - 1) && !filled(j, i))
                    edge = grid;
    }
    // No line runs through a merged area.
    for (int j = 1; j < rows; ++j)
        for (int i = 0; i < columns; ++i) {
            const QRect *area = merges.areaOf(page.rows[j], page.columns[i]);
            if (area && area == merges.areaOf(page.rows[j - 1], page.columns[i])) rules.across[j * columns + i] = {};
        }
    for (int i = 1; i < columns; ++i)
        for (int j = 0; j < rows; ++j) {
            const QRect *area = merges.areaOf(page.rows[j], page.columns[i]);
            if (area && area == merges.areaOf(page.rows[j], page.columns[i - 1])) rules.down[i * rows + j] = {};
        }
    return rules;
}

// A line from one point to another along x (or along y when turned), drawn
// centred on its edge, as one stroke or as two for a double line.
void addLine(DocumentBuilder &builder, const Edge &edge, double at, double from, double to, bool turned)
{
    const double w = edge.widthPt;
    const auto stroke = [&](double offset, double thickness) {
        const QRectF rect = turned ? QRectF(at + offset, from - w / 2.0, thickness, to - from + w)
                                   : QRectF(from - w / 2.0, at + offset, to - from + w, thickness);
        addRect(builder, rect, edge.color);
    };
    if (edge.doubled) {
        stroke(-w / 2.0, w / 3.0);
        stroke(w / 2.0 - w / 3.0, w / 3.0);
    } else {
        stroke(-w / 2.0, w);
    }
}

void addBorders(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges, DocumentBuilder &builder)
{
    const Rules rules = rulesOf(book, page, merges);
    const int rows = int(page.rows.size()), columns = int(page.columns.size());
    for (int j = 0; j <= rows; ++j)
        for (int i = 0; i < columns;) {
            const Edge &edge = rules.across[j * columns + i];
            int end = i + 1;
            while (end < columns && rules.across[j * columns + end] == edge) ++end;
            if (edge.widthPt > 0.0) addLine(builder, edge, page.ys[j], page.xs[i], page.xs[end], false);
            i = end;
        }
    for (int i = 0; i <= columns; ++i)
        for (int j = 0; j < rows;) {
            const Edge &edge = rules.down[i * rows + j];
            int end = j + 1;
            while (end < rows && rules.down[i * rows + end] == edge) ++end;
            if (edge.widthPt > 0.0) addLine(builder, edge, page.xs[i], page.ys[j], page.ys[end], true);
            j = end;
        }
}

/// Where a page of the workbook comes from: a sheet's plan and one block of its rows and columns.
struct PageRef {
    int  plan { 0 };
    Band rows, columns;
    int  number { 1 };
};

QList<PageRef> pagesOf(const QList<SheetPlan> &plans)
{
    QList<PageRef> pages;
    int number = 1;
    for (int p = 0; p < plans.size(); ++p) {
        const SheetPlan &plan = plans[p];
        if (plan.sheet->page.firstPageNumber) number = *plan.sheet->page.firstPageNumber;
        const auto add = [&](int x, int y) {
            // Where pictures may stand, a page without cells keeps its place and its number.
            if (plan.sheet->hasDrawings || plan.shown.contains({ x, y })) pages.append({ p, plan.rowBands[y], plan.columnBands[x], number++ });
        };
        const int across = int(plan.columnBands.size()), down = int(plan.rowBands.size());
        if (plan.sheet->page.overThenDown) {
            for (int y = 0; y < down; ++y)
                for (int x = 0; x < across; ++x) add(x, y);
        } else {
            for (int x = 0; x < across; ++x)
                for (int y = 0; y < down; ++y) add(x, y);
        }
        if (pages.size() > MaxPages) break;
    }
    return pages;
}

}

bool SheetPages::build(const Spreadsheet::Workbook &book, const QString &fileName,
                       DocumentBuilder &builder, QString *error)
{
    const Spreadsheet::Font &body = book.fonts.first();
    builder.setDefaultFont(body.family, body.sizePt);
    SheetPagesParts::Measure measure(builder.document()->defaultFont());
    builder.setDefaultFont(measure.family(body.family), body.sizePt);

    QList<SheetPlan> plans;
    for (const Sheet &sheet : book.sheets)
        if (std::optional<SheetPlan> plan = planOf(book, sheet, measure)) plans.append(*plan);
    if (plans.isEmpty()) {
        if (error) *error = tr("The workbook has no cells to show.");
        return false;
    }
    const QList<PageRef> pages = pagesOf(plans);
    if (pages.size() > MaxPages) {
        if (error) *error = tr("The workbook would print on more than %1 pages.").arg(MaxPages);
        return false;
    }

    std::unique_ptr<Merges> merges;
    const Sheet *mergesOf = nullptr;
    for (int n = 0; n < pages.size(); ++n) {
        const SheetPlan &plan = plans[pages[n].plan];
        if (mergesOf != plan.sheet) {
            merges = std::make_unique<Merges>(*plan.sheet);
            mergesOf = plan.sheet;
        }
        Page page = pageOf(plan, pages[n].rows, pages[n].columns);
        page.firstOfSheet = n == 0 || pages[n - 1].plan != pages[n].plan;
        page.number = pages[n].number;
        page.total  = int(pages.size());

        builder.startFixedPage(plan.paperPt);
        addFills(book, page, *merges, builder);
        addBorders(book, page, *merges, builder);
        SheetPagesParts::addTexts(book, page, *merges, measure, builder);
        SheetPagesParts::addBands(book, page, fileName, measure, builder);
    }
    return true;
}
