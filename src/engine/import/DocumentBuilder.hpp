#pragma once

#include "engine/import/NumberText.hpp"
#include "engine/import/OfficeStyle.hpp"

#include <QColor>
#include <QImage>
#include <QList>
#include <QMarginsF>
#include <QRectF>
#include <QPageLayout>
#include <QSizeF>
#include <QString>
#include <QTextFormat>

#include <memory>
#include <optional>

QT_BEGIN_NAMESPACE
class QTextCursor;
class QTextDocument;
class QTextTable;
QT_END_NAMESPACE

/// Builds the QTextDocument that a docx or odt turns into, taking lengths in points
/// and storing them in device pixels of the PDF that is written from it.
class DocumentBuilder
{
public:
    explicit DocumentBuilder(int resolution = Resolution);
    ~DocumentBuilder();

    int resolution() const;

    QTextDocument *document() const;
    QPageLayout    pageLayout() const;

    void setPageSizePt(const QSizeF &size);
    void setMarginsPt(const QMarginsF &margins);
    void setDefaultFont(const QString &family, double sizePt);

    void startParagraph(const BlockStyle &block, const std::optional<ListStyle> &list = {});
    void appendText(const QString &text, const TextStyle &style);
    // The text that comes next is a place links can lead to, under this name.
    void addTarget(const QString &name);

    enum class PageField { None, Page, Pages, SectionPages };
    // Text added while a field is set stands for a page number, which is
    // filled in for every page a header or footer is drawn on: written the
    // way its section counts unless the field names its own.
    void setPageField(PageField field, std::optional<NumberText::Format> format = {});

    /// Paragraphs at a place of their own beside the flow, as Word frames the
    /// page number of a footer: a document of its own, hung on the paragraph
    /// that comes after it.
    struct Floating {
        std::shared_ptr<DocumentBuilder> content;
        FramePlace place;
        int        anchorPosition { -1 };
    };
    // The frame a paragraph with this place goes into: the one before it if
    // that has the same place, as Word joins them, or a new one.
    DocumentBuilder &floating(const FramePlace &place);
    const QList<Floating> &floatings() const;
    // The same for a paragraph of the text itself, which is written to the
    // builder returned. A frame with a fixed place on the page, or one the
    // page margin holds, stands there like the one of a footer. In the text it
    // hangs at the left or the right with the lines after it flowing around
    // it, or stands between the paragraphs.
    DocumentBuilder &framed(const FramePlace &place);
    // Frames with a fixed place on the page go beside their paragraphs as
    // well: for a document in which they would stand on its text.
    void setFramesBesideText(bool beside);

    /// The headers and footers of the pages from a place in the text on, each
    /// a document of its own.
    struct PageBands {
        std::shared_ptr<DocumentBuilder> header, firstHeader, evenHeader;
        std::shared_ptr<DocumentBuilder> footer, firstFooter, evenFooter;
        bool   firstPageDiffers { false };
        bool   evenPagesDiffer  { false };
        // From the page's top and bottom edge.
        double headerTopPt      { 0.0 };
        double footerBottomPt   { 0.0 };
        // What an odt keeps for them whatever they hold: the least height of
        // the band with the gap to the text in it, and that gap.
        double headerRoomPt     { 0.0 };
        double headerGapPt      { 0.0 };
        double footerRoomPt     { 0.0 };
        double footerGapPt      { 0.0 };
        // An odt hangs the footer under the text; Word stands it on its distance to the edge.
        bool   footerHangs      { false };
        // The text up to here belongs to the bands before these.
        int    startPosition    { 0 };
        // Where the page numbers start anew, and how they are written.
        std::optional<int> firstNumber;
        NumberText::Format numberFormat { NumberText::Format::Decimal };
    };
    void addPageBands(const PageBands &bands);
    const QList<PageBands> &pageBands() const;
    int position() const;
    // Closes the paragraph: without text it is as tall as a line of the font it
    // would be typed in, and its lines get the leading Word gives them.
    void endParagraph(const TextStyle &mark);
    void appendLineBreak(const TextStyle &style);
    void appendPageBreak();
    void appendImage(const QImage &image, const QSizeF &sizePt);

    // One width in points per column; a zero width leaves that column to the
    // layout. An empty list sizes the whole table by its content.
    void startTable(const QList<double> &columnWidthsPt, const TableStyle &style = {});
    // Word states a minimum height per row, which a Qt table has no notion of.
    // It is turned into padding under the first line of each cell.
    void startTableRow(double minimumHeightPt = 0.0);
    void startTableCell(int span, const CellStyle &cell = {});
    void endTable();
    bool inTable() const;

    /// A filled area or picture at a fixed spot on the page rather than in the text
    /// flow, anchored to the position in the text that decides its page.
    struct Decoration {
        QRectF        pageRectPt;
        QColor        fill;
        QColor        stroke;
        QImage        image;
        QString       text;
        TextStyle     textStyle;
        Qt::Alignment textAlign { Qt::AlignLeft | Qt::AlignTop };
        std::optional<QRectF> clipPt;
        double        turn { 0.0 };          // degrees counterclockwise about the pivot
        QPointF       pivotPt;
        int           anchorPosition { 0 };
        bool          afterPageBreak { false };
        int           fixedPage { -1 };
    };

    void addDecoration(Decoration decoration);

    // Begins a page with a paper of its own that holds nothing but the
    // decorations added from here on. A document has such pages or a text.
    void startFixedPage(const QSizeF &paperPt);
    const QList<QSizeF> &fixedPages() const;

    // The current paragraph begins a page. A band that starts at the very top
    // of the page says so about the paragraph it hangs on, and without it the
    // page break can fall one paragraph late.
    void markPageStart();
    const QList<Decoration> &decorations() const;

    // On a paragraph: one character per tab stop, the one that fills the gap
    // up to that stop, or a space.
    static constexpr int LeaderProperty = QTextFormat::UserProperty + 1;
    // On text: the PageField it stands for, and above FieldFormats the format it names, plus one.
    static constexpr int FieldProperty = QTextFormat::UserProperty + 2;
    static constexpr int FieldFormats  = 16;

    // The document is laid out for a device of this resolution, so its lengths
    // are in pixels of that device while fonts stay in points. Qt lays out no
    // further down than about 8.39 million of them, some 620 pages at this
    // resolution; a longer document is built for a coarser device.
    static constexpr int Resolution = 1200;

    // Lengths the layout uses as they are: left and right margins, and the
    // first line indent.
    static double pt2device(double points) { return points * Resolution / 72.0; }

    // Lengths the layout scales itself, by the device resolution over 96: top
    // and bottom margins, cell padding and image sizes. Measured, not assumed,
    // and pinned by .claude/testing/builder_units_smoke.cpp.
    static double pt2scaled(double points) { return points * 96.0 / 72.0; }

private:
    struct Private;
    std::unique_ptr<Private> d;
};
