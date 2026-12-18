#pragma once

#include "engine/import/Spreadsheet.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QList>
#include <QPointF>
#include <QRect>
#include <QSizeF>
#include <QString>

#include <functional>
#include <memory>

class DocumentBuilder;

/// What the page layout of a sheet and the drawing of its texts share.
namespace SheetPagesParts {

/// Text widths in points, measured on fonts of a thousand pixels that no screen's resolution alters.
class Measure
{
public:
    explicit Measure(const QFont &base) : m_base(base) {}

    QString family(const QString &family);
    double  width(const Spreadsheet::Font &font, double sizePt, const QString &text);
    double  lineHeight(const Spreadsheet::Font &font, double sizePt);
    double  ascent(const Spreadsheet::Font &font, double sizePt);
    double  leading(const Spreadsheet::Font &font, double sizePt);

private:
    struct Face {
        explicit Face(const QFont &font) : metrics(font) {}

        QFontMetricsF          metrics;
        QHash<QString, double> widths;
        qsizetype              cached { 0 };
    };
    Face &face(const Spreadsheet::Font &font);

    QFont m_base;
    QHash<QString, QString> m_families;
    QHash<QString, std::shared_ptr<Face>> m_faces;
};

/// A text in one or more fonts: measured, broken into lines and drawn on a page.
class FontedText
{
public:
    struct Span {
        qsizetype         start { 0 };
        Spreadsheet::Font font;
    };
    struct Range {
        qsizetype from { 0 };
        qsizetype to   { 0 };

        qsizetype size() const { return to - from; }
    };
    /// Where a line stands, how far it may be seen and how it is turned.
    struct Spot {
        double        x     { 0.0 };
        double        top   { 0.0 };
        double        left  { -1.0e9 };
        double        right { 1.0e9 };
        double        above { -1.0e9 };
        double        below { 1.0e9 };
        Qt::Alignment align { Qt::AlignLeft };
        double        turn  { 0.0 };
        QPointF       pivotPt;
    };

    FontedText(Measure &measure, const QString &text, const QList<Span> &spans, double scale);

    const QString &text() const { return m_text; }
    Range  all() const { return { 0, m_text.size() }; }
    double width(const Range &range) const;
    double lineHeight(const Range &range) const;
    double leading() const;
    QList<Range> lines(double room) const;

    void setText(const QString &text) { m_text = text; }
    void joinLines();
    void resize(double factor) { m_scale *= factor; }
    void draw(DocumentBuilder &builder, const Range &range, const Spot &spot) const;

private:
    using Piece = std::function<void(const Spreadsheet::Font &, const Range &)>;
    void      eachPiece(const Range &range, const Piece &piece) const;
    double    sizeOf(const Spreadsheet::Font &font) const;
    Range     trimmed(Range range) const;
    qsizetype fitting(const Range &range, double room) const;
    Range     between(const Range &range, double left, double right) const;
    void      breakParagraph(QList<Range> &lines, const Range &paragraph, double room) const;

    Measure    *m_measure;
    QString     m_text;
    QList<Span> m_spans;
    double      m_scale;
};

// Excel sizes columns by digits of whole screen pixels, up to a fifteenth narrower than printed ones.
inline constexpr double ScreenWidth = 0.93;

/// The merged areas of a sheet, found by any of their cells.
class Merges
{
public:
    explicit Merges(const Spreadsheet::Sheet &sheet);
    const QRect *areaOf(int row, int column) const;

private:
    QHash<quint64, int> m_cells;
    QList<QRect>        m_areas;
};

/// How far down the sheet each printed row begins, in points.
class RowOffsets
{
public:
    void   add(int row, double heightPt);
    double topOf(int row) const;

private:
    QList<int>    m_rows;
    QList<double> m_tops { 0.0 };
};

/// One printed page: its rows and columns and where their edges lie on it, in points.
struct Page {
    const Spreadsheet::Sheet *sheet { nullptr };
    const RowOffsets         *offsets { nullptr };
    QList<int>    rows;
    QList<int>    columns;
    QList<double> ys;
    QList<double> xs;
    QSizeF        paperPt;
    double        scale  { 1.0 };
    int           number { 1 };
    int           total  { 1 };
    bool          firstOfSheet { false };
};

int    reachOf(const Spreadsheet::Workbook &book, const Spreadsheet::Sheet &sheet, const Merges &merges,
               Measure &measure, int row, int column);
double fittedRowPt(const Spreadsheet::Workbook &book, const Spreadsheet::Sheet &sheet, const Merges &merges,
                   Measure &measure, int row);
void addTexts(const Spreadsheet::Workbook &book, const Page &page, const Merges &merges,
              Measure &measure, DocumentBuilder &builder);
void addBands(const Spreadsheet::Workbook &book, const Page &page, const QString &fileName,
              Measure &measure, DocumentBuilder &builder);

}
