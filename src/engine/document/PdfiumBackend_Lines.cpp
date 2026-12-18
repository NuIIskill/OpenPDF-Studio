#include "engine/document/PdfiumBackend.hpp"

#include "app/PdfPwStore.hpp"
#include "engine/document/PdfiumFonts.hpp"
#include "engine/document/PdfiumLines.hpp"
#include "engine/document/PdfiumPageSpace.hpp"
#include "engine/document/PdfiumScanText.hpp"
#include "engine/document/PdfiumTextRules.hpp"
#include "engine/edit/ContentMap.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/edit/TextGutters.hpp"

#include <fpdf_edit.h>
#include <fpdf_annot.h>
#include <fpdf_doc.h>

#include <QHash>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

bool wordGap(const PdfiumChar &before, const PdfiumChar &after)
{
    const double size = qMax(before.fontSize, after.fontSize);
    return after.originX - before.endX > before.trackGap + 0.15 * size;
}

// Letter-spaced text is written with the same pen gap between every glyph;
// a gap no wider than that is spacing, not a word break, whether PDFium
// generated a space for it or the glyph boxes would suggest one.
// An OCR layer may write the words of a line on a page lying askew each in a
// level matrix, but stepping along the slope; others level and at one height.
// Where its level words step like that, they are levelled by the slope of its
// askew ones.
void levelSteppedWords(std::vector<PdfiumChar> &chars)
{
    std::vector<double> slopes;
    for (const PdfiumChar &c : chars)
        if (c.askew && c.slope != 0.0) slopes.push_back(c.slope);
    if (slopes.empty()) return;
    std::nth_element(slopes.begin(), slopes.begin() + slopes.size() / 2, slopes.end());
    const double slope = slopes[slopes.size() / 2];
    std::vector<double> steps;
    const PdfiumChar *last = nullptr;
    for (const PdfiumChar &c : chars) {
        if (!c.askew || c.slope != 0.0 || !c.hiddenWord || (last && last->hiddenWord == c.hiddenWord)) continue;
        if (last && c.originX > last->originX && std::abs(c.baseline - last->baseline) < c.fontSize)
            steps.push_back((c.baseline - last->baseline) / (c.originX - last->originX));
        last = &c;
    }
    if (steps.empty()) return;
    std::nth_element(steps.begin(), steps.begin() + steps.size() / 2, steps.end());
    const double step = steps[steps.size() / 2];
    if (std::abs(step - slope) >= std::abs(step)) return;
    for (PdfiumChar &c : chars)
        if (c.askew && c.slope == 0.0) c.level = c.baseline - c.originX * slope;
}

void dropLetterSpacing(std::vector<PdfiumChar> &chars)
{
    QHash<const void *, QList<double>> gaps;
    const PdfiumChar *last = nullptr;
    for (const PdfiumChar &c : chars) {
        if (c.ch.at(0).isSpace()) continue;
        if (last && last->object && last->object == c.object)
            gaps[c.object].append(c.originX - last->endX);
        last = &c;
    }
    QHash<const void *, double> median;
    for (auto it = gaps.begin(); it != gaps.end(); ++it) {
        QList<double> &g = it.value();
        std::sort(g.begin(), g.end());
        median.insert(it.key(), qMax(0.0, g.at(g.size() / 2)));
    }
    for (PdfiumChar &c : chars) c.trackGap = median.value(c.object, 0.0);

    for (size_t i = 1; i + 1 < chars.size(); ++i) {
        PdfiumChar &c = chars[i];
        if (!c.generated || !c.ch.at(0).isSpace()) continue;
        const PdfiumChar &before = chars[i - 1], &after = chars[i + 1];
        if (before.object && before.object == after.object && !before.ch.at(0).isSpace()
                && !wordGap(before, after))
            c.ch.clear();
    }
    chars.erase(std::remove_if(chars.begin(), chars.end(),
                               [](const PdfiumChar &c) { return c.ch.isEmpty(); }),
                chars.end());
}

// A smaller character raised or lowered next to a larger one (an index, a
// footnote mark) is part of that character's line, not a line of its own.
void joinRaisedCharacters(std::vector<PdfiumChar> &chars)
{
    std::vector<double> written(chars.size());
    for (size_t i = 0; i < chars.size(); ++i) written[i] = chars[i].baseline;
    for (int pass = 0; pass < 2; ++pass)
    for (size_t i = 0; i < chars.size(); ++i) {
        PdfiumChar &c = chars[i];
        // A space only follows the raised characters of its own run, as after "mc2 mit".
        const bool space = c.ch.at(0).isSpace();
        for (const size_t j : { i - 1, i + 1 }) {
            if (j >= chars.size()) continue;
            const PdfiumChar &n = chars[j];
            if (n.ch.at(0).isSpace() || n.turned != c.turned || n.turn != c.turn) continue;
            const double gap = qMax(c.box.left() - n.box.right(), n.box.left() - c.box.right());
            const bool sameRun = std::abs(written[j] - written[i]) < 0.5
                              && n.baseline != written[j];
            const double shift = std::abs(written[i] - written[j]);
            const bool raised = !space && c.fontSize < n.fontSize * 0.9 && shift >= 0.5
                             && shift <= n.fontSize * 0.6;
            if ((sameRun || raised) && gap <= qMax(n.fontSize, c.fontSize) * 0.5) {
                c.level += n.baseline - c.baseline;
                c.baseline = n.baseline;
                break;
            }
        }
    }
}

}

namespace {

bool centerInAny(const QRectF &box, const QList<QRectF> &zones)
{
    const QPointF c = box.center();
    for (const QRectF &z : zones)
        if (z.contains(c)) return true;
    return false;
}

// Puts the characters in reading order: first into rows by baseline, then
// left to right. The tolerance follows the font size, not each glyph's height,
// so a capital and a small letter of one line never land in different rows
// when a neighbouring column's baseline lies a few points off.
void sortIntoRows(std::vector<PdfiumChar> &chars)
{
    std::vector<size_t> order(chars.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (chars[a].turn != chars[b].turn) return chars[a].turn < chars[b].turn;
        if (chars[a].level != chars[b].level) return chars[a].level < chars[b].level;
        return chars[a].index < chars[b].index;
    });
    int row = -1;
    double start = 0.0;
    bool turned = false;
    int turn = 0;
    for (const size_t k : order) {
        PdfiumChar &c = chars[k];
        const double size = c.fontSize > 0.0 ? c.fontSize : c.box.height();
        if (row < 0 || c.turned != turned || c.turn != turn
                || c.level - start > qMax(2.0, size * 0.3)) {
            ++row;
            start = c.level;
            turned = c.turned;
            turn = c.turn;
        }
        c.row = row;
    }
    // The characters of a word of an OCR layer stay together, where the word's letters begin: the space
    // before it may stand far off, behind what was read before it on the row.
    QHash<std::pair<int, const void *>, double> wordLeft;
    for (const PdfiumChar &c : chars) {
        if (!c.hiddenWord || c.ch.at(0).isSpace()) continue;
        const auto key = std::make_pair(c.row, c.hiddenWord);
        const auto it = wordLeft.constFind(key);
        if (it == wordLeft.cend() || c.box.left() < it.value()) wordLeft.insert(key, c.box.left());
    }
    const auto leftOf = [&](const PdfiumChar &c) {
        const auto it = c.hiddenWord ? wordLeft.constFind(std::make_pair(c.row, c.hiddenWord)) : wordLeft.cend();
        return it == wordLeft.cend() ? c.box.left() : it.value();
    };
    std::sort(chars.begin(), chars.end(), [&](const PdfiumChar &a, const PdfiumChar &b) {
        if (a.row != b.row) return a.row < b.row;
        const double la = leftOf(a), lb = leftOf(b);
        if (la != lb) return la < lb;
        return a.index < b.index;
    });
}

int anchorIndex(const std::vector<PdfiumChar> &chars, const QPointF &at)
{
    if (chars.empty()) return -1;
    int    best     = -1;
    double bestDist = std::numeric_limits<double>::max();
    for (size_t i = 0; i < chars.size(); ++i) {
        const QRectF &b = chars[i].box;
        const QPointF pt = chars[i].turn ? QTransform().rotate(-chars[i].turn).map(at) : at;
        const double dy = qMax(0.0, qMax(b.top()  - pt.y(), pt.y() - b.bottom()));
        const double dx = qMax(0.0, qMax(b.left() - pt.x(), pt.x() - b.right()));
        const double d  = dy * 8.0 + dx;
        if (d < bestDist) { bestDist = d; best = static_cast<int>(i); }
    }
    return best;
}

}

// Text queries of the editor read the same page many times per click; the
// last pages read stay loaded with their text. They are never changed.
FPDF_PAGE PdfiumBackend::readPage(int page) const
{
    constexpr size_t kKept = 2;
    for (size_t i = 0; i < m_readPages.size(); ++i) {
        if (m_readPages[i].index != page) continue;
        const ReadPage hit = m_readPages[i];
        m_readPages.erase(m_readPages.begin() + qsizetype(i));
        m_readPages.insert(m_readPages.begin(), hit);
        return hit.page;
    }
    if (!m_doc || page < 0 || page >= pageCount()) return nullptr;
    FPDF_PAGE loaded = FPDF_LoadPage(m_doc, page);
    if (!loaded) return nullptr;
    m_readPages.insert(m_readPages.begin(), { page, loaded, nullptr });
    while (m_readPages.size() > kKept) {
        if (m_readPages.back().text) FPDFText_ClosePage(m_readPages.back().text);
        FPDF_ClosePage(m_readPages.back().page);
        m_readPages.pop_back();
    }
    return loaded;
}

FPDF_TEXTPAGE PdfiumBackend::readText(int page) const
{
    if (!readPage(page)) return nullptr;
    ReadPage &front = m_readPages.front();
    if (!front.text) front.text = FPDFText_LoadPage(front.page);
    return front.text;
}

namespace {

// Text over other text that something opaque is drawn over, as an older heading under a panel, looks the same without it.
QSet<const void *> coveredBy(FPDF_PAGE pg, const std::vector<PdfiumChar> &chars)
{
    std::vector<int> order;
    for (int i = 0; i < int(chars.size()); ++i) {
        const PdfiumChar &c = chars[size_t(i)];
        if (c.object && !c.hiddenWord && !c.generated && c.turn == 0 && !c.ch.at(0).isSpace() && !c.box.isEmpty())
            order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return chars[size_t(a)].box.left() < chars[size_t(b)].box.left(); });
    QHash<const void *, QRectF> overlapping;
    for (size_t k = 0; k < order.size(); ++k) {
        const PdfiumChar &a = chars[size_t(order[k])];
        for (size_t n = k + 1; n < order.size() && chars[size_t(order[n])].box.left() < a.box.right(); ++n) {
            const PdfiumChar &b = chars[size_t(order[n])];
            const QRectF hit = a.box.intersected(b.box);
            if (a.object == b.object || hit.isEmpty()) continue;
            if (hit.width() * hit.height() < 0.2 * qMin(a.box.width() * a.box.height(), b.box.width() * b.box.height())) continue;
            // A copy set exactly over its original is read as one already.
            if (a.ch == b.ch && std::abs(a.originX - b.originX) < 0.1 && std::abs(a.baseline - b.baseline) < 0.1) continue;
            overlapping[a.object] |= a.box;
            overlapping[b.object] |= b.box;
        }
    }
    constexpr double kScale = 2.0;
    const auto draw = [pg](const QRect &px) {
        FPDF_BITMAP bitmap = FPDFBitmap_Create(px.width(), px.height(), 0);
        if (!bitmap) return QByteArray();
        FPDFBitmap_FillRect(bitmap, 0, 0, px.width(), px.height(), 0xffffffff);
        const FS_MATRIX matrix { float(kScale), 0.f, 0.f, float(kScale), float(-px.left()), float(-px.top()) };
        const FS_RECTF clip { 0.f, 0.f, float(px.width()), float(px.height()) };
        FPDF_RenderPageBitmapWithMatrix(bitmap, pg, &matrix, &clip, 0);
        const QByteArray out(static_cast<const char *>(FPDFBitmap_GetBuffer(bitmap)),
                             qsizetype(FPDFBitmap_GetStride(bitmap)) * px.height());
        FPDFBitmap_Destroy(bitmap);
        return out;
    };
    QSet<const void *> covered;
    for (auto it = overlapping.cbegin(); it != overlapping.cend(); ++it) {
        const QRect px = QRectF(it.value().topLeft() * kScale, it.value().size() * kScale).toAlignedRect().adjusted(-1, -1, 1, 1);
        if (qint64(px.width()) * px.height() > 4'000'000) continue;
        auto object = static_cast<FPDF_PAGEOBJECT>(const_cast<void *>(it.key()));
        const QByteArray shown = draw(px);
        FPDFPageObj_SetIsActive(object, false);
        const QByteArray without = draw(px);
        FPDFPageObj_SetIsActive(object, true);
        if (!shown.isEmpty() && shown == without) covered.insert(it.key());
    }
    return covered;
}

}

QSet<const void *> PdfiumBackend::coveredText(int page, FPDF_PAGE pg, const std::vector<PdfiumChar> &chars, bool whole) const
{
    for (ReadPage &kept : m_readPages) {
        if (kept.index != page || kept.page != pg) continue;
        if (kept.coverRead) return kept.covered;
        const QSet<const void *> covered = coveredBy(pg, chars);
        // A read that left parts of the page out says nothing about them.
        if (whole) {
            kept.covered = covered;
            kept.coverRead = true;
        }
        return covered;
    }
    return {};
}

void PdfiumBackend::dropReadPages() const
{
    for (const ReadPage &kept : m_readPages) {
        if (kept.text) FPDFText_ClosePage(kept.text);
        FPDF_ClosePage(kept.page);
    }
    m_readPages.clear();
}

namespace {

/// How a character stands on the page: hidden, turned by quarters or askew with a tilted scan.
struct Stance {
    bool   invisible;
    double angle;
    double tilt;
    bool   askew;
    bool   turned;
    int    turn;
};

Stance stanceOf(FPDF_TEXTPAGE tp, int i, FPDF_PAGEOBJECT object, const PdfiumPageSpace &space)
{
    // Text turned by quarter turns is read in its own direction: it is set
    // into lines turned upright and turned back onto the page afterwards.
    // A slant, as of sheared italics, keeps the page's direction.
    const bool invisible = object && FPDFTextObj_GetTextRenderMode(object) == FPDF_TEXTRENDERMODE_INVISIBLE;
    // PDFium's angle of a character leans further the more it is squeezed,
    // as an OCR layer squeezes its narrow words; their matrix keeps the slope.
    double angle = FPDFText_GetCharAngle(tp, i);
    if (FS_MATRIX m; invisible && angle >= 0.0 && FPDFText_GetMatrix(tp, i, &m) && (m.a != 0.0f || m.b != 0.0f))
        angle = std::fmod(2.0 * M_PI - std::atan2(double(m.b), double(m.a)), 2.0 * M_PI);
    // An OCR layer over a page scanned a little askew slopes with it: it is
    // read as level text, its rows told apart where they would stand level.
    constexpr double kAskew = 0.0524;
    const double shown = space.shownAngle(angle);
    const double tilt = shown > M_PI ? shown - 2.0 * M_PI : shown;
    const bool askew = angle >= 0.0 && std::abs(tilt) <= kAskew && invisible;
    const bool turned = !askew && !space.upright(angle);
    const int turn = turned ? 90 * (int(std::lround(space.shownAngle(angle) / (M_PI / 2))) % 4)
                            : 0;
    return { invisible, angle, tilt, askew, turned, turn };
}

std::vector<PdfiumChar> readChars(FPDF_TEXTPAGE tp, const PdfiumPageSpace &space, const QList<QRectF> &scanBoxes,
                                  const QList<QRectF> &exclude, bool blocks)
{
    const int    total      = FPDFText_CountChars(tp);

    std::vector<PdfiumChar> chars;
    chars.reserve(total > 0 ? total : 0);
    int scanWord = -1;
    for (int i = 0; i < total; ++i) {
        double left = 0, right = 0, bottom = 0, top = 0;
        if (!FPDFText_GetCharBox(tp, i, &left, &right, &bottom, &top)) continue;

        char32_t cp = FPDFText_GetUnicode(tp, i);
        if (cp == 0 || cp == u'\r' || cp == u'\n') continue;
        // PDFium reports a hyphen that ends a line as U+0002.
        if (cp == 0x0002) cp = u'-';
        const QString ch = QChar::requiresSurrogates(cp) ? QString::fromUcs4(&cp, 1)
                                                         : QString(QChar(char16_t(cp)));

        double originX = 0, originY = 0;
        FPDFText_GetCharOrigin(tp, i, &originX, &originY);

        FPDF_PAGEOBJECT object = FPDFText_GetTextObject(tp, i);
        const auto [invisible, angle, tilt, askew, turned, turn] = stanceOf(tp, i, object, space);
        const QTransform unturn = QTransform().rotate(-turn);
        QRectF box = unturn.mapRect(space.toView(left, bottom, right, top));
        const QPointF origin = unturn.map(space.toView(originX, originY));
        originX = origin.x();
        double baseline = origin.y();
        // A scanned character stands where OCR found it, a space after the character before it.
        const QRectF scanned = scanBoxes.value(i);
        if (!scanned.isEmpty()) {
            box     = scanned;
            originX = scanned.left();
        } else if (!scanBoxes.isEmpty()) {
            box.setWidth(0.0);
        }

        double level = askew ? baseline - originX * std::tan(tilt) : baseline;
        double slope = askew ? std::tan(tilt) : 0.0;
        bool leaning = askew;

        // A space that the writer placed through the text matrix instead of a
        // glyph comes back with an empty box at a meaningless spot; Qt's own PDF
        // writer does exactly that. Sorted by that spot it ends up somewhere in
        // the middle of another word, and every word on the page runs into the
        // next. Anchored to the character before it, it lands where it belongs.
        if (box.width() <= 0.0 && !chars.empty()) {
            const PdfiumChar &previous = chars.back();
            box      = QRectF(previous.box.right(), previous.box.top(),
                              0.01, previous.box.height());
            baseline = previous.baseline;
            level    = previous.level;
            slope    = previous.slope;
            leaning  = previous.askew;
            if (!scanBoxes.isEmpty()) originX = previous.endX;
        }
        if (box.width() <= 0.0 && box.height() <= 0.0) continue;

        if (centerInAny(QTransform().rotate(turn).mapRect(box), exclude)) continue;

        // An edit takes turned text only where it is turned by whole quarters.
        if (turned && blocks && space.quarterTurn(angle) < 0) continue;

        const double fontSize = PdfiumTextRules::effectiveFontSize(tp, i);
        const double advance = object && scanned.isEmpty() ? PdfiumFonts::glyphWidth(FPDFTextObj_GetFont(object),
                                                               cp, fontSize)
                                      : box.width();
        const bool generated = FPDFText_IsGenerated(tp, i) == 1;
        // The letters of a ligature ("ff", "Th") come back on one glyph, each
        // from its start; set apart by the first one's advance they are set
        // anew as the word they spell.
        const bool ligated = !chars.empty() && chars.back().object == object
                          && chars.back().index == i - 1
                          && std::abs(chars.back().originX - originX) < 1e-3
                          && std::abs(chars.back().box.left() - box.left()) < 1e-3
                          && std::abs(chars.back().box.right() - box.right()) < 1e-3;
        if (ligated) originX = chars.back().endX;
        // An OCR layer's word may be stretched over the words after it; its
        // characters are read together, and a space added after it with them.
        // What OCR read here holds a whole line in one object: its words are told by their spaces.
        if (!scanBoxes.isEmpty() && (cp == u' ' || scanWord < 0)) scanWord = i;
        const void *hiddenWord = !scanBoxes.isEmpty()
            ? static_cast<const void *>(scanBoxes.constData() + qBound(0, scanWord, int(scanBoxes.size()) - 1))
            : invisible ? object : (generated && !chars.empty() && chars.back().index == i - 1 ? chars.back().hiddenWord : nullptr);
        chars.push_back({ box, ch, i, fontSize, baseline, originX,
                          originX + (advance > 0.0 ? advance : box.width()), object });
        chars.back().hiddenWord = hiddenWord;
        chars.back().ligated = ligated;
        chars.back().generated = generated;
        chars.back().turned    = turned;
        chars.back().turn      = turn;
        chars.back().written   = baseline;
        chars.back().level     = level;
        chars.back().slope     = slope;
        chars.back().askew     = leaning;
    }
    return chars;
}

QList<QRectF> textObjectBoxes(FPDF_PAGE pg, const PdfiumPageSpace &space)
{
    QList<QRectF> textObjects;
    const int objects = FPDFPage_CountObjects(pg);
    for (int i = 0; i < objects; ++i) {
        FPDF_PAGEOBJECT obj = FPDFPage_GetObject(pg, i);
        if (!obj || FPDFPageObj_GetType(obj) != FPDF_PAGEOBJ_TEXT) continue;
        float l = 0, b = 0, r = 0, t = 0;
        if (!FPDFPageObj_GetBounds(obj, &l, &b, &r, &t)) continue;
        textObjects.append(space.toView(l, b, r, t));
    }
    return textObjects;
}

}

std::vector<PdfiumLine> PdfiumBackend::linesOfPage(int page,
                                                   const QList<QRectF> &exclude,
                                                   const std::optional<QPointF> &from,
                                                   const std::optional<QPointF> &to,
                                                   LineSplit split) const
{
    std::vector<PdfiumLine> lines;
    if (!m_doc) return lines;

    FPDF_PAGE pg = readPage(page);
    if (!pg) return lines;
    FPDF_TEXTPAGE tp = readText(page);
    if (!tp) return lines;
    QList<QRectF> scanBoxes;
    if (readScan(page, pg, tp)) scanBoxes = m_scanText->boxes(page);

    const PdfiumPageSpace space(pg);
    std::vector<PdfiumChar> chars = readChars(tp, space, scanBoxes, exclude, split == LineSplit::Blocks);
    if (const QSet<const void *> covered = scanBoxes.isEmpty() ? coveredText(page, pg, chars, exclude.isEmpty())
                                                                : QSet<const void *>();
            !covered.isEmpty()) {
        // A space PDFium adds after covered text goes with it.
        int gone = -2;
        std::vector<PdfiumChar> seen;
        seen.reserve(chars.size());
        for (PdfiumChar &c : chars) {
            if (covered.contains(c.object) || (c.generated && c.index == gone + 1)) gone = c.index;
            else seen.push_back(std::move(c));
        }
        chars = std::move(seen);
    }
    levelSteppedWords(chars);
    dropLetterSpacing(chars);
    joinRaisedCharacters(chars);
    sortIntoRows(chars);

    int first = 0;
    int last  = static_cast<int>(chars.size()) - 1;
    if (from) first = anchorIndex(chars, *from);
    if (to)   last  = anchorIndex(chars, *to);
    // Turned text can read against the drag.
    if (last >= 0 && first > last && (chars[size_t(first)].turn != 0 || chars[size_t(last)].turn != 0))
        std::swap(first, last);

    QList<QRectF> textObjects;
    if (split == LineSplit::Blocks && scanBoxes.isEmpty()) textObjects = textObjectBoxes(pg, space);

    if (!chars.empty() && first >= 0 && last >= first)
        lines = buildLines(chars, first, last, split, textObjects);

    for (PdfiumLine &line : lines) {
        const QTransform turn = QTransform().rotate(line.turn);
        line.shown = turn.mapRect(line.rect);
        for (QPointF &at : line.charIn) at = turn.map(at);
    }
    return lines;
}

namespace {

/// Where the lines of a page part into blocks: its rows of ink and the gaps and word starts an OCR layer leaves.
class BlockGaps
{
public:
    BlockGaps(const std::vector<PdfiumChar> &chars, int first, int last, bool blocks);

    QList<TextGutters::Row> rows;
    std::vector<int>        rowOf;

    bool amongLetters(const PdfiumChar &p, const PdfiumChar &c) const
    {
        if (lettersOf.value({ p.row, p.hiddenWord }) != 1 || lettersOf.value({ c.row, c.hiddenWord }) != 1) return false;
        // By the step from one letter to the next: up to a place left empty between two of them.
        const double step = c.box.left() - p.box.left();
        const QList<std::pair<double, double>> gaps = hiddenGaps.value(c.row);
        return std::any_of(gaps.cbegin(), gaps.cend(), [&](const std::pair<double, double> &g) {
            const bool before = std::abs(g.second - p.box.left()) < 0.01, after = std::abs(g.first - c.box.right()) < 0.01;
            // The step beside is a letter's too, not the way to another entry on the row.
            const double beside = g.second - g.first + (before ? p.box.width() : c.box.width());
            return (before || after) && beside * 2.2 >= step && beside <= step * 1.5;
        });
    }

    int startsIn(int rowAt, double x, double fontSize) const
    {
        int alike = 0;
        // OCR finds a word's left edge a side bearing off, by its first letter.
        for (const int k : { rowAt - 2, rowAt - 1, rowAt + 1, rowAt + 2 })
            alike += std::any_of(wordStarts.value(k).cbegin(), wordStarts.value(k).cend(), [&](double at) {
                return std::abs(at - x) <= qMax(1.5, fontSize * 0.15);
            });
        return alike;
    }

    bool column(int rowAt, double from, double to, double fontSize) const
    {
        const auto ink = inkRowOf.constFind(rowAt);
        return to - from >= fontSize * 0.5 && ink != inkRowOf.cend() && startsIn(rowAt, to, fontSize) >= 2
            && TextGutters::separates(rows, ink.value(), from, to);
    }

    bool widerThan(const PdfiumChar &p, const PdfiumChar &c, double fontSize, double times) const
    {
        const double gap = c.box.left() - p.box.right();
        if (!c.hiddenWord || !p.hiddenWord || gap >= fontSize * 4.0) return true;
        const QList<std::pair<double, double>> gaps = hiddenGaps.value(c.row);
        double left = -1e9, right = 1e9;
        for (const auto &[from, to] : gaps) {
            if (!column(c.row, from, to, fontSize)) continue;
            if (to <= p.box.right()) left = qMax(left, to);
            else if (from >= c.box.left()) right = qMin(right, from);
        }
        QList<double> others;
        for (const auto &[from, to] : gaps)
            if (from >= left && to <= right && !(qFuzzyCompare(from, p.box.right()) && qFuzzyCompare(to, c.box.left())))
                others.append(to - from);
        if (others.isEmpty()) return true;
        std::sort(others.begin(), others.end());
        return gap >= others.at(others.size() / 2) * times;
    }
    // A justified line spreads its words evenly; a cell of a table stands
    // apart by a gap unlike the ones beside it.
    bool standsOut(const PdfiumChar &p, const PdfiumChar &c, double fontSize) const
    {
        if (widerThan(p, c, fontSize, 2.0)) return true;
        const QList<std::pair<double, double>> gaps = hiddenGaps.value(c.row);
        const double gap = c.box.left() - p.box.right();
        double before = -1.0, after = -1.0;
        for (const auto &[from, to] : gaps) {
            if (column(c.row, from, to, fontSize)) continue;
            if (to <= p.box.right() + 0.01 && (before < 0.0 || from > before)) before = from;
            if (from >= c.box.left() - 0.01 && (after < 0.0 || from < after)) after = from;
        }
        for (const auto &[from, to] : gaps)
            if ((from == before || from == after) && gap > 0.0 && (to - from) / gap >= 0.6 && (to - from) / gap <= 1.67)
                return false;
        return true;
    }
    // A line of a column starts where a line next to it starts; words of a
    // fixed pitch face start alike anywhere, so the gap is wider than most too.
    bool startsAlike(const PdfiumChar &c, double fontSize) const
    {
        for (const int k : { c.row - 1, c.row + 1 })
            for (const double x : wordStarts.value(k))
                if (std::abs(x - c.box.left()) <= qMax(0.75, fontSize * 0.08)) return true;
        return false;
    }

private:
    QHash<int, QList<std::pair<double, double>>> hiddenGaps;
    QHash<int, QList<double>>                    wordStarts;
    QHash<int, int>                              inkRowOf;
    QHash<std::pair<int, const void *>, int>     lettersOf;
};

BlockGaps::BlockGaps(const std::vector<PdfiumChar> &chars, int first, int last, bool blocks)
    : rowOf(chars.size(), -1)
{
    // The rows of ink, so that a gap running down through several of them is
    // read as a column or cell boundary even where it is narrow.
    if (blocks) {
        int rowOfLast = -1;
        for (int i = first; i <= last && i < static_cast<int>(chars.size()); ++i) {
            const PdfiumChar &c = chars[i];
            if (c.ch.at(0).isSpace()) continue;
            if (rows.isEmpty() || c.row != rowOfLast) {
                rows.append(TextGutters::Row { c.baseline, 0.0, {} });
                rowOfLast = c.row;
            }
            rows.last().size = qMax(rows.last().size, c.fontSize);
            rows.last().ink.append({ c.box.left(), c.box.right() });
            rowOf[i] = int(rows.size()) - 1;
        }
    }

    // An OCR layer may space the words of a justified line wider than a gap
    // between blocks, in a narrow column wider than the gutter beside it: a
    // column starts where a white channel runs down and words start alike in
    // rows around; another gap parts blocks only where it is far wider than
    // the other gaps of its column in the row or as wide as between table
    // cells, or, running down as a channel, where the words after it start
    // alike in the rows next to it.
    {
        QHash<int, int> lastInk;
        for (int i = first; i <= last && i < static_cast<int>(chars.size()); ++i) {
            const PdfiumChar &c = chars[i];
            if (c.ch.at(0).isSpace()) continue;
            if (rowOf[i] >= 0) inkRowOf.insert(c.row, rowOf[i]);
            const auto it = lastInk.constFind(c.row);
            if (it == lastInk.cend()) {
                wordStarts[c.row].append(c.box.left());
            } else {
                const PdfiumChar &p = chars[size_t(it.value())];
                if (c.hiddenWord && p.hiddenWord && c.hiddenWord != p.hiddenWord)
                    hiddenGaps[c.row].append({ p.box.right(), c.box.left() });
                if (PdfiumTextRules::separatesWords(p.box, c.box, qMax(p.fontSize, c.fontSize)))
                    wordStarts[c.row].append(c.box.left());
            }
            lastInk.insert(c.row, i);
        }
    }
    // Letters set apart are each a word of the layer: a step among them not far wider than the one beside it parts no column.
    // A line's last word and the next line's first are one word to the layer: counted by row.
    for (int i = first; i <= last && i < static_cast<int>(chars.size()); ++i)
        if (chars[i].hiddenWord && !chars[i].ch.at(0).isSpace()) ++lettersOf[{ chars[i].row, chars[i].hiddenWord }];
}

}

std::vector<PdfiumLine> PdfiumBackend::buildLines(const std::vector<PdfiumChar> &chars,
                                                  int first, int last, LineSplit split,
                                                  const QList<QRectF> &textObjects)
{
    const auto sameObject = [&textObjects](const PdfiumChar &a, const PdfiumChar &b) {
        const QTransform turn = QTransform().rotate(a.turn);
        for (const QRectF &o : textObjects)
            if (o.contains(turn.map(a.box.center())) && o.contains(turn.map(b.box.center())))
                return true;
        return false;
    };

    const BlockGaps gaps(chars, first, last, split == LineSplit::Blocks);

    std::vector<PdfiumLine> lines;
    int row = -1;
    int prev = -1;
    int added = -1;

    for (int i = first; i <= last && i < static_cast<int>(chars.size()); ++i) {
        const PdfiumChar &c = chars[i];
        const bool ink = !c.ch.at(0).isSpace();

        const bool newBaseline = lines.empty() || c.row != row;
        const auto startLine = [&]() {
            PdfiumLine line;
            line.rect = c.box;
            line.baseline = c.baseline;
            line.turn = c.turn;
            line.append(c);
            line.endX = c.endX;
            lines.push_back(line);
            row = c.row;
            prev = i;
            added = i;
        };
        if (newBaseline) {
            if (!ink) continue;
            startLine();
            continue;
        }
        if (lines.empty()) continue;

        const double fontSize = prev >= 0
            ? qMax(chars[prev].fontSize, c.fontSize) : c.fontSize;

        if (ink && split == LineSplit::Blocks && prev >= 0 && !sameObject(chars[prev], c)
                && (PdfiumTextRules::separatesSizes(chars[prev].box, c.box,
                                                    chars[prev].fontSize, c.fontSize)
                    || (PdfiumTextRules::separatesBlocks(chars[prev].box, c.box, fontSize)
                        && !gaps.amongLetters(chars[prev], c) && gaps.standsOut(chars[prev], c, fontSize))
                    || (c.hiddenWord && chars[prev].hiddenWord && gaps.rowOf[i] >= 0 && gaps.rowOf[i] == gaps.rowOf[prev]
                        && !isListMarker(lines.back().text.trimmed()) && !gaps.amongLetters(chars[prev], c)
                        && gaps.column(c.row, chars[prev].box.right(), c.box.left(), fontSize))
                    || (gaps.rowOf[i] >= 0 && gaps.rowOf[i] == gaps.rowOf[prev]
                        && !isListMarker(lines.back().text.trimmed()) && !gaps.amongLetters(chars[prev], c)
                        && TextGutters::separates(gaps.rows, gaps.rowOf[i], chars[prev].box.right(), c.box.left())
                        && (gaps.standsOut(chars[prev], c, fontSize)
                            || (gaps.startsAlike(c, fontSize) && gaps.widerThan(chars[prev], c, fontSize, 1.3)))))) {
            startLine();
            continue;
        }

        PdfiumLine &line = lines.back();
        // The same letter drawn twice over itself, as for a bolder look, is one letter.
        if (ink && prev >= 0 && chars[prev].ch == c.ch && !c.ligated
                && PdfiumTextRules::sameGlyph(chars[prev].box, c.box))
            continue;
        // So is a space a copy sets over the original's.
        if (!ink && added >= 0 && chars[added].ch == c.ch && std::abs(chars[added].originX - c.originX) < 0.1
                && std::abs(chars[added].baseline - c.baseline) < 0.1)
            continue;
        const bool tracked = prev >= 0 && chars[prev].object && chars[prev].object == c.object
                          && !wordGap(chars[prev], c);
        if (ink && prev >= 0 && !line.text.endsWith(QLatin1Char(' ')) && !tracked
                && PdfiumTextRules::separatesWords(chars[prev].box, c.box, fontSize)) {
            line.text += QLatin1Char(' ');
            line.charX.append(chars[prev].endX);
            line.charIn.append(QPointF(chars[prev].endX + 0.5, line.baseline - 1.0));
            line.charRise.append(0.0);
            line.objectStart.append(false);
        }
        line.append(c);
        added = i;
        if (ink) {
            line.rect = line.rect.united(c.box);
            line.endX = c.endX;
            prev = i;
        }
    }

    for (PdfiumLine &line : lines)
        while (line.text.endsWith(QLatin1Char(' '))) {
            line.text.chop(1);
            line.charX.removeLast();
            line.charIn.removeLast();
            line.charRise.removeLast();
            line.objectStart.removeLast();
        }

    return lines;
}
