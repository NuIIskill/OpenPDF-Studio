#include "engine/import/XlsxStyles.hpp"

#include "engine/import/NumberFormat.hpp"
#include "engine/import/XmlRead.hpp"

#include <QHash>
#include <QXmlStreamReader>

using XmlRead::attribute;
using XmlRead::hasAttribute;
using Spreadsheet::Edge;
using Spreadsheet::Font;
using Spreadsheet::Look;

namespace {

// The 64 colours of the legacy palette, which "indexed" counts into.
constexpr QRgb LegacyPalette[64] = {
    0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF,
    0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF,
    0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080, 0xC0C0C0, 0x808080,
    0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF,
    0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x800080, 0x800000, 0x008080, 0x0000FF,
    0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99,
    0x3366FF, 0x33CCCC, 0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696,
    0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333,
};

// The Office theme, for a workbook that carries none.
QList<QColor> officeTheme()
{
    constexpr QRgb colors[12] = {
        0xFFFFFF, 0x000000, 0xE7E6E6, 0x44546A, 0x4472C4, 0xED7D31,
        0xA5A5A5, 0xFFC000, 0x5B9BD5, 0x70AD47, 0x0563C1, 0x954F72,
    };
    QList<QColor> theme;
    for (QRgb rgb : colors) theme.append(QColor(rgb));
    return theme;
}

struct Palette {
    QList<QColor> theme;
    QList<QColor> indexed;
};

QColor withTint(const QColor &color, double tint)
{
    if (!color.isValid() || tint == 0.0) return color;
    float hue = 0, saturation = 0, lightness = 0;
    color.getHslF(&hue, &saturation, &lightness);
    lightness = tint < 0.0 ? lightness * float(1.0 + tint)
                           : lightness * float(1.0 - tint) + float(tint);
    return QColor::fromHslF(hue, saturation, qBound(0.0f, lightness, 1.0f));
}

// An invalid colour is Excel's "automatic" one.
QColor colorOf(const QXmlStreamReader &xml, const Palette &palette)
{
    QColor color;
    const QStringView rgb = attribute(xml, u"rgb");
    if (!rgb.isEmpty()) {
        color = XmlRead::hexColor(rgb.size() == 8 ? rgb.mid(2) : rgb);
    } else if (hasAttribute(xml, u"theme")) {
        color = palette.theme.value(attribute(xml, u"theme").toInt());
    } else if (hasAttribute(xml, u"indexed")) {
        const int index = attribute(xml, u"indexed").toInt();
        if (index >= 0 && index < palette.indexed.size()) color = palette.indexed[index];
        else if (index == 65) color = Qt::white;
    }
    return withTint(color, attribute(xml, u"tint").toDouble());
}

QString typeface(QXmlStreamReader &xml)
{
    QString face;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"latin") face = attribute(xml, u"typeface").toString();
        xml.skipCurrentElement();
    }
    return face;
}

void readThemeColors(QXmlStreamReader &xml, QList<QColor> &colors)
{
    // dk1, lt1, dk2, lt2 in the file; a cell counts them as lt1, dk1, lt2, dk2.
    QList<QColor> inFile;
    while (xml.readNextStartElement()) {
        QColor color;
        while (xml.readNextStartElement()) {
            if (xml.name() == u"srgbClr")
                color = XmlRead::hexColor(attribute(xml, u"val"));
            else if (xml.name() == u"sysClr")
                color = XmlRead::hexColor(attribute(xml, u"lastClr"));
            xml.skipCurrentElement();
        }
        inFile.append(color);
    }
    if (inFile.size() < 4) return;
    std::swap(inFile[0], inFile[1]);
    std::swap(inFile[2], inFile[3]);
    for (qsizetype i = 0; i < inFile.size() && i < colors.size(); ++i)
        if (inFile[i].isValid()) colors[i] = inFile[i];
}

QList<QColor> indexedColors(const QByteArray &stylesXml)
{
    QList<QColor> colors;
    for (QRgb rgb : LegacyPalette) colors.append(QColor(rgb));
    colors.append(QColor(Qt::black));   // 64, the system's text colour

    QXmlStreamReader xml(stylesXml);
    QList<QColor> own;
    bool inside = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == u"indexedColors") inside = true;
        else if (xml.isEndElement() && xml.name() == u"indexedColors") break;
        else if (inside && xml.isStartElement() && xml.name() == u"rgbColor") {
            const QStringView rgb = attribute(xml, u"rgb");
            own.append(XmlRead::hexColor(rgb.size() == 8 ? rgb.mid(2) : rgb));
        }
    }
    for (qsizetype i = 0; i < own.size() && i < colors.size(); ++i) colors[i] = own[i];
    return colors;
}

Font readFont(QXmlStreamReader &xml, const Palette &palette, const XlsxStyles::Theme &theme)
{
    Font font;
    QString scheme;
    bool named = false;
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        const QStringView value = attribute(xml, u"val");
        if (name == u"b")           font.bold = XmlRead::onOff(value);
        else if (name == u"i")      font.italic = XmlRead::onOff(value);
        else if (name == u"strike") font.strikeOut = XmlRead::onOff(value);
        else if (name == u"u")      font.underline = value != u"none";
        else if (name == u"sz" && value.toDouble() > 0.0) font.sizePt = value.toDouble();
        else if (name == u"color")  font.color = colorOf(xml, palette);
        else if (name == u"name" || name == u"rFont") {
            font.family = value.toString();
            named = !font.family.isEmpty();
        } else if (name == u"scheme") scheme = value.toString();
        xml.skipCurrentElement();
    }
    if (!named && scheme == u"major") font.family = theme.majorFont;
    else if (!named) font.family = theme.minorFont;
    return font;
}

// How much of the pattern's colour shows, for the patterns that are not plain.
double patternShare(QStringView pattern)
{
    if (pattern == u"gray0625") return 0.0625;
    if (pattern == u"gray125")  return 0.125;
    if (pattern == u"lightGray") return 0.25;
    if (pattern == u"mediumGray") return 0.5;
    if (pattern == u"darkGray") return 0.75;
    return pattern.startsWith(u"dark") ? 0.5 : 0.25;
}

QColor mixed(const QColor &over, const QColor &under, double share)
{
    const QColor base = under.isValid() ? under : QColor(Qt::white);
    const QColor top  = over.isValid() ? over : QColor(Qt::black);
    return QColor::fromRgbF(top.redF() * share + base.redF() * (1.0 - share),
                            top.greenF() * share + base.greenF() * (1.0 - share),
                            top.blueF() * share + base.blueF() * (1.0 - share));
}

QColor readFill(QXmlStreamReader &xml, const Palette &palette)
{
    QColor fill;
    while (xml.readNextStartElement()) {
        if (xml.name() == u"patternFill") {
            const QString pattern = attribute(xml, u"patternType").toString();
            QColor front, back;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"fgColor") front = colorOf(xml, palette);
                else if (xml.name() == u"bgColor") back = colorOf(xml, palette);
                xml.skipCurrentElement();
            }
            if (pattern == u"solid") fill = front.isValid() ? front : back;
            else if (!pattern.isEmpty() && pattern != u"none")
                fill = mixed(front, back, patternShare(pattern));
        } else if (xml.name() == u"gradientFill") {
            // A gradient is shown as the mean of its stops.
            double red = 0, green = 0, blue = 0;
            int stops = 0;
            while (xml.readNextStartElement()) {
                while (xml.readNextStartElement()) {
                    const QColor stop = colorOf(xml, palette);
                    if (stop.isValid()) {
                        red += stop.redF(); green += stop.greenF(); blue += stop.blueF();
                        ++stops;
                    }
                    xml.skipCurrentElement();
                }
            }
            if (stops > 0) fill = QColor::fromRgbF(red / stops, green / stops, blue / stops);
        } else {
            xml.skipCurrentElement();
        }
    }
    return fill;
}

Edge edgeOf(QXmlStreamReader &xml, const Palette &palette)
{
    Edge edge;
    const QStringView style = attribute(xml, u"style");
    if (style.isEmpty() || style == u"none") {
        xml.skipCurrentElement();
        return edge;
    }
    edge.widthPt = style == u"hair" ? 0.4
                 : style == u"thick" || style == u"double" ? 2.25
                 : style.startsWith(u"medium") || style == u"slantDashDot" ? 1.5 : 0.75;
    edge.doubled = style == u"double";
    while (xml.readNextStartElement()) {
        if (xml.name() == u"color") edge.color = colorOf(xml, palette);
        xml.skipCurrentElement();
    }
    return edge;
}

struct Borders { Edge left, right, top, bottom; };

Borders readBorder(QXmlStreamReader &xml, const Palette &palette)
{
    Borders borders;
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        if (name == u"left" || name == u"start")     borders.left   = edgeOf(xml, palette);
        else if (name == u"right" || name == u"end") borders.right  = edgeOf(xml, palette);
        else if (name == u"top")                     borders.top    = edgeOf(xml, palette);
        else if (name == u"bottom")                  borders.bottom = edgeOf(xml, palette);
        else xml.skipCurrentElement();
    }
    return borders;
}

Look::Across acrossOf(QStringView value)
{
    if (value == u"left")             return Look::Across::Left;
    if (value == u"center")           return Look::Across::Center;
    if (value == u"right")            return Look::Across::Right;
    if (value == u"fill")             return Look::Across::Fill;
    if (value == u"justify")          return Look::Across::Justify;
    if (value == u"centerContinuous") return Look::Across::CenterAcross;
    if (value == u"distributed")      return Look::Across::Distributed;
    return Look::Across::General;
}

struct Parts {
    QHash<int, QString> numberFormats;
    QList<QColor>       fills;
    QList<Borders>      borders;
};

Look readLook(QXmlStreamReader &xml, const Parts &parts)
{
    Look look;
    look.font = attribute(xml, u"fontId").toInt();
    look.fill = parts.fills.value(attribute(xml, u"fillId").toInt());
    const Borders borders = parts.borders.value(attribute(xml, u"borderId").toInt());
    look.left   = borders.left;
    look.right  = borders.right;
    look.top    = borders.top;
    look.bottom = borders.bottom;
    const int format = attribute(xml, u"numFmtId").toInt();
    look.numberFormat = parts.numberFormats.contains(format) ? parts.numberFormats.value(format)
                                                             : NumberFormat::builtIn(format);
    while (xml.readNextStartElement()) {
        if (xml.name() == u"alignment") {
            look.across = acrossOf(attribute(xml, u"horizontal"));
            const QStringView down = attribute(xml, u"vertical");
            look.down   = down == u"top" ? Look::Down::Top
                        : down == u"center" ? Look::Down::Center : Look::Down::Bottom;
            look.wrap   = XmlRead::onOff(attribute(xml, u"wrapText")) && hasAttribute(xml, u"wrapText");
            look.shrink = XmlRead::onOff(attribute(xml, u"shrinkToFit")) && hasAttribute(xml, u"shrinkToFit");
            look.indent = qMax(0, attribute(xml, u"indent").toInt());
        }
        xml.skipCurrentElement();
    }
    return look;
}

}

XlsxStyles::Theme XlsxStyles::theme(const QByteArray &themeXml)
{
    Theme theme;
    theme.colors = officeTheme();
    QXmlStreamReader xml(themeXml);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) continue;
        if (xml.name() == u"clrScheme")      readThemeColors(xml, theme.colors);
        else if (xml.name() == u"majorFont") theme.majorFont = typeface(xml);
        else if (xml.name() == u"minorFont") theme.minorFont = typeface(xml);
    }
    if (theme.majorFont.isEmpty()) theme.majorFont = QStringLiteral("Calibri Light");
    if (theme.minorFont.isEmpty()) theme.minorFont = QStringLiteral("Calibri");
    return theme;
}

void XlsxStyles::read(const QByteArray &stylesXml, const Theme &theme, Spreadsheet::Workbook *book)
{
    const Palette palette { theme.colors, indexedColors(stylesXml) };
    Parts parts;
    QXmlStreamReader xml(stylesXml);
    if (xml.readNextStartElement()) {
        while (xml.readNextStartElement()) {
            const QStringView part = xml.name();
            if (part == u"numFmts") {
                while (xml.readNextStartElement()) {
                    parts.numberFormats.insert(attribute(xml, u"numFmtId").toInt(),
                                               attribute(xml, u"formatCode").toString());
                    xml.skipCurrentElement();
                }
            } else if (part == u"fonts") {
                while (xml.readNextStartElement()) book->fonts.append(readFont(xml, palette, theme));
            } else if (part == u"fills") {
                while (xml.readNextStartElement()) parts.fills.append(readFill(xml, palette));
            } else if (part == u"borders") {
                while (xml.readNextStartElement()) parts.borders.append(readBorder(xml, palette));
            } else if (part == u"cellXfs") {
                while (xml.readNextStartElement()) book->looks.append(readLook(xml, parts));
            } else {
                xml.skipCurrentElement();
            }
        }
    }
    if (book->fonts.isEmpty()) {
        Font font;
        font.family = theme.minorFont;
        book->fonts.append(font);
    }
    if (book->looks.isEmpty()) {
        Look look;
        look.numberFormat = NumberFormat::builtIn(0);
        book->looks.append(look);
    }
    for (Look &look : book->looks)
        if (look.font < 0 || look.font >= book->fonts.size()) look.font = 0;
}
