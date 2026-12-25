#include "engine/import/SheetPagesParts.hpp"

#include "engine/import/NumberFormat.hpp"

#include <QCoreApplication>
#include <QtMath>

#include <algorithm>
#include <cmath>

using Spreadsheet::Cell;
using Spreadsheet::Look;

namespace SheetPagesParts {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("SheetPagesParts", text); }

quint64 keyOf(int row, int column) { return (quint64(quint32(row)) << 32) | quint32(column); }

}

Merges::Merges(const Spreadsheet::Sheet &sheet) : m_areas(sheet.merged)
{
    for (int n = 0; n < m_areas.size(); ++n) {
        const QRect &area = m_areas[n];
        if (qint64(area.width()) * area.height() > 4000000) continue;
        for (int row = area.top(); row <= area.bottom(); ++row)
            for (int column = area.left(); column <= area.right(); ++column)
                m_cells.insert(keyOf(row, column), n);
    }
}

const QRect *Merges::areaOf(int row, int column) const
{
    const auto found = m_cells.constFind(keyOf(row, column));
    return found == m_cells.cend() ? nullptr : &m_areas[*found];
}

void RowOffsets::add(int row, double heightPt)
{
    m_rows.append(row);
    m_tops.append(m_tops.last() + heightPt);
}

double RowOffsets::topOf(int row) const
{
    return m_tops[std::lower_bound(m_rows.cbegin(), m_rows.cend(), row) - m_rows.cbegin()];
}

namespace {

constexpr double PadPt    = 1.5;
constexpr double IndentPt = 7.5;
constexpr double MaxRowPt = 409.0;

// How much smaller a wrapped text may get so that all of its lines show.
constexpr double SmallestWrapped = 0.88;

// Wider than any page.
constexpr double Unbroken = 1.0e9;

/// The text of one cell, how it stands in its box and what its number format asks for.
struct Shown {
    FontedText   text;
    Look::Across across  { Look::Across::Left };
    bool         number  { false };
    bool         general { false };
    bool         hashes  { false };
    qsizetype    fillAt  { -1 };
    QChar        fill    { u' ' };
};

const Look &lookOf(const Spreadsheet::Workbook &book, const Cell &cell)
{
    static const Look none;
    return cell.look >= 0 && cell.look < book.looks.size() ? book.looks[cell.look] : none;
}

bool wraps(const Cell &cell, const Look &look)
{
    return cell.kind != Cell::Kind::Number
        && (look.wrap || look.across == Look::Across::Justify || look.across == Look::Across::Distributed);
}

bool turned(const Look &look) { return look.turn != 0 || look.stacked; }

// Text that keeps to one line runs on over empty cells beside it.
bool runsOn(const Cell &cell, const Look &look)
{
    return cell.kind == Cell::Kind::Text && !wraps(cell, look) && !turned(look) && !look.shrink
        && look.across != Look::Across::Fill;
}

Look::Across acrossOf(const Look &look, Look::Across usual)
{
    switch (look.across) {
    case Look::Across::General:      return usual;
    case Look::Across::Justify:
    case Look::Across::Distributed:  return Look::Across::Left;
    case Look::Across::CenterAcross: return Look::Across::Center;
    default:                         return look.across;
    }
}

Shown shownOf(const Spreadsheet::Workbook &book, const Cell &cell, Measure &measure, double scale)
{
    const Look &look = lookOf(book, cell);
    NumberFormat::Shown text;
    Look::Across usual = Look::Across::Center;
    switch (cell.kind) {
    case Cell::Kind::Number:
        text = NumberFormat::number(cell.number, look.numberFormat, book.date1904);
        usual = Look::Across::Right;
        break;
    case Cell::Kind::Text:
        text = NumberFormat::text(cell.text, look.numberFormat);
        usual = Look::Across::Left;
        break;
    case Cell::Kind::Boolean: text.text = cell.number != 0.0 ? tr("TRUE") : tr("FALSE"); break;
    case Cell::Kind::Error:   text.text = cell.text; break;
    case Cell::Kind::Empty:   break;
    }
    const Spreadsheet::Font own = book.fonts.value(look.font, book.fonts.first());
    QList<FontedText::Span> spans { { 0, own } };
    const qsizetype offset = cell.runs.isEmpty() ? 0 : qMax<qsizetype>(0, text.text.indexOf(cell.text));
    for (const Spreadsheet::Run &run : cell.runs) {
        if (run.start + offset == 0) spans.first().font = run.font.value_or(own);
        else spans.append({ run.start + offset, run.font.value_or(own) });
    }
    if (text.color.isValid())
        for (FontedText::Span &span : spans) span.font.color = text.color;

    Shown shown { FontedText(measure, text.text, spans, scale), acrossOf(look, usual) };
    shown.number  = cell.kind == Cell::Kind::Number;
    shown.general = text.general;
    shown.hashes  = text.hashes;
    shown.fillAt  = text.fillAt;
    shown.fill    = text.fill;
    if (!wraps(cell, look) && text.text.contains(u'\n')) shown.text.joinLines();
    return shown;
}

double columnPt(const Spreadsheet::Sheet &sheet, int column)
{
    return sheet.hiddenColumns.contains(column) ? 0.0 : sheet.columnWidthsPt.value(column, sheet.defaultColumnPt);
}

double columnsPt(const Spreadsheet::Sheet &sheet, int first, int end)
{
    double width = 0.0;
    for (int column = first; column < end; ++column) width += columnPt(sheet, column);
    return width;
}

bool emptyAt(const Spreadsheet::Sheet &sheet, const Merges &merges, int row, int column)
{
    const Cell *cell = sheet.cell(row, column);
    return (!cell || cell->kind == Cell::Kind::Empty) && !merges.areaOf(row, column);
}

// Makes room for a text a little wider than its cell: first the padding, then a slightly smaller size.
double squeeze(FontedText &text, QRectF &inner, double pad, Look::Across across)
{
    const double width = text.width(text.all());
    if (width <= inner.width()) return width;
    const double grow = qMin(width - inner.width(), across == Look::Across::Center ? 2.0 * pad : pad);
    const double left = across == Look::Across::Center ? grow / 2.0 : across == Look::Across::Right ? grow : 0.0;
    inner.adjust(-left, 0.0, grow - left, 0.0);
    if (width <= inner.width() || width * ScreenWidth > inner.width()) return width;
    text.resize(inner.width() / width);
    return inner.width();
}

double startOf(const QRectF &inner, double width, Look::Across across)
{
    return across == Look::Across::Right  ? inner.right() - width
         : across == Look::Across::Center ? inner.center().x() - width / 2.0 : inner.left();
}

double topOf(const QRectF &cell, double height, double pad, Look::Down down)
{
    return down == Look::Down::Top    ? cell.top() + pad / 2.0
         : down == Look::Down::Center ? cell.center().y() - height / 2.0 : cell.bottom() - pad / 2.0 - height;
}

Qt::Alignment alignOf(Look::Across across)
{
    return across == Look::Across::Right ? Qt::AlignRight
         : across == Look::Across::Center ? Qt::AlignHCenter : Qt::AlignLeft;
}

/// Puts the texts of one page's cells where Excel prints them.
class PageTexts
{
public:
    PageTexts(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges, Measure &measure,
              DocumentBuilder &builder)
        : m_book(book), m_page(page), m_sheet(*page.sheet), m_merges(merges), m_measure(measure), m_builder(builder),
          m_pad(PadPt * page.scale)
    {
    }

    void add()
    {
        const QList<Strip> strips = stripsOf();
        for (int j = 0; j < m_page.rows.size(); ++j)
            for (const Strip &strip : strips) {
                addBefore(j, strip);
                for (int i = strip.first; i <= strip.last; ++i) {
                    const int row = m_page.rows[j], column = m_page.columns[i];
                    if (const QRect *area = m_merges.areaOf(row, column)) addMerged(j, i, strip, *area);
                    else if (const Cell *cell = m_sheet.cell(row, column); cell && cell->kind != Cell::Kind::Empty)
                        addCell(*cell, row, column, placeOf(j, strip, column, m_page.xs[i]));
                }
                addAfter(j, strip);
            }
    }

private:
    /// Columns of the page that follow each other in the sheet as well.
    struct Strip {
        int first { 0 };
        int last  { 0 };
    };
    /// A cell or merged area, whole, and the part of the page it shows on.
    struct Place {
        QRectF cell;
        QRectF window;
        bool   merged { false };
    };

    QList<Strip> stripsOf() const
    {
        QList<Strip> strips;
        for (int i = 0; i < m_page.columns.size(); ++i) {
            if (i == 0 || columnsPt(m_sheet, m_page.columns[i - 1] + 1, m_page.columns[i]) > 0.0
                    || m_page.columns[i] <= m_page.columns[i - 1])
                strips.append({ i, i });
            strips.last().last = i;
        }
        return strips;
    }

    Place placeOf(int j, const Strip &strip, int column, double x) const
    {
        const double top = m_page.ys[j], height = m_page.ys[j + 1] - top;
        const double left = m_page.xs[strip.first];
        // Text centred across a selection stands over the cells that ask for the same and are empty.
        const auto joins = [&](int other) {
            const int look = m_sheet.lookAt(m_page.rows[j], other);
            return look >= 0 && look < m_book.looks.size() && m_book.looks[look].across == Look::Across::CenterAcross;
        };
        double width = columnPt(m_sheet, column);
        if (joins(column))
            for (int next = column + 1; emptyAt(m_sheet, m_merges, m_page.rows[j], next) && joins(next)
                                        && next - column < 256; ++next)
                width += columnPt(m_sheet, next);
        return { QRectF(x, top, width * m_page.scale, height),
                 QRectF(left, top, m_page.xs[strip.last + 1] - left, height) };
    }

    // The text of a cell on the page before that runs on into this one.
    void addBefore(int j, const Strip &strip)
    {
        const int row = m_page.rows[j], first = m_page.columns[strip.first];
        if (!emptyAt(m_sheet, m_merges, row, first)) return;
        int column = first - 1;
        while (column >= 0 && emptyAt(m_sheet, m_merges, row, column)) --column;
        if (column < 0 || m_merges.areaOf(row, column)) return;
        const double x = m_page.xs[strip.first] - columnsPt(m_sheet, column, first) * m_page.scale;
        addRunOn(row, column, placeOf(j, strip, column, x));
    }

    // The same for a centred or right-aligned text of the page after this one.
    void addAfter(int j, const Strip &strip)
    {
        const int row = m_page.rows[j], last = m_page.columns[strip.last];
        if (!emptyAt(m_sheet, m_merges, row, last)) return;
        const auto cells = m_sheet.rows.constFind(row);
        if (cells == m_sheet.rows.cend()) return;
        int column = INT_MAX;
        for (auto cell = cells->cbegin(); cell != cells->cend(); ++cell)
            if (cell.key() > last && cell->kind != Cell::Kind::Empty) column = qMin(column, cell.key());
        if (column == INT_MAX || acrossOf(lookOf(m_book, *m_sheet.cell(row, column)), Look::Across::Left) == Look::Across::Left)
            return;
        for (int between = last + 1; between <= column; ++between)
            if (m_merges.areaOf(row, between)) return;
        const double x = m_page.xs[strip.last + 1] + columnsPt(m_sheet, last + 1, column) * m_page.scale;
        addRunOn(row, column, placeOf(j, strip, column, x));
    }

    void addRunOn(int row, int column, const Place &place)
    {
        const Cell &cell = *m_sheet.cell(row, column);
        if (runsOn(cell, lookOf(m_book, cell))) addCell(cell, row, column, place);
    }

    void addMerged(int j, int i, const Strip &strip, const QRect &area)
    {
        if (i > strip.first && m_page.columns[i - 1] >= area.left()) return;
        if (j > 0 && area.contains(m_page.columns[i], m_page.rows[j - 1])) return;
        const Cell *cell = m_sheet.cell(area.top(), area.left());
        if (!cell || cell->kind == Cell::Kind::Empty) return;
        int lastRow = j, lastColumn = i;
        while (lastRow + 1 < m_page.rows.size() && area.contains(m_page.columns[i], m_page.rows[lastRow + 1])) ++lastRow;
        while (lastColumn < strip.last && m_page.columns[lastColumn + 1] <= area.right()) ++lastColumn;

        const double scale = m_page.scale;
        const double top = m_page.offsets->topOf(area.top());
        const QPointF origin(m_page.xs[i] - columnsPt(m_sheet, area.left(), m_page.columns[i]) * scale,
                             m_page.ys[j] - (m_page.offsets->topOf(m_page.rows[j]) - top) * scale);
        const QSizeF size(columnsPt(m_sheet, area.left(), area.right() + 1) * scale,
                          (m_page.offsets->topOf(area.bottom() + 1) - top) * scale);
        addCell(*cell, area.top(), area.left(),
                { QRectF(origin, size), QRectF(QPointF(m_page.xs[i], m_page.ys[j]),
                                               QPointF(m_page.xs[lastColumn + 1], m_page.ys[lastRow + 1])), true });
    }

    void addCell(const Cell &cell, int row, int column, const Place &place)
    {
        const Look &look = lookOf(m_book, cell);
        Shown shown = shownOf(m_book, cell, m_measure, m_page.scale);
        if (shown.text.text().isEmpty() && !shown.hashes && shown.fillAt < 0) return;
        QRectF inner = place.cell.adjusted(m_pad, 0.0, -m_pad, 0.0);
        const double indent = look.indent * IndentPt * m_page.scale;
        if (shown.across == Look::Across::Left) inner.setLeft(qMin(inner.left() + indent, inner.right()));
        else if (shown.across == Look::Across::Right) inner.setRight(qMax(inner.right() - indent, inner.left()));

        if (turned(look)) addTurned(shown.text, look, place, acrossOf(look, Look::Across::Center));
        else if (wraps(cell, look)) addWrapped(shown, look, place, inner);
        else if (shown.fillAt < 0 || !addFilled(shown, look, place, inner))
            addSingle(cell, row, column, shown, look, place, inner);
    }

    FontedText::Spot spotOf(const Place &place, double x, double top, Look::Across across) const
    {
        FontedText::Spot spot;
        spot.x     = x;
        spot.top   = top;
        spot.left  = qMax(place.cell.left(), place.window.left());
        spot.right = qMin(place.cell.right(), place.window.right());
        spot.above = place.cell.top();
        spot.below = place.cell.bottom();
        spot.align = alignOf(across);
        return spot;
    }

    static bool holds(const QRectF &window, double y) { return y >= window.top() && y <= window.bottom(); }

    void addWrapped(Shown &shown, const Look &look, const Place &place, const QRectF &inner)
    {
        FontedText &text = shown.text;
        const auto heightOf = [&](const QList<FontedText::Range> &lines) {
            double height = 0.0;
            for (const FontedText::Range &line : lines) height += text.lineHeight(line);
            return height;
        };
        QList<FontedText::Range> lines = text.lines(inner.width());
        if (heightOf(lines) > place.cell.height()) {
            const QList<FontedText::Range> fewer = text.lines(inner.width() / ScreenWidth);
            if (fewer.size() < lines.size()) lines = fewer;
        }
        // Rather a smaller text than one whose last lines are missing.
        const auto isCut = [&](const QList<FontedText::Range> &lines) {
            return heightOf(lines) - text.leading() * lines.size() - text.lineHeight(lines.last()) / 2.0 > place.cell.height();
        };
        if (isCut(lines)) {
            const QList<FontedText::Range> smaller = text.lines(inner.width() / SmallestWrapped);
            if (!isCut(smaller)) lines = smaller;
        }
        double widest = inner.width();
        for (const FontedText::Range &line : std::as_const(lines)) widest = qMax(widest, text.width(line));
        if (inner.width() > 0.0) text.resize(inner.width() / widest);

        // Lines that need more room than there is give up the space between them;
        // those that would still stand outside the cell are cut off, the first ones kept.
        const double closer = qBound(0.0, (heightOf(lines) - place.cell.height()) / lines.size(), text.leading());
        double top = qMax(place.cell.top(), topOf(place.cell, heightOf(lines) - closer * lines.size(), m_pad, look.down));
        for (const FontedText::Range &line : std::as_const(lines)) {
            const double height = text.lineHeight(line) - closer, middle = top + height / 2.0;
            if (middle > place.cell.bottom()) break;
            if (holds(place.window, middle))
                text.draw(m_builder, line, spotOf(place, startOf(inner, text.width(line), shown.across), top, shown.across));
            top += height;
        }
    }

    // What an asterisk in the number format asks for: the text around it at
    // both ends of the cell and its character in between.
    bool addFilled(Shown &shown, const Look &look, const Place &place, QRectF inner)
    {
        FontedText &text = shown.text;
        if (squeeze(text, inner, m_pad, Look::Across::Right) > inner.width() + 0.01) return false;
        const double top = topOf(place.cell, text.lineHeight(text.all()), m_pad, look.down) + text.leading() / 2.0;
        if (!holds(place.window, top + text.lineHeight(text.all()) / 2.0)) return true;
        const FontedText::Range before { 0, shown.fillAt }, after { shown.fillAt, text.text().size() };
        if (shown.fill != u' ') {
            FontedText unit = text;
            unit.setText(QString(shown.fill));
            const double wide = qMax(0.1, unit.width(unit.all())), room = inner.width() - text.width(text.all());
            unit.setText(QString(int(room / wide), shown.fill));
            unit.draw(m_builder, unit.all(), spotOf(place, inner.left() + text.width(before), top, Look::Across::Left));
        }
        text.draw(m_builder, before, spotOf(place, inner.left(), top, Look::Across::Left));
        text.draw(m_builder, after, spotOf(place, inner.right() - text.width(after), top, Look::Across::Right));
        return true;
    }

    // The room beside a cell that its text may run on into, one way along the row.
    double roomBeside(int row, int column, int step, double need) const
    {
        constexpr int LastColumn = 16383;
        double room = 0.0;
        for (int next = column + step; next >= 0 && next <= LastColumn && room < need
                                       && emptyAt(m_sheet, m_merges, row, next); next += step)
            room += columnPt(m_sheet, next) * m_page.scale;
        return room;
    }

    void addSingle(const Cell &cell, int row, int column, Shown &shown, const Look &look, Place place, QRectF inner)
    {
        FontedText &text = shown.text;
        double width = 0.0;
        const auto fits = [&] { return width <= inner.width() + 0.01; };
        if (shown.number && !shown.hashes) {
            width = squeeze(text, inner, m_pad, shown.across);
            // General gives up decimals before the cell fills with #.
            for (int characters = int(text.text().size()) - 1; shown.general && !fits() && characters >= 0; --characters) {
                text.setText(NumberFormat::general(cell.number, characters));
                if (text.text().isEmpty()) break;
                width = text.width(text.all());
            }
        }
        if (shown.number && (shown.hashes || text.text().isEmpty() || !fits())) {
            text.setText(QStringLiteral("#"));
            text.setText(QString(qMax(1, int(inner.width() / qMax(0.1, text.width(text.all())))), u'#'));
        }
        width = text.width(text.all());
        if (look.shrink && !fits() && inner.width() > 0.0) text.resize(inner.width() / width);
        if (look.across == Look::Across::Fill && width > 0.0)
            text.setText(text.text().repeated(qMax(1, int(inner.width() / width))));

        width = text.width(text.all());
        if (runsOn(cell, look) && !place.merged && !fits()) {
            const double need = width - inner.width();
            if (shown.across != Look::Across::Left)  place.cell.setLeft(place.cell.left() - roomBeside(row, column, -1, need));
            if (shown.across != Look::Across::Right) place.cell.setRight(place.cell.right() + roomBeside(row, column, 1, need));
        }
        if (!fits() && width > place.cell.width()) width = squeeze(text, inner, m_pad, shown.across);

        const double height = text.lineHeight(text.all());
        const double top = topOf(place.cell, height, m_pad, look.down);
        if (!place.merged || holds(place.window, top + height / 2.0))
            text.draw(m_builder, text.all(),
                      spotOf(place, startOf(inner, width, shown.across), top + text.leading() / 2.0, shown.across));
    }

    // Text set at an angle, or with its letters one below the other.
    void addTurned(FontedText &text, const Look &look, const Place &place, Look::Across across)
    {
        const double angle = qDegreesToRadians(double(look.turn));
        const double cosine = std::cos(angle), sine = std::abs(std::sin(angle));
        const bool upright = std::abs(look.turn) == 90;
        QList<FontedText::Range> lines;
        if (look.stacked)
            for (qsizetype at = 0; at < text.text().size(); ++at) lines.append({ at, at + 1 });
        else
            lines = text.lines(upright && look.wrap ? place.cell.height() - 2.0 * m_pad : Unbroken);
        double width = 0.0, height = 0.0;
        for (const FontedText::Range &line : std::as_const(lines)) {
            width = qMax(width, text.width(line));
            height += text.lineHeight(line);
        }
        const double down = width * sine + height * cosine;
        if (const double room = place.cell.height(); down > room && down * ScreenWidth <= room) {
            text.resize(room / down);
            width  *= room / down;
            height *= room / down;
        }
        const QSizeF turned(width * cosine + height * sine, width * sine + height * cosine);
        const QPointF middle(startOf(place.cell.adjusted(m_pad, 0.0, -m_pad, 0.0), turned.width(), across) + turned.width() / 2.0,
                             topOf(place.cell, turned.height(), m_pad, look.down) + turned.height() / 2.0);
        if (!upright && !place.window.contains(middle)) return;
        const QRectF seen = place.cell & place.window;

        // Along an upright line the cell's bottom is its start when it reads upwards and its end otherwise.
        const bool up = look.turn > 0;
        const Look::Across along = look.stacked || (upright && look.down == Look::Down::Center) ? Look::Across::Center
                                 : upright && (look.down == Look::Down::Top) == up ? Look::Across::Right : Look::Across::Left;
        const QRectF block(middle.x() - width / 2.0,
                           look.stacked ? qMax(place.cell.top(), middle.y() - height / 2.0) : middle.y() - height / 2.0,
                           width, height);
        FontedText::Spot spot;
        spot.top     = block.top();
        spot.align   = alignOf(along);
        spot.turn    = look.turn;
        spot.pivotPt = middle;
        if (upright) {
            spot.left  = middle.x() - (up ? seen.bottom() - middle.y() : middle.y() - seen.top());
            spot.right = middle.x() + (up ? middle.y() - seen.top() : seen.bottom() - middle.y());
        }
        for (const FontedText::Range &line : std::as_const(lines)) {
            if (look.stacked && spot.top + text.lineHeight(line) / 2.0 > place.cell.bottom()) break;
            spot.x = startOf(block, text.width(line), along);
            text.draw(m_builder, line, spot);
            spot.top += text.lineHeight(line);
        }
    }

    const Spreadsheet::Workbook &m_book;
    const Page                  &m_page;
    const Spreadsheet::Sheet    &m_sheet;
    const Merges                &m_merges;
    Measure                     &m_measure;
    DocumentBuilder             &m_builder;
    double                       m_pad;
};

}

int reachOf(const Spreadsheet::Workbook &book, const Spreadsheet::Sheet &sheet, const Merges &merges,
            Measure &measure, int row, int column)
{
    const Cell &cell = *sheet.cell(row, column);
    const Look &look = lookOf(book, cell);
    if (!runsOn(cell, look) || merges.areaOf(row, column)) return column;
    const Shown shown = shownOf(book, cell, measure, 1.0);
    if (shown.across == Look::Across::Right || shown.fillAt >= 0) return column;
    double over = shown.text.width(shown.text.all()) + PadPt + look.indent * IndentPt - columnPt(sheet, column);
    if (shown.across == Look::Across::Center) over /= 2.0;
    constexpr int LastColumn = 16383;
    while (over > 0.0 && column < LastColumn) over -= columnPt(sheet, ++column);
    return column;
}

double fittedRowPt(const Spreadsheet::Workbook &book, const Spreadsheet::Sheet &sheet, const Merges &merges,
                   Measure &measure, int row)
{
    double height = sheet.defaultRowPt;
    const double usual = book.fonts.first().sizePt;
    const auto cells = sheet.rows.constFind(row);
    if (cells == sheet.rows.cend()) return height;
    for (auto cell = cells->cbegin(); cell != cells->cend(); ++cell) {
        if (cell->kind == Cell::Kind::Empty || merges.areaOf(row, cell.key())) continue;
        const Look &look = lookOf(book, *cell);
        double tallest = book.fonts.value(look.font, book.fonts.first()).sizePt;
        for (const Spreadsheet::Run &run : cell->runs)
            if (run.font) tallest = qMax(tallest, run.font->sizePt);
        if (!wraps(*cell, look) && !turned(look) && tallest <= usual) continue;
        const Shown shown = shownOf(book, *cell, measure, 1.0);
        const FontedText &text = shown.text;
        double needed = 0.0;
        if (turned(look)) {
            const double angle = qDegreesToRadians(double(look.turn)), line = text.lineHeight(text.all());
            needed = look.stacked ? line * text.text().size()
                                  : text.width(text.all()) * std::abs(std::sin(angle)) + line * std::cos(angle);
            needed += 2.0 * PadPt;
        } else {
            const double room = wraps(*cell, look) ? qMax(PadPt, columnPt(sheet, cell.key()) - 2.0 * PadPt) / ScreenWidth
                                                   : Unbroken;
            for (const FontedText::Range &line : text.lines(room))
                needed += (std::ceil(text.lineHeight(line) / 0.75) + 2.0) * 0.75;
        }
        height = qMax(height, needed);
    }
    return qMin(height, MaxRowPt);
}

void addTexts(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges,
              Measure &measure, DocumentBuilder &builder)
{
    PageTexts(book, page, merges, measure, builder).add();
}

}
