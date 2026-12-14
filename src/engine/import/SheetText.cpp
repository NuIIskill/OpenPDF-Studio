#include "engine/import/SheetPagesParts.hpp"

#include "engine/import/DocumentBuilder.hpp"
#include "engine/import/NumberFormat.hpp"

#include <QCoreApplication>
#include <QDate>
#include <QFontDatabase>
#include <QLocale>
#include <QTime>

#include <cmath>

using Spreadsheet::Cell;
using Spreadsheet::Look;

namespace SheetPagesParts {

namespace {

QString tr(const char *text) { return QCoreApplication::translate("DocumentImport", text); }

quint64 keyOf(int row, int column) { return (quint64(quint32(row)) << 32) | quint32(column); }

// Where Excel's fonts are missing, faces drawn to the same widths stand in.
QString standIn(const QString &family)
{
    const QString lower = family.toLower();
    if (lower == u"calibri" || lower.startsWith(QLatin1String("aptos"))) return QStringLiteral("Carlito");
    if (lower == u"cambria") return QStringLiteral("Caladea");
    return {};
}

}

QString Measure::family(const QString &family)
{
    const auto known = m_families.constFind(family);
    if (known != m_families.cend()) return *known;
    QString chosen = family;
    const QString other = standIn(family);
    if (!other.isEmpty() && !QFontDatabase::hasFamily(family) && QFontDatabase::hasFamily(other)) chosen = other;
    m_families.insert(family, chosen);
    return chosen;
}

const QFontMetricsF &Measure::metrics(const Spreadsheet::Font &font)
{
    const QString key = font.family + (font.bold ? u'b' : u'n') + (font.italic ? u'i' : u'n');
    auto found = m_metrics.find(key);
    if (found == m_metrics.end()) {
        QFont measured = m_base;
        measured.setFamily(family(font.family));
        measured.setStyleHint(QFont::SansSerif);
        measured.setBold(font.bold);
        measured.setItalic(font.italic);
        measured.setPixelSize(1000);
        found = m_metrics.insert(key, std::make_shared<QFontMetricsF>(measured));
    }
    return **found;
}

double Measure::width(const Spreadsheet::Font &font, double sizePt, const QString &text)
{
    return metrics(font).horizontalAdvance(text) * sizePt / 1000.0;
}

double Measure::lineHeight(const Spreadsheet::Font &font, double sizePt)
{
    return metrics(font).lineSpacing() * sizePt / 1000.0;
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

namespace {

/// The text of one cell and how it stands in its box.
struct Shown {
    QString      text;
    QColor       color;
    Look::Across across { Look::Across::Left };
    bool         number  { false };
    bool         general { false };
    bool         hashes  { false };
};

Shown shownOf(const Cell &cell, const Look &look, bool date1904)
{
    Shown shown;
    switch (cell.kind) {
    case Cell::Kind::Number: {
        const NumberFormat::Shown text = NumberFormat::number(cell.number, look.numberFormat, date1904);
        shown = { text.text, text.color, Look::Across::Right, true, text.general, text.hashes };
        break;
    }
    case Cell::Kind::Text: {
        const NumberFormat::Shown text = NumberFormat::text(cell.text, look.numberFormat);
        shown = { text.text, text.color, Look::Across::Left, false, false, false };
        break;
    }
    case Cell::Kind::Boolean:
        shown = { cell.number != 0.0 ? tr("TRUE") : tr("FALSE"), {}, Look::Across::Center, false, false, false };
        break;
    case Cell::Kind::Error:
        shown = { cell.text, {}, Look::Across::Center, false, false, false };
        break;
    case Cell::Kind::Empty:
        break;
    }
    if (look.across == Look::Across::Justify || look.across == Look::Across::Distributed)
        shown.across = Look::Across::Left;
    else if (look.across == Look::Across::CenterAcross)
        shown.across = Look::Across::Center;
    else if (look.across != Look::Across::General)
        shown.across = look.across;
    return shown;
}

Qt::Alignment alignOf(Look::Across across)
{
    return across == Look::Across::Right ? Qt::AlignRight
         : across == Look::Across::Center ? Qt::AlignHCenter : Qt::AlignLeft;
}

/// Everything a cell's text needs to be placed: its font at the page's scale and its box.
struct Place {
    Spreadsheet::Font font;
    double size { 11.0 };
    QColor color;
    QRectF box;       // the cell, or its merged area, on the page
    double pad { 1.5 };
};

void addLine(DocumentBuilder &builder, Measure &measure, const Place &place, const QString &text,
             const QRectF &rect, Qt::Alignment align)
{
    if (text.trimmed().isEmpty()) return;
    DocumentBuilder::Decoration decoration;
    decoration.pageRectPt = rect;
    decoration.text = text;
    decoration.textAlign = align;
    decoration.textStyle.family    = measure.family(place.font.family);
    decoration.textStyle.sizePt    = place.size;
    decoration.textStyle.bold      = place.font.bold;
    decoration.textStyle.italic    = place.font.italic;
    decoration.textStyle.underline = place.font.underline;
    decoration.textStyle.strikeOut = place.font.strikeOut;
    decoration.textStyle.color     = place.color.isValid() ? place.color : QColor(Qt::black);
    builder.addDecoration(decoration);
}

// As many characters as fit, from the start or, for text set to the right, from the end.
QString cut(Measure &measure, const Place &place, const QString &text, double room, bool fromEnd)
{
    QString kept = text;
    while (!kept.isEmpty() && measure.width(place.font, place.size, kept) > room) {
        if (fromEnd) kept.remove(0, 1);
        else kept.chop(1);
    }
    return kept;
}

QStringList wrapped(Measure &measure, const Place &place, const QString &text, double room)
{
    QStringList lines;
    for (const QString &paragraph : text.split(u'\n')) {
        QString line;
        for (const QString &word : paragraph.split(u' ')) {
            const QString longer = line.isEmpty() ? word : line + u' ' + word;
            if (line.isEmpty() || measure.width(place.font, place.size, longer) <= room) {
                line = longer;
                continue;
            }
            lines.append(line);
            line = word;
        }
        // A word longer than the cell is broken between its letters.
        while (line.size() > 1 && measure.width(place.font, place.size, line) > room) {
            QString head = cut(measure, place, line, room, false);
            if (head.isEmpty()) head = line.left(1);
            lines.append(head);
            line.remove(0, head.size());
        }
        lines.append(line);
    }
    return lines;
}

QRectF lineBox(const Place &place, const QRectF &box, Look::Down down, double height)
{
    const double inset = place.pad / 2.0;
    if (down == Look::Down::Top)    return QRectF(box.left(), box.top() + inset, box.width(), height);
    if (down == Look::Down::Center) return QRectF(box.left(), box.center().y() - height / 2.0, box.width(), height);
    return QRectF(box.left(), box.bottom() - inset - height, box.width(), height);
}

void addWrapped(DocumentBuilder &builder, Measure &measure, const Place &place, const Shown &shown,
                const Look &look, const QRectF &inner)
{
    const QStringList lines = wrapped(measure, place, shown.text, inner.width());
    const double line = measure.lineHeight(place.font, place.size);
    const double total = line * lines.size();
    QRectF block = lineBox(place, inner, look.down, total);
    // Lines that would stand outside the cell are cut off, the first ones kept.
    if (block.top() < place.box.top()) block.moveTop(place.box.top());
    for (int n = 0; n < lines.size(); ++n) {
        const QRectF rect(block.left(), block.top() + n * line, block.width(), line);
        if (rect.center().y() > place.box.bottom()) break;
        addLine(builder, measure, place, lines[n], rect, alignOf(shown.across) | Qt::AlignTop);
    }
}

bool emptyAt(const Spreadsheet::Sheet &sheet, const Merges &merges, int row, int column)
{
    const Cell *cell = sheet.cell(row, column);
    return (!cell || cell->kind == Cell::Kind::Empty) && !merges.areaOf(row, column);
}

// How far the text of a cell may run over its empty neighbours on the page, left and right.
std::pair<double, double> overflowRoom(const Page &page, const Merges &merges, int j, int i, double need,
                                       Look::Across across)
{
    double left = 0.0, right = 0.0;
    const int row = page.rows[j];
    if (across != Look::Across::Left) {
        for (int k = i - 1; k >= 0 && left < need && emptyAt(*page.sheet, merges, row, page.columns[k]); --k)
            left = page.xs[i] - page.xs[k];
    }
    if (across != Look::Across::Right) {
        for (int k = i + 1; k < page.columns.size() && right < need
                         && emptyAt(*page.sheet, merges, row, page.columns[k]); ++k)
            right = page.xs[k + 1] - page.xs[i + 1];
    }
    return { left, right };
}

void addSingle(DocumentBuilder &builder, Measure &measure, Place place, Shown shown, const Look &look,
               const Page &page, const Merges &merges, int j, int i, bool merged)
{
    QRectF inner = place.box.adjusted(place.pad, 0.0, -place.pad, 0.0);
    const double indent = look.indent * 7.5 * page.scale;
    if (shown.across == Look::Across::Left) inner.setLeft(inner.left() + indent);
    else if (shown.across == Look::Across::Right) inner.setRight(inner.right() - indent);
    double width = measure.width(place.font, place.size, shown.text);

    if (shown.number && !shown.hashes && width > inner.width() && shown.general) {
        // General gives up decimals before the cell fills with #.
        const Cell *cell = page.sheet->cell(page.rows[j], page.columns[i]);
        for (int characters = int(shown.text.size()) - 1; characters >= 1 && width > inner.width(); --characters) {
            shown.text = NumberFormat::general(cell->number, characters);
            width = shown.text.isEmpty() ? 0.0 : measure.width(place.font, place.size, shown.text);
            if (shown.text.isEmpty()) { shown.hashes = true; break; }
        }
    }
    if (shown.number && (shown.hashes || width > inner.width())) {
        const double hash = measure.width(place.font, place.size, QStringLiteral("#"));
        shown.text = QString(qMax(1, int(inner.width() / qMax(0.1, hash))), u'#');
        width = 0.0;
    }
    if (look.shrink && width > inner.width() && width > 0.0) {
        place.size = qMax(1.0, place.size * inner.width() / width);
        width = inner.width();
    }
    if (look.across == Look::Across::Fill && width > 0.0) {
        const QString unit = shown.text;
        while (measure.width(place.font, place.size, shown.text + unit) <= inner.width()) shown.text += unit;
        width = measure.width(place.font, place.size, shown.text);
    }
    if (!shown.number && !merged && width > inner.width()) {
        const double need = width - inner.width();
        const auto [left, right] = overflowRoom(page, merges, j, i, shown.across == Look::Across::Center ? need / 2.0 : need,
                                                shown.across);
        if (shown.across == Look::Across::Center) {
            const double side = qMin(left, right);
            inner.adjust(-side, 0.0, side, 0.0);
        } else {
            inner.adjust(-left, 0.0, right, 0.0);
        }
    }
    if (width > inner.width())
        shown.text = cut(measure, place, shown.text, inner.width(), shown.across == Look::Across::Right);

    const double height = measure.lineHeight(place.font, place.size);
    addLine(builder, measure, place, shown.text, lineBox(place, inner, look.down, height),
            alignOf(shown.across) | Qt::AlignVCenter);
}

}

void addTexts(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges,
              Measure &measure, DocumentBuilder &builder)
{
    for (int j = 0; j < page.rows.size(); ++j)
        for (int i = 0; i < page.columns.size(); ++i) {
            const int row = page.rows[j], column = page.columns[i];
            const Cell *cell = page.sheet->cell(row, column);
            if (!cell || cell->kind == Cell::Kind::Empty) continue;
            const QRect *area = merges.areaOf(row, column);
            if (area && (area->top() != row || area->left() != column)) continue;

            // A merged area reaches as far over the page as its rows and columns stand there in a row.
            int lastRow = j, lastColumn = i;
            if (area) {
                while (lastRow + 1 < page.rows.size() && page.rows[lastRow + 1] == page.rows[lastRow] + 1
                       && page.rows[lastRow + 1] <= area->bottom()) ++lastRow;
                while (lastColumn + 1 < page.columns.size() && page.columns[lastColumn + 1] == page.columns[lastColumn] + 1
                       && page.columns[lastColumn + 1] <= area->right()) ++lastColumn;
            }
            const Look &look = cell->look >= 0 && cell->look < book.looks.size() ? book.looks[cell->look] : Look();
            const Shown shown = shownOf(*cell, look, book.date1904);
            if (shown.text.isEmpty() && !shown.hashes) continue;

            Place place;
            place.font  = book.fonts.value(look.font, book.fonts.first());
            place.size  = place.font.sizePt * page.scale;
            place.color = shown.color.isValid() ? shown.color : place.font.color;
            place.box   = QRectF(QPointF(page.xs[i], page.ys[j]), QPointF(page.xs[lastColumn + 1], page.ys[lastRow + 1]));
            place.pad   = 1.5 * page.scale;
            const bool wraps = look.wrap || look.across == Look::Across::Justify
                            || look.across == Look::Across::Distributed;
            if (wraps && !shown.number)
                addWrapped(builder, measure, place, shown, look, place.box.adjusted(place.pad, 0.0, -place.pad, 0.0));
            else
                addSingle(builder, measure, place, shown, look, page, merges, j, i, area != nullptr);
        }
}

namespace {

/// One of the three parts of a header or footer, with the look its text begins in.
struct BandPart {
    QString           text;
    Spreadsheet::Font font;
    bool              styled { false };
};

struct BandContext {
    const Page *page;
    QString     fileName;
};

void readFontCode(const QString &spec, Spreadsheet::Font &font, const Spreadsheet::Font &body)
{
    const qsizetype comma = spec.indexOf(u',');
    const QString family = spec.left(comma).trimmed();
    const QString style = comma < 0 ? QString() : spec.mid(comma + 1).toLower();
    font.family = family.isEmpty() || family == u"-" ? body.family : family;
    font.bold   = style.contains(QLatin1String("bold")) || style.contains(QLatin1String("fett"));
    font.italic = style.contains(QLatin1String("italic")) || style.contains(QLatin1String("kursiv"));
}

// Excel's header and footer codes: &L, &C and &R begin a part, &P, &N, &D, &T,
// &F and &A stand for page, pages, date, time, file and sheet, and the rest set the look.
QList<BandPart> partsOf(const QString &code, const BandContext &context, const Spreadsheet::Font &body)
{
    QList<BandPart> parts(3);
    int part = 1;
    Spreadsheet::Font font = body;
    const auto append = [&](const QString &text) {
        if (text.isEmpty()) return;
        if (!parts[part].styled) { parts[part].font = font; parts[part].styled = true; }
        parts[part].text += text;
    };
    for (qsizetype i = 0; i < code.size(); ++i) {
        const QChar c = code.at(i);
        if (c != u'&' || i + 1 >= code.size()) { append(QString(c)); continue; }
        const QChar n = code.at(++i);
        switch (n.toUpper().unicode()) {
        case 'L': part = 0; break;
        case 'C': part = 1; break;
        case 'R': part = 2; break;
        case 'P': {
            int number = context.page->number;
            if (i + 2 < code.size() && (code.at(i + 1) == u'+' || code.at(i + 1) == u'-') && code.at(i + 2).isDigit()) {
                const int sign = code.at(++i) == u'+' ? 1 : -1;
                int offset = 0;
                while (i + 1 < code.size() && code.at(i + 1).isDigit()) offset = offset * 10 + code.at(++i).digitValue();
                number += sign * offset;
            }
            append(QString::number(number));
            break;
        }
        case 'N': append(QString::number(context.page->total)); break;
        case 'D': {
            // As Excel prints it: the short date of the locale with the whole year.
            QString format = QLocale().dateFormat(QLocale::ShortFormat);
            if (!format.contains(QLatin1String("yyyy"))) format.replace(QLatin1String("yy"), QLatin1String("yyyy"));
            append(QLocale().toString(QDate::currentDate(), format));
            break;
        }
        case 'T': append(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat)); break;
        case 'F': append(context.fileName); break;
        case 'A': append(context.page->sheet->name); break;
        case 'B': font.bold = !font.bold; break;
        case 'I': font.italic = !font.italic; break;
        case 'U': case 'E': font.underline = !font.underline; break;
        case 'S': font.strikeOut = !font.strikeOut; break;
        case 'K': i += 6; break;
        case '&': append(QStringLiteral("&")); break;
        case '"': {
            qsizetype end = code.indexOf(u'"', i + 1);
            if (end < 0) end = code.size();
            readFontCode(code.mid(i + 1, end - i - 1), font, body);
            i = end;
            break;
        }
        default:
            if (n.isDigit()) {
                int size = n.digitValue();
                while (i + 1 < code.size() && code.at(i + 1).isDigit()) size = size * 10 + code.at(++i).digitValue();
                if (size > 0) font.sizePt = size;
            }
            break;
        }
    }
    return parts;
}

}

void addBands(const Spreadsheet::Workbook &book, const Page &page, const QString &fileName,
              Measure &measure, DocumentBuilder &builder)
{
    const Spreadsheet::PageSetup &setup = page.sheet->page;
    const Spreadsheet::Bands &bands = setup.bands;
    const bool first = bands.firstDiffers && page.number == (setup.firstPageNumber ? *setup.firstPageNumber : 1);
    const bool even  = bands.evenDiffers && page.number % 2 == 0;
    const QString header = first ? bands.firstHeader : even ? bands.evenHeader : bands.header;
    const QString footer = first ? bands.firstFooter : even ? bands.evenFooter : bands.footer;

    const BandContext context { &page, fileName };
    const double left = setup.marginsPt.left();
    const double width = page.paperPt.width() - left - setup.marginsPt.right();
    const Qt::Alignment aligns[3] = { Qt::AlignLeft, Qt::AlignHCenter, Qt::AlignRight };
    for (const bool top : { true, false }) {
        const QList<BandPart> parts = partsOf(top ? header : footer, context, book.fonts.first());
        for (int p = 0; p < 3; ++p) {
            if (parts[p].text.trimmed().isEmpty()) continue;
            Place place;
            place.font  = parts[p].font;
            place.size  = parts[p].font.sizePt;
            place.color = parts[p].font.color;
            const QStringList lines = parts[p].text.split(u'\n');
            const double line = measure.lineHeight(place.font, place.size);
            double y = top ? setup.headerPt : page.paperPt.height() - setup.footerPt - line * lines.size();
            for (const QString &text : lines) {
                addLine(builder, measure, place, text, QRectF(left, y, width, line), aligns[p] | Qt::AlignTop);
                y += line;
            }
        }
    }
}

}
