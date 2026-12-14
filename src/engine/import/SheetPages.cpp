#include "engine/import/SheetPages.hpp"

#include "engine/import/DocumentBuilder.hpp"
#include "engine/import/SheetPagesParts.hpp"

#include <QCoreApplication>
#include <QTextDocument>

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
    QList<Band> rowBands, columnBands;
};

bool rowHidden(const Sheet &sheet, int row)
{
    return sheet.hiddenRows.contains(row)
        || (sheet.rowsHiddenUnlessListed && !sheet.rowHeightsPt.contains(row));
}

bool shows(const Look &look)
{
    return look.fill.isValid() || look.left.widthPt > 0.0 || look.right.widthPt > 0.0
        || look.top.widthPt > 0.0 || look.bottom.widthPt > 0.0;
}

// Every cell with a value or a fill or border, as Excel prints a sheet without a print area.
std::optional<QRect> usedRange(const Spreadsheet::Workbook &book, const Sheet &sheet)
{
    int top = INT_MAX, left = INT_MAX, bottom = -1, right = -1;
    for (auto row = sheet.rows.cbegin(); row != sheet.rows.cend(); ++row)
        for (auto cell = row->cbegin(); cell != row->cend(); ++cell) {
            if (cell->kind == Spreadsheet::Cell::Kind::Empty && !shows(book.looks.value(cell->look)))
                continue;
            if (cell->kind == Spreadsheet::Cell::Kind::Text && cell->text.isEmpty()
                    && !shows(book.looks.value(cell->look)))
                continue;
            top = qMin(top, row.key());
            bottom = qMax(bottom, row.key());
            left = qMin(left, cell.key());
            right = qMax(right, cell.key());
        }
    if (bottom < 0) return {};
    QRect used(QPoint(left, top), QPoint(right, bottom));
    for (const QRect &area : sheet.merged)
        if (used.contains(area.topLeft())) used = used.united(area);
    return used;
}

Lines rowLines(const Sheet &sheet, int first, int last)
{
    Lines lines;
    for (int row = qMax(0, first); row <= last; ++row) {
        const double height = sheet.rowHeightsPt.value(row, sheet.defaultRowPt);
        if (rowHidden(sheet, row) || height <= 0.0) continue;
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

double scaleOf(const Spreadsheet::PageSetup &setup, const SheetPlan &plan, double width, double height)
{
    if (!setup.fitToPage) return setup.scale / 100.0;
    double scale = 1.0;
    const double across = plan.columns.total(), down = plan.rows.total();
    if (setup.fitWidth > 0 && across > 0.0) scale = qMin(scale, width * setup.fitWidth / across);
    if (setup.fitHeight > 0 && down > 0.0) scale = qMin(scale, height * setup.fitHeight / down);
    return qBound(0.1, std::floor(scale * 100.0) / 100.0, 1.0);
}

std::optional<SheetPlan> planOf(const Spreadsheet::Workbook &book, const Sheet &sheet, const QSizeF &paper)
{
    const std::optional<QRect> range = sheet.printArea ? sheet.printArea : usedRange(book, sheet);
    if (!range) return {};
    SheetPlan plan;
    plan.sheet   = &sheet;
    plan.rows    = rowLines(sheet, range->top(), range->bottom());
    plan.columns = columnLines(sheet, range->left(), range->right());
    if (plan.rows.index.isEmpty() || plan.columns.index.isEmpty()) return {};
    if (sheet.titleRows) {
        plan.titleRows = rowLines(sheet, sheet.titleRows->first, sheet.titleRows->second);
        plan.titleRowLast = sheet.titleRows->second;
    }
    if (sheet.titleColumns) {
        plan.titleColumns = columnLines(sheet, sheet.titleColumns->first, sheet.titleColumns->second);
        plan.titleColumnLast = sheet.titleColumns->second;
    }
    const QMarginsF &margins = sheet.page.marginsPt;
    const double width  = qMax(36.0, paper.width() - margins.left() - margins.right());
    const double height = qMax(36.0, paper.height() - margins.top() - margins.bottom());
    plan.scale = scaleOf(sheet.page, plan, width, height);
    const bool breaks = !sheet.page.fitToPage;
    plan.columnBands = bandsOf(plan.columns, width / plan.scale, plan.titleColumns, plan.titleColumnLast,
                               breaks ? &sheet.columnBreaks : nullptr);
    plan.rowBands = bandsOf(plan.rows, height / plan.scale, plan.titleRows, plan.titleRowLast,
                            breaks ? &sheet.rowBreaks : nullptr);
    return plan;
}

// The lines of a band, behind the titles when the band does not hold them itself.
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

Page pageOf(const SheetPlan &plan, const Band &rows, const Band &columns, const QSizeF &paper)
{
    Page page;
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
    const Spreadsheet::Cell *cell = page.sheet->cell(row, column);
    return cell && cell->look >= 0 && cell->look < book.looks.size() ? book.looks[cell->look] : none;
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

void addGrid(const Page &page, DocumentBuilder &builder)
{
    const double width = 0.25;
    const QColor gray(0x80, 0x80, 0x80);
    for (double y : page.ys)
        addRect(builder, QRectF(page.xs.first(), y - width / 2.0, page.xs.last() - page.xs.first(), width), gray);
    for (double x : page.xs)
        addRect(builder, QRectF(x - width / 2.0, page.ys.first(), width, page.ys.last() - page.ys.first()), gray);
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
            const Spreadsheet::Cell *cell = page.sheet->cell(page.rows[j], page.columns[i]);
            if (!cell || cell->look < 0 || cell->look >= book.looks.size()) continue;
            const Look &look = book.looks[cell->look];
            Edge &top = rules.across[j * columns + i], &bottom = rules.across[(j + 1) * columns + i];
            Edge &left = rules.down[i * rows + j], &right = rules.down[(i + 1) * rows + j];
            top = stronger(top, look.top);
            bottom = stronger(bottom, look.bottom);
            left = stronger(left, look.left);
            right = stronger(right, look.right);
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
        const auto add = [&](const Band &rows, const Band &columns) {
            pages.append({ p, rows, columns, number++ });
        };
        if (plan.sheet->page.overThenDown) {
            for (const Band &rows : plan.rowBands)
                for (const Band &columns : plan.columnBands) add(rows, columns);
        } else {
            for (const Band &columns : plan.columnBands)
                for (const Band &rows : plan.rowBands) add(rows, columns);
        }
        if (pages.size() > MaxPages) break;
    }
    return pages;
}

QSizeF paperOf(const Sheet &sheet)
{
    const QSizeF paper = sheet.page.paperPt.isEmpty() ? QSizeF(595.0, 842.0) : sheet.page.paperPt;
    return sheet.page.landscape ? paper.transposed() : paper;
}

}

bool SheetPages::build(const Spreadsheet::Workbook &book, const QString &fileName,
                       DocumentBuilder &builder, QString *error)
{
    // The PDF has one size of page: the paper of the first sheet that prints.
    QSizeF paper;
    QList<SheetPlan> plans;
    for (const Sheet &sheet : book.sheets) {
        if (paper.isEmpty()) {
            const QSizeF own = paperOf(sheet);
            if (!planOf(book, sheet, own)) continue;
            paper = own;
            builder.setPageSizePt(paper);
            builder.setMarginsPt(sheet.page.marginsPt);
        }
        if (std::optional<SheetPlan> plan = planOf(book, sheet, paper)) plans.append(*plan);
    }
    if (plans.isEmpty()) {
        if (error) *error = tr("The workbook has no cells to show.");
        return false;
    }
    const QList<PageRef> pages = pagesOf(plans);
    if (pages.size() > MaxPages) {
        if (error) *error = tr("The workbook would print on more than %1 pages.").arg(MaxPages);
        return false;
    }

    const Spreadsheet::Font &body = book.fonts.first();
    builder.setDefaultFont(body.family, body.sizePt);
    SheetPagesParts::Measure measure(builder.document()->defaultFont());
    builder.setDefaultFont(measure.family(body.family), body.sizePt);

    std::unique_ptr<Merges> merges;
    const Sheet *mergesOf = nullptr;
    for (int n = 0; n < pages.size(); ++n) {
        const SheetPlan &plan = plans[pages[n].plan];
        if (mergesOf != plan.sheet) {
            merges = std::make_unique<Merges>(*plan.sheet);
            mergesOf = plan.sheet;
        }
        Page page = pageOf(plan, pages[n].rows, pages[n].columns, paper);
        page.number = pages[n].number;
        page.total  = int(pages.size());

        if (n > 0) builder.appendPageBreak();
        builder.startParagraph(BlockStyle {});
        addFills(book, page, *merges, builder);
        if (plan.sheet->page.gridLines) addGrid(page, builder);
        addBorders(book, page, *merges, builder);
        SheetPagesParts::addTexts(book, page, *merges, measure, builder);
        SheetPagesParts::addBands(book, page, fileName, measure, builder);
        builder.endParagraph(TextStyle {});
    }
    return true;
}
