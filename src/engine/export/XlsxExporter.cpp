#include "engine/export/XlsxExporter.hpp"

#include "engine/export/CellValue.hpp"
#include "engine/export/DocxXml.hpp"
#include "engine/export/XlsxBook.hpp"

#include <QCoreApplication>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {

using XlsxBook::Cell;
using XlsxBook::Look;
using XlsxBook::Sheet;
using Hint = std::optional<bool>;

constexpr double DefaultRowPt = 15.0;
constexpr double LineFactor   = 1.3;

QString tr(const char *text) { return QCoreApplication::translate("XlsxExporter", text); }

QString textOf(const QString &text) { return DocxXml::withoutSymbolFont(text).trimmed(); }

bool carriesText(const DocxBlock &block)
{
    return block.kind == DocxBlock::Kind::Table || block.kind == DocxBlock::Kind::Paragraph
        || block.kind == DocxBlock::Kind::TextBox;
}

// The page's text blocks: its layout's, or one per text where it has none.
QList<DocxBlock> blocksOf(const DocxPage &page)
{
    QList<DocxBlock> blocks;
    for (const DocxBlock &block : page.blocks)
        if (carriesText(block)) blocks.append(block);
    if (!page.blocks.isEmpty()) return blocks;
    for (const ContentItem &item : page.items) {
        if (!item.isTextual() || textOf(item.text).isEmpty()) continue;
        DocxBlock block;
        block.bounds = item.bounds;
        block.lines  = { item };
        blocks.append(block);
    }
    return blocks;
}

QStringList textsOf(const QList<DocxPage> &pages)
{
    QStringList texts;
    for (const DocxPage &page : pages)
        for (const DocxBlock &block : blocksOf(page)) {
            for (const DocxCell &cell : block.table.cells) texts.append(textOf(cell.item.text));
            for (const ContentItem &line : block.lines) texts.append(textOf(line.text));
        }
    return texts;
}

Look lookOf(const ContentItem &item)
{
    Look look;
    if (!item.fontFamily.isEmpty() && !DocxXml::isSymbolFont(item.fontFamily))
        look.family = item.fontFamily;
    if (item.fontSizePt > 0.0)
        look.sizePt = qBound(1.0, std::round(item.fontSizePt * 2.0) / 2.0, 409.0);
    look.bold   = item.bold;
    look.italic = item.italic;
    if (item.textColor.isValid() && (item.textColor.rgb() & 0xFFFFFF) != 0)
        look.color = item.textColor;
    return look;
}

Cell cellOf(int row, int col, const QString &text, const Look &look, Hint comma)
{
    Cell cell;
    cell.row  = row;
    cell.col  = col;
    cell.look = look;
    const CellValue::Value value = CellValue::of(text, comma);
    if (value.numeric) {
        cell.numeric     = true;
        cell.number      = value.number;
        cell.look.format = value.format;
    } else {
        cell.text = text;
    }
    return cell;
}

// Blocks side by side share a band; a table always stands alone.
QList<QList<const DocxBlock *>> bandsOf(const QList<DocxBlock> &blocks)
{
    QList<const DocxBlock *> sorted;
    for (const DocxBlock &block : blocks) sorted.append(&block);
    std::stable_sort(sorted.begin(), sorted.end(), [](const DocxBlock *a, const DocxBlock *b) {
        return a->bounds.top() < b->bounds.top();
    });
    QList<QList<const DocxBlock *>> bands;
    double bottom = 0.0;
    for (const DocxBlock *block : sorted) {
        const bool table = block->kind == DocxBlock::Kind::Table;
        const bool joins = !bands.isEmpty() && !table
                        && bands.last().first()->kind != DocxBlock::Kind::Table
                        && block->bounds.top() < bottom - 1.0;
        if (joins) {
            bands.last().append(block);
        } else {
            bands.append({ block });
            bottom = 0.0;
        }
        bottom = qMax(bottom, block->bounds.bottom());
    }
    return bands;
}

// Text beside text keeps its own column, one sheet row per line.
int placeText(Sheet &sheet, const QList<const DocxBlock *> &band, int row, Hint comma)
{
    QList<double> lefts;
    for (const DocxBlock *block : band) lefts.append(block->bounds.left());
    std::sort(lefts.begin(), lefts.end());
    QList<double> columns;
    for (const double left : lefts)
        if (columns.isEmpty() || left - columns.last() > 6.0) columns.append(left);
    const auto columnOf = [&](double left) {
        int col = 0;
        while (col + 1 < columns.size() && left - columns[col + 1] > -6.0) ++col;
        return col;
    };

    struct Line { double y; double height; int col; const ContentItem *item; QString text; };
    QList<Line> lines;
    for (const DocxBlock *block : band)
        for (const ContentItem &line : block->lines) {
            const QString text = textOf(line.text);
            if (text.isEmpty()) continue;
            lines.append({ line.bounds.center().y(), qMax(1.0, line.bounds.height()),
                           columnOf(block->bounds.left()), &line, text });
        }
    std::stable_sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.y < b.y; });

    QMap<QPair<int, int>, QPair<QString, Look>> placed;
    int r = row - 1;
    double rowY = 0.0, rowHeight = 0.0;
    for (const Line &line : lines) {
        if (r < row || line.y - rowY > 0.5 * qMin(rowHeight, line.height)) {
            ++r;
            rowY = line.y;
            rowHeight = line.height;
        }
        auto &slot = placed[{ r, line.col }];
        slot.first = slot.first.isEmpty() ? line.text : slot.first + u' ' + line.text;
        if (slot.second == Look()) slot.second = lookOf(*line.item);
    }
    for (auto it = placed.cbegin(); it != placed.cend(); ++it) {
        Cell cell = cellOf(it.key().first, it.key().second, it.value().first, it.value().second, comma);
        // A number among the lines stands where the text does, not at the column's end.
        if (cell.numeric) cell.look.align = Qt::AlignLeft;
        sheet.cells.append(cell);
    }
    for (int col = 0; col + 1 < columns.size(); ++col)
        sheet.columnPt[col] = qMax(sheet.columnPt.value(col), columns[col + 1] - columns[col]);
    return r + 1;
}

/// Where a table's columns and rows lie on its page.
struct Grid {
    QList<double> xs;
    QList<double> ys;

    explicit Grid(const DocxBlock &block)
    {
        xs.append(block.bounds.left());
        for (const double width : block.table.colWidthsPt) xs.append(xs.last() + width);
        ys.append(block.bounds.top());
        for (const double height : block.table.rowHeightsPt) ys.append(ys.last() + height);
    }
};

// Where the page sets the text within its cell; numbers lean right unless it is clear they do not.
Qt::Alignment alignmentOf(const DocxCell &cell, const Cell &placed, const Grid &grid, int span)
{
    Qt::Alignment across;
    if (cell.align & Qt::AlignHCenter) {
        across = Qt::AlignHCenter;
    } else if (placed.numeric) {
        const QRectF &box = cell.item.bounds;
        const int end = cell.col + span;
        const bool known = end < grid.xs.size();
        if (known && grid.xs[end] - box.right() > box.left() - grid.xs[cell.col] + placed.look.sizePt)
            across = Qt::AlignLeft;
    } else if (cell.align & Qt::AlignRight) {
        across = Qt::AlignRight;
    }

    Qt::Alignment down;
    if (cell.row + 1 < grid.ys.size()) {
        const double top = grid.ys[cell.row], height = grid.ys[cell.row + 1] - top;
        if (height > 1.5 * placed.look.sizePt * LineFactor) {
            const double at = (cell.item.bounds.center().y() - top) / height;
            down = at < 0.4 ? Qt::AlignTop : at <= 0.6 ? Qt::AlignVCenter : Qt::Alignment();
        }
    }
    return across | down;
}

// Text in a row high enough for more lines wraps there as it did on the page,
// where it is wider than its cell at half the font size a letter.
bool wraps(const QString &text, const Look &look, double widthPt, double rowPt)
{
    if (text.contains(u'\n')) return true;
    return rowPt > 1.8 * look.sizePt * 1.2 && text.size() * look.sizePt * 0.5 > widthPt - 4.0;
}

// Thousands apart in one number of a column means in all of them.
QString groupedOf(const QString &format)
{
    if (format.isEmpty()) return QStringLiteral("#,##0");
    QString grouped;
    bool quoted = false;
    QChar before;
    for (const QChar ch : format) {
        if (ch == u'"') quoted = !quoted;
        if (!quoted && ch == u'0' && before != u'0' && before != u'.' && before != u'#' && before != u',')
            grouped += QStringLiteral("#,##");
        grouped += ch;
        if (!quoted) before = ch;
    }
    return grouped;
}

void unifyFormats(QList<Cell> &cells, qsizetype from)
{
    QHash<int, QSet<QString>> formats;
    for (qsizetype i = from; i < cells.size(); ++i)
        if (cells[i].numeric) formats[cells[i].col].insert(cells[i].look.format);
    for (qsizetype i = from; i < cells.size(); ++i) {
        Cell &cell = cells[i];
        if (!cell.numeric || cell.look.format.contains(QLatin1String("#,##"))) continue;
        if (cell.look.format.isEmpty() && cell.number != std::floor(cell.number)) continue;
        const QString grouped = groupedOf(cell.look.format);
        if (formats.value(cell.col).contains(grouped)) cell.look.format = grouped;
    }
}

// A table keeps its grid, its widths, its shading and its rules.
int placeTable(Sheet &sheet, const DocxBlock &block, int row, Hint comma)
{
    const DocxTable &table = block.table;
    const Grid grid(block);
    int cols = int(table.colWidthsPt.size());
    for (const DocxCell &cell : table.cells) cols = qMax(cols, cell.col + cell.colSpan);
    const int rows = qMax(table.rowCount, 1);
    Look frame;
    if (table.hasBorders)
        frame.border = table.ruleColor.isValid() ? table.ruleColor : QColor(0xBF, 0xBF, 0xBF);

    const qsizetype first = sheet.cells.size();
    QSet<QPair<int, int>> filled;
    for (const DocxCell &cell : table.cells) {
        const int r = row + cell.row;
        if (cell.row < 0 || cell.row >= rows || filled.contains({ r, cell.col })) continue;
        const int span = qMax(1, qMin(cell.colSpan, cols - cell.col));
        Look look = lookOf(cell.item);
        look.border = frame.border;
        if (cell.shading.isValid() && cell.shading.alpha() > 0 && cell.shading.rgb() != qRgb(255, 255, 255))
            look.fill = cell.shading;
        const QString text = textOf(cell.item.text);
        Cell placed = cellOf(r, cell.col, text, look, comma);
        placed.look.align = alignmentOf(cell, placed, grid, span);
        double widthPt = 0.0;
        for (int c = cell.col; c < cell.col + span; ++c) widthPt += table.colWidthsPt.value(c, 48.0);
        if (!placed.numeric && wraps(text, placed.look, widthPt, table.rowHeightsPt.value(cell.row)))
            placed.look.wrap = true;
        sheet.cells.append(placed);
        filled.insert({ r, cell.col });

        if (span > 1) {
            sheet.merged.append(QRect(cell.col, r, span, 1));
            Look covered = frame;
            covered.fill = look.fill;
            for (int c = cell.col + 1; c < cell.col + span; ++c) {
                sheet.cells.append({ r, c, {}, false, 0.0, covered });
                filled.insert({ r, c });
            }
        }
    }
    unifyFormats(sheet.cells, first);
    if (frame.border.isValid())
        for (int r = row; r < row + rows; ++r)
            for (int c = 0; c < cols; ++c)
                if (!filled.contains({ r, c })) sheet.cells.append({ r, c, {}, false, 0.0, frame });

    for (int c = 0; c < table.colWidthsPt.size(); ++c)
        sheet.columnPt[c] = qMax(sheet.columnPt.value(c), table.colWidthsPt[c]);
    for (int r = 0; r < table.rowHeightsPt.size() && r < rows; ++r)
        sheet.rowPt[row + r] = table.rowHeightsPt[r];
    return row + rows;
}

// Rows grow to the largest text they hold on one line.
void fitRows(Sheet &sheet)
{
    QHash<int, double> needed;
    for (const Cell &cell : std::as_const(sheet.cells))
        if (!cell.text.isEmpty() || cell.numeric)
            needed[cell.row] = qMax(needed.value(cell.row), cell.look.sizePt * LineFactor);
    for (auto it = needed.cbegin(); it != needed.cend(); ++it) {
        const auto set = sheet.rowPt.constFind(it.key());
        if (set != sheet.rowPt.cend()) {
            if (set.value() < it.value()) sheet.rowPt[it.key()] = it.value();
        } else if (it.value() > DefaultRowPt) {
            sheet.rowPt[it.key()] = it.value();
        }
    }
}

double topOf(const QList<const DocxBlock *> &band)
{
    double top = band.first()->bounds.top();
    for (const DocxBlock *block : band) top = qMin(top, block->bounds.top());
    return top;
}

double bottomOf(const QList<const DocxBlock *> &band)
{
    double bottom = band.first()->bounds.bottom();
    for (const DocxBlock *block : band) bottom = qMax(bottom, block->bounds.bottom());
    return bottom;
}

double lineHeightOf(const DocxBlock &block)
{
    const ContentItem &item = block.kind == DocxBlock::Kind::Table
        ? (block.table.cells.isEmpty() ? ContentItem() : block.table.cells.first().item)
        : (block.lines.isEmpty() ? ContentItem() : block.lines.first());
    return (item.fontSizePt > 0.0 ? item.fontSizePt : 11.0) * 1.2;
}

Sheet sheetOf(const DocxPage &page, const QString &name, Hint comma)
{
    Sheet sheet;
    sheet.name    = name;
    sheet.paperPt = page.pageSizePt.isValid() ? page.pageSizePt : QSizeF(595.0, 842.0);
    sheet.marginsPt = page.marginsPt;

    const QList<DocxBlock> blocks = blocksOf(page);
    int row = 0;
    double lastBottom = -1.0;
    for (const QList<const DocxBlock *> &band : bandsOf(blocks)) {
        // An empty line between parts keeps apart what the page keeps apart.
        if (lastBottom >= 0.0 && topOf(band) - lastBottom > lineHeightOf(*band.first())) ++row;
        const int before = row;
        row = band.first()->kind == DocxBlock::Kind::Table ? placeTable(sheet, *band.first(), row, comma)
                                                            : placeText(sheet, band, row, comma);
        if (row > before) lastBottom = bottomOf(band);
    }
    fitRows(sheet);
    return sheet;
}

// Excel allows 31 characters and no []:*?/\ in a sheet's name, and no name twice.
QString sheetName(const QString &wanted, QSet<QString> &taken)
{
    QString name = wanted;
    static const QString banned = QStringLiteral("[]:*?/\\");
    for (QChar &ch : name)
        if (banned.contains(ch)) ch = u'_';
    name = name.left(31);
    QString unique = name;
    for (int n = 2; taken.contains(unique.toCaseFolded()); ++n) {
        const QString suffix = QStringLiteral(" (%1)").arg(n);
        unique = name.left(31 - suffix.size()) + suffix;
    }
    taken.insert(unique.toCaseFolded());
    return unique;
}

}

bool XlsxExporter::exportToXlsx(const QString &outputPath, const QList<DocxPage> &pages,
                                const QList<int> &pageIndexes)
{
    const Hint comma = CellValue::decimalCommaOf(textsOf(pages));
    const bool named = pageIndexes.size() == pages.size();
    QSet<QString> taken;
    QList<Sheet> sheets;
    for (int i = 0; i < pages.size(); ++i) {
        const int number = (named ? pageIndexes[i] : i) + 1;
        sheets.append(sheetOf(pages[i], sheetName(tr("Page %1").arg(number), taken), comma));
    }
    if (sheets.isEmpty()) {
        Sheet empty;
        empty.name = sheetName(tr("Page %1").arg(1), taken);
        sheets.append(empty);
    }
    return XlsxBook::write(outputPath, sheets);
}
