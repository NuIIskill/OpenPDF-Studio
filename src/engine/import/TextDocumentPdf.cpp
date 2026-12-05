#include "engine/import/TextDocumentPdf.hpp"

#include "engine/import/DocumentBuilder.hpp"

#include <QAbstractTextDocumentLayout>
#include <QCoreApplication>
#include <QFileInfo>
#include <QPageLayout>
#include <QPainter>
#include <QPdfWriter>
#include <QHash>
#include <QList>
#include <QFont>
#include <QFontMetricsF>
#include <QPen>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#include <QTextOption>

#include <climits>
#include <tuple>

namespace {

constexpr int MaxPages = 5000;

// QFIXED_MAX: Qt lays out no further down than this many device pixels, and
// what would follow is left without a place.
constexpr double DeepestLayout = INT_MAX / 256;

QString tr(const char *text) { return QCoreApplication::translate("DocumentImport", text); }

}

namespace {

// Which page a fixed area belongs on is decided by the paragraph it was
// anchored to, because that is the only thing that survives a reflow.
QHash<int, QList<const DocumentBuilder::Decoration *>> decorationsByPage(
    QTextDocument *document, const QList<DocumentBuilder::Decoration> &decorations, const QSizeF &body, int pages)
{
    QHash<int, QList<const DocumentBuilder::Decoration *>> perPage;
    for (const DocumentBuilder::Decoration &decoration : decorations) {
        // A paragraph that holds nothing but shapes says nothing about where it
        // belongs: it is one point tall and lands on whichever side of a page
        // break the flow happens to leave it. The content it introduces decides
        // instead, which is the page the shapes were drawn for. That content
        // ends where the next page is forced to begin; with none before it,
        // the shapes stay with their own paragraph.
        const auto opensPage = [](const QTextBlock &b) {
            return b.blockFormat().pageBreakPolicy() & QTextFormat::PageBreak_AlwaysBefore;
        };
        QTextBlock anchor = document->findBlock(decoration.anchorPosition);
        if (decoration.afterPageBreak) {
            QTextBlock next = anchor.next();
            while (next.isValid() && !opensPage(next)) next = next.next();
            if (next.isValid()) anchor = next;
        }
        QTextBlock block = anchor;
        while (block.isValid() && block.text().trimmed().isEmpty()
               && block.next().isValid() && !opensPage(block.next()))
            block = block.next();
        if (block.text().trimmed().isEmpty()) block = anchor;

        const QRectF at = document->documentLayout()->blockBoundingRect(block);
        perPage[qBound(0, int(at.top() / body.height()), pages - 1)].append(&decoration);
    }
    return perPage;
}

// A line set tighter than its font reaches above its place, and the first
// line of a page can reach back onto the page before. A line belongs to the
// page that holds its middle; the page before stops just above it.
QList<double> pageEndsOf(QTextDocument *document, const QSizeF &body, int pages, double edge)
{
    QList<double> pageEnds;
    for (int page = 0; page < pages; ++page) pageEnds.append((page + 1) * body.height() - edge);
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const QTextLayout *lines = block.layout();
        if (!lines) continue;
        const QPointF at = document->documentLayout()->blockBoundingRect(block).topLeft();
        for (int i = 0; i < lines->lineCount(); ++i) {
            const QRectF line = lines->lineAt(i).rect().translated(at);
            const int top = int(line.top() / body.height());
            if (top >= 0 && top < pages && int(line.center().y() / body.height()) > top)
                pageEnds[top] = qMin(pageEnds[top], line.top() - edge);
        }
    }
    return pageEnds;
}

QList<QTextBlock> blocksWithLeaders(QTextDocument *document)
{
    QList<QTextBlock> blocks;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
        if (block.blockFormat().hasProperty(DocumentBuilder::LeaderProperty)) blocks.append(block);
    return blocks;
}

// Qt lays a tab out as an empty gap. Where the stop it runs up to has a
// leader, the gap of the lines between top and bottom is filled with it.
void drawLeaders(QPainter &painter, QTextDocument *document, const QTextBlock &block,
                 double top, double bottom)
{
    const QTextLayout *layout = block.layout();
    const QRectF bounds = document->documentLayout()->blockBoundingRect(block);
    if (!layout || bounds.bottom() < top || bounds.top() >= bottom) return;
    const QString leaders = block.blockFormat().stringProperty(DocumentBuilder::LeaderProperty);
    const QList<QTextOption::Tab> stops = block.blockFormat().tabPositions();
    const QPointF origin = bounds.topLeft();
    const double  scale  = painter.device()->logicalDpiX() / 96.0;
    const QString text   = block.text();

    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        const int begin = fragment.position() - block.position();
        for (int at = text.indexOf(u'\t', begin); at >= 0 && at < begin + fragment.length();
             at = text.indexOf(u'\t', at + 1)) {
            const QTextLine line = layout->lineForTextPosition(at);
            const double middle = origin.y() + line.y() + line.height() / 2.0;
            if (!line.isValid() || middle < top || middle >= bottom) continue;

            const double from = line.cursorToX(at), to = line.cursorToX(at + 1);
            qsizetype stop = 0;
            while (stop < stops.size() && stops[stop].position * scale <= from - line.x() + 1.0) ++stop;
            const QChar leader = stop < leaders.size() ? leaders[stop] : QChar(u' ');
            if (leader == u' ') continue;

            const QFont font(fragment.charFormat().font().resolve(document->defaultFont()),
                             painter.device());
            const double advance = QFontMetricsF(font).horizontalAdvance(leader);
            const int    count   = advance > 0.0 ? int((to - from) / advance) : 0;
            if (count <= 0) continue;
            const QBrush ink = fragment.charFormat().foreground();
            painter.setFont(font);
            painter.setPen(ink.style() == Qt::NoBrush ? QColor(Qt::black) : ink.color());
            painter.drawText(QPointF(origin.x() + to - count * advance,
                                     origin.y() + line.y() + line.ascent()),
                             QString(count, leader));
        }
    }
}

// The headers and footers of a page are those of the section its first paragraph is in.
QList<int> sectionOfPages(QTextDocument *document, const QList<DocumentBuilder::PageBands> &bands,
                          const QSizeF &body, int pages)
{
    QList<int> sections(pages, 0);
    if (bands.size() < 2) return sections;
    QList<int> firstPosition(pages, -1);
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const double top = document->documentLayout()->blockBoundingRect(block).top();
        const int page = qBound(0, int(top / body.height()), pages - 1);
        if (firstPosition[page] < 0) firstPosition[page] = block.position();
    }
    for (int page = 0; page < pages; ++page) {
        int section = page > 0 ? sections[page - 1] : 0;
        while (firstPosition[page] >= 0 && section + 1 < bands.size()
               && bands[section + 1].startPosition < firstPosition[page])
            ++section;
        sections[page] = section;
    }
    return sections;
}

struct BandPage {
    int                number;
    int                count;
    const QPageLayout &layout;
    QSizeF             body;
    double             toPixels;
};

// The text of a band that stands for a page number is set to this page's.
void fillPageFields(QTextDocument *document, const BandPage &page)
{
    QList<std::tuple<int, int, int>> fields;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const int kind = it.fragment().charFormat().intProperty(DocumentBuilder::FieldProperty);
            if (kind != 0) fields.prepend({ it.fragment().position(), it.fragment().length(), kind });
        }
    // From the back, so that the places before keep their positions.
    for (const auto &[position, length, kind] : std::as_const(fields)) {
        QTextCursor cursor(document);
        cursor.setPosition(position);
        cursor.setPosition(position + length, QTextCursor::KeepAnchor);
        const QTextCharFormat format = cursor.charFormat();
        cursor.insertText(QString::number(kind == int(DocumentBuilder::PageField::Page)
                                              ? page.number : page.count), format);
    }
}

void drawFloating(QPainter &painter, const DocumentBuilder::Floating &piece, QTextDocument *document,
                  const BandPage &page)
{
    QString text = piece.text;
    text.replace(QChar(DocumentBuilder::PageMark), QString::number(page.number));
    text.replace(QChar(DocumentBuilder::PagesMark), QString::number(page.count));

    QFont font = document->defaultFont();
    if (piece.style.family && !piece.style.family->isEmpty()) font.setFamilies({ *piece.style.family });
    if (piece.style.sizePt && *piece.style.sizePt > 0.0) font.setPointSizeF(*piece.style.sizePt);
    font.setBold(piece.style.bold.value_or(false));
    font.setItalic(piece.style.italic.value_or(false));
    const QFontMetricsF metrics(QFont(font, painter.device()));
    const double width = metrics.horizontalAdvance(text);

    // It hangs on the paragraph after it, or under the last one.
    const QTextBlock anchor = document->findBlock(piece.anchorPosition);
    const double top = (piece.anchorPosition >= 0 && anchor.isValid()
                            ? document->documentLayout()->blockBoundingRect(anchor).top()
                            : document->size().height())
                     + piece.place.yPt * page.toPixels;
    const double left = page.layout.margins(QPageLayout::Point).left();
    const double x = piece.place.xPt ? (*piece.place.xPt - (piece.place.fromPage ? left : 0.0)) * page.toPixels
                   : piece.place.align & Qt::AlignRight   ? page.body.width() - width
                   : piece.place.align & Qt::AlignHCenter ? (page.body.width() - width) / 2.0 : 0.0;
    painter.setFont(font);
    painter.setPen(piece.style.color && piece.style.color->isValid() ? *piece.style.color : QColor(Qt::black));
    painter.drawText(QPointF(x, top + metrics.ascent()), text);
}

void drawDecoration(QPainter &painter, const DocumentBuilder::Decoration *decoration, QTextDocument *document,
                    const QPointF &origin, double toPixels);

// A header hangs from its distance to the page's top edge, a footer stands on
// its distance to the bottom edge; both are as wide as the text.
void drawBand(QPainter &painter, QPdfWriter &writer, const DocumentBuilder &band, const BandPage &page,
              double edgePt, bool footer)
{
    QTextDocument *document = band.document();
    fillPageFields(document, page);
    document->documentLayout()->setPaintDevice(&writer);
    document->setTextWidth(page.body.width());

    const QMarginsF margins = page.layout.margins(QPageLayout::Point);
    const double pageHeightPt = page.layout.fullRect(QPageLayout::Point).height();
    const double top = footer ? (pageHeightPt - edgePt - margins.top()) * page.toPixels - document->size().height()
                              : (edgePt - margins.top()) * page.toPixels;

    for (const DocumentBuilder::Decoration &decoration : band.decorations())
        drawDecoration(painter, &decoration, document, QPointF(margins.left(), margins.top()), page.toPixels);

    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, Qt::black);
    painter.save();
    painter.translate(0, top);
    document->documentLayout()->draw(&painter, context);
    for (const QTextBlock &block : blocksWithLeaders(document))
        drawLeaders(painter, document, block, 0.0, document->size().height());
    for (const DocumentBuilder::Floating &piece : band.floatings())
        drawFloating(painter, piece, document, page);
    painter.restore();
}

void drawDecoration(QPainter &painter, const DocumentBuilder::Decoration *decoration, QTextDocument *document,
                    const QPointF &origin, double toPixels)
{
    const QRectF area(
        (decoration->pageRectPt.x() - origin.x()) * toPixels,
        (decoration->pageRectPt.y() - origin.y()) * toPixels,
        decoration->pageRectPt.width()  * toPixels,
        decoration->pageRectPt.height() * toPixels);

    if (!decoration->image.isNull()) {
        painter.drawImage(area, decoration->image);
    } else if (decoration->fill.isValid()) {
        painter.fillRect(area, decoration->fill);
    }
    if (decoration->stroke.isValid()) {
        painter.setPen(QPen(decoration->stroke, toPixels));
        painter.drawRect(area);
    }
    if (!decoration->text.isEmpty()) {
        const TextStyle &style = decoration->textStyle;
        QFont font = document->defaultFont();
        if (style.family && !style.family->isEmpty()) font.setFamily(*style.family);
        if (style.sizePt && *style.sizePt > 0.0) font.setPointSizeF(*style.sizePt);
        font.setBold(style.bold.value_or(false));
        font.setItalic(style.italic.value_or(false));
        font.setUnderline(style.underline.value_or(false));
        painter.setFont(font);
        painter.setPen(style.color && style.color->isValid() ? *style.color
                                                             : QColor(Qt::black));
        // The box is sized for the text it holds, so nothing is clipped
        // away and a line that runs long simply keeps going.
        painter.drawText(area, decoration->textAlign | Qt::TextDontClip,
                         decoration->text);
    }
}

}

// QTextDocument::print is deliberately not used: it lays out on a clone, and
// whether the images registered as resources survive that clone depends on the
// Qt version. The loop below is what print does anyway, minus the guessing.
bool TextDocumentPdf::write(const DocumentBuilder &builder, const WriteGrant &outPdfGrant,
                            QString *error, bool *tooLong)
{
    const QString outPdf = outPdfGrant.path();
    QTextDocument *document = builder.document();
    const QPageLayout layout = builder.pageLayout();
    const QList<DocumentBuilder::Decoration> &decorations = builder.decorations();
    if (!document) return false;

    QPdfWriter writer(outPdf);
    writer.setResolution(builder.resolution());
    writer.setPageLayout(layout);

    QPainter painter;
    if (!painter.begin(&writer)) {
        if (error) *error = tr("The PDF could not be written.");
        return false;
    }

    // Both lines have to come before anything asks for the page count: without
    // the paint device the document lays itself out against the screen.
    document->documentLayout()->setPaintDevice(&writer);
    document->setPageSize(writer.pageLayout()
                              .paintRectPixels(writer.resolution()).size());

    const QSizeF body  = document->pageSize();
    const int    pages = qMin(document->pageCount(), MaxPages);
    if (document->documentLayout()->documentSize().height() > DeepestLayout - body.height()) {
        painter.end();
        if (tooLong) *tooLong = true;
        if (error) *error = tr("The PDF could not be written.");
        return false;
    }

    const double toPixels = writer.resolution() / 72.0;
    const QPointF origin(layout.margins().left(), layout.margins().top());
    const QHash<int, QList<const DocumentBuilder::Decoration *>> perPage
        = decorationsByPage(document, decorations, body, pages);
    const QList<double> pageEnds = pageEndsOf(document, body, pages, toPixels);
    const QList<QTextBlock> leaderBlocks = blocksWithLeaders(document);
    const QList<int> sections = sectionOfPages(document, builder.pageBands(), body, pages);

    for (int page = 0; page < pages; ++page) {
        if (page > 0) writer.newPage();

        for (const DocumentBuilder::Decoration *decoration : perPage.value(page)) {
            drawDecoration(painter, decoration, document, origin, toPixels);
        }

        QAbstractTextDocumentLayout::PaintContext context;
        context.palette.setColor(QPalette::Text, Qt::black);
        // A paragraph is picked for a page when its rectangle touches it, and
        // that rectangle starts at its top margin. One that begins in the last
        // point of a page therefore gets painted here as well as on the page it
        // really belongs to, with its text landing in the bottom margin. The
        // last point is left out, where nothing can be visible anyway.
        context.clip = QRectF(0, page * body.height(),
                              body.width(), pageEnds[page] - page * body.height());

        painter.save();
        painter.translate(0, -page * body.height());
        document->documentLayout()->draw(&painter, context);
        for (const QTextBlock &block : leaderBlocks)
            drawLeaders(painter, document, block, page * body.height(), pageEnds[page]);
        painter.restore();

        if (builder.pageBands().isEmpty()) continue;
        const DocumentBuilder::PageBands &bands = builder.pageBands().at(sections[page]);
        const bool first = bands.firstPageDiffers && (page == 0 || sections[page - 1] != sections[page]);
        const bool even  = bands.evenPagesDiffer && page % 2 == 1;
        const BandPage at { page + 1, pages, layout, body, toPixels };
        if (DocumentBuilder *header = (first ? bands.firstHeader : even ? bands.evenHeader : bands.header).get())
            drawBand(painter, writer, *header, at, bands.headerTopPt, false);
        if (DocumentBuilder *footer = (first ? bands.firstFooter : even ? bands.evenFooter : bands.footer).get())
            drawBand(painter, writer, *footer, at, bands.footerBottomPt, true);
    }
    painter.end();

    if (QFileInfo(outPdf).size() <= 0) {
        if (error) *error = tr("The PDF could not be written.");
        return false;
    }
    return true;
}
