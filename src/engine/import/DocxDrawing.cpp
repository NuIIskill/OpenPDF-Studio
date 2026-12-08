#include "engine/import/DocxReaderParts.hpp"

#include "engine/import/XmlRead.hpp"
#include "engine/import/ZipArchive.hpp"

#include <QImage>
#include <QXmlStreamReader>

using XmlRead::attribute;

namespace {

QHash<QStringView, QStringView> vmlStyle(QStringView style)
{
    QHash<QStringView, QStringView> values;
    for (const QStringView part : style.tokenize(u';', Qt::SkipEmptyParts)) {
        const qsizetype colon = part.indexOf(u':');
        if (colon <= 0) continue;
        values.insert(part.left(colon).trimmed(), part.mid(colon + 1).trimmed());
    }
    return values;
}

/// What a drawing says about itself: where it sits, what it shows and the text box it may carry.
struct Drawing {
    QSizeF        size;
    QPointF       pagePosition;
    QString       relationshipId;
    QColor        fill;
    QColor        stroke;
    bool          anchored;
    bool          behindText;
    QString       boxText;
    TextStyle     boxStyle;
    Qt::Alignment boxAlign;
};

// A drawing carries its size and its relationship id somewhere below itself;
// which way round depends on whether it is inline, anchored or a legacy VML
// shape, so the whole subtree is scanned for the handful of elements that say
// something.
Drawing scanDrawing(QXmlStreamReader &xml)
{
    QSizeF  size;
    QPointF pagePosition;
    QString relationshipId;
    QColor  fill;
    QColor  stroke;
    bool    anchored   = false;
    bool    behindText = false;
    bool    horizontal = true;

    // A VML shape can carry a text box, and a document converted out of a PDF
    // is made almost entirely of those. Only the text and the first run's
    // formatting are taken; that is what such a box holds.
    QString       boxText;
    TextStyle     boxStyle;
    Qt::Alignment boxAlign = Qt::AlignLeft | Qt::AlignTop;
    bool          inTextBox = false;

    for (int depth = 1; depth > 0 && !xml.atEnd();) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::EndElement) { --depth; continue; }
        if (token != QXmlStreamReader::StartElement) continue;

        const QStringView name = xml.name();

        if (name == u"t" && inTextBox) {
            boxText += xml.readElementText();
            continue;
        }
        if (name == u"posOffset") {
            const double offset = XmlRead::emuToPt(xml.readElementText());
            if (horizontal) pagePosition.setX(offset);
            else            pagePosition.setY(offset);
            continue;               // the reader already sits on the closing tag
        }
        ++depth;

        if (name == u"textbox") {
            inTextBox = true;
        } else if (name == u"br" && inTextBox) {
            boxText += QLatin1Char('\n');
        } else if (name == u"jc" && inTextBox) {
            const QStringView value = attribute(xml, u"val");
            if (value == QStringView(u"center")) boxAlign = Qt::AlignHCenter | Qt::AlignTop;
            else if (value == QStringView(u"right") || value == QStringView(u"end"))
                boxAlign = Qt::AlignRight | Qt::AlignTop;
        } else if (name == u"rPr" && inTextBox && !boxStyle.sizePt) {
            boxStyle = DocxStyles::readRunProperties(xml);
            --depth;                 // readRunProperties consumed the element
        } else if (name == u"anchor") {
            anchored   = true;
            behindText = attribute(xml, u"behindDoc") == QStringView(u"1");
        } else if (name == u"positionH") {
            horizontal = true;
        } else if (name == u"positionV") {
            horizontal = false;
        } else if (name == u"extent") {
            size = QSizeF(XmlRead::emuToPt(attribute(xml, u"cx")),
                          XmlRead::emuToPt(attribute(xml, u"cy")));
        } else if (name == u"blip") {
            relationshipId = attribute(xml, u"embed").toString();
        } else if (name == u"imagedata") {
            relationshipId = attribute(xml, u"id").toString();
        } else if (name == u"rect" || name == u"roundrect" || name == u"oval"
                   || name == u"shape" || name == u"background") {
            const auto style = vmlStyle(attribute(xml, u"style"));
            const QSizeF shapeSize(XmlRead::odfLengthToPt(style.value(u"width")),
                                   XmlRead::odfLengthToPt(style.value(u"height")));
            if (!shapeSize.isEmpty()) {
                size = shapeSize;
                pagePosition = QPointF(XmlRead::odfLengthToPt(style.value(u"margin-left")),
                                       XmlRead::odfLengthToPt(style.value(u"margin-top")));
            }
            // A negative stacking order is Word's way of saying "behind the text".
            if (style.value(u"z-index").toDouble() < 0.0) {
                anchored   = true;
                behindText = true;
            }
            if (attribute(xml, u"filled") != QStringView(u"f"))
                fill = XmlRead::hexColor(attribute(xml, u"fillcolor"));
            if (attribute(xml, u"stroked") != QStringView(u"f"))
                stroke = XmlRead::hexColor(attribute(xml, u"strokecolor"));
        }
    }

    return { size, pagePosition, relationshipId, fill, stroke, anchored, behindText, boxText, boxStyle, boxAlign };
}

}

void DocxParts::readDrawing(QXmlStreamReader &xml, Context &context)
{
    const auto [size, pagePosition, relationshipId, fill, stroke, anchored, behindText, boxText, boxStyle, boxAlign]
        = scanDrawing(xml);

    QImage image;
    if (!relationshipId.isEmpty()) {
        QString target = relationTarget(context, relationshipId);
        while (target.startsWith(QLatin1String("../"))) target = target.mid(3);
        if (target.startsWith(QLatin1Char('/'))) target = target.mid(1);
        else if (!target.isEmpty())              target.prepend(QStringLiteral("word/"));
        if (!target.isEmpty()) image.loadFromData(context.zip.read(target));
    }

    // Anything that sits behind the text is placed on the page, not in the flow:
    // putting it in the flow would push the real content around, and leaving it
    // out drops the panels and bands a designed document is made of.
    if (anchored || !boxText.isEmpty()) {
        DocumentBuilder::Decoration decoration;
        decoration.pageRectPt = QRectF(pagePosition, size);
        decoration.fill       = fill;
        decoration.stroke     = stroke;
        decoration.text       = boxText;
        decoration.textStyle  = context.styles.themed(boxStyle);
        decoration.textAlign  = boxAlign;
        if (behindText) decoration.image = image;
        context.builder.addDecoration(decoration);

        // A wide band flush with the top edge is a page header: the paragraph
        // it hangs on is the one that opens that page.
        if (behindText && fill.isValid() && pagePosition.y() <= 1.0
                && size.width() >= 200.0 && size.height() >= 4.0)
            context.builder.markPageStart();
        if (!behindText && !image.isNull()) context.builder.appendImage(image, size);
        return;
    }

    if (!image.isNull()) context.builder.appendImage(image, size);
}
