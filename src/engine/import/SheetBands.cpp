#include "engine/import/SheetPagesParts.hpp"

#include "engine/import/DocumentBuilder.hpp"

#include <QDate>
#include <QLocale>
#include <QTime>

namespace SheetPagesParts {

namespace {

/// One of the three parts of a header or footer.
struct BandPart {
    QString                 text;
    QList<FontedText::Span> spans;
};

// Wider than any page.
constexpr double Unbroken = 1.0e9;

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
    font.color = QColor();
    bool restyled = false;
    const auto append = [&](const QString &text) {
        if (text.isEmpty()) return;
        if (restyled || parts[part].spans.isEmpty()) parts[part].spans.append({ parts[part].text.size(), font });
        restyled = false;
        parts[part].text += text;
    };
    for (qsizetype i = 0; i < code.size(); ++i) {
        const QChar c = code.at(i);
        if (c != u'&' || i + 1 >= code.size()) { append(QString(c)); continue; }
        const QChar n = code.at(++i);
        const Spreadsheet::Font before = font;
        switch (n.toUpper().unicode()) {
        // Each part begins in the workbook's own font.
        case 'L': case 'C': case 'R':
            part = n.toUpper() == u'L' ? 0 : n.toUpper() == u'C' ? 1 : 2;
            font = body;
            font.color = QColor();
            break;
        case 'P': {
            int number = context.page->number;
            if (i + 2 < code.size() && (code.at(i + 1) == u'+' || code.at(i + 1) == u'-') && code.at(i + 2).isDigit()) {
                const int sign = code.at(++i) == u'+' ? 1 : -1;
                int offset = 0;
                while (i + 1 < code.size() && code.at(i + 1).isDigit()) offset = qMin(offset * 10 + code.at(++i).digitValue(), 100000);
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
        case 'K': font.color = QColor(u'#' + code.mid(i + 1, 6)); i += 6; break;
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
        restyled |= font != before;
    }
    return parts;
}

}

void addBands(const Spreadsheet::Workbook &book, const Page &page, const QString &fileName,
              Measure &measure, DocumentBuilder &builder)
{
    const Spreadsheet::PageSetup &setup = page.sheet->page;
    const Spreadsheet::Bands &bands = setup.bands;
    const bool first = bands.firstDiffers && page.firstOfSheet;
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
            const FontedText text(measure, parts[p].text, parts[p].spans, bands.scaleWithSheet ? page.scale : 1.0);
            const QList<FontedText::Range> lines = text.lines(Unbroken);
            double height = 0.0;
            for (const FontedText::Range &line : lines) height += text.lineHeight(line);
            FontedText::Spot spot;
            spot.top = top ? setup.headerPt : page.paperPt.height() - setup.footerPt - height;
            for (const FontedText::Range &line : lines) {
                const double free = width - text.width(line);
                spot.x = left + (p == 0 ? 0.0 : p == 1 ? free / 2.0 : free);
                spot.align = aligns[p];
                text.draw(builder, line, spot);
                spot.top += text.lineHeight(line);
            }
        }
    }
}

}
