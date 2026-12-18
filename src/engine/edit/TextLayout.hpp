#pragma once

#include "engine/edit/TextBoxProperties.hpp"

#include <QColor>
#include <QHash>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <functional>
#include <optional>

/// Lays out edited text into lines, the same way for the PDF writer and the editor.
namespace TextLayout {

inline constexpr char16_t kSoftBreak = 0x2028;

struct OriginalLine {
    QRectF        rect;
    QString       text;
    double        baseline { 0.0 };
    QList<double> charX;
    QList<bool>   objectStart;
    double        endX { 0.0 };

    bool operator==(const OriginalLine &) const = default;
};

using Advance = std::function<double(int position, char32_t codePoint)>;

QString originalText(const QList<OriginalLine> &originals);

QList<int> styleIndices(const QString &text, const QString &original,
                        const QList<int> &originalStyles);

int dominantStyle(const QList<int> &styles, int count);

// A character of the open document whose style a pasted character takes.
struct Source {
    int        page { -1 };
    QPointF    at;
    double     rise { 0.0 };
    QList<int> layers {};

    bool isValid() const { return page >= 0; }
    bool operator==(const Source &) const = default;
};

QList<Source> distinctSources(const QList<Source> &sources);
QList<Source> alignSources(const QString &text, const QList<Source> &plain);

// What the user set on some characters only, over the style they have.
struct Mark {
    QString             family;
    std::optional<bool> bold;
    std::optional<bool> italic;
    std::optional<bool> underline;
    double              scale { 0.0 };
    QColor              color;

    bool isEmpty() const { return *this == Mark{}; }
    bool styled() const;
    Mark over(const Mark &top) const;
    Mark without(const Mark &fields) const;
    bool operator==(const Mark &) const = default;
};

QList<Mark> distinctMarks(const QList<Mark> &marks);
QList<Mark> alignMarks(const QString &text, const QList<Mark> &plain);

// How the characters of one style look, as the format bar shows them.
struct Appearance {
    QString family;
    double  sizePt { 0.0 };
    bool    bold   { false };
    bool    italic { false };
    QColor  color;

    bool isValid() const { return sizePt > 0.0; }
    bool operator==(const Appearance &) const = default;
};

// Which letters of a scan's text have another face than the scan gave them, and the style each has as the scan shows it.
struct OnScan {
    QList<bool> anew;
    QList<int>  own;
};

struct Metrics {
    QList<double>             sizes;
    QList<QHash<uint, double>> advances;
    QString                   original;
    QList<int>                originalStyles;
    QList<OriginalLine>       originals;
    bool                      anchor { false };
    bool                      holdGaps { false };
    double                    scanSpacingPt { 0.0 };
    double                    scanScale { 1.0 };
    QPointF                   boxTopLeft;
    QList<Source>             sources;
    QList<int>                sourceStyles;
    QList<Source>             styleSources;
    QList<Appearance>         appearances;
    QList<Mark>               marks;
    QList<QList<int>>         markStyles;
    QList<Mark>               scanMarks;

    bool isValid() const { return !advances.isEmpty() && sizes.size() == advances.size(); }
    bool covers(const QString &text, const QList<Source> &chars = {},
                const QList<Mark> &marked = {}) const;
    QList<int> stylesOf(const QString &text, const QList<Source> &chars = {},
                        const QList<Mark> &marked = {}) const;
    OnScan onScan(const QString &text, const QList<Source> &chars, const QList<Mark> &marked,
                  const QList<int> &styles) const;
    double sizeFor(const QList<int> &styles) const;
    Advance advanceFor(const QList<int> &styles) const;
};

struct Params {
    double widthPt            { 0.0 };
    double alignWidthPt       { 0.0 };
    double lineStepPt         { 0.0 };
    bool   lineStepSet        { false };
    double paragraphSpacingPt { 0.0 };
    double charSpacingPt      { 0.0 };
    double scanWiderPt        { 0.0 };
    double scanScale          { 1.0 };
    bool   anchor             { false };
    bool   keep               { false };
    bool   holdGaps           { false };
    // A scan's letters given another face, and a letter's width in the face the scan has it in.
    QList<bool> anew;
    Advance     own;
    TextBoxProperties::ListStyle      list  { TextBoxProperties::ListStyle::None };
    TextBoxProperties::HorizontalAlign align { TextBoxProperties::HorizontalAlign::Left };
};

bool anchors(const TextBoxProperties &box);

OnScan onScan(const QString &text, const QString &original, const QList<Mark> &marks,
              const QList<Mark> &scanMarks, const QList<int> &plain, const QList<int> &styles,
              const QList<Mark> &distinct, const QList<QList<int>> &markStyles,
              const QList<Appearance> &looks);

struct Line {
    int     start     { 0 };
    int     length    { 0 };
    int     paragraph { 0 };
    bool    first     { false };
    QString prefix;
    double  prefixWidth { 0.0 };
    double  x         { 0.0 };
    double  y         { 0.0 };
    double  width     { 0.0 };
    double  spaceExtra { 0.0 };
    double  alignShift { 0.0 };
    int     original  { -1 };
    bool    keep      { false };
    int     keptCount  { 0 };
    int     fixedCount { 0 };
    QList<double> fixedX;
    int     tailCount { 0 };
    QList<double> tailX;
    double  tailShift { 0.0 };
    QList<double> placedX;
    QList<int>    from;
    double  pitch { 0.0 };
};

struct Result {
    QList<Line> lines;
    QPointF     firstBaseline;
    bool        anchored { false };
};

QString markerFor(TextBoxProperties::ListStyle list, int paragraph);

QString measuredCharacters(const QString &text, TextBoxProperties::ListStyle list);

QList<Line> lay(const QString &text, const Params &params, const Advance &advance);

double lineStep(double sizePt, double lineSpacingPt);

QPointF firstBaseline(const TextBoxProperties &box, const QSizeF &bounds, double sizePt,
                      const QList<Line> &lines, bool hasTextOrigin,
                      const QPointF &textOriginOffset);

double textWidth(const TextBoxProperties &box, const QSizeF &bounds,
                 const QPointF &firstBaseline);

double indentPt(const TextBoxProperties &box, const QSizeF &bounds, double sizePt);

QList<int> sourcesOf(const QString &text, const QString &original);

void anchorLine(Line &line, const QString &text, const OriginalLine &original, const QPointF &written,
                const Params &params, double sizePt, const Advance &advance, bool keep);

int commonPrefix(const OriginalLine &original, QStringView line);

int commonSuffix(const OriginalLine &original, QStringView line, int prefix);

int keptPrefix(const OriginalLine &original, QStringView line);

double restartX(const OriginalLine &original, int kept);

Result layout(const QString &text, const Params &params, const TextBoxProperties &box,
              const QRectF &bounds, double sizePt, bool wraps, bool hasTextOrigin,
              const QPointF &textOriginOffset, const QList<OriginalLine> &originals,
              const Advance &advance);

double xAt(const Line &line, const QString &text, int position, double charSpacing,
           const Advance &advance);

QString withSoftBreaks(const QString &text, const QList<Line> &lines);

QString withoutSoftBreaks(QString text);

}
