#include "engine/document/PdfiumText.hpp"

#include "engine/document/PdfiumFontChoice.hpp"
#include "engine/document/PdfiumFonts.hpp"
#include "engine/document/PdfiumObjects.hpp"
#include "engine/document/PdfiumPageSpace.hpp"

#include <fpdf_edit.h>
#include <fpdf_text.h>

#include <QHash>

#include <algorithm>
#include <cmath>

namespace {

using PdfiumObjects::rotateObject;
using PdfiumObjects::setColor;

QString typicalCharacters()
{
    QString out;
    for (char16_t c = 0x20; c < 0x7f; ++c) out += QChar(c);
    for (char16_t c = 0xa0; c <= 0xff; ++c) out += QChar(c);
    return out + QStringLiteral("\n\u2028\u2013\u2014\u2018\u2019\u201a\u201c\u201d\u201e\u2026\u2022\u20ac\u2212");
}

}

namespace {

FPDF_PAGEOBJECT roundedRectPath(const QRectF &qtRect, double radius, const PdfiumPageSpace &space)
{
    const QRectF pdf = space.toPdf(qtRect);
    const double l = pdf.left(), r = pdf.right(), b = pdf.top(), t = pdf.bottom();
    const double rad = qBound(0.0, radius, qMin(qtRect.width(), qtRect.height()) / 2.0);
    // In user space, where a page turned by /Rotate has width and height swapped.
    if (rad <= 0.0) return FPDFPageObj_CreateNewRect(l, b, pdf.width(), pdf.height());
    constexpr double k = .5522847498;
    FPDF_PAGEOBJECT p = FPDFPageObj_CreateNewPath(l + rad, b);
    FPDFPath_LineTo(p, r - rad, b);
    FPDFPath_BezierTo(p, r - rad + k * rad, b, r, b + rad - k * rad, r, b + rad);
    FPDFPath_LineTo(p, r, t - rad);
    FPDFPath_BezierTo(p, r, t - rad + k * rad, r - rad + k * rad, t, r - rad, t);
    FPDFPath_LineTo(p, l + rad, t);
    FPDFPath_BezierTo(p, l + rad - k * rad, t, l, t - rad + k * rad, l, t - rad);
    FPDFPath_LineTo(p, l, b + rad);
    FPDFPath_BezierTo(p, l, b + rad - k * rad, l + rad - k * rad, b, l + rad, b);
    FPDFPath_Close(p);
    return p;
}

void insertBoxDecoration(FPDF_PAGE page, const EditSession::Edit &edit,
                         const PdfiumPageSpace &space)
{
    const TextBoxProperties &box = edit.box;
    if (!box.backgroundEnabled && !box.borderEnabled) return;
    FPDF_PAGEOBJECT path = roundedRectPath(edit.pdfBounds, box.cornerRadiusPt, space);
    if (!path) return;
    if (box.backgroundEnabled) setColor(path, box.backgroundColor, box.opacity, false);
    const bool solidBorder = box.borderEnabled
                          && box.borderStyle == TextBoxProperties::BorderStyle::Solid;
    if (solidBorder) {
        setColor(path, box.borderColor, box.opacity, true);
        FPDFPageObj_SetStrokeWidth(path, qMax(.1, box.borderWidthPt));
    }
    FPDFPath_SetDrawMode(path, box.backgroundEnabled ? FPDF_FILLMODE_WINDING : FPDF_FILLMODE_NONE,
                         solidBorder);
    rotateObject(path, edit, space);
    FPDFPage_InsertObject(page, path);
    if (!box.borderEnabled || solidBorder) return;

    const QRectF r = space.toPdf(edit.pdfBounds);
    const double left = r.left(), right = r.right(), bottom = r.top(), top = r.bottom();
    FPDF_PAGEOBJECT dashed = FPDFPageObj_CreateNewPath(left, bottom);
    const double dash = box.borderStyle == TextBoxProperties::BorderStyle::Dotted
                            ? qMax(.2, box.borderWidthPt * .25)
                            : qMax(2., box.borderWidthPt * 4.);
    const double gap = qMax(2., box.borderWidthPt * 2.5);
    const auto edge = [&](double x1, double y1, double x2, double y2) {
        const double len = std::hypot(x2 - x1, y2 - y1);
        for (double at = 0; at < len; at += dash + gap) {
            const double e = qMin(len, at + dash);
            FPDFPath_MoveTo(dashed, x1 + (x2 - x1) * at / len, y1 + (y2 - y1) * at / len);
            FPDFPath_LineTo(dashed, x1 + (x2 - x1) * e / len, y1 + (y2 - y1) * e / len);
        }
    };
    edge(left, bottom, right, bottom);
    edge(right, bottom, right, top);
    edge(right, top, left, top);
    edge(left, top, left, bottom);
    setColor(dashed, box.borderColor, box.opacity, true);
    FPDFPageObj_SetStrokeWidth(dashed, qMax(.1, box.borderWidthPt));
    FPDFPath_SetDrawMode(dashed, FPDF_FILLMODE_NONE, true);
    rotateObject(dashed, edit, space);
    FPDFPage_InsertObject(page, dashed);
}

}

namespace PdfiumText {

void Typeset::insertInto(FPDF_PAGE page, const PdfiumPageSpace &space) const
{
    if (m_text.isEmpty() || m_styles.isEmpty()) return;
    insertBoxDecoration(page, m_edit, space);

    const QRectF &bounds = m_edit.pdfBounds;
    const QPointF base = m_layout.firstBaseline;
    const double spacing = m_edit.box.characterSpacingPt;
    const TextLayout::Advance advance = advanceFunction();
    for (int n = 0; n < m_layout.lines.size(); ++n) {
        const TextLayout::Line &line = m_layout.lines.at(n);
        // Words of a scan that stay its own pixels are not set again.
        const auto [head, tail] = m_scanKept.value(n);
        if (line.keep) continue;
        const bool whole = line.length > 0 && head >= line.length;
        // A word cut keeps some letters as pixels and is written whole for reading.
        const int headWords = m_scanParts.value(n).headWords, tailWords = m_scanParts.value(n).tailWords;
        const double baseline = bounds.top() + base.y() + line.y;
        const double lineX = bounds.left() + base.x() + line.x;

        QList<Placed> glyphs;
        if (!line.prefix.isEmpty()) {
            double x = lineX - line.prefixWidth;
            const int style = styleAt(line.start);
            for (const char32_t cp : line.prefix.toUcs4()) {
                glyphs.append({ cp, x, style });
                x += advance(-1, cp) + spacing;
            }
        }
        // Words that only move are the scan's pixels there, under text that does not show.
        const QList<Moved> moved = m_scanMoved.value(n);
        const auto hiddenAt = [&](int k) {
            return k < head || k >= line.length - tail || std::any_of(moved.cbegin(), moved.cend(), [k](const Moved &m) {
                return m.pixels && k >= m.from && k < m.to;
            });
        };
        double inkStart = -1.0;
        const int end = line.start + line.length;
        for (int i = line.start; i < end && inkStart < 0.0; ++i)
            if (!m_text.at(i).isSpace()) inkStart = lineX + TextLayout::xAt(line, m_text, i, spacing, advance);
        for (int i = line.start + line.keptCount + headWords; i < end - tailWords && !whole;) {
            char32_t cp = m_text.at(i).unicode();
            int len = 1;
            if (m_text.at(i).isHighSurrogate() && i + 1 < end && m_text.at(i + 1).isLowSurrogate()) {
                cp  = QChar::surrogateToUcs4(m_text.at(i), m_text.at(i + 1));
                len = 2;
            }
            const double x = lineX + TextLayout::xAt(line, m_text, i, spacing, advance);
            // A break the paragraph flows over within a line is a space there.
            if (cp == U'\n') cp = U' ';
            glyphs.append({ cp, x, styleAt(i), hiddenAt(i - line.start) });
            i += len;
        }
        insertRuns(page, glyphs, baseline, space);

        if (inkStart >= 0.0) underline(page, n, lineX, baseline, inkStart, space);
    }
}

void Typeset::underline(FPDF_PAGE page, int n, double lineX, double baseline, double inkStart,
                        const PdfiumPageSpace &space) const
{
    // The underlined stretches of the line, each from its first ink to its last.
    const TextLayout::Line &line = m_layout.lines.at(n);
    const double spacing = m_edit.box.characterSpacingPt;
    const TextLayout::Advance advance = advanceFunction();
    const int end = line.start + line.length;
    QList<std::pair<int, int>> stretches;
    if (m_charMarks.isEmpty()) {
        if (m_edit.underline) stretches.append({ line.start, -1 });
    } else {
        int first = -1, last = -1;
        for (int i = line.start; i <= end; ++i) {
            const bool under = i < end && i < m_text.size() && underlinedAt(i);
            if (under && !m_text.at(i).isSpace()) {
                if (first < 0) first = i;
                last = i;
            } else if (!under && first >= 0) {
                stretches.append({ first, last });
                first = -1;
            }
        }
    }
    for (const auto &[first, last] : std::as_const(stretches)) {
        const Style &s = m_styles.at(styleAt(first));
        const double thickness = qMax(0.3, s.size * 0.06);
        const double from = last < 0 ? inkStart
                                     : lineX + TextLayout::xAt(line, m_text, first, spacing, advance);
        const double to = last < 0 ? lineX + line.width
                                   : lineX + TextLayout::xAt(line, m_text, last + 1, spacing, advance);
        const QRectF stroke(from, baseline + s.size * 0.12 - thickness, to - from, thickness);
        // On a scan the line is printed as the scan printed its own strokes.
        if (printedOnScan()) {
            QPainterPath path;
            path.addRect(stroke);
            const QPointF c = m_edit.pdfBounds.center();
            m_printed.append({ QTransform().translate(c.x(), c.y()).rotate(m_edit.box.rotationDeg).translate(-c.x(), -c.y()).map(path),
                               0.0, s.fill, chosenColour(styleAt(first)), m_edit.box.opacity });
            continue;
        }
        const QRectF under = space.toPdf(stroke);
        FPDF_PAGEOBJECT rule = FPDFPageObj_CreateNewRect(under.left(), under.top(),
                                                         under.width(), under.height());
        if (!rule) continue;
        setColor(rule, s.fill, m_edit.box.opacity, false);
        FPDFPath_SetDrawMode(rule, FPDF_FILLMODE_WINDING, false);
        rotateObject(rule, m_edit, space);
        FPDFPage_InsertObject(page, rule);
    }
}

void Typeset::insertRuns(FPDF_PAGE page, const QList<Placed> &glyphs, double baseline,
                         const PdfiumPageSpace &space) const
{
    struct Run {
        int          style;
        FPDF_FONT    font;
        QString      text;
        QList<double> x;
        bool         hidden;
    };
    QList<Run> runs;
    for (const Placed &g : glyphs) {
        const QString ch = QString::fromUcs4(&g.codePoint, 1);
        // A run that starts with a space is read back without it, so a space
        // ends the run before it instead.
        if (QChar::isSpace(g.codePoint) && !runs.isEmpty()) {
            runs.last().text += ch;
            runs.last().x.append(g.x);
            continue;
        }
        FPDF_FONT font = m_fonts.at(size_t(g.style)).front()->fontFor(g.codePoint);
        if (!font) continue;
        if (runs.isEmpty() || runs.last().style != g.style || runs.last().font != font
                || runs.last().hidden != g.hidden)
            runs.append({ g.style, font, {}, {}, g.hidden });
        runs.last().text += ch;
        runs.last().x.append(g.x);
    }

    runs.removeIf([](const Run &run) { return run.text.trimmed().isEmpty(); });
    // Text drawn over itself is set as often, all of the bottom copy first.
    qsizetype deepest = 0;
    for (const Run &run : std::as_const(runs)) deepest = qMax(deepest, m_styles.at(run.style).under.size());
    for (qsizetype depth = deepest; depth > 0; --depth)
        for (const Run &run : std::as_const(runs))
            if (const qsizetype copy = m_styles.at(run.style).under.size() - depth; copy >= 0)
                insertCopy(page, run.style, int(copy), run.text.toUcs4(), run.x, baseline, space);
    for (const Run &run : std::as_const(runs)) {
        const QList<uint> codes = run.text.toUcs4();
        if (!insertOnScan(page, run.style, run.font, codes, run.x, baseline, space, run.hidden))
            insertRun(page, m_styles.at(run.style), run.font, codes, run.x, baseline, space, false);
    }
}

void Typeset::insertCopy(FPDF_PAGE page, int style, int copy, const QList<uint> &codePoints,
                         const QList<double> &x, double baseline, const PdfiumPageSpace &space) const
{
    FontChoice &fonts = *m_fonts.at(size_t(style)).at(size_t(copy) + 1);
    for (qsizetype from = 0, to = 0; from < codePoints.size(); from = to) {
        FPDF_FONT font = fonts.fontFor(codePoints.at(from));
        for (to = from + 1; to < codePoints.size(); ++to)
            if (!QChar::isSpace(codePoints.at(to)) && fonts.fontFor(codePoints.at(to)) != font) break;
        if (font)
            insertRun(page, m_styles.at(style).under.at(copy), font, codePoints.mid(from, to - from),
                      x.mid(from, to - from), baseline, space);
    }
}

void Typeset::insertRun(FPDF_PAGE page, const Style &s, FPDF_FONT font, const QList<uint> &codePoints,
                        const QList<double> &x, double baseline,
                        const PdfiumPageSpace &space, bool hidden) const
{
    FPDF_PAGEOBJECT obj = FPDFPageObj_CreateTextObj(m_doc, font, float(s.size));
    if (!obj) return;
    PdfiumFonts::setText(obj, font, QString::fromUcs4(
        reinterpret_cast<const char32_t *>(codePoints.constData()), codePoints.size()));
    if (codePoints.size() > 1) {
        std::vector<float> positions;
        for (int i = 1; i < codePoints.size(); ++i)
            positions.push_back(float((x.at(i) - x.first()) / s.a));
        if (!FPDFText_SetPositions(obj, positions.data(), positions.size())) {
            FPDFPageObj_Destroy(obj);
            for (int i = 0; i < codePoints.size(); ++i)
                if (!QChar::isSpace(codePoints.at(i)))
                    insertRun(page, s, font, { codePoints.at(i) }, { x.at(i) }, baseline,
                              space, hidden);
            return;
        }
    }
    // The glyphs stand upright on the shown page, whatever way the page turns.
    const QPointF across = space.rightward() * s.a;
    const QPointF up = space.rightward() * s.c + space.upward();
    const QPointF origin = space.toPdf(QPointF(x.first(), baseline - s.rise) + s.by);
    const FS_MATRIX m { float(across.x()), float(across.y()), float(up.x()), float(up.y()),
                        float(origin.x()), float(origin.y()) };
    FPDFPageObj_SetMatrix(obj, &m);
    setColor(obj, s.fill, m_edit.box.opacity, false);
    if (s.mode != 0) {
        FPDFTextObj_SetTextRenderMode(obj, FPDF_TEXT_RENDERMODE(s.mode));
        if (s.stroke.isValid()) setColor(obj, s.stroke, m_edit.box.opacity, true);
        FPDFPageObj_SetStrokeWidth(obj, float(s.strokeWidth));
    }
    if (hidden) FPDFTextObj_SetTextRenderMode(obj, FPDF_TEXTRENDERMODE_INVISIBLE);
    if (!s.blend.isEmpty()) FPDFPageObj_SetBlendMode(obj, s.blend.constData());
    rotateObject(obj, m_edit, space);
    FPDFPage_InsertObject(page, obj);
}

QList<TextLayout::OriginalLine> Typeset::laidLines(QList<QList<TextLayout::Source>> *sources,
                                                   QList<QList<TextLayout::Mark>> *marks) const
{
    // Where every character of the text is set, line by line, and a character
    // of the document in its style for each.
    QList<TextLayout::OriginalLine> out;
    const QRectF &bounds = m_edit.pdfBounds;
    const QPointF base = m_layout.firstBaseline;
    const double spacing = m_edit.box.characterSpacingPt;
    const TextLayout::Advance advance = advanceFunction();
    for (const TextLayout::Line &line : m_layout.lines) {
        TextLayout::OriginalLine laid;
        QList<TextLayout::Source> lineSources;
        QList<TextLayout::Mark> lineMarks;
        laid.baseline = bounds.top() + base.y() + line.y;
        const double lineX = bounds.left() + base.x() + line.x;
        double top = laid.baseline, bottom = laid.baseline;
        const int end = line.start + line.length;
        for (int i = line.start; i < end && i < m_text.size(); ++i) {
            const QChar ch = m_text.at(i);
            if (ch == u'\n' || ch == QChar(TextLayout::kSoftBreak)) continue;
            const double size = m_styles.at(styleAt(i)).size;
            laid.text += ch;
            laid.charX.append(lineX + TextLayout::xAt(line, m_text, i, spacing, advance));
            laid.objectStart.append(false);
            top    = qMin(top, laid.baseline - size * 0.8);
            bottom = qMax(bottom, laid.baseline + size * 0.25);
            // A marked character is read as its own style plus the mark.
            lineSources.append(m_styleSources.value(m_unmarked.value(i, styleAt(i))));
            lineMarks.append(m_charMarks.value(i));
        }
        if (laid.text.isEmpty()) continue;
        // What the layout keeps is still the original objects, set where
        // they were, so it is kept again when the box is edited again.
        if (m_keep && line.original >= 0 && line.original < m_edit.originalLines.size()) {
            const TextLayout::OriginalLine &o = m_edit.originalLines.at(line.original);
            const int kept = line.keep ? int(o.text.size()) : line.keptCount;
            for (int k = 0; k < kept && k < laid.objectStart.size() && k < o.objectStart.size(); ++k)
                laid.objectStart[k] = o.objectStart.at(k);
        }
        laid.endX = lineX + TextLayout::xAt(line, m_text, end, spacing, advance);
        laid.rect = QRectF(QPointF(laid.charX.first(), top), QPointF(laid.endX, bottom));
        out.append(laid);
        if (sources) sources->append(lineSources);
        if (marks) marks->append(lineMarks);
    }
    return out;
}

TextLayout::Metrics Typeset::metrics() const
{
    TextLayout::Metrics out;
    if (m_styles.isEmpty()) return out;
    out.original       = m_original;
    out.originalStyles = m_originalStyles;
    out.originals      = m_edit.originalLines;
    out.anchor         = m_anchor;
    out.holdGaps       = m_edit.scanned;
    out.scanSpacingPt  = m_edit.scanSpacingPt * m_scanScale;
    out.scanScale      = m_scanScale;
    out.boxTopLeft     = m_edit.pdfBounds.topLeft();
    out.sources        = m_sources;
    out.sourceStyles   = m_sourceStyles;
    out.styleSources   = m_styleSources;
    out.marks          = m_marks;
    out.markStyles     = m_markStyles;
    out.scanMarks      = m_edit.scanMarks;
    // The usual characters come along, so typing them needs no new metrics.
    const QString characters = TextLayout::measuredCharacters(m_text, m_edit.box.listStyle)
                             + typicalCharacters();
    const QList<uint> measured = characters.toUcs4();
    for (int s = 0; s < m_styles.size(); ++s) {
        const Style &style = m_styles.at(s);
        out.sizes.append(style.size);
        m_fonts.at(size_t(s)).front()->prepare(characters);
        QHash<uint, double> table;
        for (const uint cp : measured)
            if (!table.contains(cp)) table.insert(cp, advance(s, char32_t(cp)));
        table.insert(uint(u'\t'), table.value(uint(u' ')));
        out.advances.append(table);
        // The family as the document names it, unless one was picked; bold
        // and italic as drawn, also where they are simulated.
        const PdfiumFonts::Face face = PdfiumFonts::faceOf(style.font);
        out.appearances.append({ !style.family.isEmpty() ? style.family
                                 : m_edit.familyChanged
                                     ? m_edit.fontFamily
                                     : PdfiumFonts::familyName(m_ownFonts.value(s, style.font)),
                                 style.size,
                                 face.bold || style.mode == FPDF_TEXTRENDERMODE_FILL_STROKE,
                                 face.italic || std::abs(style.c) > 0.05, style.fill });
    }
    return out;
}

}
