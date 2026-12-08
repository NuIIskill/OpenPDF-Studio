#include "engine/import/DocxStyles.hpp"

#include "engine/import/NumberText.hpp"
#include "engine/import/XmlRead.hpp"
#include "engine/import/ZipArchive.hpp"

#include <QTextCharFormat>
#include <QXmlStreamReader>

#include <utility>

using XmlRead::attribute;

namespace {

constexpr int MaxStyleDepth = 12;

// How DrawingML writes "the theme's heading font" and "the theme's body font".
const QString MajorFont = QStringLiteral("+mj-lt");
const QString MinorFont = QStringLiteral("+mn-lt");

// "heading 3" and "Heading3" both mean the same thing, and files in the wild
// carry one or the other.
std::optional<int> headingLevelOf(const QString &styleId, const QString &name)
{
    for (const QString &candidate : { name.toLower(), styleId.toLower() }) {
        if (!candidate.startsWith(QLatin1String("heading"))) continue;
        const QString digits = candidate.mid(7).trimmed();
        bool ok = false;
        const int level = digits.toInt(&ok);
        if (ok && level >= 1 && level <= 6) return level;
    }
    return {};
}

FramePlace framePlaceOf(QXmlStreamReader &xml)
{
    const auto anchor = [&](QStringView name) {
        const QStringView value = attribute(xml, name);
        return value == u"page" ? FramePlace::Anchor::Page
             : value == u"margin" ? FramePlace::Anchor::Margin : FramePlace::Anchor::Text;
    };
    const QStringView side  = attribute(xml, u"xAlign");
    const QStringView level = attribute(xml, u"yAlign");
    const QStringView wrap  = attribute(xml, u"wrap");

    FramePlace place;
    place.across = anchor(u"hAnchor");
    place.down   = anchor(u"vAnchor");
    place.wraps  = wrap.isEmpty() || wrap == u"around" || wrap == u"auto" || wrap == u"tight";
    Qt::Alignment across = Qt::AlignLeft, down = Qt::AlignTop;
    if      (side == u"center")                      across = Qt::AlignHCenter;
    else if (side == u"right" || side == u"outside") across = Qt::AlignRight;
    if      (level == u"center")                         down = Qt::AlignVCenter;
    else if (level == u"bottom" || level == u"outside")  down = Qt::AlignBottom;
    place.align = across | down;
    // Beside its paragraph a frame cannot be aligned down the page: without an
    // anchor of its own such a frame is aligned in the text area.
    if (attribute(xml, u"vAnchor").isEmpty() && down != Qt::AlignTop) place.down = FramePlace::Anchor::Margin;
    // An alignment goes before an offset, as Word reads them.
    if (side.isEmpty() && XmlRead::hasAttribute(xml, u"x"))
        place.xPt = XmlRead::twipsToPt(attribute(xml, u"x"));
    if ((level.isEmpty() || level == u"inline") && XmlRead::hasAttribute(xml, u"y"))
        place.yPt = XmlRead::twipsToPt(attribute(xml, u"y"));
    if (XmlRead::hasAttribute(xml, u"w")) place.widthPt  = XmlRead::twipsToPt(attribute(xml, u"w"));
    if (XmlRead::hasAttribute(xml, u"h")) place.heightPt = XmlRead::twipsToPt(attribute(xml, u"h"));
    place.gapPt = XmlRead::twipsToPt(attribute(xml, u"hSpace"));
    return place;
}

TabStop tabStopOf(QXmlStreamReader &xml)
{
    const QStringView kind   = attribute(xml, u"val");
    const QStringView leader = attribute(xml, u"leader");

    TabStop stop;
    stop.positionPt = XmlRead::twipsToPt(attribute(xml, u"pos"));
    if      (kind == u"clear" || kind == u"bar")                   stop.kind = TabStop::Kind::Clear;
    else if (kind == u"center")                                    stop.kind = TabStop::Kind::Center;
    else if (kind == u"right" || kind == u"end" || kind == u"decimal") stop.kind = TabStop::Kind::Right;
    if      (leader == u"dot")                                stop.leader = u'.';
    else if (leader == u"middleDot")                          stop.leader = QChar(0x00B7);
    else if (leader == u"hyphen")                             stop.leader = u'-';
    else if (leader == u"underscore" || leader == u"heavy")   stop.leader = u'_';
    return stop;
}

DocxLevel readLevel(QXmlStreamReader &xml)
{
    DocxLevel level;
    while (xml.readNextStartElement()) {
        const QStringView name  = xml.name();
        const QStringView value = attribute(xml, u"val");

        if (name == u"pPr") {
            level.block = DocxStyles::readParagraphProperties(xml);
            continue;
        }
        if      (name == u"numFmt")  level.format = value.toString();
        else if (name == u"lvlText") level.text   = value.toString();
        else if (name == u"start")   level.start  = value.toInt();
        else if (name == u"suff")
            level.suffix = value == u"space" ? QStringLiteral(" ")
                         : value == u"nothing" ? QString() : QStringLiteral("\t");
        xml.skipCurrentElement();
    }
    return level;
}

Qt::Alignment alignmentOf(QStringView value)
{
    if (value == QStringView(u"center"))  return Qt::AlignHCenter;
    if (value == QStringView(u"right") || value == QStringView(u"end"))
        return Qt::AlignRight;
    if (value == QStringView(u"both") || value == QStringView(u"distribute"))
        return Qt::AlignJustify;
    return Qt::AlignLeft;
}

}

TextStyle DocxStyles::readRunProperties(QXmlStreamReader &xml)
{
    TextStyle style;
    while (xml.readNextStartElement()) {
        const QStringView name  = xml.name();
        const QStringView value = attribute(xml, u"val");

        if      (name == u"b")      style.bold      = XmlRead::onOff(value);
        else if (name == u"i")      style.italic    = XmlRead::onOff(value);
        else if (name == u"u")      style.underline = XmlRead::onOff(value);
        else if (name == u"strike") style.strikeOut = XmlRead::onOff(value);
        else if (name == u"sz") {
            const double halfPoints = value.toDouble();
            if (halfPoints > 0.0) style.sizePt = halfPoints / 2.0;
        }
        else if (name == u"color") {
            const QColor color = XmlRead::hexColor(value);
            if (color.isValid()) style.color = color;
        }
        else if (name == u"rFonts") {
            const QStringView family = attribute(xml, u"ascii");
            const QStringView theme  = attribute(xml, u"asciiTheme");
            if (!family.isEmpty())              style.family = family.toString();
            else if (theme.startsWith(u"major")) style.family = MajorFont;
            else if (theme.startsWith(u"minor")) style.family = MinorFont;
        }
        else if (name == u"vertAlign") {
            if (value == QStringView(u"superscript"))
                style.verticalAlign = QTextCharFormat::AlignSuperScript;
            else if (value == QStringView(u"subscript"))
                style.verticalAlign = QTextCharFormat::AlignSubScript;
        }
        else if (name == u"position") {
            style.raisePt = value.toDouble() / 2.0;
        }
        xml.skipCurrentElement();
    }
    return style;
}

BlockStyle DocxStyles::readParagraphProperties(QXmlStreamReader &xml,
                                               QString *styleId,
                                               DocxListRef *list,
                                               bool *pageBreakBefore,
                                               const std::function<void(QXmlStreamReader &)>
                                                   &section,
                                               TextStyle *mark)
{
    BlockStyle block;
    while (xml.readNextStartElement()) {
        const QStringView name  = xml.name();
        const QStringView value = attribute(xml, u"val");

        if (name == u"pStyle") {
            if (styleId) *styleId = value.toString();
        }
        else if (name == u"jc") block.alignment = alignmentOf(value);
        else if (name == u"pageBreakBefore") {
            if (pageBreakBefore) *pageBreakBefore = XmlRead::onOff(value);
        }
        else if (name == u"ind") {
            for (const QStringView side : { QStringView(u"left"), QStringView(u"start") })
                if (XmlRead::hasAttribute(xml, side))
                    block.leftIndentPt = XmlRead::twipsToPt(attribute(xml, side));
            for (const QStringView side : { QStringView(u"right"), QStringView(u"end") })
                if (XmlRead::hasAttribute(xml, side))
                    block.rightIndentPt = XmlRead::twipsToPt(attribute(xml, side));
            if (XmlRead::hasAttribute(xml, u"firstLine"))
                block.firstLineIndentPt = XmlRead::twipsToPt(attribute(xml, u"firstLine"));
            if (XmlRead::hasAttribute(xml, u"hanging"))
                block.firstLineIndentPt = -XmlRead::twipsToPt(attribute(xml, u"hanging"));
        }
        else if (name == u"spacing") {
            if (XmlRead::hasAttribute(xml, u"before"))
                block.spaceBeforePt = XmlRead::twipsToPt(attribute(xml, u"before"));
            if (XmlRead::hasAttribute(xml, u"after"))
                block.spaceAfterPt = XmlRead::twipsToPt(attribute(xml, u"after"));
            // With the default rule the line height counts in 240ths of a line.
            // "exact" and "atLeast" measure in twips instead and pin the line,
            // which is what a document converted out of a PDF relies on: ignore
            // it and every paragraph drifts down the page.
            const QStringView rule = attribute(xml, u"lineRule");
            const double line = attribute(xml, u"line").toDouble();
            if (line > 0.0) {
                if (rule == QStringView(u"exact"))
                    block.lineHeightExactPt = line / 20.0;
                else if (rule == QStringView(u"atLeast"))
                    block.lineHeightMinimumPt = line / 20.0;
                else
                    block.lineHeightPercent = line / 240.0 * 100.0;
            }
        }
        else if (name == u"shd") {
            const QColor fill = XmlRead::hexColor(attribute(xml, u"fill"));
            if (fill.isValid()) block.background = fill;
        }
        else if (name == u"numPr") {
            DocxListRef found;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"ilvl")
                    found.level = attribute(xml, u"val").toInt();
                else if (xml.name() == u"numId")
                    found.numberId = attribute(xml, u"val").toInt();
                xml.skipCurrentElement();
            }
            if (list) *list = found;
            continue;
        }
        else if (name == u"sectPr" && section) {
            section(xml);
            continue;
        }
        else if (name == u"tabs") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"tab") block.tabs.append(tabStopOf(xml));
                xml.skipCurrentElement();
            }
            continue;
        }
        else if (name == u"rPr" && mark) {
            *mark = readRunProperties(xml);
            continue;
        }
        else if (name == u"framePr") {
            block.frame = framePlaceOf(xml);
        }
        xml.skipCurrentElement();
    }
    return block;
}

void DocxStyles::load(const ZipArchive &zip)
{
    readTheme(zip.read(QStringLiteral("word/theme/theme1.xml")));
    readStyles(zip.read(QStringLiteral("word/styles.xml")));
    readNumbering(zip.read(QStringLiteral("word/numbering.xml")));
    readSettings(zip.read(QStringLiteral("word/settings.xml")));
    m_relationships = relationshipsOf(zip.read(QStringLiteral("word/_rels/document.xml.rels")));
}

void DocxStyles::readTheme(const QByteArray &data)
{
    QXmlStreamReader xml(data);
    QString *font = nullptr;
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if      (xml.name() == u"majorFont") font = &m_majorFont;
        else if (xml.name() == u"minorFont") font = &m_minorFont;
        else if (xml.name() == u"latin" && font && font->isEmpty())
            *font = attribute(xml, u"typeface").toString();
    }
}

TextStyle DocxStyles::themed(TextStyle style) const
{
    if (style.family == MajorFont || style.family == MinorFont) {
        const QString &font = style.family == MajorFont ? m_majorFont : m_minorFont;
        if (font.isEmpty()) style.family.reset();
        else                style.family = font;
    }
    return style;
}

void DocxStyles::readStyles(const QByteArray &data)
{
    if (data.isEmpty()) return;
    QXmlStreamReader xml(data);

    while (xml.readNextStartElement()) {
        if (xml.name() != u"styles") { xml.skipCurrentElement(); continue; }

        while (xml.readNextStartElement()) {
            if (xml.name() == u"docDefaults") {
                while (xml.readNextStartElement()) {
                    const bool run = xml.name() == u"rPrDefault";
                    while (xml.readNextStartElement()) {
                        if (run) m_defaultText = themed(readRunProperties(xml));
                        else     m_defaultBlock = readParagraphProperties(xml);
                    }
                }
                continue;
            }
            if (xml.name() != u"style") { xml.skipCurrentElement(); continue; }

            const QString id = attribute(xml, u"styleId").toString();
            const bool isDefault = attribute(xml, u"type") == QStringView(u"paragraph")
                                && XmlRead::onOff(attribute(xml, u"default"))
                                && !attribute(xml, u"default").isNull();
            Style style;
            while (xml.readNextStartElement()) {
                const QStringView name = xml.name();
                if (name == u"name") {
                    style.name = attribute(xml, u"val").toString();
                    xml.skipCurrentElement();
                } else if (name == u"basedOn") {
                    style.basedOn = attribute(xml, u"val").toString();
                    xml.skipCurrentElement();
                } else if (name == u"rPr") {
                    style.text = themed(readRunProperties(xml));
                } else if (name == u"pPr") {
                    style.block = readParagraphProperties(xml, nullptr, &style.list);
                } else {
                    xml.skipCurrentElement();
                }
            }
            if (const auto level = headingLevelOf(id, style.name))
                style.block.headingLevel = level;
            if (!id.isEmpty()) m_styles.insert(id, style);
            if (isDefault && m_defaultStyleId.isEmpty()) m_defaultStyleId = id;
        }
    }
}

void DocxStyles::readNumbering(const QByteArray &data)
{
    if (data.isEmpty()) return;
    QXmlStreamReader xml(data);

    while (xml.readNextStartElement()) {
        if (xml.name() != u"numbering") { xml.skipCurrentElement(); continue; }

        while (xml.readNextStartElement()) {
            if (xml.name() == u"abstractNum") {
                const int id = attribute(xml, u"abstractNumId").toInt();
                QList<DocxLevel> levels;
                while (xml.readNextStartElement()) {
                    const int index = attribute(xml, u"ilvl").toInt();
                    if (xml.name() == u"lvl" && index >= 0 && index < 9) {
                        while (levels.size() <= index) levels.append(DocxLevel {});
                        levels[index] = readLevel(xml);
                        continue;
                    }
                    xml.skipCurrentElement();
                }
                const QString first = levels.value(0).format;
                m_abstractIsNumbered.insert(id, !first.isEmpty() && first != u"bullet");
                m_abstractLevels.insert(id, levels);
                continue;
            }
            if (xml.name() == u"num") {
                const int id = attribute(xml, u"numId").toInt();
                while (xml.readNextStartElement()) {
                    if (xml.name() == u"abstractNumId")
                        m_numberToAbstract.insert(id, attribute(xml, u"val").toInt());
                    xml.skipCurrentElement();
                }
                continue;
            }
            xml.skipCurrentElement();
        }
    }
}

void DocxStyles::readSettings(const QByteArray &data)
{
    QXmlStreamReader xml(data);
    while (!xml.atEnd())
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == u"evenAndOddHeaders")
            m_evenPagesDiffer = XmlRead::onOff(attribute(xml, u"val"));
}

QHash<QString, QString> DocxStyles::relationshipsOf(const QByteArray &data)
{
    QHash<QString, QString> targets;
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) continue;
        if (xml.name() != u"Relationship") continue;
        targets.insert(attribute(xml, u"Id").toString(), attribute(xml, u"Target").toString());
    }
    return targets;
}

QStringList DocxStyles::chainFor(const QString &styleId) const
{
    QStringList chain;
    for (QString id = styleId; !id.isEmpty() && chain.size() < MaxStyleDepth;) {
        const auto it = m_styles.constFind(id);
        if (it == m_styles.constEnd() || chain.contains(id)) break;
        chain.prepend(id);
        id = it->basedOn;
    }
    if (!m_defaultStyleId.isEmpty() && !chain.contains(m_defaultStyleId))
        chain.prepend(m_defaultStyleId);
    return chain;
}

TextStyle DocxStyles::textFor(const QString &styleId) const
{
    TextStyle result = m_defaultText;
    for (const QString &id : chainFor(styleId))
        result.merge(m_styles.value(id).text);
    return result;
}

BlockStyle DocxStyles::blockFor(const QString &styleId) const
{
    BlockStyle result = m_defaultBlock;
    for (const QString &id : chainFor(styleId))
        result.merge(m_styles.value(id).block);
    return result;
}

DocxListRef DocxStyles::listFor(const QString &styleId) const
{
    DocxListRef result;
    for (const QString &id : chainFor(styleId)) {
        const DocxListRef &list = m_styles.value(id).list;
        // A stated 0 takes the numbering off again, as the heading of a table of contents does.
        if (list.numberId >= 0) result = list;
    }
    return result;
}

std::optional<QString> DocxStyles::numberText(const DocxListRef &list, const QList<int> &counts) const
{
    const QList<DocxLevel> &levels = levelsFor(list);
    if (list.level < 0 || list.level >= levels.size() || counts.size() < levels.size()) return {};
    const DocxLevel &level = levels[list.level];
    if (level.format == u"bullet" || level.text == QStringLiteral("%%1.").arg(list.level + 1))
        return {};
    QString label = level.text;
    for (qsizetype i = levels.size() - 1; i >= 0; --i)
        label.replace(QStringLiteral("%%1").arg(i + 1),
                      NumberText::of(counts[i], NumberText::fromDocx(levels[i].format)));
    return label.isEmpty() ? label : label + level.suffix;
}

const QList<DocxLevel> &DocxStyles::levelsFor(const DocxListRef &list) const
{
    static const QList<DocxLevel> none;
    const auto levels = m_abstractLevels.constFind(m_numberToAbstract.value(list.numberId, -1));
    return levels == m_abstractLevels.cend() ? none : *levels;
}

bool DocxStyles::isNumbered(const DocxListRef &list) const
{
    const int abstractId = m_numberToAbstract.value(list.numberId, -1);
    return m_abstractIsNumbered.value(abstractId, false);
}

QString DocxStyles::relationshipTarget(const QString &id) const
{
    return m_relationships.value(id);
}
