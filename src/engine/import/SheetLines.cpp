#include "engine/import/SheetPagesParts.hpp"

#include "engine/import/DocumentBuilder.hpp"

#include <QFontDatabase>
#include <QFontInfo>
#include <QTextBoundaryFinder>

using Spreadsheet::Font;

namespace SheetPagesParts {

namespace {

// Where Excel's fonts are missing, faces of the same or much the same widths stand in.
QString standIn(const QString &family)
{
    const QString lower = family.toLower();
    if (lower == u"calibri" || lower.startsWith(QLatin1String("aptos"))) return QStringLiteral("Carlito");
    if (lower == u"cambria") return QStringLiteral("Caladea");
    if (lower == u"verdana") return QStringLiteral("DejaVu Sans");
    if (lower == u"tahoma" || lower == u"ms sans serif" || lower == u"microsoft sans serif")
        return QStringLiteral("Liberation Sans");
    return {};
}

// Superscripts and subscripts: their size, and how far they leave the line, in heights of the font.
constexpr double LiftedSize = 0.65, Raised = 0.35, Lowered = 0.14;

}

QString Measure::family(const QString &family)
{
    const auto known = m_families.constFind(family);
    if (known != m_families.cend()) return *known;
    QString chosen = family;
    if (!QFontDatabase::hasFamily(family)) {
        QString named = family;
        if (named.endsWith(u')')) named = named.left(named.lastIndexOf(QLatin1String(" ("))).trimmed();
        const QString other = standIn(named);
        QFont wanted(family);
        wanted.setStyleHint(QFont::SansSerif);
        chosen = !other.isEmpty() && QFontDatabase::hasFamily(other) ? other : QFontInfo(wanted).family();
    }
    m_families.insert(family, chosen);
    return chosen;
}

Measure::Face &Measure::face(const Font &font)
{
    const QString key = font.family + (font.bold ? u'b' : u'n') + (font.italic ? u'i' : u'n');
    auto found = m_faces.find(key);
    if (found == m_faces.end()) {
        QFont measured = m_base;
        measured.setFamily(family(font.family));
        measured.setStyleHint(QFont::SansSerif);
        measured.setBold(font.bold);
        measured.setItalic(font.italic);
        measured.setPixelSize(1000);
        found = m_faces.insert(key, std::make_shared<Face>(measured));
    }
    return **found;
}

double Measure::width(const Font &font, double sizePt, const QString &text)
{
    Face &face = this->face(font);
    const auto known = face.widths.constFind(text);
    if (known != face.widths.cend()) return *known * sizePt / 1000.0;
    constexpr qsizetype MaxCached = 4000000;
    if (face.cached > MaxCached) {
        face.widths.clear();
        face.cached = 0;
    }
    const double width = face.metrics.horizontalAdvance(text);
    face.widths.insert(text, width);
    face.cached += text.size() + 16;
    return width * sizePt / 1000.0;
}

double Measure::lineHeight(const Font &font, double sizePt)
{
    return face(font).metrics.lineSpacing() * sizePt / 1000.0;
}

double Measure::ascent(const Font &font, double sizePt)
{
    return face(font).metrics.ascent() * sizePt / 1000.0;
}

double Measure::leading(const Font &font, double sizePt)
{
    return face(font).metrics.leading() * sizePt / 1000.0;
}

FontedText::FontedText(Measure &measure, const QString &text, const QList<Span> &spans, double scale)
    : m_measure(&measure), m_text(text), m_spans(spans), m_scale(scale)
{
}

double FontedText::sizeOf(const Font &font) const
{
    return font.sizePt * m_scale * (font.lift != 0 ? LiftedSize : 1.0);
}

void FontedText::eachPiece(const Range &range, const Piece &piece) const
{
    for (qsizetype n = 0; n < m_spans.size(); ++n) {
        const qsizetype end = n + 1 < m_spans.size() ? m_spans[n + 1].start : m_text.size();
        const Range part { qMax(range.from, m_spans[n].start), qMin(range.to, end) };
        if (part.size() > 0) piece(m_spans[n].font, part);
    }
}

double FontedText::width(const Range &range) const
{
    double width = 0.0;
    eachPiece(range, [&](const Font &font, const Range &part) {
        width += m_measure->width(font, sizeOf(font), m_text.mid(part.from, part.size()));
    });
    return width;
}

double FontedText::lineHeight(const Range &range) const
{
    double height = 0.0;
    eachPiece(range, [&](const Font &font, const Range &) {
        height = qMax(height, m_measure->lineHeight(font, font.sizePt * m_scale));
    });
    if (height > 0.0) return height;
    const Font &first = m_spans.first().font;
    return m_measure->lineHeight(first, first.sizePt * m_scale);
}

double FontedText::leading() const
{
    const Font &first = m_spans.first().font;
    return m_measure->leading(first, first.sizePt * m_scale);
}

void FontedText::joinLines()
{
    for (qsizetype n = m_spans.size() - 1; n > 0; --n)
        m_spans[n].start -= QStringView(m_text).left(m_spans[n].start).count(u'\n');
    m_text.remove(u'\n');
}

FontedText::Range FontedText::trimmed(Range range) const
{
    while (range.size() > 0 && m_text.at(range.to - 1) == u' ') --range.to;
    return range;
}

// How many characters from the start of the range are no wider than the room.
qsizetype FontedText::fitting(const Range &range, double room) const
{
    qsizetype fits = 0, over = qMin<qsizetype>(32, range.size());
    while (over < range.size() && width({ range.from, range.from + over }) <= room) {
        fits = over;
        over = qMin(over * 2, range.size());
    }
    if (over == range.size() && width(range) <= room) return range.size();
    while (over - fits > 1) {
        const qsizetype half = (fits + over) / 2;
        (width({ range.from, range.from + half }) <= room ? fits : over) = half;
    }
    if (fits > 0 && m_text.at(range.from + fits - 1).isHighSurrogate()) --fits;
    return fits;
}

// The characters of which something shows between two distances from the start of the range.
FontedText::Range FontedText::between(const Range &range, double left, double right) const
{
    if (right <= 0.0) return { range.from, range.from };
    Range shown = range;
    if (left > 0.0) shown.from += fitting(range, left);
    const qsizetype fits = fitting(range, right);
    if (fits < range.size()) {
        shown.to = range.from + fits + 1;
        if (m_text.at(shown.to - 1).isHighSurrogate()) ++shown.to;
    }
    shown.to = qBound(shown.from, shown.to, range.to);
    return shown;
}

void FontedText::breakParagraph(QList<Range> &lines, const Range &paragraph, double room) const
{
    if (paragraph.size() < 64 && width(trimmed(paragraph)) <= room) {
        lines.append(trimmed(paragraph));
        return;
    }
    const QString text = m_text.mid(paragraph.from, paragraph.size());
    QTextBoundaryFinder breaks(QTextBoundaryFinder::Line, text);
    qsizetype start = paragraph.from, last = start;
    double used = 0.0;
    for (qsizetype next = breaks.toNextBoundary(); next >= 0; next = breaks.toNextBoundary()) {
        const Range word { last, paragraph.from + next };
        Range bare = trimmed(word);
        double wide = width(bare);
        if (last > start && used + wide > room + 0.01) {
            lines.append(trimmed({ start, last }));
            start = last;
            used = 0.0;
        }
        // A word longer than the cell is broken between its letters.
        while (start == bare.from && bare.size() > 1 && wide * ScreenWidth > room) {
            const qsizetype fits = qMax<qsizetype>(m_text.at(start).isHighSurrogate() ? 2 : 1, fitting(bare, room));
            lines.append({ start, start + fits });
            start += fits;
            bare.from = start;
            wide = width(bare);
        }
        used += wide + width({ bare.to, word.to });
        last = word.to;
    }
    lines.append(trimmed({ start, paragraph.to }));
}

QList<FontedText::Range> FontedText::lines(double room) const
{
    QList<Range> lines;
    for (qsizetype start = 0; start <= m_text.size();) {
        qsizetype end = m_text.indexOf(u'\n', start);
        if (end < 0) end = m_text.size();
        breakParagraph(lines, { start, end }, room);
        start = end + 1;
    }
    return lines;
}

void FontedText::draw(DocumentBuilder &builder, const Range &range, const Spot &spot) const
{
    constexpr double Tolerance = 0.05;
    Range shown = range;
    double x = spot.x;
    const double height = lineHeight(range);
    std::optional<QRectF> clip;
    if (x < spot.left - Tolerance || x + width(range) > spot.right + Tolerance) {
        shown = between(range, spot.left - x, spot.right - x);
        x += width({ range.from, shown.from });
        clip = QRectF(spot.left, spot.top - height, spot.right - spot.left, 3.0 * height);
    }
    // A quarter of the line may stand out of a low row before it is cut there.
    if (spot.top + height / 4.0 < spot.above || spot.top + 0.75 * height > spot.below) {
        const QRectF wide = clip.value_or(QRectF(x - height, 0.0, width(range) + 2.0 * height, 0.0));
        clip = QRectF(wide.left(), spot.above, wide.width(), spot.below - spot.above);
    }
    double ascent = 0.0;
    int pieces = 0;
    eachPiece(shown, [&](const Font &font, const Range &) {
        ascent = qMax(ascent, m_measure->ascent(font, font.sizePt * m_scale));
        ++pieces;
    });
    eachPiece(shown, [&](const Font &font, const Range &part) {
        const double size = sizeOf(font), nominal = font.sizePt * m_scale;
        const double wide = width(part);
        const double lift = font.lift > 0 ? Raised * nominal : font.lift < 0 ? -Lowered * nominal : 0.0;
        DocumentBuilder::Decoration decoration;
        decoration.text = m_text.mid(part.from, part.size());
        decoration.pageRectPt = QRectF(x, spot.top + ascent - lift - m_measure->ascent(font, size),
                                       wide, m_measure->lineHeight(font, size));
        x += wide;
        if (decoration.text.trimmed().isEmpty() && !font.underline && !font.strikeOut) return;
        decoration.textAlign = (pieces == 1 && !clip ? spot.align : Qt::AlignLeft) | Qt::AlignTop;
        decoration.textStyle.family    = m_measure->family(font.family);
        decoration.textStyle.sizePt    = size;
        decoration.textStyle.bold      = font.bold;
        decoration.textStyle.italic    = font.italic;
        decoration.textStyle.underline = font.underline;
        decoration.textStyle.strikeOut = font.strikeOut;
        decoration.textStyle.color     = font.color.isValid() ? font.color : QColor(Qt::black);
        decoration.clipPt  = clip;
        decoration.turn    = spot.turn;
        decoration.pivotPt = spot.pivotPt;
        builder.addDecoration(decoration);
    });
}

}
