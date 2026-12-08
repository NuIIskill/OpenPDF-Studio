#pragma once

#include <QChar>
#include <QColor>
#include <QList>
#include <QMarginsF>
#include <QString>
#include <Qt>

#include <optional>

/// Character and paragraph properties as docx and odt both express them, each
/// optional so that direct formatting overwrites only what it states.
struct TextStyle {
    std::optional<bool>    bold;
    std::optional<bool>    italic;
    std::optional<bool>    underline;
    std::optional<bool>    strikeOut;
    std::optional<double>  sizePt;
    std::optional<QString> family;
    std::optional<QColor>  color;
    std::optional<int>     verticalAlign;   // QTextCharFormat::VerticalAlignment
    // How far the text stands above its line, or below it when negative.
    std::optional<double>  raisePt;
    // Where the text leads: a web address, or "#" and the name of a place in the document.
    std::optional<QString> link;

    void merge(const TextStyle &over)
    {
        if (over.bold)          bold          = over.bold;
        if (over.italic)        italic        = over.italic;
        if (over.underline)     underline     = over.underline;
        if (over.strikeOut)     strikeOut     = over.strikeOut;
        if (over.sizePt)        sizePt        = over.sizePt;
        if (over.family)        family        = over.family;
        if (over.color)         color         = over.color;
        if (over.verticalAlign) verticalAlign = over.verticalAlign;
        if (over.raisePt)       raisePt       = over.raisePt;
        if (over.link)          link          = over.link;
    }
};

/// A tab stop of a paragraph: where it is, how the text after the tab meets it
/// and what fills the gap up to it.
struct TabStop {
    enum class Kind { Left, Center, Right, Clear };

    double positionPt { 0.0 };
    Kind   kind       { Kind::Left };
    QChar  leader;
    // Measured from the paragraph's left indent, as odt does, not from the text area's edge.
    bool   fromIndent { false };
};

/// Where paragraphs stand that Word takes out of the text flow (w:framePr), as
/// it does with the page number of a footer.
struct FramePlace {
    enum class Anchor { Text, Margin, Page };

    // What x and y count from; down the page, Text is the paragraph after the frame.
    Anchor                across { Anchor::Text };
    Anchor                down   { Anchor::Text };
    std::optional<double> xPt;
    std::optional<double> yPt;
    // Used where no x or no y is given.
    Qt::Alignment         align { Qt::AlignLeft | Qt::AlignTop };
    std::optional<double> widthPt;
    std::optional<double> heightPt;
    // The room it keeps to the text beside it.
    double                gapPt { 0.0 };
    // The text flows beside it instead of running under it.
    bool                  wraps { true };

    bool operator==(const FramePlace &) const = default;

    // The left edge of a frame this wide, counted from where the text begins,
    // on a page with this much text between these margins.
    double leftPt(double width, double textWidth, double marginLeft, double marginRight) const
    {
        const bool   page = across == Anchor::Page;
        const double from = page ? -marginLeft : 0.0;
        const double room = page ? marginLeft + textWidth + marginRight : textWidth;
        if (xPt) return from + *xPt;
        return from + (align & Qt::AlignRight   ? room - width
                     : align & Qt::AlignHCenter ? (room - width) / 2.0 : 0.0);
    }
};

struct BlockStyle {
    std::optional<Qt::Alignment> alignment;
    std::optional<double>        leftIndentPt;
    std::optional<double>        rightIndentPt;
    std::optional<double>        firstLineIndentPt;
    std::optional<double>        spaceBeforePt;
    std::optional<double>        spaceAfterPt;
    std::optional<double>        lineHeightPercent;
    std::optional<double>        lineHeightExactPt;
    std::optional<double>        lineHeightMinimumPt;
    std::optional<int>           headingLevel;
    std::optional<QColor>        background;
    std::optional<bool>          pageBreakBefore;
    std::optional<FramePlace>    frame;
    QList<TabStop>               tabs;

    void merge(const BlockStyle &over)
    {
        // A stop replaces the one at its place; a cleared one only takes it away.
        for (const TabStop &stop : over.tabs) {
            tabs.removeIf([&](const TabStop &own) {
                return qAbs(own.positionPt - stop.positionPt) < 0.05;
            });
            if (stop.kind != TabStop::Kind::Clear) tabs.append(stop);
        }
        if (over.alignment)         alignment         = over.alignment;
        if (over.leftIndentPt)      leftIndentPt      = over.leftIndentPt;
        if (over.rightIndentPt)     rightIndentPt     = over.rightIndentPt;
        if (over.firstLineIndentPt) firstLineIndentPt = over.firstLineIndentPt;
        if (over.spaceBeforePt)     spaceBeforePt     = over.spaceBeforePt;
        if (over.spaceAfterPt)      spaceAfterPt      = over.spaceAfterPt;
        if (over.lineHeightPercent) lineHeightPercent = over.lineHeightPercent;
        if (over.lineHeightExactPt) lineHeightExactPt = over.lineHeightExactPt;
        if (over.lineHeightMinimumPt) lineHeightMinimumPt = over.lineHeightMinimumPt;
        if (over.headingLevel)      headingLevel      = over.headingLevel;
        if (over.background)        background        = over.background;
        if (over.pageBreakBefore)   pageBreakBefore   = over.pageBreakBefore;
        if (over.frame)             frame             = over.frame;
    }
};

/// Borders and shading of a table and of one cell.
struct TableStyle {
    std::optional<QColor> borderColor;
    std::optional<double> borderWidthPt;
};

struct CellStyle {
    std::optional<QColor>    background;
    std::optional<QColor>    borderColor;
    std::optional<double>    borderWidthPt;
    std::optional<QMarginsF> paddingPt;

    void merge(const CellStyle &over)
    {
        if (over.background)    background    = over.background;
        if (over.borderColor)   borderColor   = over.borderColor;
        if (over.borderWidthPt) borderWidthPt = over.borderWidthPt;
        if (over.paddingPt)     paddingPt     = over.paddingPt;
    }
};

/// One level of a bullet or numbered list.
struct ListStyle {
    bool numbered { false };
    int  level    { 0 };

    bool operator==(const ListStyle &other) const
    { return numbered == other.numbered && level == other.level; }
};
