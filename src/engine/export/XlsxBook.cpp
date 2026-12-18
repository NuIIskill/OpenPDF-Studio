#include "engine/export/XlsxBook.hpp"

#include "engine/export/DocxXml.hpp"
#include "engine/export/ZipWriter.hpp"

#include <QLocale>
#include <QPageSize>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace XlsxBook {

namespace {

constexpr auto kMain = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr auto kRelations = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr auto kHead = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
constexpr int MaxText = 32767;

QString esc(const QString &text) { return DocxXml::xmlEsc(text); }

QString argb(const QColor &color)
{
    return QStringLiteral("FF") + color.name(QColor::HexRgb).mid(1).toUpper();
}

QString decimal(double value)
{
    return QString::number(value, 'g', QLocale::FloatingPointShortest);
}

QString measure(double value) { return decimal(std::round(value * 100.0) / 100.0); }

QString columnName(int col)
{
    QString name;
    for (int n = col + 1; n > 0; n = (n - 1) / 26)
        name.prepend(QChar(u'A' + (n - 1) % 26));
    return name;
}

QString ref(int row, int col) { return columnName(col) + QString::number(row + 1); }

/// Entries written once each and referred to by their place.
struct Pool {
    QStringList        entries;
    QHash<QString, int> places;

    int add(const QString &entry)
    {
        const auto it = places.constFind(entry);
        if (it != places.cend()) return it.value();
        places.insert(entry, int(entries.size()));
        entries.append(entry);
        return int(entries.size()) - 1;
    }
};

/// The workbook's fonts, fills, borders, number formats and the cell formats made of them.
class Styles
{
public:
    Styles()
    {
        m_fonts.add(QStringLiteral("<font><sz val=\"11\"/><name val=\"Calibri\"/><family val=\"2\"/></font>"));
        m_fills.add(QStringLiteral("<fill><patternFill patternType=\"none\"/></fill>"));
        m_fills.add(QStringLiteral("<fill><patternFill patternType=\"gray125\"/></fill>"));
        m_borders.add(QStringLiteral("<border><left/><right/><top/><bottom/><diagonal/></border>"));
        m_xfs.add(QStringLiteral("<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"));
    }

    int xfOf(const Look &look)
    {
        const int format = formatOf(look.format);
        const int font   = fontOf(look);
        const int fill   = look.fill.isValid()
            ? m_fills.add(QStringLiteral("<fill><patternFill patternType=\"solid\"><fgColor rgb=\"%1\"/>"
                                         "<bgColor indexed=\"64\"/></patternFill></fill>").arg(argb(look.fill)))
            : 0;
        const int border = look.border.isValid() ? borderOf(look.border) : 0;
        const QString alignment = alignmentOf(look);

        QString xf = QStringLiteral("<xf numFmtId=\"%1\" fontId=\"%2\" fillId=\"%3\" borderId=\"%4\" xfId=\"0\"")
                         .arg(format).arg(font).arg(fill).arg(border);
        if (format) xf += QStringLiteral(" applyNumberFormat=\"1\"");
        if (font)   xf += QStringLiteral(" applyFont=\"1\"");
        if (fill)   xf += QStringLiteral(" applyFill=\"1\"");
        if (border) xf += QStringLiteral(" applyBorder=\"1\"");
        xf += alignment.isEmpty() ? QStringLiteral("/>")
                                  : QStringLiteral(" applyAlignment=\"1\">") + alignment + QStringLiteral("</xf>");
        return m_xfs.add(xf);
    }

    QByteArray xml() const
    {
        QString x = QLatin1String(kHead) + QStringLiteral("<styleSheet xmlns=\"%1\">").arg(QLatin1String(kMain));
        if (!m_formats.entries.isEmpty()) {
            x += QStringLiteral("<numFmts count=\"%1\">").arg(m_formats.entries.size());
            for (int i = 0; i < m_formats.entries.size(); ++i)
                x += QStringLiteral("<numFmt numFmtId=\"%1\" formatCode=\"%2\"/>")
                         .arg(FirstFormat + i).arg(esc(m_formats.entries[i]));
            x += QStringLiteral("</numFmts>");
        }
        x += listOf(QStringLiteral("fonts"), m_fonts) + listOf(QStringLiteral("fills"), m_fills)
           + listOf(QStringLiteral("borders"), m_borders)
           + QStringLiteral("<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/>"
                            "</cellStyleXfs>")
           + listOf(QStringLiteral("cellXfs"), m_xfs)
           + QStringLiteral("<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/>"
                            "</cellStyles></styleSheet>");
        return x.toUtf8();
    }

private:
    static constexpr int FirstFormat = 164;

    static QString listOf(const QString &tag, const Pool &pool)
    {
        return QStringLiteral("<%1 count=\"%2\">").arg(tag).arg(pool.entries.size())
             + pool.entries.join(QString()) + QStringLiteral("</%1>").arg(tag);
    }

    static QString alignmentOf(const Look &look)
    {
        QString a;
        if (look.align & Qt::AlignLeft)    a += QStringLiteral(" horizontal=\"left\"");
        if (look.align & Qt::AlignHCenter) a += QStringLiteral(" horizontal=\"center\"");
        if (look.align & Qt::AlignRight)   a += QStringLiteral(" horizontal=\"right\"");
        if (look.align & Qt::AlignTop)     a += QStringLiteral(" vertical=\"top\"");
        if (look.align & Qt::AlignVCenter) a += QStringLiteral(" vertical=\"center\"");
        if (look.wrap)                     a += QStringLiteral(" wrapText=\"1\"");
        return a.isEmpty() ? a : QStringLiteral("<alignment") + a + QStringLiteral("/>");
    }

    int formatOf(const QString &code)
    {
        static const QHash<QString, int> builtIn {
            { QStringLiteral("0"), 1 },      { QStringLiteral("0.00"), 2 },
            { QStringLiteral("#,##0"), 3 },  { QStringLiteral("#,##0.00"), 4 },
            { QStringLiteral("0%"), 9 },     { QStringLiteral("0.00%"), 10 },
        };
        if (code.isEmpty()) return 0;
        if (const int id = builtIn.value(code, 0)) return id;
        return FirstFormat + m_formats.add(code);
    }

    int fontOf(const Look &look)
    {
        const bool plain = look.family.isEmpty() && qFuzzyCompare(look.sizePt, 11.0)
                        && !look.bold && !look.italic && !look.color.isValid();
        if (plain) return 0;
        QString font = QStringLiteral("<font>");
        if (look.bold)   font += QStringLiteral("<b/>");
        if (look.italic) font += QStringLiteral("<i/>");
        font += QStringLiteral("<sz val=\"%1\"/>").arg(decimal(look.sizePt));
        if (look.color.isValid()) font += QStringLiteral("<color rgb=\"%1\"/>").arg(argb(look.color));
        font += QStringLiteral("<name val=\"%1\"/>")
                    .arg(esc(look.family.isEmpty() ? QStringLiteral("Calibri") : look.family));
        return m_fonts.add(font + QStringLiteral("</font>"));
    }

    int borderOf(const QColor &color)
    {
        const QString edge = QStringLiteral(" style=\"thin\"><color rgb=\"%1\"/>").arg(argb(color));
        return m_borders.add(QStringLiteral("<border><left%1</left><right%1</right><top%1</top>"
                                            "<bottom%1</bottom><diagonal/></border>").arg(edge));
    }

    Pool m_formats;
    Pool m_fonts;
    Pool m_fills;
    Pool m_borders;
    Pool m_xfs;
};

int paperCode(const QSizeF &paperPt)
{
    switch (QPageSize::id(paperPt, QPageSize::Point, QPageSize::FuzzyOrientationMatch)) {
    case QPageSize::Letter:    return 1;
    case QPageSize::Tabloid:   return 3;
    case QPageSize::Legal:     return 5;
    case QPageSize::Executive: return 7;
    case QPageSize::A3:        return 8;
    case QPageSize::A4:        return 9;
    case QPageSize::A5:        return 11;
    default:                   return 0;
    }
}

QString rowsXml(const Sheet &sheet, Styles &styles, Pool &strings, int *uses)
{
    QList<Cell> cells = sheet.cells;
    std::stable_sort(cells.begin(), cells.end(), [](const Cell &a, const Cell &b) {
        return a.row != b.row ? a.row < b.row : a.col < b.col;
    });
    QList<int> rows = sheet.rowPt.keys();
    for (const Cell &cell : cells) rows.append(cell.row);
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());

    QString x = QStringLiteral("<sheetData>");
    qsizetype next = 0;
    for (const int row : rows) {
        x += QStringLiteral("<row r=\"%1\"").arg(row + 1);
        if (sheet.rowPt.contains(row))
            x += QStringLiteral(" ht=\"%1\" customHeight=\"1\"").arg(measure(qBound(0.75, sheet.rowPt.value(row), 409.5)));
        x += u'>';
        int lastCol = -1;
        for (; next < cells.size() && cells[next].row == row; ++next) {
            const Cell &cell = cells[next];
            if (cell.col == lastCol) continue;
            lastCol = cell.col;
            const int style = styles.xfOf(cell.look);
            x += QStringLiteral("<c r=\"%1\"").arg(ref(row, cell.col));
            if (style) x += QStringLiteral(" s=\"%1\"").arg(style);
            if (cell.numeric)
                x += QStringLiteral("><v>%1</v></c>").arg(decimal(cell.number));
            else if (!cell.text.isEmpty()) {
                x += QStringLiteral(" t=\"s\"><v>%1</v></c>").arg(strings.add(cell.text.left(MaxText)));
                ++*uses;
            }
            else {
                x += QStringLiteral("/>");
            }
        }
        x += QStringLiteral("</row>");
    }
    return x + QStringLiteral("</sheetData>");
}

QByteArray sheetXml(const Sheet &sheet, bool selected, Styles &styles, Pool &strings, int *uses)
{
    int lastRow = 0, lastCol = 0;
    for (const Cell &cell : sheet.cells) {
        lastRow = qMax(lastRow, cell.row);
        lastCol = qMax(lastCol, cell.col);
    }
    for (const QRect &area : sheet.merged) {
        lastRow = qMax(lastRow, area.bottom());
        lastCol = qMax(lastCol, area.right());
    }
    QList<int> columns = sheet.columnPt.keys();
    std::sort(columns.begin(), columns.end());

    QString x = QLatin1String(kHead)
              + QStringLiteral("<worksheet xmlns=\"%1\" xmlns:r=\"%2\">")
                    .arg(QLatin1String(kMain), QLatin1String(kRelations));
    // Text running past its column counts as well, and every program measures it a little
    // differently. A sheet that fits anyway is not scaled.
    x += QStringLiteral("<sheetPr><pageSetUpPr fitToPage=\"1\"/></sheetPr>");
    x += QStringLiteral("<dimension ref=\"%1\"/>")
             .arg(sheet.cells.isEmpty() ? QStringLiteral("A1") : QStringLiteral("A1:") + ref(lastRow, lastCol));
    x += selected ? QStringLiteral("<sheetViews><sheetView tabSelected=\"1\" workbookViewId=\"0\"/></sheetViews>")
                  : QStringLiteral("<sheetViews><sheetView workbookViewId=\"0\"/></sheetViews>");
    x += QStringLiteral("<sheetFormatPr defaultRowHeight=\"15\"/>");
    if (!columns.isEmpty()) {
        x += QStringLiteral("<cols>");
        for (const int col : columns) {
            // Excel keeps a width in characters of its digit, 7 pixels in Calibri 11.
            const double px = qMax(1.0, std::round(sheet.columnPt.value(col) * 4.0 / 3.0));
            const double width = qMin(255.0, std::floor(px * 256.0 / 7.0) / 256.0);
            x += QStringLiteral("<col min=\"%1\" max=\"%1\" width=\"%2\" customWidth=\"1\"/>")
                     .arg(col + 1).arg(decimal(width));
        }
        x += QStringLiteral("</cols>");
    }
    x += rowsXml(sheet, styles, strings, uses);
    if (!sheet.merged.isEmpty()) {
        x += QStringLiteral("<mergeCells count=\"%1\">").arg(sheet.merged.size());
        for (const QRect &area : sheet.merged)
            x += QStringLiteral("<mergeCell ref=\"%1:%2\"/>")
                     .arg(ref(area.top(), area.left()), ref(area.bottom(), area.right()));
        x += QStringLiteral("</mergeCells>");
    }
    const auto inch = [](double pt) { return measure(qBound(0.2, pt / 72.0, 2.0)); };
    const QMarginsF &m = sheet.marginsPt;
    x += QStringLiteral("<pageMargins left=\"%1\" right=\"%2\" top=\"%3\" bottom=\"%4\" header=\"%5\" footer=\"%6\"/>")
             .arg(inch(m.left()), inch(m.right()), inch(m.top()), inch(m.bottom()),
                  measure(qBound(0.1, m.top() / 144.0, 0.3)), measure(qBound(0.1, m.bottom() / 144.0, 0.3)));
    x += QStringLiteral("<pageSetup");
    if (const int paper = paperCode(sheet.paperPt)) x += QStringLiteral(" paperSize=\"%1\"").arg(paper);
    x += sheet.paperPt.width() > sheet.paperPt.height() ? QStringLiteral(" orientation=\"landscape\"")
                                                        : QStringLiteral(" orientation=\"portrait\"");
    x += QStringLiteral(" fitToWidth=\"1\" fitToHeight=\"0\"/></worksheet>");
    return x.toUtf8();
}

QByteArray stringsXml(const Pool &strings, int uses)
{
    QString x = QLatin1String(kHead)
              + QStringLiteral("<sst xmlns=\"%1\" count=\"%2\" uniqueCount=\"%3\">")
                    .arg(QLatin1String(kMain)).arg(uses).arg(strings.entries.size());
    for (const QString &text : strings.entries) {
        const bool spaced = text.front().isSpace() || text.back().isSpace() || text.contains(u'\n')
                         || text.contains(u'\t');
        x += (spaced ? QStringLiteral("<si><t xml:space=\"preserve\">") : QStringLiteral("<si><t>"))
           + esc(text) + QStringLiteral("</t></si>");
    }
    return (x + QStringLiteral("</sst>")).toUtf8();
}

QByteArray workbookXml(const QList<Sheet> &sheets)
{
    QString x = QLatin1String(kHead)
              + QStringLiteral("<workbook xmlns=\"%1\" xmlns:r=\"%2\"><bookViews><workbookView/></bookViews><sheets>")
                    .arg(QLatin1String(kMain), QLatin1String(kRelations));
    for (int i = 0; i < sheets.size(); ++i)
        x += QStringLiteral("<sheet name=\"%1\" sheetId=\"%2\" r:id=\"rId%2\"/>").arg(esc(sheets[i].name)).arg(i + 1);
    return (x + QStringLiteral("</sheets></workbook>")).toUtf8();
}

QByteArray workbookRelations(int sheets)
{
    const QString kind = QStringLiteral("http://schemas.openxmlformats.org/officeDocument/2006/relationships/");
    QString x = QLatin1String(kHead)
              + QStringLiteral("<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
    for (int i = 1; i <= sheets; ++i)
        x += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"%2worksheet\" Target=\"worksheets/sheet%1.xml\"/>")
                 .arg(i).arg(kind);
    x += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"%2styles\" Target=\"styles.xml\"/>").arg(sheets + 1).arg(kind);
    x += QStringLiteral("<Relationship Id=\"rId%1\" Type=\"%2sharedStrings\" Target=\"sharedStrings.xml\"/>")
             .arg(sheets + 2).arg(kind);
    return (x + QStringLiteral("</Relationships>")).toUtf8();
}

QByteArray contentTypes(int sheets)
{
    const QString part = QStringLiteral("application/vnd.openxmlformats-officedocument.spreadsheetml.");
    QString x = QLatin1String(kHead)
              + QStringLiteral("<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                               "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                               "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                               "<Override PartName=\"/xl/workbook.xml\" ContentType=\"%1sheet.main+xml\"/>"
                               "<Override PartName=\"/xl/styles.xml\" ContentType=\"%1styles+xml\"/>"
                               "<Override PartName=\"/xl/sharedStrings.xml\" ContentType=\"%1sharedStrings+xml\"/>")
                    .arg(part);
    for (int i = 1; i <= sheets; ++i)
        x += QStringLiteral("<Override PartName=\"/xl/worksheets/sheet%1.xml\" ContentType=\"%2worksheet+xml\"/>")
                 .arg(i).arg(part);
    return (x + QStringLiteral("</Types>")).toUtf8();
}

}

bool write(const QString &path, const QList<Sheet> &sheets)
{
    if (sheets.isEmpty()) return false;
    Styles styles;
    Pool strings;
    ZipWriter zip;
    zip.add("_rels/.rels",
            QByteArray(kHead) +
            "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
            "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
            "officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>");
    zip.add("[Content_Types].xml", contentTypes(int(sheets.size())));
    zip.add("xl/workbook.xml", workbookXml(sheets));
    zip.add("xl/_rels/workbook.xml.rels", workbookRelations(int(sheets.size())));
    int uses = 0;
    for (int i = 0; i < sheets.size(); ++i)
        zip.add(QStringLiteral("xl/worksheets/sheet%1.xml").arg(i + 1).toUtf8(),
                sheetXml(sheets[i], i == 0, styles, strings, &uses));
    zip.add("xl/styles.xml", styles.xml());
    zip.add("xl/sharedStrings.xml", stringsXml(strings, uses));

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = zip.archive();
    return file.write(bytes) == bytes.size() && file.commit();
}

}
