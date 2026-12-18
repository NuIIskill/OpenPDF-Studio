#include "engine/import/XlsxReader.hpp"

#include "engine/import/SheetPagesParts.hpp"
#include "engine/import/XlsxStyles.hpp"
#include "engine/import/XmlRead.hpp"
#include "engine/import/ZipArchive.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFont>
#include <QLocale>
#include <QPageSize>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <cmath>
#include <optional>

using XmlRead::attribute;
using XmlRead::hasAttribute;
using Spreadsheet::Cell;
using Spreadsheet::Sheet;

namespace {

QString tr(const char *text) { return QCoreApplication::translate("DocumentImport", text); }

constexpr int MaxColumns = 16384;
constexpr int MaxRows    = 1048576;
constexpr int MaxCellText = 32767;

struct Relation {
    QString target;
    QString type;
};

QString partPath(const QString &from, const QString &target)
{
    if (target.startsWith(u'/')) return target.mid(1);
    const QStringList pieces = (from.left(from.lastIndexOf(u'/') + 1) + target).split(u'/');
    QStringList path;
    for (const QString &piece : pieces) {
        if (piece == u"..") { if (!path.isEmpty()) path.removeLast(); }
        else if (!piece.isEmpty() && piece != u".") path.append(piece);
    }
    return path.join(u'/');
}

QHash<QString, Relation> relationsOf(const ZipArchive &zip, const QString &part)
{
    const qsizetype slash = part.lastIndexOf(u'/');
    const QString rels = part.left(slash + 1) + QStringLiteral("_rels/") + part.mid(slash + 1)
                       + QStringLiteral(".rels");
    QHash<QString, Relation> out;
    if (!zip.contains(rels)) return out;
    QXmlStreamReader xml(zip.read(rels));
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != u"Relationship") continue;
        if (attribute(xml, u"TargetMode") == u"External") continue;
        out.insert(attribute(xml, u"Id").toString(),
                   { partPath(part, attribute(xml, u"Target").toString()), attribute(xml, u"Type").toString() });
    }
    return out;
}

bool cellRef(QStringView ref, int *row, int *column)
{
    qsizetype i = 0;
    int col = 0;
    if (i < ref.size() && ref[i] == u'$') ++i;
    while (i < ref.size() && ref[i].isLetter()) {
        col = col * 26 + (ref[i].toUpper().unicode() - u'A' + 1);
        if (col > MaxColumns) return false;
        ++i;
    }
    if (i < ref.size() && ref[i] == u'$') ++i;
    bool ok = false;
    const int number = ref.mid(i).toInt(&ok);
    if (col == 0 || !ok || number < 1 || number > MaxRows) return false;
    *row = number - 1;
    *column = col - 1;
    return true;
}

std::optional<QRect> rangeRef(QStringView ref)
{
    const qsizetype colon = ref.indexOf(u':');
    int r0 = 0, c0 = 0, r1 = 0, c1 = 0;
    if (!cellRef(colon < 0 ? ref : ref.left(colon), &r0, &c0)) return {};
    if (colon < 0) { r1 = r0; c1 = c0; }
    else if (!cellRef(ref.mid(colon + 1), &r1, &c1)) return {};
    return QRect(QPoint(qMin(c0, c1), qMin(r0, r1)), QPoint(qMax(c0, c1), qMax(r0, r1)));
}

// OOXML writes the characters XML cannot hold as _xHHHH_.
QString unescaped(const QString &text)
{
    if (!text.contains(QLatin1String("_x"))) return text;
    static const QRegularExpression code(QStringLiteral("_x([0-9A-Fa-f]{4})_"));
    QString out;
    qsizetype from = 0;
    for (const QRegularExpressionMatch &match : code.globalMatch(text)) {
        out += text.mid(from, match.capturedStart() - from);
        out += QChar(char16_t(match.captured(1).toUShort(nullptr, 16)));
        from = match.capturedEnd();
    }
    return out + text.mid(from);
}

/// A text as a cell holds it, with the stretches that have a font of their own.
struct RichText {
    QString text;
    QList<Spreadsheet::Run> runs;
};

/// What a text's own fonts are read with.
struct TextFonts {
    XlsxStyles::Theme theme;
    Spreadsheet::Font base;
};

QString plain(QXmlStreamReader &xml)
{
    return unescaped(xml.readElementText()).remove(u'\r');
}

// The text of a shared string or an inline one, its phonetic guides left out.
RichText richText(QXmlStreamReader &xml, const TextFonts &fonts)
{
    RichText rich;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"t") {
            rich.text += plain(xml);
        } else if (xml.name() == u"r") {
            Spreadsheet::Run run { rich.text.size(), {} };
            while (xml.readNextStartElement()) {
                if (xml.name() == u"t") rich.text += plain(xml);
                else if (xml.name() == u"rPr") run.font = XlsxStyles::font(xml, fonts.theme, fonts.base);
                else xml.skipCurrentElement();
            }
            if (run.start < rich.text.size()) rich.runs.append(run);
        } else {
            xml.skipCurrentElement();
        }
    }
    rich.text.truncate(MaxCellText);
    while (!rich.runs.isEmpty() && rich.runs.last().start >= rich.text.size()) rich.runs.removeLast();
    if (rich.runs.size() == 1 && !rich.runs.first().font) rich.runs.clear();
    return rich;
}

QList<RichText> sharedStrings(const QByteArray &data, const TextFonts &fonts)
{
    QList<RichText> out;
    QXmlStreamReader xml(data);
    if (!xml.readNextStartElement()) return out;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"si") out.append(richText(xml, fonts));
        else xml.skipCurrentElement();
    }
    return out;
}

/// What the cells of every sheet share.
struct SharedParts {
    TextFonts       fonts;
    QList<RichText> strings;
    bool            date1904 { false };
};

// The widest digit of the workbook's default font in whole pixels, which
// Excel counts column widths in.
int maxDigitWidth(const Spreadsheet::Font &font)
{
    const int pixels = qRound(font.sizePt * 96.0 / 72.0);
    const QString family = font.family.toLower();
    if (family == u"calibri" || family == u"carlito" || family.startsWith(QLatin1String("aptos")))
        return qMax(4, int(1038.0 / 2048.0 * pixels));
    SheetPagesParts::Measure measure { QFont() };
    double em = 0.0;
    for (char16_t digit = u'0'; digit <= u'9'; ++digit)
        em = qMax(em, measure.width(font, 1.0, QString(QChar(digit))));
    // Screen fonts round their digits to whole pixels.
    return qMax(4, int(std::floor(em * pixels + 0.4)));
}

double columnPt(double width, int digit)
{
    const double pixels = std::trunc((256.0 * width + std::trunc(128.0 / digit)) / 256.0 * digit);
    return qMax(0.0, pixels) * 0.75;
}

QSizeF paperOf(int code)
{
    static const QHash<int, QPageSize::PageSizeId> sizes {
        { 1, QPageSize::Letter },   { 2, QPageSize::Letter },    { 3, QPageSize::Tabloid },
        { 4, QPageSize::Ledger },   { 5, QPageSize::Legal },     { 6, QPageSize::Statement },
        { 7, QPageSize::Executive }, { 8, QPageSize::A3 },       { 9, QPageSize::A4 },
        { 10, QPageSize::A4 },      { 11, QPageSize::A5 },       { 12, QPageSize::JisB4 },
        { 13, QPageSize::JisB5 },   { 14, QPageSize::Folio },    { 17, QPageSize::Tabloid },
        { 18, QPageSize::Letter },  { 66, QPageSize::A2 },       { 70, QPageSize::A6 },
    };
    const QSizeF size = QPageSize::size(sizes.value(code, QPageSize::Letter), QPageSize::Point);
    return size;
}

QSizeF localePaper()
{
    return QLocale::system().measurementSystem() == QLocale::ImperialUSSystem
        ? QPageSize::size(QPageSize::Letter, QPageSize::Point)
        : QPageSize::size(QPageSize::A4, QPageSize::Point);
}

void readPageSetup(QXmlStreamReader &xml, Spreadsheet::PageSetup &page)
{
    const QStringView width = attribute(xml, u"paperWidth"), height = attribute(xml, u"paperHeight");
    if (!width.isEmpty() && !height.isEmpty())
        page.paperPt = QSizeF(XmlRead::odfLengthToPt(width), XmlRead::odfLengthToPt(height));
    else
        page.paperPt = paperOf(hasAttribute(xml, u"paperSize") ? attribute(xml, u"paperSize").toInt() : 1);
    page.landscape = attribute(xml, u"orientation") == u"landscape";
    if (hasAttribute(xml, u"scale")) page.scale = qBound(10, attribute(xml, u"scale").toInt(), 400);
    if (hasAttribute(xml, u"fitToWidth"))  page.fitWidth  = attribute(xml, u"fitToWidth").toInt();
    if (hasAttribute(xml, u"fitToHeight")) page.fitHeight = attribute(xml, u"fitToHeight").toInt();
    page.overThenDown = attribute(xml, u"pageOrder") == u"overThenDown";
    if (XmlRead::onOff(attribute(xml, u"useFirstPageNumber")) && hasAttribute(xml, u"useFirstPageNumber"))
        page.firstPageNumber = attribute(xml, u"firstPageNumber").toInt();
    xml.skipCurrentElement();
}

void readMargins(QXmlStreamReader &xml, Spreadsheet::PageSetup &page)
{
    const auto inches = [&](QStringView name, double fallback) {
        return hasAttribute(xml, name) ? attribute(xml, name).toDouble() * 72.0 : fallback;
    };
    page.marginsPt = QMarginsF(inches(u"left", page.marginsPt.left()), inches(u"top", page.marginsPt.top()),
                               inches(u"right", page.marginsPt.right()),
                               inches(u"bottom", page.marginsPt.bottom()));
    page.headerPt = inches(u"header", page.headerPt);
    page.footerPt = inches(u"footer", page.footerPt);
    xml.skipCurrentElement();
}

void readBands(QXmlStreamReader &xml, Spreadsheet::Bands &bands)
{
    bands.firstDiffers = XmlRead::onOff(attribute(xml, u"differentFirst")) && hasAttribute(xml, u"differentFirst");
    bands.evenDiffers  = XmlRead::onOff(attribute(xml, u"differentOddEven")) && hasAttribute(xml, u"differentOddEven");
    bands.scaleWithSheet = !hasAttribute(xml, u"scaleWithDoc") || XmlRead::onOff(attribute(xml, u"scaleWithDoc"));
    while (xml.readNextStartElement()) {
        const QString name = xml.name().toString();
        const QString text = xml.readElementText();
        if (name == u"oddHeader")        bands.header      = text;
        else if (name == u"oddFooter")   bands.footer      = text;
        else if (name == u"evenHeader")  bands.evenHeader  = text;
        else if (name == u"evenFooter")  bands.evenFooter  = text;
        else if (name == u"firstHeader") bands.firstHeader = text;
        else if (name == u"firstFooter") bands.firstFooter = text;
    }
}

double serialOf(const QDateTime &moment, bool date1904)
{
    const QDate epoch = date1904 ? QDate(1904, 1, 1) : QDate(1899, 12, 30);
    double days = double(epoch.daysTo(moment.date()));
    if (!date1904 && days < 61.0) days -= 1.0;
    return days + moment.time().msecsSinceStartOfDay() / 86400000.0;
}

Cell readCell(QXmlStreamReader &xml, const SharedParts &shared)
{
    Cell cell;
    cell.look = qMax(0, attribute(xml, u"s").toInt());
    const QString type = attribute(xml, u"t").toString();
    QString value;
    RichText inlineText;
    bool hasValue = false, hasInline = false;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"v") { value = xml.readElementText(); hasValue = true; }
        else if (xml.name() == u"is") { inlineText = richText(xml, shared.fonts); hasInline = true; }
        else xml.skipCurrentElement();
    }
    if (type == u"inlineStr") {
        if (hasInline) { cell.kind = Cell::Kind::Text; cell.text = inlineText.text; cell.runs = inlineText.runs; }
    } else if (!hasValue) {
        return cell;
    } else if (type == u"s") {
        cell.kind = Cell::Kind::Text;
        const RichText text = shared.strings.value(value.toInt());
        cell.text = text.text;
        cell.runs = text.runs;
    } else if (type == u"str") {
        cell.kind = Cell::Kind::Text;
        cell.text = unescaped(value).remove(u'\r').left(MaxCellText);
    } else if (type == u"b") {
        cell.kind = Cell::Kind::Boolean;
        cell.number = value.trimmed() == u"1" ? 1.0 : 0.0;
    } else if (type == u"e") {
        cell.kind = Cell::Kind::Error;
        cell.text = value;
    } else if (type == u"d") {
        const QDateTime moment = QDateTime::fromString(value, Qt::ISODate);
        if (moment.isValid()) { cell.kind = Cell::Kind::Number; cell.number = serialOf(moment, shared.date1904); }
    } else {
        bool ok = false;
        cell.number = value.toDouble(&ok);
        cell.kind = ok ? Cell::Kind::Number : Cell::Kind::Text;
        if (!ok) cell.text = value;
    }
    return cell;
}

void readRows(QXmlStreamReader &xml, const SharedParts &shared, Sheet &sheet)
{
    int nextRow = 0;
    while (xml.readNextStartElement()) {
        if (xml.name() != u"row") { xml.skipCurrentElement(); continue; }
        const int row = hasAttribute(xml, u"r") ? attribute(xml, u"r").toInt() - 1 : nextRow;
        nextRow = row + 1;
        if (row < 0 || row >= MaxRows) { xml.skipCurrentElement(); continue; }
        if (sheet.rowsHiddenUnlessListed) sheet.listedRows.insert(row);
        if (hasAttribute(xml, u"ht")) sheet.rowHeightsPt.insert(row, attribute(xml, u"ht").toDouble());
        // Excel marks the rows it has laid out itself and leaves out their height only where it is the usual one.
        else if (hasAttribute(xml, u"dyDescent")) sheet.rowHeightsPt.insert(row, sheet.defaultRowPt);
        if (XmlRead::onOff(attribute(xml, u"hidden")) && hasAttribute(xml, u"hidden")) sheet.hiddenRows.insert(row);
        if (hasAttribute(xml, u"customFormat") && XmlRead::onOff(attribute(xml, u"customFormat")))
            sheet.rowLooks.insert(row, attribute(xml, u"s").toInt());
        int nextColumn = 0;
        while (xml.readNextStartElement()) {
            if (xml.name() != u"c") { xml.skipCurrentElement(); continue; }
            int r = row, column = nextColumn;
            if (hasAttribute(xml, u"r") && !cellRef(attribute(xml, u"r"), &r, &column)) column = nextColumn;
            nextColumn = column + 1;
            const Cell cell = readCell(xml, shared);
            if (cell.kind == Cell::Kind::Empty && cell.look == 0) continue;
            sheet.rows[row].insert(column, cell);
        }
    }
}

struct SheetSizes {
    double baseWidth { 8.0 };
    std::optional<double> defaultWidth;
};

void readColumns(QXmlStreamReader &xml, int digit, Sheet &sheet)
{
    while (xml.readNextStartElement()) {
        if (xml.name() == u"col") {
            const int first = qMax(1, attribute(xml, u"min").toInt());
            const int last  = qMin(MaxColumns, attribute(xml, u"max").toInt());
            const bool hidden = XmlRead::onOff(attribute(xml, u"hidden")) && hasAttribute(xml, u"hidden");
            const bool sized  = hasAttribute(xml, u"width");
            const double width = columnPt(attribute(xml, u"width").toDouble(), digit);
            const int look = attribute(xml, u"style").toInt();
            for (int column = first; column <= last; ++column) {
                if (look > 0) sheet.columnLooks.insert(column - 1, look);
                if (hidden) sheet.hiddenColumns.insert(column - 1);
                else if (sized) sheet.columnWidthsPt.insert(column - 1, width);
            }
        }
        xml.skipCurrentElement();
    }
}

void readBreaks(QXmlStreamReader &xml, QSet<int> &breaks)
{
    while (xml.readNextStartElement()) {
        if (xml.name() == u"brk" && hasAttribute(xml, u"id")) breaks.insert(attribute(xml, u"id").toInt());
        xml.skipCurrentElement();
    }
}

void readSheetPart(QXmlStreamReader &xml, const SharedParts &shared, int digit, Sheet &sheet, SheetSizes &sizes)
{
    const QStringView name = xml.name();
    if (name == u"sheetPr") {
        while (xml.readNextStartElement()) {
            if (xml.name() == u"pageSetUpPr")
                sheet.page.fitToPage = XmlRead::onOff(attribute(xml, u"fitToPage"))
                                    && hasAttribute(xml, u"fitToPage");
            xml.skipCurrentElement();
        }
    } else if (name == u"sheetFormatPr") {
        if (hasAttribute(xml, u"defaultRowHeight")) sheet.defaultRowPt = attribute(xml, u"defaultRowHeight").toDouble();
        if (hasAttribute(xml, u"baseColWidth")) sizes.baseWidth = attribute(xml, u"baseColWidth").toDouble();
        if (hasAttribute(xml, u"defaultColWidth")) sizes.defaultWidth = attribute(xml, u"defaultColWidth").toDouble();
        sheet.rowsHiddenUnlessListed = XmlRead::onOff(attribute(xml, u"zeroHeight")) && hasAttribute(xml, u"zeroHeight");
        sheet.rowsFitText = !(XmlRead::onOff(attribute(xml, u"customHeight")) && hasAttribute(xml, u"customHeight"));
        xml.skipCurrentElement();
    } else if (name == u"cols") {
        readColumns(xml, digit, sheet);
    } else if (name == u"sheetData") {
        readRows(xml, shared, sheet);
    } else if (name == u"mergeCells") {
        while (xml.readNextStartElement()) {
            if (const std::optional<QRect> area = rangeRef(attribute(xml, u"ref")); area && xml.name() == u"mergeCell")
                sheet.merged.append(*area);
            xml.skipCurrentElement();
        }
    } else if (name == u"printOptions") {
        sheet.page.gridLines    = XmlRead::onOff(attribute(xml, u"gridLines")) && hasAttribute(xml, u"gridLines");
        sheet.page.centerAcross = XmlRead::onOff(attribute(xml, u"horizontalCentered")) && hasAttribute(xml, u"horizontalCentered");
        sheet.page.centerDown   = XmlRead::onOff(attribute(xml, u"verticalCentered")) && hasAttribute(xml, u"verticalCentered");
        xml.skipCurrentElement();
    } else if (name == u"pageMargins") {
        readMargins(xml, sheet.page);
    } else if (name == u"pageSetup") {
        readPageSetup(xml, sheet.page);
    } else if (name == u"headerFooter") {
        readBands(xml, sheet.page.bands);
    } else if (name == u"drawing") {
        sheet.hasDrawings = true;
        xml.skipCurrentElement();
    } else if (name == u"rowBreaks") {
        readBreaks(xml, sheet.rowBreaks);
    } else if (name == u"colBreaks") {
        readBreaks(xml, sheet.columnBreaks);
    } else {
        xml.skipCurrentElement();
    }
}

void readSheet(const QByteArray &data, const SharedParts &shared, const Spreadsheet::Workbook &book,
               Sheet &sheet)
{
    const int digit = maxDigitWidth(book.fonts.first());
    SheetSizes sizes;
    sheet.defaultRowPt = book.fonts.first().sizePt * 15.0 / 11.0;
    QXmlStreamReader xml(data);
    if (xml.readNextStartElement())
        while (xml.readNextStartElement()) readSheetPart(xml, shared, digit, sheet, sizes);
    if (sizes.defaultWidth) {
        sheet.defaultColumnPt = columnPt(*sizes.defaultWidth, digit);
    } else {
        const double pixels = std::ceil((sizes.baseWidth * digit + 5.0) / 8.0) * 8.0;
        sheet.defaultColumnPt = pixels * 0.75;
    }
}

// The ranges of a defined name, without the sheet they are on: "'Sheet 1'!$A$1:$C$9,'Sheet 1'!$E:$E".
QStringList rangesOf(const QString &text)
{
    QStringList out;
    QString current;
    bool quoted = false;
    for (const QChar c : text) {
        if (c == u'\'') quoted = !quoted;
        if (c == u',' && !quoted) { out.append(current); current.clear(); continue; }
        current += c;
    }
    out.append(current);
    for (QString &range : out) range = range.mid(range.lastIndexOf(u'!') + 1).remove(u'$').trimmed();
    return out;
}

std::optional<std::pair<int, int>> lineRange(const QString &range, bool rows)
{
    const QStringList ends = range.split(u':');
    if (ends.size() != 2) return {};
    if (rows) {
        bool a = false, b = false;
        const int first = ends[0].toInt(&a), last = ends[1].toInt(&b);
        if (!a || !b || first < 1) return {};
        return std::pair { first - 1, last - 1 };
    }
    int r = 0, first = 0, last = 0;
    if (!cellRef(QString(ends[0] + u'1'), &r, &first) || !cellRef(QString(ends[1] + u'1'), &r, &last)) return {};
    return std::pair { first, last };
}

void applyName(const QString &name, const QString &text, Sheet &sheet)
{
    if (name.compare(QLatin1String("_xlnm.Print_Area"), Qt::CaseInsensitive) == 0) {
        if (const std::optional<QRect> area = rangeRef(rangesOf(text).value(0))) sheet.printArea = area;
    } else if (name.compare(QLatin1String("_xlnm.Print_Titles"), Qt::CaseInsensitive) == 0) {
        for (const QString &range : rangesOf(text)) {
            const bool rows = !range.isEmpty() && range.front().isDigit();
            if (const auto lines = lineRange(range, rows)) (rows ? sheet.titleRows : sheet.titleColumns) = lines;
        }
    }
}

struct SheetEntry {
    QString name;
    QString part;
    bool    hidden { false };
};

struct DefinedName {
    QString name;
    int     sheet { -1 };
    QString text;
};

void readWorkbookPart(const QByteArray &data, const QHash<QString, Relation> &rels,
                      Spreadsheet::Workbook *book, QList<SheetEntry> &sheets, QList<DefinedName> &names)
{
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) continue;
        if (xml.name() == u"workbookPr") {
            book->date1904 = XmlRead::onOff(attribute(xml, u"date1904")) && hasAttribute(xml, u"date1904");
        } else if (xml.name() == u"sheet") {
            const QStringView state = attribute(xml, u"state");
            sheets.append({ attribute(xml, u"name").toString(),
                            rels.value(attribute(xml, u"id").toString()).target,
                            state == u"hidden" || state == u"veryHidden" });
        } else if (xml.name() == u"definedName") {
            DefinedName name;
            name.name  = attribute(xml, u"name").toString();
            name.sheet = hasAttribute(xml, u"localSheetId") ? attribute(xml, u"localSheetId").toInt() : -1;
            name.text  = xml.readElementText();
            names.append(name);
        }
    }
}

QString workbookPartOf(const ZipArchive &zip)
{
    if (zip.contains(QStringLiteral("_rels/.rels"))) {
        QXmlStreamReader xml(zip.read(QStringLiteral("_rels/.rels")));
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == u"Relationship"
                    && attribute(xml, u"Type").endsWith(u"/officeDocument"))
                return partPath(QString(), attribute(xml, u"Target").toString());
        }
    }
    return QStringLiteral("xl/workbook.xml");
}

}

bool XlsxReader::read(const ZipArchive &zip, Spreadsheet::Workbook *book, QString *error)
{
    const QString workbookPart = workbookPartOf(zip);
    if (!zip.contains(workbookPart)) {
        if (error) *error = tr("The file is not an Excel workbook.");
        return false;
    }
    const QHash<QString, Relation> rels = relationsOf(zip, workbookPart);
    QString stylesPart, stringsPart, themePart;
    for (const Relation &rel : rels) {
        if (rel.type.endsWith(u"/styles")) stylesPart = rel.target;
        else if (rel.type.endsWith(u"/sharedStrings")) stringsPart = rel.target;
        else if (rel.type.endsWith(u"/theme")) themePart = rel.target;
    }
    const QByteArray styles = stylesPart.isEmpty() ? QByteArray() : zip.read(stylesPart);
    const XlsxStyles::Theme theme = XlsxStyles::theme(themePart.isEmpty() ? QByteArray() : zip.read(themePart), styles);
    XlsxStyles::read(styles, theme, book);
    SharedParts shared;
    shared.fonts = { theme, book->fonts.first() };
    if (!stringsPart.isEmpty()) shared.strings = sharedStrings(zip.read(stringsPart), shared.fonts);

    QList<SheetEntry> entries;
    QList<DefinedName> names;
    readWorkbookPart(zip.read(workbookPart), rels, book, entries, names);
    shared.date1904 = book->date1904;
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (entries[i].hidden || !zip.contains(entries[i].part)) continue;
        Sheet sheet;
        sheet.name = entries[i].name;
        sheet.page.paperPt = localePaper();
        readSheet(zip.read(entries[i].part), shared, *book, sheet);
        for (const DefinedName &name : std::as_const(names))
            if (name.sheet == i) applyName(name.name, name.text, sheet);
        book->sheets.append(std::move(sheet));
    }
    if (book->sheets.isEmpty()) {
        if (error) *error = tr("The workbook has no sheet that can be shown.");
        return false;
    }
    return true;
}
