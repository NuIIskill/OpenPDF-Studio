#include "engine/import/DocumentBuilder.hpp"

#include "engine/document/BigEndian.hpp"

#include <QFont>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QPageSize>
#include <QRawFont>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextList>
#include <QTextOption>
#include <QTextTable>
#include <QFontMetricsF>
#include <QTextTableCell>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr double DefaultPageWidthPt  = 595.0;
constexpr double DefaultPageHeightPt = 842.0;
constexpr double DefaultMarginPt     = 56.7;   // 2 cm

// The line height of an empty paragraph that should take no room; none at all
// would count as not set.
constexpr double SlimLine = 0.01;

// Qt drops a border thinner than one unit, so a hairline still has to ask for
// a whole one. Measured, and pinned by .claude/testing/builder_units_smoke.cpp.
qreal borderWidth(double points)
{
    if (points <= 0.0) return 0.0;
    return qMax(1.0, DocumentBuilder::pt2scaled(points));
}

// Ligatures are turned off for the whole document. Qt writes a ligature into
// the PDF as one glyph without a character mapping behind it, so "starting"
// comes back out of the file as "star" and "ng": unsearchable, and wrong as
// soon as anyone copies it. One glyph per character is worth more here than
// the typography.
const QMap<QFont::Tag, quint32> &noLigatures()
{
    static const QMap<QFont::Tag, quint32> features {
        { QFont::Tag("liga"), 0 },
        { QFont::Tag("clig"), 0 },
        { QFont::Tag("dlig"), 0 },
        { QFont::Tag("hlig"), 0 },
    };
    return features;
}

struct TableState {
    QTextTable *table           { nullptr };
    int         columns         { 0 };
    int         row             { -1 };
    int         column          { -1 };
    double      rowMinimumPt    { 0.0 };
    bool        cellNeedsHeight { false };
};

}

struct DocumentBuilder::Private {
    std::unique_ptr<QTextDocument> document;
    std::unique_ptr<QTextCursor>   cursor;

    QSizeF    pageSizePt { DefaultPageWidthPt, DefaultPageHeightPt };
    QMarginsF marginsPt  { DefaultMarginPt, DefaultMarginPt,
                           DefaultMarginPt, DefaultMarginPt };

    // The cursor sits on an empty block that the next paragraph should take
    // over instead of inserting one of its own.
    bool emptyBlockReady { true };
    bool breakBeforeNext { false };

    int resolution { Resolution };
    double device(double points) const { return points * resolution / 72.0; }

    QStringList targets;
    PageField field { PageField::None };
    std::optional<NumberText::Format> fieldFormat;
    QList<Floating> floatings;
    QList<PageBands> pageBands;
    QHash<QString, double> leadingShares;
    double leadingShare(const QFont &stated);

    QList<Decoration>   decorations;
    QList<QSizeF>       fixedPages;
    QList<TableState>   tables;
    QList<QTextList *>  lists;
    std::optional<ListStyle> currentList;
    int imageCount { 0 };

    // A frame in the text: the one the next paragraph belongs to, and the one
    // the cursor is in.
    std::optional<FramePlace> frameAhead;
    QTextFrame *frame { nullptr };
    FramePlace  framePlace;
    // The space under the paragraph before the frame, which Qt drops there.
    double      spaceAboveFrame { 0.0 };
    // The width the frames since the last paragraph of the text take up side by side.
    double      floatedPt { 0.0 };
    bool        framesBesideText { false };
    double textWidthPt() const { return pageSizePt.width() - marginsPt.left() - marginsPt.right(); }
    double frameLeftPt(const FramePlace &place) const;
    std::optional<FramePlace> settleFrame();
    void openFrame(const FramePlace &place);
    void closeFrame();
};

namespace {

// How wide the paragraphs of a frame are when nothing makes them wrap.
double naturalWidthPt(const QTextFrame *frame, const QFont &base)
{
    double widest = 0.0;
    for (QTextFrame::iterator it = frame->begin(); !it.atEnd(); ++it) {
        const QTextBlock block = it.currentBlock();
        double width = 0.0;
        for (QTextBlock::iterator run = block.begin(); !run.atEnd(); ++run) {
            // Measured on a font of a thousand pixels, which no screen's resolution alters.
            QFont font = run.fragment().charFormat().font().resolve(base);
            const double size = font.pointSizeF();
            font.setPixelSize(1000);
            width += QFontMetricsF(font).horizontalAdvance(run.fragment().text()) * size / 1000.0;
        }
        widest = qMax(widest, width);
    }
    return widest;
}

}

double DocumentBuilder::Private::frameLeftPt(const FramePlace &place) const
{
    return place.leftPt(place.widthPt.value_or(0.0), textWidthPt(), marginsPt.left(), marginsPt.right());
}

// The paragraph that starts now enters, keeps or leaves the frame in the text.
std::optional<FramePlace> DocumentBuilder::Private::settleFrame()
{
    std::optional<FramePlace> wanted = std::exchange(frameAhead, std::nullopt);
    if (frame && !(wanted && *wanted == framePlace)) closeFrame();
    if (!wanted) floatedPt = 0.0;
    if (wanted && wanted->wraps && !frame) {
        // Qt sets frames side by side whether there is room or not: one that
        // no longer fits beside those before it stands between the paragraphs.
        const double width = wanted->widthPt.value_or(textWidthPt());
        if (floatedPt > 0.0 && floatedPt + width > textWidthPt()) {
            wanted->wraps = false;
        } else {
            openFrame(*wanted);
            floatedPt += width + wanted->gapPt;
        }
    }
    return wanted;
}

void DocumentBuilder::Private::openFrame(const FramePlace &place)
{
    const bool   known   = place.widthPt.has_value();
    const double left    = known || place.xPt ? qMax(0.0, frameLeftPt(place)) : 0.0;
    const double right   = known ? qMax(0.0, textWidthPt() - left - *place.widthPt) : 0.0;
    const bool   atRight = known ? left > right : !place.xPt && (place.align & Qt::AlignRight);

    QTextFrameFormat format;
    format.setPosition(atRight ? QTextFrameFormat::FloatRight : QTextFrameFormat::FloatLeft);
    format.setLeftMargin(pt2scaled(atRight ? place.gapPt : left));
    format.setRightMargin(pt2scaled(atRight ? right : place.gapPt));
    if (known) format.setWidth(pt2scaled(*place.widthPt) + format.leftMargin() + format.rightMargin());
    spaceAboveFrame = emptyBlockReady ? 0.0 : cursor->blockFormat().bottomMargin();
    format.setTopMargin(spaceAboveFrame);

    // An empty paragraph the cursor waits on stays above the frame, as good as
    // no line, and a page break that is due falls before it.
    if (breakBeforeNext && !emptyBlockReady) cursor->insertBlock();
    if (breakBeforeNext || emptyBlockReady) {
        QTextBlockFormat slim;
        slim.setLineHeight(SlimLine, QTextBlockFormat::FixedHeight);
        if (breakBeforeNext) slim.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        cursor->setBlockFormat(slim);
        breakBeforeNext = false;
    }
    frame      = cursor->insertFrame(format);
    framePlace = place;
    emptyBlockReady = true;
    currentList.reset();
    lists.clear();
}

void DocumentBuilder::Private::closeFrame()
{
    // Without a width of its own a frame is as wide as its text.
    if (!framePlace.widthPt) {
        QTextFrameFormat format = frame->frameFormat();
        format.setWidth(pt2scaled(naturalWidthPt(frame, document->defaultFont()) + 1.0)
                        + format.leftMargin() + format.rightMargin());
        frame->setFrameFormat(format);
    }
    // Qt gives the paragraph after a frame no space above it. An empty
    // paragraph, as good as no line, stands in between and hands on the space
    // of the paragraph before the frame.
    QTextBlockFormat slim;
    slim.setLineHeight(SlimLine, QTextBlockFormat::FixedHeight);
    slim.setBottomMargin(spaceAboveFrame);
    cursor->setPosition(frame->lastPosition() + 1);
    cursor->setBlockFormat(slim);
    frame = nullptr;
    emptyBlockReady = false;
    currentList.reset();
    lists.clear();
}

// Word and LibreOffice set a line as tall as the font's Windows ascent and
// descent plus its external leading, the way GDI works that out. Qt sets it
// without the leading: what the leading adds, as a share of Qt's line.
double DocumentBuilder::Private::leadingShare(const QFont &stated)
{
    const QFont font = stated.resolve(document->defaultFont());
    const QString key = font.families().join(u',') + QString::number(font.weight())
                      + (font.italic() ? u'i' : u'n');
    const auto known = leadingShares.constFind(key);
    if (known != leadingShares.cend()) return *known;

    const QRawFont raw = QRawFont::fromFont(font);
    const QByteArray hhea = raw.fontTable("hhea"), os2 = raw.fontTable("OS/2");
    double share = 0.0;
    // With the typographic metrics chosen (fsSelection bit 7) Qt counts the leading itself.
    if (hhea.size() >= 10 && os2.size() >= 78 && !(BigEndian::u16(os2, 62) & 0x80)) {
        const int line    = BigEndian::u16(os2, 74) + BigEndian::u16(os2, 76);
        const int inner   = qint16(BigEndian::u16(hhea, 4)) - qint16(BigEndian::u16(hhea, 6));
        const int leading = qint16(BigEndian::u16(hhea, 8)) - (line - inner);
        if (line > 0 && leading > 0) share = double(leading) / line;
    }
    leadingShares.insert(key, share);
    return share;
}

DocumentBuilder::DocumentBuilder(int resolution) : d(std::make_unique<Private>())
{
    d->resolution = resolution;
    d->document = std::make_unique<QTextDocument>();
    d->document->setDocumentMargin(0);
    d->document->setUndoRedoEnabled(false);
    d->cursor = std::make_unique<QTextCursor>(d->document.get());
}

DocumentBuilder::~DocumentBuilder() = default;

int DocumentBuilder::resolution() const { return d->resolution; }

QTextDocument *DocumentBuilder::document() const { return d->document.get(); }

QPageLayout DocumentBuilder::pageLayout() const
{
    return QPageLayout(QPageSize(d->pageSizePt, QPageSize::Point, QString(),
                                 QPageSize::ExactMatch),
                       QPageLayout::Portrait, d->marginsPt, QPageLayout::Point);
}

void DocumentBuilder::setPageSizePt(const QSizeF &size)
{
    if (size.width() > 1.0 && size.height() > 1.0) d->pageSizePt = size;
}

void DocumentBuilder::setMarginsPt(const QMarginsF &margins)
{
    d->marginsPt = margins;
}

void DocumentBuilder::setDefaultFont(const QString &family, double sizePt)
{
    QFont font = d->document->defaultFont();
    if (!family.isEmpty()) font.setFamily(family);
    if (sizePt > 0.0)      font.setPointSizeF(sizePt);
    font.setStyleHint(QFont::SansSerif);
    for (auto it = noLigatures().cbegin(); it != noLigatures().cend(); ++it)
        font.setFeature(it.key(), it.value());
    d->document->setDefaultFont(font);
}

namespace {

// Qt measures a stop from where the line begins, in units it scales itself.
void setTabStops(QTextBlockFormat &format, const BlockStyle &block)
{
    const double left  = block.leftIndentPt.value_or(0.0);
    const double first = block.firstLineIndentPt.value_or(0.0);
    QList<TabStop> stops = block.tabs;
    // A hanging first line has a stop where the lines under it begin.
    if (first < 0.0) stops.append(TabStop { left, TabStop::Kind::Left, QChar(), false });
    for (TabStop &stop : stops) stop.positionPt -= first + (stop.fromIndent ? 0.0 : left);
    std::sort(stops.begin(), stops.end(), [](const TabStop &a, const TabStop &b) {
        return a.positionPt < b.positionPt;
    });

    QList<QTextOption::Tab> tabs;
    QString leaders;
    for (const TabStop &stop : std::as_const(stops)) {
        if (stop.kind == TabStop::Kind::Clear || stop.positionPt <= 0.0) continue;
        const QTextOption::TabType type = stop.kind == TabStop::Kind::Right ? QTextOption::RightTab
                                        : stop.kind == TabStop::Kind::Center ? QTextOption::CenterTab
                                                                             : QTextOption::LeftTab;
        tabs.append(QTextOption::Tab(DocumentBuilder::pt2scaled(stop.positionPt), type));
        leaders.append(stop.leader.isNull() ? QChar(u' ') : stop.leader);
    }
    if (tabs.isEmpty()) return;
    format.setTabPositions(tabs);
    if (!leaders.trimmed().isEmpty()) format.setProperty(DocumentBuilder::LeaderProperty, leaders);
}

}

void DocumentBuilder::startParagraph(const BlockStyle &block,
                                     const std::optional<ListStyle> &list)
{
    if (block.pageBreakBefore.value_or(false)) d->breakBeforeNext = true;
    const std::optional<FramePlace> frame = d->settleFrame();

    QTextBlockFormat format;
    if (block.alignment)         format.setAlignment(*block.alignment);
    if (block.leftIndentPt)      format.setLeftMargin(d->device(*block.leftIndentPt));
    if (block.rightIndentPt)     format.setRightMargin(d->device(*block.rightIndentPt));
    if (block.firstLineIndentPt) format.setTextIndent(d->device(*block.firstLineIndentPt));
    if (block.spaceBeforePt)     format.setTopMargin(pt2scaled(*block.spaceBeforePt));
    if (block.spaceAfterPt)      format.setBottomMargin(pt2scaled(*block.spaceAfterPt));
    if (block.background)        format.setBackground(*block.background);
    if (block.headingLevel)      format.setHeadingLevel(*block.headingLevel);
    if (block.lineHeightExactPt)
        format.setLineHeight(pt2scaled(*block.lineHeightExactPt),
                             QTextBlockFormat::FixedHeight);
    else if (block.lineHeightMinimumPt)
        format.setLineHeight(pt2scaled(*block.lineHeightMinimumPt),
                             QTextBlockFormat::MinimumHeight);
    else if (block.lineHeightPercent)
        format.setLineHeight(*block.lineHeightPercent, QTextBlockFormat::ProportionalHeight);
    setTabStops(format, block);
    // A frame the text does not flow beside is its paragraphs, set in to its place.
    if (frame && !frame->wraps) {
        const double left = qMax(0.0, d->frameLeftPt(*frame));
        format.setLeftMargin(format.leftMargin() + d->device(left));
        if (frame->widthPt)
            format.setRightMargin(format.rightMargin()
                                  + d->device(qMax(0.0, d->textWidthPt() - left - *frame->widthPt)));
    }
    if (d->breakBeforeNext) {
        format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        d->breakBeforeNext = false;
    }

    // The row's minimum height becomes padding under the cell's first line, now
    // that the line's own height is known.
    if (!d->tables.isEmpty() && d->tables.last().cellNeedsHeight) {
        TableState &state = d->tables.last();
        state.cellNeedsHeight = false;

        const double lineHeight = block.lineHeightExactPt.value_or(
            QFontMetricsF(d->document->defaultFont()).height() * 72.0 / 96.0);
        const double missing = state.rowMinimumPt - lineHeight;
        if (missing > 0.0) {
            QTextTableCell cell = state.table->cellAt(state.row, state.column);
            QTextTableCellFormat format = cell.format().toTableCellFormat();
            format.setBottomPadding(format.bottomPadding() + pt2scaled(missing));
            cell.setFormat(format);
        }
    }

    if (d->emptyBlockReady) {
        // The block character format is left alone: inside a table cell Qt keeps
        // the cell's own format there, and resetting it strips the shading and
        // the borders off the cell again.
        d->cursor->setBlockFormat(format);
        d->emptyBlockReady = false;
    } else {
        d->cursor->insertBlock(format, QTextCharFormat());
    }

    for (Floating &piece : d->floatings)
        if (piece.anchorPosition < 0) piece.anchorPosition = d->cursor->block().position();

    if (list) {
        if (!d->currentList || !(*d->currentList == *list)
                || list->level >= d->lists.size() || !d->lists.value(list->level)) {
            QTextListFormat listFormat;
            listFormat.setStyle(list->numbered ? QTextListFormat::ListDecimal
                                               : QTextListFormat::ListDisc);
            listFormat.setIndent(list->level + 1);
            while (d->lists.size() <= list->level) d->lists.append(nullptr);
            d->lists[list->level] = d->cursor->createList(listFormat);
        } else {
            d->lists[list->level]->add(d->cursor->block());
        }
        d->currentList = list;
    } else {
        d->currentList.reset();
        d->lists.clear();
    }
}

void DocumentBuilder::appendText(const QString &text, const TextStyle &style)
{
    if (text.isEmpty()) return;

    QTextCharFormat format;
    format.setFontFeatures(noLigatures());
    if (style.bold)      format.setFontWeight(*style.bold ? QFont::Bold : QFont::Normal);
    if (style.italic)    format.setFontItalic(*style.italic);
    if (style.underline) format.setFontUnderline(*style.underline);
    if (style.strikeOut) format.setFontStrikeOut(*style.strikeOut);
    if (style.sizePt && *style.sizePt > 0.0) format.setFontPointSize(*style.sizePt);
    if (style.family && !style.family->isEmpty()) {
        format.setFontFamilies({ *style.family });
        // Where the document's font is not installed, the fallback should still
        // be a proportional face. Without the hint a missing Calibri can end up
        // as a monospace font, which is never what the document meant.
        format.setFontStyleHint(QFont::SansSerif);
    }
    if (style.color && style.color->isValid()) format.setForeground(*style.color);
    if (style.verticalAlign)
        format.setVerticalAlignment(
            static_cast<QTextCharFormat::VerticalAlignment>(*style.verticalAlign));
    if (style.raisePt && *style.raisePt != 0.0) {
        // Qt takes it as a share of the font's height, measured here on a font
        // of a thousand pixels, which no screen's resolution alters. It keeps
        // the share in 64ths and cuts off the rest.
        QFont font = format.font().resolve(d->document->defaultFont());
        const double size = font.pointSizeF();
        font.setPixelSize(1000);
        const QFontMetricsF metrics(font);
        const double share = std::round(*style.raisePt * 64000.0 / (size * (metrics.ascent() + metrics.descent()))) / 64.0;
        format.setBaselineOffset((share + std::copysign(1.0e-4, share)) * 100.0);
    }

    if (style.link && !style.link->isEmpty()) {
        format.setAnchor(true);
        format.setAnchorHref(*style.link);
    }
    if (d->field != PageField::None)
        format.setProperty(FieldProperty, int(d->field)
                               + FieldFormats * (d->fieldFormat ? int(*d->fieldFormat) + 1 : 0));

    // Qt takes one name per piece of text into the PDF: with several waiting,
    // each of the first characters carries one.
    QString rest = text;
    while (!d->targets.isEmpty() && !rest.isEmpty()) {
        QTextCharFormat named = format;
        named.setAnchorNames({ d->targets.takeFirst() });
        const qsizetype size = !d->targets.isEmpty() ? (rest.at(0).isHighSurrogate() ? 2 : 1)
                                                     : rest.size();
        d->cursor->insertText(rest.left(size), named);
        rest.remove(0, size);
    }
    if (!rest.isEmpty()) d->cursor->insertText(rest, format);
    d->emptyBlockReady = false;
}

void DocumentBuilder::addTarget(const QString &name)
{
    if (!name.isEmpty() && !d->targets.contains(name)) d->targets.append(name);
}

void DocumentBuilder::setPageField(PageField field, std::optional<NumberText::Format> format)
{
    d->field       = field;
    d->fieldFormat = format;
}

DocumentBuilder &DocumentBuilder::floating(const FramePlace &place)
{
    if (!d->floatings.isEmpty() && d->floatings.last().anchorPosition < 0
            && d->floatings.last().place == place)
        return *d->floatings.last().content;

    Floating piece;
    piece.place   = place;
    piece.content = std::make_shared<DocumentBuilder>(d->resolution);
    piece.content->document()->setDefaultFont(d->document->defaultFont());
    d->floatings.append(piece);
    return *piece.content;
}

const QList<DocumentBuilder::Floating> &DocumentBuilder::floatings() const { return d->floatings; }

DocumentBuilder &DocumentBuilder::framed(const FramePlace &place)
{
    // In a table cell the paragraph stays where it is.
    if (!d->tables.isEmpty()) return *this;

    const double left    = d->frameLeftPt(place);
    const bool   beside  = (place.widthPt && left + *place.widthPt <= 0.0)
                        || ((place.widthPt || place.xPt) && left >= d->textWidthPt());
    const bool   fixed   = place.down != FramePlace::Anchor::Text;
    const bool   fromTop = place.down == FramePlace::Anchor::Page && place.yPt;
    const bool   above   = fromTop && place.heightPt && *place.yPt + *place.heightPt <= d->marginsPt.top();
    const bool   below   = fromTop && *place.yPt >= d->pageSizePt.height() - d->marginsPt.bottom();
    if (beside || above || below || (fixed && !d->framesBesideText)) return floating(place);

    d->frameAhead = place;
    return *this;
}

void DocumentBuilder::setFramesBesideText(bool beside) { d->framesBesideText = beside; }

void DocumentBuilder::addPageBands(const PageBands &bands) { d->pageBands.append(bands); }

const QList<DocumentBuilder::PageBands> &DocumentBuilder::pageBands() const { return d->pageBands; }

int DocumentBuilder::position() const { return d->cursor->position(); }

void DocumentBuilder::endParagraph(const TextStyle &mark)
{
    const QTextBlock block = d->cursor->block();
    // Inside a table the cell keeps its own format on the block.
    if (block.length() <= 1 && d->tables.isEmpty()) {
        QTextCharFormat format;
        if (mark.sizePt && *mark.sizePt > 0.0) format.setFontPointSize(*mark.sizePt);
        if (mark.family && !mark.family->isEmpty()) {
            format.setFontFamilies({ *mark.family });
            format.setFontStyleHint(QFont::SansSerif);
        }
        d->cursor->mergeBlockCharFormat(format);
    }

    // A tab set larger than the text around it does not make its line taller.
    double tallest = 0.0;
    QList<std::pair<int, int>> tabs;
    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        if (fragment.text().count(u'\t') == fragment.length())
            tabs.append({ fragment.position(), fragment.length() });
        else if (!fragment.text().trimmed().isEmpty())
            tallest = qMax(tallest, fragment.charFormat().fontPointSize());
    }
    for (const auto &[position, length] : std::as_const(tabs)) {
        QTextCursor tab(d->document.get());
        tab.setPosition(position);
        tab.setPosition(position + length, QTextCursor::KeepAnchor);
        if (tallest <= 0.0 || tab.charFormat().fontPointSize() <= tallest) continue;
        QTextCharFormat smaller;
        smaller.setFontPointSize(tallest);
        tab.mergeCharFormat(smaller);
    }

    const QTextBlockFormat::LineHeightTypes spacing
        = QTextBlockFormat::LineHeightTypes(block.blockFormat().lineHeightType());
    if (spacing != QTextBlockFormat::SingleHeight && spacing != QTextBlockFormat::ProportionalHeight)
        return;
    double share = block.length() <= 1 ? d->leadingShare(block.charFormat().font()) : 0.0;
    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        // A line that holds a picture is as tall as the picture.
        if (it.fragment().charFormat().isImageFormat()) return;
        share = qMax(share, d->leadingShare(it.fragment().charFormat().font()));
    }
    if (share <= 0.0) return;

    const double percent = spacing == QTextBlockFormat::ProportionalHeight
                         ? block.blockFormat().lineHeight() : 100.0;
    QTextBlockFormat taller;
    taller.setLineHeight(percent * (1.0 + share), QTextBlockFormat::ProportionalHeight);
    d->cursor->mergeBlockFormat(taller);
}

void DocumentBuilder::appendLineBreak(const TextStyle &style)
{
    appendText(QString(QChar::LineSeparator), style);
}

void DocumentBuilder::appendPageBreak()
{
    d->breakBeforeNext = true;
}

void DocumentBuilder::appendImage(const QImage &image, const QSizeF &sizePt)
{
    if (image.isNull()) return;

    const QString name = QStringLiteral("import://image%1").arg(++d->imageCount);
    d->document->addResource(QTextDocument::ImageResource, QUrl(name), image);

    QSizeF size = sizePt;
    if (size.width() <= 1.0 || size.height() <= 1.0)
        size = QSizeF(image.width() * 72.0 / 96.0, image.height() * 72.0 / 96.0);

    QTextImageFormat format;
    format.setName(name);
    format.setWidth(pt2scaled(size.width()));
    format.setHeight(pt2scaled(size.height()));
    d->cursor->insertImage(format);
    d->emptyBlockReady = false;
}

void DocumentBuilder::addDecoration(Decoration decoration)
{
    if (decoration.pageRectPt.isEmpty()) return;
    if (!decoration.fill.isValid() && decoration.image.isNull()
            && decoration.text.isEmpty() && !decoration.stroke.isValid())
        return;
    decoration.anchorPosition = d->cursor->position();
    decoration.afterPageBreak = d->breakBeforeNext;
    decoration.fixedPage = int(d->fixedPages.size()) - 1;
    d->decorations.append(std::move(decoration));
}

void DocumentBuilder::startFixedPage(const QSizeF &paperPt) { d->fixedPages.append(paperPt); }

const QList<QSizeF> &DocumentBuilder::fixedPages() const { return d->fixedPages; }

void DocumentBuilder::markPageStart()
{
    if (d->cursor->block().position() <= 0) return;   // page one starts by itself
    if (!d->tables.isEmpty()) return;                 // not inside a table

    QTextBlockFormat format;
    format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
    // No space above a paragraph that opens a page: the margin would reach back
    // onto the page before it.
    format.setTopMargin(0);
    d->cursor->mergeBlockFormat(format);
}

const QList<DocumentBuilder::Decoration> &DocumentBuilder::decorations() const
{
    return d->decorations;
}

void DocumentBuilder::startTable(const QList<double> &columnWidthsPt,
                                const TableStyle &style)
{
    const int columns = qMax(1, static_cast<int>(columnWidthsPt.size()));
    d->frameAhead.reset();
    d->settleFrame();

    QTextTableFormat format;
    format.setCellPadding(pt2scaled(2.0));
    format.setCellSpacing(0);
    format.setBorderCollapse(true);
    format.setBorder(borderWidth(style.borderWidthPt.value_or(0.5)));
    format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    if (style.borderColor && style.borderColor->isValid())
        format.setBorderBrush(*style.borderColor);

    // Column widths go in as percentages: those need no unit and so cannot be
    // caught out by the two different length scales in this document.
    double total = 0.0;
    for (double width : columnWidthsPt) total += qMax(0.0, width);
    if (total > 1.0) {
        QList<QTextLength> constraints;
        constraints.reserve(columns);
        for (double width : columnWidthsPt)
            constraints.append(QTextLength(QTextLength::PercentageLength,
                                           qMax(0.0, width) / total * 100.0));
        format.setColumnWidthConstraints(constraints);

        const double textWidth = d->pageSizePt.width()
                               - d->marginsPt.left() - d->marginsPt.right();
        if (textWidth > 1.0)
            format.setWidth(QTextLength(QTextLength::PercentageLength,
                                        qBound(5.0, total / textWidth * 100.0, 100.0)));
    }

    TableState state;
    state.columns = columns;
    state.table   = d->cursor->insertTable(1, columns, format);
    d->tables.append(state);
    d->emptyBlockReady = false;
}

void DocumentBuilder::startTableRow(double minimumHeightPt)
{
    if (d->tables.isEmpty()) return;
    TableState &state = d->tables.last();
    ++state.row;
    if (state.row > 0) state.table->appendRows(1);
    state.column       = -1;
    state.rowMinimumPt = minimumHeightPt;
}

void DocumentBuilder::startTableCell(int span, const CellStyle &style)
{
    if (d->tables.isEmpty()) return;
    TableState &state = d->tables.last();
    if (state.row < 0) startTableRow();

    state.column = qMin(state.column + 1, state.columns - 1);
    if (span > 1 && state.column + span <= state.columns)
        state.table->mergeCells(state.row, state.column, 1, span);

    QTextTableCell cell = state.table->cellAt(state.row, state.column);
    if (style.background || style.borderColor || style.borderWidthPt
            || style.paddingPt) {
        QTextTableCellFormat format = cell.format().toTableCellFormat();
        if (style.background && style.background->isValid())
            format.setBackground(*style.background);

        // Word states the inset per side, and a table of several rows drifts
        // visibly down the page if it is guessed instead of read.
        if (style.paddingPt) {
            format.setLeftPadding(pt2scaled(style.paddingPt->left()));
            format.setTopPadding(pt2scaled(style.paddingPt->top()));
            format.setRightPadding(pt2scaled(style.paddingPt->right()));
            format.setBottomPadding(pt2scaled(style.paddingPt->bottom()));
        }

        // With collapsing borders the grid comes from the cells, so a cell that
        // states its own border has to state all four sides of it.
        if (style.borderWidthPt || style.borderColor) {
            const qreal width = borderWidth(style.borderWidthPt.value_or(0.5));
            const QBrush brush = style.borderColor && style.borderColor->isValid()
                ? QBrush(*style.borderColor) : QBrush(Qt::darkGray);
            const auto edge = width > 0.0 ? QTextFrameFormat::BorderStyle_Solid
                                          : QTextFrameFormat::BorderStyle_None;
            format.setTopBorder(width);    format.setTopBorderStyle(edge);
            format.setLeftBorder(width);   format.setLeftBorderStyle(edge);
            format.setRightBorder(width);  format.setRightBorderStyle(edge);
            format.setBottomBorder(width); format.setBottomBorderStyle(edge);
            format.setTopBorderBrush(brush);    format.setLeftBorderBrush(brush);
            format.setRightBorderBrush(brush);  format.setBottomBorderBrush(brush);
        }
        cell.setFormat(format);
    }

    state.cellNeedsHeight = state.rowMinimumPt > 0.0;

    *d->cursor = cell.firstCursorPosition();
    d->emptyBlockReady = true;
    if (span > 1) state.column += span - 1;
}

void DocumentBuilder::endTable()
{
    if (d->tables.isEmpty()) return;
    QTextTable *table = d->tables.takeLast().table;
    d->cursor->setPosition(table->lastPosition() + 1);
    d->emptyBlockReady = false;
    d->currentList.reset();
    d->lists.clear();
}

bool DocumentBuilder::inTable() const { return !d->tables.isEmpty(); }
