#include "engine/export/XlsxExporter.hpp"

#include "engine/export/CellValue.hpp"
#include "engine/export/DocxXml.hpp"
#include "engine/export/XlsxBook.hpp"

#include <QCoreApplication>
#include <QImage>
#include <QMap>
#include <QSet>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {

using XlsxBook::Cell;
using XlsxBook::Look;
using XlsxBook::Sheet;
using Hint = CellValue::Hints;

constexpr double DefaultRowPt = 15.0;
constexpr double LineFactor   = 1.3;

QString tr(const char *text) { return QCoreApplication::translate("XlsxExporter", text); }

QString textOf(const QString &text) { return DocxXml::withoutSymbolFont(text).trimmed(); }

bool carriesText(const DocxBlock &block)
{
    return block.kind == DocxBlock::Kind::Table || block.kind == DocxBlock::Kind::Paragraph
        || block.kind == DocxBlock::Kind::TextBox;
}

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
    for (const DocxPage &page : pages) {
        for (const DocxBlock &block : blocksOf(page)) {
            for (const DocxCell &cell : block.table.cells) texts.append(textOf(cell.item.text));
            for (const ContentItem &line : block.lines) texts.append(textOf(line.text));
        }
        for (const ContentItem &line : page.turned) texts.append(textOf(line.text));
    }
    return texts;
}

Look lookOf(const ContentItem &item)
{
    Look look;
    // Excel refuses a font name longer than 31 characters.
    if (!item.fontFamily.isEmpty() && !DocxXml::isSymbolFont(item.fontFamily))
        look.family = item.fontFamily.left(31);
    if (item.fontSizePt > 0.0)
        look.sizePt = qBound(1.0, std::round(item.fontSizePt * 2.0) / 2.0, 409.0);
    look.bold   = item.bold;
    look.italic = item.italic;
    if (item.textColor.isValid() && (item.textColor.rgb() & 0xFFFFFF) != 0)
        look.color = item.textColor;
    return look;
}

Cell cellOf(int row, int col, const QString &text, const Look &look, const Hint &hints)
{
    Cell cell;
    cell.row  = row;
    cell.col  = col;
    cell.look = look;
    const CellValue::Value value = CellValue::of(text, hints);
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

/// The colours drawn under the page's text: its filled shapes and the areas kept as pictures.
class Backdrop
{
public:
    explicit Backdrop(const DocxPage &page)
    {
        for (const DocxBlock &block : page.blocks)
            if ((block.kind == DocxBlock::Kind::Shape && block.fillColor.isValid())
                    || (block.kind == DocxBlock::Kind::Picture && !block.picture.isNull()))
                m_areas.append({ &block, {}, false });
    }

    QColor at(const QPointF &point)
    {
        for (qsizetype i = m_areas.size() - 1; i >= 0; --i) {
            Area &area = m_areas[i];
            if (!area.block->bounds.contains(point)) continue;
            if (area.block->kind == DocxBlock::Kind::Shape) return area.block->fillColor;
            if (!area.decoded) {
                area.image   = QImage::fromData(area.block->picture.data);
                area.decoded = true;
            }
            return plainAt(area.image, area.block->bounds, point);
        }
        return {};
    }

private:
    struct Area {
        const DocxBlock *block;
        QImage           image;
        bool             decoded;
    };

    static QColor plainAt(const QImage &image, const QRectF &bounds, const QPointF &point)
    {
        if (image.isNull() || bounds.width() <= 0.0 || bounds.height() <= 0.0) return {};
        const int x = int((point.x() - bounds.left()) * image.width() / bounds.width());
        const int y = int((point.y() - bounds.top()) * image.height() / bounds.height());
        const auto pixel = [&](int dx, int dy) {
            return image.pixelColor(qBound(0, x + dx, image.width() - 1), qBound(0, y + dy, image.height() - 1));
        };
        const QColor centre = pixel(0, 0);
        for (int dy = -2; dy <= 2; dy += 2)
            for (int dx = -2; dx <= 2; dx += 2) {
                const QColor near = pixel(dx, dy);
                if (qAbs(near.red() - centre.red()) + qAbs(near.green() - centre.green())
                        + qAbs(near.blue() - centre.blue()) + qAbs(near.alpha() - centre.alpha()) > 24)
                    return {};
            }
        return centre.alpha() < 128 ? QColor() : QColor(centre.rgb());
    }

    QList<Area> m_areas;
};

// Light text kept without the colour it stood on would vanish on the white sheet.
void keepVisible(Look &look)
{
    if (look.color.isValid() && look.color.lightness() > 220 && !look.fill.isValid()) look.color = QColor();
}

/// Text that stood apart on its line: a label and its value, a heading and its date.
struct Piece {
    double  x { 0.0 };
    double  y { 0.0 };
    QString text;
    Look    look;
};

double rightOf(const QList<QRectF> &boxes, const ContentItem &line, double x)
{
    for (const QRectF &box : boxes)
        if (qAbs(box.left() - x) < 2.0 && box.center().y() > line.bounds.top()
                && box.center().y() < line.bounds.bottom())
            return box.right();
    return -1.0;
}

// Only a gap of most of a letter's height keeps the parts of a line apart; less is a change of font within a sentence.
QList<Piece> piecesOf(const ContentItem &line, const QList<QRectF> &boxes)
{
    struct Part { int from; double x; const ContentRun *run; };
    QList<Part> parts { { 0, line.bounds.left(), line.runs.isEmpty() ? nullptr : &line.runs.first() } };
    double end = rightOf(boxes, line, line.bounds.left());
    for (const ContentRun &run : line.runs) {
        if (!run.apart || run.start <= parts.last().from) continue;
        const double size = run.fontSizePt > 0.0 ? run.fontSizePt : DocxXml::fontSizeOf_(line);
        const bool close = end >= 0.0 && run.x - end < 0.8 * size;
        end = rightOf(boxes, line, run.x);
        if (!close) parts.append({ run.start, run.x, &run });
    }

    QList<Piece> pieces;
    for (int i = 0; i < parts.size(); ++i) {
        const Part &part = parts[i];
        ContentItem styled = line;
        if (part.run) {
            if (!part.run->fontFamily.isEmpty()) styled.fontFamily = part.run->fontFamily;
            if (part.run->fontSizePt > 0.0) styled.fontSizePt = part.run->fontSizePt;
            if (part.run->textColor.isValid()) styled.textColor = part.run->textColor;
            styled.bold   = part.run->bold;
            styled.italic = part.run->italic;
        }
        const int to = i + 1 < parts.size() ? parts[i + 1].from : int(line.text.size());
        const QString text = textOf(line.text.mid(part.from, to - part.from));
        if (!text.isEmpty()) pieces.append({ part.x, line.bounds.center().y(), text, lookOf(styled) });
    }
    return pieces;
}

// The dots leading from a title to its number stand apart, but are one run.
void joinLeaders(QList<Piece> &pieces)
{
    const auto dots = [](const QString &text) {
        return std::all_of(text.cbegin(), text.cend(), [](QChar ch) { return ch == u'.' || ch.isSpace(); });
    };
    for (qsizetype i = pieces.size() - 1; i > 0; --i)
        if (dots(pieces[i].text) && dots(pieces[i - 1].text)) {
            pieces[i - 1].text += u' ' + pieces[i].text;
            pieces.removeAt(i);
        }
}

int placeText(Sheet &sheet, const QList<const DocxBlock *> &band, int row, const Hint &hints, Backdrop &backdrop,
              const QList<QRectF> &boxes)
{
    struct Line { double y; double height; const ContentItem *item; };
    QList<Line> lines;
    for (const DocxBlock *block : band)
        for (const ContentItem &line : block->lines)
            if (!textOf(line.text).isEmpty())
                lines.append({ line.bounds.center().y(), qMax(1.0, line.bounds.height()), &line });
    std::stable_sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.y < b.y; });

    QList<QList<Piece>> rows;
    double rowY = 0.0, rowHeight = 0.0;
    for (const Line &line : lines) {
        if (rows.isEmpty() || line.y - rowY > 0.5 * qMin(rowHeight, line.height)) {
            rows.append(QList<Piece>());
            rowY = line.y;
            rowHeight = line.height;
        }
        rows.last().append(piecesOf(*line.item, boxes));
    }
    for (int i = 0; i < rows.size(); ++i) {
        QList<Piece> &pieces = rows[i];
        std::stable_sort(pieces.begin(), pieces.end(), [](const Piece &a, const Piece &b) { return a.x < b.x; });
        joinLeaders(pieces);
        for (int col = 0; col < pieces.size(); ++col) {
            Look look = pieces[col].look;
            const QColor under = backdrop.at({ pieces[col].x + 1.5, pieces[col].y });
            if (under.isValid() && under.lightness() < 250) look.fill = under;
            keepVisible(look);
            Cell cell = cellOf(row + i, col, pieces[col].text, look, hints);
            // A number among the lines stands where the text does, not at the column's end.
            if (cell.numeric) cell.look.align = Qt::AlignLeft;
            sheet.cells.append(cell);
            // A part followed by another needs the room it took, up to where the next began.
            if (col + 1 < pieces.size()) {
                const double wide = pieces[col].text.size() * pieces[col].look.sizePt * 0.5 + 6.0;
                const double room = qMin(wide, qMax(0.0, pieces[col + 1].x - pieces[col].x));
                sheet.columnPt[col] = qMax(sheet.columnPt.value(col, 48.0), room);
            }
        }
    }
    return row + int(rows.size());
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

// Numbers lean right as Excel sets them, unless the page clearly sets them left.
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

int placeTable(Sheet &sheet, const DocxBlock &block, int row, const Hint &hints)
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
        keepVisible(look);
        const QString text = textOf(cell.item.text);
        Cell placed = cellOf(r, cell.col, text, look, hints);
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

// Text running up or down the page comes last, its lines set upright again.
void placeTurned(Sheet &sheet, const QList<ContentItem> &turned, int row, const Hint &hints)
{
    QMap<int, DocxBlock> blocks;
    for (ContentItem line : turned) {
        line.bounds = QTransform().rotate(-line.turn).mapRect(line.bounds);
        blocks[line.turn].lines.append(line);
    }
    Backdrop none { DocxPage() };
    for (const DocxBlock &block : std::as_const(blocks)) {
        QList<QRectF> boxes;
        for (const ContentItem &line : block.lines) boxes.append(line.bounds);
        row = placeText(sheet, { &block }, row > 0 ? row + 1 : 0, hints, none, boxes);
    }
}

Sheet sheetOf(const DocxPage &page, const QString &name, const Hint &hints)
{
    Sheet sheet;
    sheet.name    = name;
    sheet.paperPt = page.pageSizePt.isValid() ? page.pageSizePt : QSizeF(595.0, 842.0);
    sheet.marginsPt = page.marginsPt;

    const QList<DocxBlock> blocks = blocksOf(page);
    Backdrop backdrop(page);
    QList<QRectF> boxes;
    for (const ContentItem &item : page.items)
        if (item.isTextual()) boxes.append(item.bounds);
    int row = 0;
    double lastBottom = -1.0;
    for (const QList<const DocxBlock *> &band : bandsOf(blocks)) {
        // An empty line between parts keeps apart what the page keeps apart.
        if (lastBottom >= 0.0 && topOf(band) - lastBottom > lineHeightOf(*band.first())) ++row;
        const int before = row;
        row = band.first()->kind == DocxBlock::Kind::Table ? placeTable(sheet, *band.first(), row, hints)
                                                            : placeText(sheet, band, row, hints, backdrop, boxes);
        if (row > before) lastBottom = bottomOf(band);
    }
    placeTurned(sheet, page.turned, row, hints);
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
    const Hint hints = CellValue::hintsOf(textsOf(pages));
    const bool named = pageIndexes.size() == pages.size();
    QSet<QString> taken;
    QList<Sheet> sheets;
    for (int i = 0; i < pages.size(); ++i) {
        const int number = (named ? pageIndexes[i] : i) + 1;
        sheets.append(sheetOf(pages[i], sheetName(tr("Page %1").arg(number), taken), hints));
    }
    if (sheets.isEmpty()) {
        Sheet empty;
        empty.name = sheetName(tr("Page %1").arg(1), taken);
        sheets.append(empty);
    }
    return XlsxBook::write(outputPath, sheets);
}
