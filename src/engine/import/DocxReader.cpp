#include "engine/import/DocxReader.hpp"

#include "engine/import/DocumentBuilder.hpp"
#include "engine/import/DocxReaderParts.hpp"
#include "engine/import/DocxStyles.hpp"
#include "engine/import/XmlRead.hpp"
#include "engine/import/ZipArchive.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QMarginsF>
#include <memory>
#include <optional>
#include <QXmlStreamReader>

using XmlRead::attribute;
using DocxParts::Context;
using DocxParts::readDrawing;
using DocxParts::relationTarget;

namespace {

constexpr int MaxTableDepth = 5;

QString tr(const char *text) { return QCoreApplication::translate("DocumentImport", text); }

void readParagraph(QXmlStreamReader &xml, Context &context);
bool readSectionProperties(QXmlStreamReader &xml, Context &context);
void readTable(QXmlStreamReader &xml, Context &context);

bool isContentControl(QStringView name)
{
    return name == u"sdt" || name == u"sdtContent";
}

bool wrapsRuns(QStringView name)
{
    return isContentControl(name) || name == u"ins" || name == u"smartTag" || name == u"bdo";
}

// The next element, stepping into the wrappers and out of them again: Word
// keeps a table of contents in a content control. False at the end of the
// element the reading began in.
bool nextInside(QXmlStreamReader &xml, int &depth, bool (*wraps)(QStringView))
{
    for (;;) {
        if (xml.readNextStartElement()) {
            if (!wraps(xml.name())) return true;
            ++depth;
        } else if (depth > 0 && !xml.hasError()) {
            --depth;
        } else {
            return false;
        }
    }
}

// Counts the paragraph in its list. The number comes back where a list of
// Qt's cannot show it: "1" without a dot, "1.1" over two levels, "a)".
std::optional<QString> countInList(Context &context, const DocxListRef &list)
{
    const QList<DocxLevel> &levels = context.styles.levelsFor(list);
    if (list.level < 0 || list.level >= levels.size()) return {};

    QList<int> &counts = context.listCounts[list.numberId];
    for (qsizetype i = counts.size(); i < levels.size(); ++i) counts.append(levels[i].start - 1);
    ++counts[list.level];
    for (qsizetype deeper = list.level + 1; deeper < levels.size(); ++deeper)
        counts[deeper] = levels[deeper].start - 1;

    return context.styles.numberText(list, counts);
}

std::optional<QMarginsF> readCellMargins(QXmlStreamReader &xml)
{
    QMarginsF margins;
    while (xml.readNextStartElement()) {
        const double value = XmlRead::twipsToPt(attribute(xml, u"w"));
        if      (xml.name() == u"top")    margins.setTop(value);
        else if (xml.name() == u"bottom") margins.setBottom(value);
        else if (xml.name() == u"left" || xml.name() == u"start")  margins.setLeft(value);
        else if (xml.name() == u"right" || xml.name() == u"end")   margins.setRight(value);
        xml.skipCurrentElement();
    }
    return margins;
}

// w:tblBorders and w:tcBorders name every side on its own. One width and one
// colour for the whole thing is as much as the layout can show anyway, so the
// strongest side wins.
void readBorders(QXmlStreamReader &xml, std::optional<double> *width,
                 std::optional<QColor> *color)
{
    double widest = 0.0;
    QColor found;
    bool   stated = false;

    while (xml.readNextStartElement()) {
        const QStringView side = xml.name();
        if (side == u"top" || side == u"left" || side == u"bottom"
                || side == u"right" || side == u"insideH" || side == u"insideV") {
            stated = true;
            const QStringView kind = attribute(xml, u"val");
            if (kind != QStringView(u"none") && kind != QStringView(u"nil")) {
                widest = qMax(widest, XmlRead::eighthPointsToPt(attribute(xml, u"sz")));
                const QColor sideColor = XmlRead::hexColor(attribute(xml, u"color"));
                if (sideColor.isValid() && !found.isValid()) found = sideColor;
            }
        }
        xml.skipCurrentElement();
    }

    if (!stated) return;
    *width = widest;
    if (found.isValid()) *color = found;
}

DocumentBuilder::PageField pageFieldOf(const QString &instruction)
{
    const QString word = instruction.trimmed().section(u' ', 0, 0).toUpper();
    if (word == u"PAGE")         return DocumentBuilder::PageField::Page;
    if (word == u"NUMPAGES")     return DocumentBuilder::PageField::Pages;
    if (word == u"SECTIONPAGES") return DocumentBuilder::PageField::SectionPages;
    return DocumentBuilder::PageField::None;
}

// "PAGE \* roman": the field writes its number its own way.
std::optional<NumberText::Format> numberFormatOf(const QString &instruction)
{
    const qsizetype at = instruction.indexOf(QLatin1String("\\*"));
    const QString name = at < 0 ? QString() : instruction.mid(at + 2).trimmed().section(u' ', 0, 0);
    if (name == u"roman")      return NumberText::Format::LowerRoman;
    if (name == u"ROMAN")      return NumberText::Format::UpperRoman;
    if (name == u"alphabetic") return NumberText::Format::LowerLetter;
    if (name == u"ALPHABETIC") return NumberText::Format::UpperLetter;
    if (name.compare(u"Arabic", Qt::CaseInsensitive) == 0) return NumberText::Format::Decimal;
    return {};
}

// In a header or footer the result of a page field stands for the number of
// the page it is drawn on; everywhere else a field is the text Word stored.
void readFieldMark(Context &context, QStringView type, const TextStyle &style)
{
    if (type == u"begin") {
        context.fields.append(Context::Field {});
        return;
    }
    if (context.fields.isEmpty()) return;
    Context::Field &field = context.fields.last();
    const DocumentBuilder::PageField kind = context.band ? pageFieldOf(field.instruction)
                                                         : DocumentBuilder::PageField::None;
    if (type == u"separate") {
        field.inResult = true;
        context.builder.setPageField(kind, numberFormatOf(field.instruction));
    } else if (type == u"end") {
        // A field Word never worked out has no result to stand for the number.
        if (kind != DocumentBuilder::PageField::None && !field.wrote) {
            context.builder.setPageField(kind, numberFormatOf(field.instruction));
            context.builder.appendText(QStringLiteral("0"), style);
        }
        context.builder.setPageField(DocumentBuilder::PageField::None);
        context.fields.removeLast();
    }
}

void readRun(QXmlStreamReader &xml, Context &context, const TextStyle &paragraphStyle)
{
    TextStyle style = paragraphStyle;

    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();

        if (name == u"rPr") {
            style.merge(context.styles.themed(DocxStyles::readRunProperties(xml)));
        } else if (name == u"t") {
            context.builder.appendText(xml.readElementText(), style);
            if (!context.fields.isEmpty() && context.fields.last().inResult)
                context.fields.last().wrote = true;
        } else if (name == u"fldChar") {
            readFieldMark(context, attribute(xml, u"fldCharType"), style);
            xml.skipCurrentElement();
        } else if (name == u"instrText") {
            const QString text = xml.readElementText();
            if (!context.fields.isEmpty() && !context.fields.last().inResult)
                context.fields.last().instruction += text;
        } else if (name == u"tab") {
            context.builder.appendText(QStringLiteral("\t"), style);
            xml.skipCurrentElement();
        } else if (name == u"br") {
            if (attribute(xml, u"type") == QStringView(u"page"))
                context.builder.appendPageBreak();
            else
                context.builder.appendLineBreak(style);
            xml.skipCurrentElement();
        } else if (name == u"drawing" || name == u"pict" || name == u"object") {
            readDrawing(xml, context);
        } else {
            xml.skipCurrentElement();
        }
    }
}

// What the properties of a paragraph settle before its text is read.
struct ParagraphLook {
    BlockStyle  block;
    TextStyle   text;
    TextStyle   mark;
    DocxListRef list;
    std::optional<QString> number;
    bool framed        { false };
    bool sectionEnds   { false };
    bool closesSection { false };
};

void readParagraphLook(QXmlStreamReader &xml, Context &context, ParagraphLook &look)
{
    QString   styleId;
    TextStyle mark;
    bool      pageBreakBefore = false;
    const BlockStyle direct = DocxStyles::readParagraphProperties(
        xml, &styleId, &look.list, &pageBreakBefore, [&](QXmlStreamReader &section) {
            look.sectionEnds   = readSectionProperties(section, context);
            look.closesSection = true;
        }, &mark);

    // A style can put the paragraph in a list all by itself; ListBullet
    // and ListParagraph do exactly that and carry no w:numPr of their own.
    if (look.list.numberId < 0) look.list = context.styles.listFor(styleId);
    if (look.list.numberId > 0) look.number = countInList(context, look.list);

    look.block = context.styles.blockFor(styleId);
    look.text  = context.styles.textFor(styleId);
    look.mark  = look.text;
    look.mark.merge(context.styles.themed(mark));
    // The level places its number; what the paragraph states itself goes over that.
    if (look.number)
        look.block.merge(context.styles.levelsFor(look.list).at(look.list.level).block);
    look.block.merge(direct);
    look.framed = look.block.frame.has_value();
    if (pageBreakBefore) context.builder.appendPageBreak();
}

void readParagraph(QXmlStreamReader &xml, Context &context)
{
    // Without properties of its own a paragraph still has the default paragraph style.
    ParagraphLook look;
    look.block = context.styles.blockFor({});
    look.text  = context.styles.textFor({});
    look.mark  = look.text;
    bool started = false;
    // A framed paragraph goes into its frame, a document of its own.
    std::optional<Context> frame;
    Context *into = &context;

    auto start = [&] {
        if (started) return;
        started = true;
        std::optional<ListStyle> listStyle;
        if (look.list.numberId > 0 && !look.number)
            listStyle = ListStyle { context.styles.isNumbered(look.list), qBound(0, look.list.level, 8) };
        into->builder.startParagraph(look.block, listStyle);
        // The number is set like the paragraph mark, not like the text.
        if (look.number) into->builder.appendText(*look.number, look.mark);
    };

    int     wrappers   = 0;
    int     linkDepth  = 0;
    int     fieldDepth = 0;
    QString link;
    while (nextInside(xml, wrappers, wrapsRuns)) {
        const QStringView name = xml.name();
        if (wrappers < linkDepth) {
            link.clear();
            linkDepth = 0;
        }
        if (wrappers < fieldDepth) {
            into->builder.setPageField(DocumentBuilder::PageField::None);
            fieldDepth = 0;
        }

        if (name == u"pPr" && !started) {
            readParagraphLook(xml, context, look);
            if (look.framed) {
                // In a header or footer it always has a place of its own.
                frame.emplace(Context { context.zip, context.styles,
                                        context.band ? context.builder.floating(*look.block.frame)
                                                     : context.builder.framed(*look.block.frame) });
                frame->band          = context.band;
                frame->relationships = context.relationships;
                into = &*frame;
            }
            continue;
        }

        start();

        if (name == u"hyperlink") {
            // Stepped into like the other wrappers; its runs lead to a bookmark
            // of the document or to an address outside it.
            const QStringView anchor = attribute(xml, u"anchor");
            link = anchor.isEmpty() ? relationTarget(context, attribute(xml, u"id").toString())
                                    : u'#' + anchor.toString();
            linkDepth = ++wrappers;
            continue;
        }
        if (name == u"fldSimple") {
            // Stepped into as well: a field whose marks and result are one element.
            const QString instruction = attribute(xml, u"instr").toString();
            if (context.band)
                into->builder.setPageField(pageFieldOf(instruction), numberFormatOf(instruction));
            fieldDepth = ++wrappers;
            continue;
        }

        // A deleted range (w:del) goes with the rest that is skipped: its text
        // is not in the document any more.
        if (name == u"r") {
            TextStyle runStyle = look.text;
            if (!link.isEmpty()) runStyle.link = link;
            readRun(xml, *into, runStyle);
        } else {
            if (name == u"bookmarkStart") into->builder.addTarget(attribute(xml, u"name").toString());
            xml.skipCurrentElement();
        }
    }
    start();
    if (fieldDepth) into->builder.setPageField(DocumentBuilder::PageField::None);
    into->builder.endParagraph(look.mark);
    if (look.closesSection) context.sectionStart = context.builder.position();
    if (look.sectionEnds) context.builder.appendPageBreak();
}

void readCell(QXmlStreamReader &xml, Context &context, const CellStyle &tableDefault)
{
    int       span    = 1;
    bool      started = false;
    CellStyle style   = tableDefault;

    auto start = [&] {
        if (started) return;
        started = true;
        context.builder.startTableCell(span, style);
    };

    int controls = 0;
    while (nextInside(xml, controls, isContentControl)) {
        if (xml.name() == u"tcPr" && !started) {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"gridSpan") {
                    span = qMax(1, attribute(xml, u"val").toInt());
                } else if (xml.name() == u"tcBorders") {
                    readBorders(xml, &style.borderWidthPt, &style.borderColor);
                    continue;
                } else if (xml.name() == u"tcMar") {
                    style.paddingPt = readCellMargins(xml);
                    continue;
                } else if (xml.name() == u"shd") {
                    const QColor fill = XmlRead::hexColor(attribute(xml, u"fill"));
                    if (fill.isValid()) style.background = fill;
                }
                xml.skipCurrentElement();
            }
            continue;
        }
        start();

        if (xml.name() == u"p")        readParagraph(xml, context);
        else if (xml.name() == u"tbl") readTable(xml, context);
        else                           xml.skipCurrentElement();
    }
    start();
}

void readTable(QXmlStreamReader &xml, Context &context)
{
    if (context.tableDepth >= MaxTableDepth) { xml.skipCurrentElement(); return; }

    QList<double> columns;
    bool          started = false;
    TableStyle    table;
    CellStyle     cellDefault;

    int controls = 0;
    while (nextInside(xml, controls, isContentControl)) {
        const QStringView name = xml.name();

        if (name == u"tblPr") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"tblBorders") {
                    readBorders(xml, &table.borderWidthPt, &table.borderColor);
                    cellDefault.borderWidthPt = table.borderWidthPt;
                    cellDefault.borderColor   = table.borderColor;
                    continue;
                }
                if (xml.name() == u"tblCellMar") {
                    cellDefault.paddingPt = readCellMargins(xml);
                    continue;
                }
                xml.skipCurrentElement();
            }
            continue;
        }
        if (name == u"tblGrid") {
            while (xml.readNextStartElement()) {
                if (xml.name() == u"gridCol")
                    columns.append(XmlRead::twipsToPt(attribute(xml, u"w")));
                xml.skipCurrentElement();
            }
            continue;
        }
        if (name == u"tr") {
            if (!started) {
                if (columns.isEmpty()) columns.append(0.0);
                context.builder.startTable(columns, table);
                ++context.tableDepth;
                started = true;
            }

            bool rowStarted = false;
            int  cellControls = 0;
            while (nextInside(xml, cellControls, isContentControl)) {
                if (xml.name() == u"trPr" && !rowStarted) {
                    double minimum = 0.0;
                    while (xml.readNextStartElement()) {
                        if (xml.name() == u"trHeight"
                                && attribute(xml, u"hRule") != QStringView(u"exact"))
                            minimum = XmlRead::twipsToPt(attribute(xml, u"val"));
                        xml.skipCurrentElement();
                    }
                    context.builder.startTableRow(minimum);
                    rowStarted = true;
                    continue;
                }
                if (!rowStarted) { context.builder.startTableRow(); rowStarted = true; }

                if (xml.name() == u"tc") readCell(xml, context, cellDefault);
                else                     xml.skipCurrentElement();
            }
            if (!rowStarted) context.builder.startTableRow();
            continue;
        }
        xml.skipCurrentElement();
    }

    if (started) {
        --context.tableDepth;
        context.builder.endTable();
    }
}

QSizeF pageSizeOf(QXmlStreamReader &xml)
{
    QSizeF size(XmlRead::twipsToPt(attribute(xml, u"w")), XmlRead::twipsToPt(attribute(xml, u"h")));
    if (attribute(xml, u"orient") == QStringView(u"landscape") && size.width() < size.height())
        size.transpose();
    return size;
}

// A first pass over the sections. The whole document is laid out on the page
// of the first one, which has to be known before its frames can be placed.
// The result says whether each section but the last ends in a page break: the
// section after it decides, it starts on a new page unless it is continuous
// and keeps the page size.
QList<bool> scanSections(const QByteArray &data, DocumentBuilder &builder)
{
    struct Section { bool continuous { false }; QString size; };
    QList<Section> sections;
    QXmlStreamReader xml(data);
    int depth = 0;   // a w:sectPrChange carries an older w:sectPr inside
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::EndElement && xml.name() == u"sectPr") --depth;
        if (token != QXmlStreamReader::StartElement) continue;
        if (xml.name() == u"sectPr") {
            if (++depth == 1) sections.append(Section {});
        } else if (depth == 1 && xml.name() == u"type") {
            sections.last().continuous = attribute(xml, u"val") == QStringView(u"continuous");
        } else if (depth == 1 && xml.name() == u"pgSz") {
            sections.last().size = attribute(xml, u"w").toString() + u'x'
                                  + attribute(xml, u"h");
            if (sections.size() == 1) builder.setPageSizePt(pageSizeOf(xml));
        } else if (depth == 1 && sections.size() == 1 && xml.name() == u"pgMar") {
            builder.setMarginsPt(QMarginsF(XmlRead::twipsToPt(attribute(xml, u"left")),
                                           XmlRead::twipsToPt(attribute(xml, u"top")),
                                           XmlRead::twipsToPt(attribute(xml, u"right")),
                                           XmlRead::twipsToPt(attribute(xml, u"bottom"))));
        }
    }
    QList<bool> breaks;
    for (qsizetype i = 0; i + 1 < sections.size(); ++i)
        breaks.append(!sections[i + 1].continuous || sections[i + 1].size != sections[i].size);
    return breaks;
}

void readBlocks(QXmlStreamReader &xml, Context &context)
{
    int controls = 0;
    while (nextInside(xml, controls, isContentControl)) {
        const QStringView name = xml.name();
        if      (name == u"p")      readParagraph(xml, context);
        else if (name == u"tbl")    readTable(xml, context);
        else if (name == u"sectPr") readSectionProperties(xml, context);
        else {
            if (name == u"bookmarkStart")
                context.builder.addTarget(attribute(xml, u"name").toString());
            xml.skipCurrentElement();
        }
    }
}

// A header or footer is a part of its own; one that several sections name is read once.
std::shared_ptr<DocumentBuilder> readBand(Context &context, const QString &id)
{
    const QString target = context.styles.relationshipTarget(id);
    if (target.isEmpty()) return {};
    const auto known = context.bandParts.constFind(target);
    if (known != context.bandParts.cend()) return *known;

    auto band = std::make_shared<DocumentBuilder>(context.builder.resolution());
    band->setDefaultFont(context.styles.defaultText().family.value_or(QString()),
                         context.styles.defaultText().sizePt.value_or(0.0));
    const QHash<QString, QString> relations = DocxStyles::relationshipsOf(
        context.zip.read(QStringLiteral("word/_rels/%1.rels").arg(target)));
    Context inside { context.zip, context.styles, *band };
    inside.band          = true;
    inside.relationships = &relations;
    QXmlStreamReader xml(context.zip.read(QStringLiteral("word/") + target));
    while (xml.readNextStartElement()) readBlocks(xml, inside);
    context.bandParts.insert(target, band);
    return band;
}

// The result says whether a page break follows the section.
bool readSectionProperties(QXmlStreamReader &xml, Context &context)
{
    if (context.band) {
        xml.skipCurrentElement();
        return false;
    }
    const int index = context.sectionsRead++;
    // A header or footer the section does not name again stays the one before.
    DocumentBuilder::PageBands bands = context.bands;
    bands.firstPageDiffers = false;
    bands.firstNumber.reset();
    bands.numberFormat     = NumberText::Format::Decimal;
    bands.evenPagesDiffer  = context.styles.evenPagesDiffer();
    bands.startPosition    = context.sectionStart;
    while (xml.readNextStartElement()) {
        const QStringView name = xml.name();
        if (name == u"headerReference" || name == u"footerReference") {
            const bool header = name == u"headerReference";
            const QStringView type = attribute(xml, u"type");
            auto &band = type == u"first" ? (header ? bands.firstHeader : bands.firstFooter)
                       : type == u"even"  ? (header ? bands.evenHeader : bands.evenFooter)
                                          : (header ? bands.header : bands.footer);
            band = readBand(context, attribute(xml, u"id").toString());
        } else if (name == u"titlePg") {
            bands.firstPageDiffers = XmlRead::onOff(attribute(xml, u"val"));
        } else if (name == u"pgNumType") {
            if (XmlRead::hasAttribute(xml, u"start")) bands.firstNumber = attribute(xml, u"start").toInt();
            bands.numberFormat = NumberText::fromDocx(attribute(xml, u"fmt"));
        } else if (name == u"pgMar") {
            bands.headerTopPt    = XmlRead::twipsToPt(attribute(xml, u"header"));
            bands.footerBottomPt = XmlRead::twipsToPt(attribute(xml, u"footer"));
        }
        xml.skipCurrentElement();
    }
    context.bands = bands;
    context.builder.addPageBands(bands);
    return context.breaksAfterSections.value(index, true);
}

}

bool DocxReader::read(const ZipArchive &zip, DocumentBuilder &builder, QString *error)
{
    const QByteArray data = zip.read(QStringLiteral("word/document.xml"));
    if (data.isEmpty()) {
        if (error) *error = tr("The file has no readable document part.");
        return false;
    }

    DocxStyles styles;
    styles.load(zip);
    builder.setDefaultFont(styles.defaultText().family.value_or(QString()),
                           styles.defaultText().sizePt.value_or(0.0));

    Context context { zip, styles, builder, 0, scanSections(data, builder) };
    QXmlStreamReader xml(data);

    while (xml.readNextStartElement()) {
        if (xml.name() != u"document") { xml.skipCurrentElement(); continue; }

        while (xml.readNextStartElement()) {
            if (xml.name() != u"body") { xml.skipCurrentElement(); continue; }

            readBlocks(xml, context);
        }
    }

    if (xml.hasError()) {
        if (error) *error = tr("The document is damaged: %1").arg(xml.errorString());
        return false;
    }
    return true;
}
