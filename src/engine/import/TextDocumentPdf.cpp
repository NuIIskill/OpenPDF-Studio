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
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPen>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#include <QTextList>
#include <QTextOption>

#include <algorithm>
#include <climits>
#include <memory>
#include <optional>
#include <tuple>

namespace {

constexpr int MaxPages = 5000;

// QFIXED_MAX: Qt lays out no further down than this many device pixels, and
// what would follow is left without a place.
constexpr double DeepestLayout = INT_MAX / 256;

QString tr(const char *text) { return QCoreApplication::translate("TextDocumentPdf", text); }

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

// The page a line that starts here is drawn on.
int pageOfTop(double top, const QSizeF &body, const QList<double> &pageEnds)
{
    const int page = qBound(0, int(top / body.height()), int(pageEnds.size()) - 1);
    return top > pageEnds[page] && page + 1 < pageEnds.size() ? page + 1 : page;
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

// A paragraph that is drawn by hand on a page, with the place its lines are counted from.
struct Carried {
    QTextBlock block;
    QPointF    origin;
};

// Qt draws one line too many of a paragraph that began on an earlier page, the
// last one above the page, and fills a shaded one over the page's edge. These
// are left out of its drawing and done by hand.
QHash<int, QList<Carried>> carriedByPage(QTextDocument *document, const QSizeF &body,
                                         const QList<double> &pageEnds)
{
    QHash<int, QList<Carried>> perPage;
    const int pages = pageEnds.size();
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const QTextLayout *lines = block.layout();
        if (!lines || lines->lineCount() == 0) continue;
        const QRectF bounds = document->documentLayout()->blockBoundingRect(block);
        const int begins = pageOfTop(bounds.top() + lines->lineAt(0).y(), body, pageEnds);
        const int ends   = qMin(int(bounds.bottom() / body.height()), pages - 1);
        // The marker of a list item is Qt's to draw, on the page the item begins.
        const bool shaded = block.blockFormat().background().style() != Qt::NoBrush && !block.textList();
        for (int page = shaded && ends > begins ? begins : begins + 1; page <= ends; ++page)
            perPage[page].append({ block, bounds.topLeft() });
    }
    return perPage;
}

// What the main text needs to be drawn page by page.
struct PageText {
    QSizeF                     body;
    QList<double>              ends;
    QList<QTextBlock>          leaders;
    QHash<int, QList<Carried>> carried;
};

void drawCarried(QPainter &painter, const Carried &paragraph, const PageText &text, int page)
{
    const QTextLayout *lines = paragraph.block.layout();
    const QBrush fill = paragraph.block.blockFormat().background();
    const QRectF filled = lines->boundingRect().translated(paragraph.origin);
    const QRectF onPage(filled.left(), page * text.body.height(), filled.width(), text.body.height());
    if (fill.style() != Qt::NoBrush) painter.fillRect(filled & onPage, fill);

    painter.setPen(Qt::black);
    for (int i = 0; i < lines->lineCount(); ++i) {
        const double top = paragraph.origin.y() + lines->lineAt(i).y();
        if ((page == 0 || top > text.ends[page - 1]) && top <= text.ends[page])
            lines->lineAt(i).draw(&painter, paragraph.origin);
    }
}

void drawTextOfPage(QPainter &painter, QTextDocument *document, const PageText &text, int page)
{
    const double top = page * text.body.height();
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, Qt::black);
    // A paragraph is picked for a page when its rectangle touches it, and
    // that rectangle starts at its top margin. One that begins in the last
    // point of a page therefore gets painted here as well as on the page it
    // really belongs to, with its text landing in the bottom margin. The
    // last point is left out, where nothing can be visible anyway.
    context.clip = QRectF(0, top, text.body.width(), text.ends[page] - top);

    const QList<Carried> carried = text.carried.value(page);
    const auto show = [&carried](bool visible) {
        for (Carried paragraph : carried) paragraph.block.setVisible(visible);
    };
    painter.save();
    painter.translate(0, -top);
    show(false);
    document->documentLayout()->draw(&painter, context);
    show(true);
    for (const Carried &paragraph : carried) drawCarried(painter, paragraph, text, page);
    for (const QTextBlock &block : text.leaders)
        drawLeaders(painter, document, block, top, text.ends[page]);
    painter.restore();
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

// What a header or footer has to know of the page it is drawn on.
struct BandPage {
    int                number;
    int                count;
    int                sectionCount;
    NumberText::Format format;
    const QPageLayout &layout;
    QSizeF             body;
    double             toPixels;
};

// The number every page shows: counted on, or started anew where its section says so.
QList<int> numbersOfPages(const QList<int> &sections, const QList<DocumentBuilder::PageBands> &bands)
{
    QList<int> numbers;
    for (int page = 0; page < sections.size(); ++page) {
        const bool first = page == 0 || sections[page - 1] != sections[page];
        const std::optional<int> start = bands.isEmpty() ? std::nullopt : bands[sections[page]].firstNumber;
        numbers.append(first && start ? *start : page > 0 ? numbers.last() + 1 : 1);
    }
    return numbers;
}

// The text of a band that stands for a page number is set to this page's.
void fillPageFields(QTextDocument *document, const BandPage &page)
{
    QList<std::tuple<int, int, int>> fields;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next())
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const int field = it.fragment().charFormat().intProperty(DocumentBuilder::FieldProperty);
            if (field != 0) fields.prepend({ it.fragment().position(), it.fragment().length(), field });
        }
    // From the back, so that the places before keep their positions.
    for (const auto &[position, length, field] : std::as_const(fields)) {
        const auto kind = DocumentBuilder::PageField(field % DocumentBuilder::FieldFormats);
        const int  own  = field / DocumentBuilder::FieldFormats;
        const bool isPage = kind == DocumentBuilder::PageField::Page;
        const int  value  = isPage ? page.number
                          : kind == DocumentBuilder::PageField::Pages ? page.count : page.sectionCount;
        const NumberText::Format format = own > 0 ? NumberText::Format(own - 1)
                                        : isPage ? page.format : NumberText::Format::Decimal;
        QTextCursor cursor(document);
        cursor.setPosition(position);
        cursor.setPosition(position + length, QTextCursor::KeepAnchor);
        const QTextCharFormat look = cursor.charFormat();
        cursor.insertText(NumberText::of(value, format), look);
    }
}

void drawDecoration(QPainter &painter, const DocumentBuilder::Decoration *decoration, QTextDocument *document,
                    const QPointF &origin, double toPixels);

// Draws a document of its own, a band or a frame, with its top left corner at the place given.
void drawPiece(QPainter &painter, QTextDocument *document, const QPointF &at)
{
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, Qt::black);
    painter.save();
    painter.translate(at);
    document->documentLayout()->draw(&painter, context);
    for (const QTextBlock &block : blocksWithLeaders(document))
        drawLeaders(painter, document, block, 0.0, document->size().height());
    painter.restore();
}

// Where the paragraph a frame hangs on begins, or the end of the text without one.
double anchorTop(QTextDocument *beside, const DocumentBuilder::Floating &piece)
{
    const QTextBlock anchor = beside->findBlock(piece.anchorPosition);
    return piece.anchorPosition >= 0 && anchor.isValid()
         ? beside->documentLayout()->blockBoundingRect(anchor).top() : beside->size().height();
}

// A frame is as wide as Word made it or as its text. Its y counts from the top given.
QRectF placeOfFloating(QPdfWriter &writer, const DocumentBuilder::Floating &piece, double top,
                       const BandPage &page)
{
    QTextDocument *content = piece.content->document();
    fillPageFields(content, page);
    content->documentLayout()->setPaintDevice(&writer);
    content->setTextWidth(piece.place.widthPt ? *piece.place.widthPt * page.toPixels : -1);
    const double width = piece.place.widthPt ? content->textWidth() : content->idealWidth();

    const QMarginsF margins = page.layout.margins(QPageLayout::Point);
    const double left = piece.place.leftPt(width / page.toPixels, page.body.width() / page.toPixels,
                                           margins.left(), margins.right());
    return QRectF(left * page.toPixels, top + piece.place.yPt.value_or(0.0) * page.toPixels,
                  width, content->size().height());
}

// The frames of the text that have a place of their own, by the page of the paragraph they hang on.
QHash<int, QList<const DocumentBuilder::Floating *>> floatingsByPage(
    QTextDocument *document, const QList<DocumentBuilder::Floating> &floatings, const QSizeF &body,
    const QList<double> &pageEnds)
{
    QHash<int, QList<const DocumentBuilder::Floating *>> perPage;
    for (const DocumentBuilder::Floating &piece : floatings)
        perPage[pageOfTop(anchorTop(document, piece), body, pageEnds)].append(&piece);
    return perPage;
}

// Where such a frame stands on its page, counted from where that page's text
// begins. Down the page it counts from its paragraph, from where the text
// begins or from the page's edge, and in the last two it can be aligned.
QRectF placeOfFloatingOfText(QPdfWriter &writer, const DocumentBuilder::Floating &piece,
                             QTextDocument *document, int index, const BandPage &page)
{
    const FramePlace &place = piece.place;
    if (place.down == FramePlace::Anchor::Text)
        return placeOfFloating(writer, piece, anchorTop(document, piece) - index * page.body.height(), page);

    const bool   fromPage = place.down == FramePlace::Anchor::Page;
    const double from = fromPage ? -page.layout.margins(QPageLayout::Point).top() * page.toPixels : 0.0;
    const double room = fromPage ? page.layout.fullRect(QPageLayout::Point).height() * page.toPixels
                                 : page.body.height();
    QRectF at = placeOfFloating(writer, piece, from, page);
    const double height = qMax(at.height(), place.heightPt.value_or(0.0) * page.toPixels);
    if (!place.yPt && (place.align & Qt::AlignBottom))  at.moveTop(from + room - height);
    if (!place.yPt && (place.align & Qt::AlignVCenter)) at.moveTop(from + (room - height) / 2.0);
    return at;
}

// Whether a frame with a fixed place on its page stands on text of the document there.
bool framesStandOnText(QTextDocument *document, QPdfWriter &writer, const BandPage &page,
                       const QHash<int, QList<const DocumentBuilder::Floating *>> &floatings)
{
    QList<QRectF> frames;
    for (auto it = floatings.cbegin(); it != floatings.cend(); ++it)
        for (const DocumentBuilder::Floating *piece : it.value())
            if (piece->place.down != FramePlace::Anchor::Text)
                frames.append(placeOfFloatingOfText(writer, *piece, document, it.key(), page)
                                  .translated(0.0, it.key() * page.body.height())
                                  .adjusted(page.toPixels, page.toPixels, -page.toPixels, -page.toPixels));
    if (frames.isEmpty()) return false;

    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        const QTextLayout *lines = block.layout();
        if (!lines || block.length() <= 1) continue;
        const QPointF origin = document->documentLayout()->blockBoundingRect(block).topLeft();
        for (int i = 0; i < lines->lineCount(); ++i) {
            const QRectF inked = lines->lineAt(i).naturalTextRect().translated(origin);
            for (const QRectF &frame : std::as_const(frames))
                if (inked.width() >= page.toPixels && frame.intersects(inked)) return true;
        }
    }
    return false;
}

double bandHeightPt(const std::shared_ptr<DocumentBuilder> &band, QPdfWriter &writer, double width)
{
    if (!band) return 0.0;
    band->document()->documentLayout()->setPaintDevice(&writer);
    band->document()->setTextWidth(width);
    return band->document()->size().height() * 72.0 / writer.resolution();
}

// A header or footer that needs more than its margin leaves takes it from the
// text, on every page alike: the document is laid out for one page.
QPageLayout layoutWithBands(const DocumentBuilder &builder, QPdfWriter &writer)
{
    QPageLayout layout = builder.pageLayout();
    writer.setPageLayout(layout);
    const double width = writer.pageLayout().paintRectPixels(writer.resolution()).width();
    QMarginsF margins = layout.margins(QPageLayout::Point);
    for (const DocumentBuilder::PageBands &bands : builder.pageBands()) {
        for (const auto &header : { bands.header, bands.firstHeader, bands.evenHeader })
            if (header)
                margins.setTop(qMax(margins.top(), bands.headerTopPt + qMax(
                    bands.headerRoomPt, bandHeightPt(header, writer, width) + bands.headerGapPt)));
        for (const auto &footer : { bands.footer, bands.firstFooter, bands.evenFooter })
            if (footer)
                margins.setBottom(qMax(margins.bottom(), bands.footerBottomPt + qMax(
                    bands.footerRoomPt, bandHeightPt(footer, writer, width) + bands.footerGapPt)));
    }
    layout.setMargins(margins);
    return layout;
}

// A header hangs from its distance to the page's top edge. A footer stands on
// its distance to the bottom edge, or hangs under the text. Both are as wide as the text.
void drawBand(QPainter &painter, QPdfWriter &writer, const DocumentBuilder &band, const BandPage &page,
              const DocumentBuilder::PageBands &bands, bool footer)
{
    QTextDocument *document = band.document();
    fillPageFields(document, page);
    document->documentLayout()->setPaintDevice(&writer);
    document->setTextWidth(page.body.width());

    const QMarginsF margins = page.layout.margins(QPageLayout::Point);
    const double pageHeightPt = page.layout.fullRect(QPageLayout::Point).height();
    const double topPt = !footer ? bands.headerTopPt - margins.top()
                       : bands.footerHangs ? pageHeightPt - margins.bottom() - margins.top() + bands.footerGapPt
                       : pageHeightPt - bands.footerBottomPt - margins.top()
                             - document->size().height() / page.toPixels;

    for (const DocumentBuilder::Decoration &decoration : band.decorations())
        drawDecoration(painter, &decoration, document, QPointF(margins.left(), margins.top()), page.toPixels);
    drawPiece(painter, document, QPointF(0.0, topPt * page.toPixels));
    painter.save();
    painter.translate(0.0, topPt * page.toPixels);
    for (const DocumentBuilder::Floating &piece : band.floatings())
        drawPiece(painter, piece.content->document(),
                  placeOfFloating(writer, piece, anchorTop(document, piece), page).topLeft());
    painter.restore();
}

// Qt writes bold text twice where the bold face belongs to a variable font, but not one weight below it.
QFont::Weight boldOf(const QString &family)
{
    static thread_local QHash<QString, QFont::Weight> known;
    const auto found = known.constFind(family);
    if (found != known.cend()) return *found;
    const QStringList styles = QFontDatabase::styles(family);
    const bool own = std::any_of(styles.cbegin(), styles.cend(),
                                 [&](const QString &style) { return QFontDatabase::bold(family, style); });
    return *known.insert(family, own ? QFont::Weight(QFont::Bold - 1) : QFont::Bold);
}

void drawDecoration(QPainter &painter, const DocumentBuilder::Decoration *decoration, QTextDocument *document,
                    const QPointF &origin, double toPixels)
{
    const auto onPage = [&](const QRectF &rect) {
        return QRectF((rect.x() - origin.x()) * toPixels, (rect.y() - origin.y()) * toPixels,
                      rect.width() * toPixels, rect.height() * toPixels);
    };
    const QRectF area = onPage(decoration->pageRectPt);
    const bool placed = decoration->clipPt || decoration->turn != 0.0;
    if (placed) painter.save();
    if (decoration->turn != 0.0) {
        const QPointF pivot = onPage(QRectF(decoration->pivotPt, QSizeF())).topLeft();
        painter.translate(pivot);
        painter.rotate(-decoration->turn);
        painter.translate(-pivot);
    }
    if (decoration->clipPt) painter.setClipRect(onPage(*decoration->clipPt));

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
        font.setWeight(style.bold.value_or(false) ? boldOf(font.family()) : QFont::Normal);
        font.setItalic(style.italic.value_or(false));
        font.setUnderline(style.underline.value_or(false));
        font.setStrikeOut(style.strikeOut.value_or(false));
        painter.setFont(font);
        painter.setPen(style.color && style.color->isValid() ? *style.color
                                                             : QColor(Qt::black));
        // The box is sized for the text it holds, so nothing is clipped
        // away and a line that runs long simply keeps going.
        painter.drawText(area, decoration->textAlign | Qt::TextDontClip,
                         decoration->text);
    }
    if (placed) painter.restore();
}

// A document of fixed pages: each on its own paper, its decorations and nothing else.
bool writeFixedPages(const DocumentBuilder &builder, QPdfWriter &writer)
{
    const auto paperOf = [](const QSizeF &paper) {
        return QPageLayout(QPageSize(paper, QPageSize::Point, QString(), QPageSize::ExactMatch),
                           QPageLayout::Portrait, QMarginsF(), QPageLayout::Point);
    };
    const QList<QSizeF> &pages = builder.fixedPages();
    const QList<DocumentBuilder::Decoration> &decorations = builder.decorations();
    writer.setPageLayout(paperOf(pages.first()));
    QPainter painter;
    if (!painter.begin(&writer)) return false;
    qsizetype next = 0;
    for (int page = 0; page < pages.size(); ++page) {
        if (page > 0) {
            writer.setPageLayout(paperOf(pages[page]));
            writer.newPage();
        }
        for (; next < decorations.size() && decorations[next].fixedPage == page; ++next)
            drawDecoration(painter, &decorations[next], builder.document(), QPointF(), writer.resolution() / 72.0);
    }
    return painter.end();
}

}

// QTextDocument::print is deliberately not used: it lays out on a clone, and
// whether the images registered as resources survive that clone depends on the
// Qt version. The loop below is what print does anyway, minus the guessing.
bool TextDocumentPdf::write(const DocumentBuilder &builder, const WriteGrant &outPdfGrant,
                            QString *error, bool *tooLong, bool *framesOnText)
{
    const QString outPdf = outPdfGrant.path();
    QTextDocument *document = builder.document();
    const QList<DocumentBuilder::Decoration> &decorations = builder.decorations();
    if (!document) return false;

    QPdfWriter writer(outPdf);
    writer.setResolution(builder.resolution());
    if (!builder.fixedPages().isEmpty()) {
        const bool written = writeFixedPages(builder, writer) && QFileInfo(outPdf).size() > 0;
        if (!written && error) *error = tr("The PDF could not be written.");
        return written;
    }
    const QPageLayout layout = layoutWithBands(builder, writer);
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
    const PageText text { body, pageEnds, blocksWithLeaders(document), carriedByPage(document, body, pageEnds) };
    const QList<int> sections = sectionOfPages(document, builder.pageBands(), body, pages);
    const QList<int> numbers  = numbersOfPages(sections, builder.pageBands());
    const QHash<int, QList<const DocumentBuilder::Floating *>> floatings
        = floatingsByPage(document, builder.floatings(), body, pageEnds);
    if (framesOnText && framesStandOnText(document, writer, { 0, pages, 0, NumberText::Format::Decimal,
                                                              layout, body, toPixels }, floatings)) {
        painter.end();
        *framesOnText = true;
        if (error) *error = tr("The PDF could not be written.");
        return false;
    }

    for (int page = 0; page < pages; ++page) {
        if (page > 0) writer.newPage();

        for (const DocumentBuilder::Decoration *decoration : perPage.value(page)) {
            drawDecoration(painter, decoration, document, origin, toPixels);
        }

        drawTextOfPage(painter, document, text, page);

        const DocumentBuilder::PageBands bands = builder.pageBands().value(sections[page]);
        const BandPage at { numbers[page], pages, int(sections.count(sections[page])),
                            bands.numberFormat, layout, body, toPixels };
        for (const DocumentBuilder::Floating *piece : floatings.value(page))
            drawPiece(painter, piece->content->document(),
                      placeOfFloatingOfText(writer, *piece, document, page, at).topLeft());

        const bool first = bands.firstPageDiffers && (page == 0 || sections[page - 1] != sections[page]);
        const bool even  = bands.evenPagesDiffer && numbers[page] % 2 == 0;
        if (DocumentBuilder *header = (first ? bands.firstHeader : even ? bands.evenHeader : bands.header).get())
            drawBand(painter, writer, *header, at, bands, false);
        if (DocumentBuilder *footer = (first ? bands.firstFooter : even ? bands.evenFooter : bands.footer).get())
            drawBand(painter, writer, *footer, at, bands, true);
    }
    painter.end();

    if (QFileInfo(outPdf).size() <= 0) {
        if (error) *error = tr("The PDF could not be written.");
        return false;
    }
    return true;
}
