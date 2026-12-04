#include "ui/edit/EditOpener.hpp"

#include "engine/document/DocumentSource.hpp"
#include "ui/edit/EditOpen.hpp"
#include "ui/view/PageCanvas.hpp"
#include "ui/view/ZoomController.hpp"

#include <QStringList>

#include <algorithm>
#include <cmath>
#include <optional>
#include <QLabel>

namespace {

// The characters of a line a frame takes: those whose middle lies inside it,
// spaces too.
std::pair<int, int> charsInFrame(const TextLayout::OriginalLine &line, const QRectF &frame)
{
    const int n = int(line.text.size());
    int first = -1, last = -1;
    for (int i = 0; i < n; ++i) {
        const double right = i + 1 < n ? line.charX.at(i + 1) : line.endX;
        const double middle = (line.charX.at(i) + right) / 2.0;
        // A row of spaces is read back as one wide space; a frame within it takes it.
        const bool within = line.text.at(i).isSpace() && frame.left() >= line.charX.at(i)
                         && frame.right() <= right;
        if (!within && (middle < frame.left() || middle > frame.right())) continue;
        if (first < 0) first = i;
        last = i;
    }
    return { first, last + 1 };
}

bool halfInFrame(const TextLayout::OriginalLine &line, const QRectF &frame)
{
    const double inside = std::min(line.rect.bottom(), frame.bottom())
                        - std::max(line.rect.top(), frame.top());
    return inside >= line.rect.height() * 0.5;
}

// Characters first to end of a line, each where it is.
TextLayout::OriginalLine sliceOf(const TextLayout::OriginalLine &line, int first, int end)
{
    const int n = int(line.text.size());
    TextLayout::OriginalLine part;
    part.text        = line.text.mid(first, end - first);
    part.charX       = line.charX.mid(first, end - first);
    part.objectStart = line.objectStart.mid(first, end - first);
    part.baseline    = line.baseline;
    part.endX        = end < n ? line.charX.at(end) : line.endX;
    part.rect = QRectF(part.charX.first(), line.rect.top(),
                       part.endX - part.charX.first(), line.rect.height());
    return part;
}

// What of one line a frame takes. Where it cuts a text object the part has no
// object start, so nothing of it is kept as an original object; the cut
// object is split when the text is taken out.
std::optional<TextLayout::OriginalLine> partInFrame(const TextLayout::OriginalLine &line,
                                                    const QRectF &frame)
{
    const int n = int(line.text.size());
    const auto [first, end] = charsInFrame(line, frame);
    if (first < 0) return std::nullopt;
    if (first == 0 && end == n) return line;
    TextLayout::OriginalLine part = sliceOf(line, first, end);
    if (!line.objectStart.value(first) || (end < n && !line.objectStart.value(end)))
        part.objectStart.fill(false);
    return part;
}

template <typename T>
QList<T> flatLines(const QList<QList<T>> &lines)
{
    // Aligned with the lines joined by line breaks, which have no source and no mark.
    QList<T> out;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (i > 0) out.append(T{});
        out += lines.at(i);
    }
    return out;
}

QList<TextLayout::Source> flatSources(const QList<QList<TextLayout::Source>> &lines)
{
    return flatLines(lines);
}

QList<TextLayout::Mark> flatMarks(const QList<QList<TextLayout::Mark>> &lines)
{
    const QList<TextLayout::Mark> out = flatLines(lines);
    for (const TextLayout::Mark &m : out)
        if (!m.isEmpty()) return out;
    return {};
}

}

// Text edited or moved before is taken from where it is set now.
// The smallest box holding the frame's middle, else the one it covers most.
const EditSession::Edit *EditOpener::editInFrame(int page, const QRectF &frame) const
{
    const EditSession::Edit *edited = nullptr;
    double most = -1.0, smallest = -1.0;
    for (const EditSession::Edit &e : m_session->edits()) {
        if (e.page != page || e.newText.isEmpty() || !e.formField.isEmpty()
                || !qFuzzyIsNull(e.box.rotationDeg))
            continue;
        const QRectF hit = e.pdfBounds.intersected(frame);
        const double area = hit.width() * hit.height();
        const double size = e.pdfBounds.width() * e.pdfBounds.height();
        if (e.pdfBounds.contains(frame.center())) {
            if (smallest < 0.0 || size < smallest) { smallest = size; edited = &e; }
            continue;
        }
        if (smallest >= 0.0 || area < frame.width() * frame.height() * 0.5) continue;
        if (area > most) { most = area; edited = &e; }
    }
    return edited;
}

QList<TextLayout::OriginalLine> EditOpener::linesOfEdit(PdfBackend *backend, const EditSession::Edit &edited,
                                                        const QRectF &frame, Cut &taken)
{
    QList<TextLayout::OriginalLine> out;
    if (!m_editLines.valid || !(m_editLines.edit == edited)) {
        m_editLines = { true, edited, {}, {}, {} };
        m_editLines.lines = backend->editLines(edited, &m_editLines.sources, &m_editLines.marks);
    }
    taken.valid   = true;
    taken.edit    = edited;
    taken.lines   = m_editLines.lines;
    taken.sources = m_editLines.sources;
    taken.marks   = m_editLines.marks;
    for (qsizetype k = 0; k < m_editLines.lines.size(); ++k) {
        const TextLayout::OriginalLine &line = m_editLines.lines.at(k);
        const QList<TextLayout::Source> sources = m_editLines.sources.value(k);
        const QList<TextLayout::Mark> marks = m_editLines.marks.value(k);
        const int n = int(line.text.size());
        const auto [first, end] = halfInFrame(line, frame) ? charsInFrame(line, frame)
                                                           : std::pair<int, int>(-1, 0);
        if (first < 0) {
            taken.rest.append(line);
            taken.restSources.append(sources);
            taken.restMarks.append(marks);
            continue;
        }
        TextLayout::OriginalLine part = sliceOf(line, first, end);
        part.objectStart.fill(false);
        out.append(part);
        taken.takenSources.append(sources.mid(first, end - first));
        taken.takenMarks.append(marks.mid(first, end - first));
        // What is left of the line stays where it is, a gap where the part was.
        TextLayout::OriginalLine left = first > 0 ? sliceOf(line, 0, first) : TextLayout::OriginalLine();
        TextLayout::OriginalLine right = end < n ? sliceOf(line, end, n) : TextLayout::OriginalLine();
        TextLayout::OriginalLine kept = left.text.isEmpty() ? right : left;
        if (!left.text.isEmpty() && !right.text.isEmpty()) {
            kept.text  += right.text;
            kept.charX += right.charX;
            kept.endX   = right.endX;
            kept.rect   = left.rect.united(right.rect);
        }
        kept.objectStart = QList<bool>(kept.text.size(), false);
        if (!kept.text.trimmed().isEmpty()) {
            taken.rest.append(kept);
            taken.restSources.append(sources.mid(0, first) + sources.mid(end));
            taken.restMarks.append(marks.mid(0, first) + marks.mid(end));
        }
    }
    return out;
}

void EditOpener::takeGap(const QRectF &frame, QList<TextLayout::OriginalLine> &out, Cut *cut) const
{
    // A frame on the gap between two pieces of one line, text that far
    // apart being read as two, takes the gap as spaces.
    const TextLayout::OriginalLine *before = nullptr, *after = nullptr;
    for (const TextLayout::OriginalLine &line : std::as_const(m_pageLines.lines)) {
        if (line.text.isEmpty() || line.charX.size() != line.text.size()
                || !halfInFrame(line, frame))
            continue;
        if (line.endX <= frame.center().x() && (!before || line.endX > before->endX))
            before = &line;
        if (line.charX.first() >= frame.center().x()
                && (!after || line.charX.first() < after->charX.first()))
            after = &line;
    }
    if (before && after && std::abs(before->baseline - after->baseline) < 1.0
            && frame.left() < after->charX.first() && frame.right() > before->endX) {
        TextLayout::OriginalLine gap;
        gap.text        = QStringLiteral(" ");
        gap.charX       = { before->endX };
        gap.objectStart = { false };
        gap.baseline    = after->baseline;
        gap.endX        = after->charX.first();
        gap.rect        = QRectF(before->endX, after->rect.top(),
                                 gap.endX - before->endX, after->rect.height());
        out.append(gap);
        if (cut) cut->gapLines = { *before, *after };
    }
}

QList<TextLayout::OriginalLine> EditOpener::linesInFrame(const QPoint &from, const QPoint &to,
                                                         QPoint *firstAt, int *pageOut, Cut *cut)
{
    // The frame decides what is edited, not the detection: the text of every
    // line lying at least half its height inside it. The page's lines are
    // read once per frame, not on every step of the drag.
    QList<TextLayout::OriginalLine> out;
    PdfBackend *backend = m_src->backend();
    auto [page, label] = m_canvas->pageAtCanvasPos((from + to) / 2);
    if (!backend || page < 0) return out;
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    const QPointF origin(label->pos());
    const QRectF frame = QRectF((QPointF(from) - origin) / scale,
                                (QPointF(to) - origin) / scale).normalized();
    if (pageOut) *pageOut = page;

    if (const EditSession::Edit *edited = editInFrame(page, frame)) {
        Cut taken;
        out = linesOfEdit(backend, *edited, frame, taken);
        if (!out.isEmpty() && firstAt)
            *firstAt = (origin + edited->pdfBounds.center() * scale).toPoint();
        if (cut) *cut = taken;
        return out;
    }

    if (m_pageLines.page != page)
        m_pageLines = { page, backend->originalLines(
                                  page, QRectF(QPointF(), m_src->renderer()->pageSizePts(page)),
                                  m_session->blankRegions(page)) };
    for (const TextLayout::OriginalLine &line : std::as_const(m_pageLines.lines)) {
        if (line.text.isEmpty() || line.charX.size() != line.text.size()) continue;
        if (!halfInFrame(line, frame)) continue;
        if (const auto part = partInFrame(line, frame)) {
            out.append(*part);
            if (cut) cut->wholeLines.append(line);
        }
    }
    if (out.isEmpty()) takeGap(frame, out, cut);
    std::stable_sort(out.begin(), out.end(),
                     [](const TextLayout::OriginalLine &l, const TextLayout::OriginalLine &r) {
        if (std::abs(l.baseline - r.baseline) > 1.0) return l.baseline < r.baseline;
        return l.charX.first() < r.charX.first();
    });
    if (!out.isEmpty() && firstAt)
        *firstAt = (origin + out.first().rect.center() * scale).toPoint();
    return out;
}

bool EditOpener::fit(EditOpen &o)
{
    // The box, face, origin and size of what is opened, measured on the page.
    applyEditTargetBounds(o);
    chooseEditorFont(o);
    if (o.ruleOnly) return false;
    o.baseSizePt = o.isSessionEdit && o.sessionEdit.baseSizePt > 0.0 ? o.sessionEdit.baseSizePt
                                                                      : o.fontSizePt;
    anchorEditOrigin(o);
    if (!o.isSessionEdit) fitEditHeight(o);
    sampleEditColors(o);
    if (!o.isSessionEdit) fitEditWidth(o);
    alignScan(o);
    if (!o.isSessionEdit) levelScan(o);
    placeTurnedWindow(o);
    measureScan(o);
    return true;
}

bool EditOpener::framesWholeScanUnit(EditOpen &o, const QList<TextLayout::OriginalLine> &lines, const QPoint &from, const QPoint &to)
{
    // A frame around all the ink of what a click on a scan opens there takes it as that click does, its
    // lines fitted to the scan's ink, so it moves and is changed as that ink.
    PdfBackend *backend = m_src->backend();
    if (!backend || o.isSessionEdit || o.contentItem.isFormField() || !o.block.isValid() || !o.label || o.scale <= 0.0) return false;
    if (!backend->hiddenText(o.block.page, o.block.pdfBounds)
            && !(backend->hasScanText(o.block.page) && !backend->hasSelectableText(o.block.page)))
        return false;
    // The frame holds that text and none beside it: a label and its entry framed together are not the label alone.
    QStringList framed;
    for (const TextLayout::OriginalLine &line : lines) framed << line.text.simplified();
    QStringList whole;
    for (const QString &line : o.block.text.split(u'\n')) whole << line.simplified();
    if (framed != whole) return false;
    EditOpen unit = o;
    if (!fit(unit) || !unit.scanned || unit.scanRects.isEmpty()) return false;
    const QRectF frame = QRectF((QPointF(from) - QPointF(o.label->pos())) / o.scale, (QPointF(to) - QPointF(o.label->pos())) / o.scale).normalized();
    for (const QRectF &ink : std::as_const(unit.scanRects))
        if (!frame.contains(ink.center())) return false;
    o = unit;
    return true;
}

bool EditOpener::framesScanLines(EditOpen &o, const QList<TextLayout::OriginalLine> &lines, const QPoint &from, const QPoint &to)
{
    // A frame around whole lines of what a click on a scan opens there takes them as a click on those lines
    // alone would, fitted to the scan's ink: they move and are changed as that ink, and the lines beside them
    // stay the scan's own, untouched.
    PdfBackend *backend = m_src->backend();
    if (!backend || lines.isEmpty() || o.isSessionEdit || o.contentItem.isFormField() || !o.block.isValid() || !o.label || o.scale <= 0.0)
        return false;
    if (!backend->hiddenText(o.block.page, o.block.pdfBounds)
            && !(backend->hasScanText(o.block.page) && !backend->hasSelectableText(o.block.page)))
        return false;
    QStringList whole;
    for (const QString &line : o.block.text.split(u'\n')) whole << line.simplified();
    for (const TextLayout::OriginalLine &line : lines)
        if (!whole.contains(line.text.simplified())) return false;
    EditOpen part = o;
    if (!scopeToFrame(part, lines)) return false;
    part.framedLines.clear();
    if (!fit(part) || !part.scanned || part.scanRects.isEmpty() || part.scanOriginals.size() != lines.size()) return false;
    const QRectF frame = QRectF((QPointF(from) - QPointF(o.label->pos())) / o.scale, (QPointF(to) - QPointF(o.label->pos())) / o.scale).normalized();
    for (const QRectF &ink : std::as_const(part.scanRects))
        if (!frame.contains(ink.center())) return false;
    o = part;
    return true;
}

bool EditOpener::scanUnitsIn(const EditOpen &o, const QList<TextLayout::OriginalLine> &lines, const QRectF &frame,
                             int lastCommittedPage, const QRectF &lastCommittedOrigBounds, QList<EditOpen> &units)
{
    QStringList framed;
    for (const TextLayout::OriginalLine &line : lines) framed << line.text.simplified();
    for (const TextLayout::OriginalLine &piece : lines) {
        const QPointF middle = piece.rect.center();
        if (std::any_of(units.cbegin(), units.cend(), [&](const EditOpen &u) { return u.bounds.adjusted(-1.0, -1.0, 1.0, 1.0).contains(middle); }))
            continue;
        EditOpen u;
        u.color = o.color;
        u.faces = o.faces;
        int committed = lastCommittedPage;
        if (!resolveEditTarget((QPointF(o.label->pos()) + middle * o.scale).toPoint(), u, committed, lastCommittedOrigBounds)
                || u.isSessionEdit || u.page != o.page || !u.contentItem.fieldName.isEmpty())
            return false;
        if (!fit(u) || !u.scanned || u.scanOriginals.isEmpty() || u.scanRects.isEmpty() || !qFuzzyIsNull(u.turn) || !qFuzzyIsNull(u.scanSlope))
            return false;
        for (const TextLayout::OriginalLine &line : std::as_const(u.scanOriginals))
            if (line.charX.size() != line.text.size() || !framed.contains(line.text.simplified())) return false;
        for (const QRectF &ink : std::as_const(u.scanRects))
            if (!frame.contains(ink.center())) return false;
        units.append(u);
    }
    return true;
}

bool EditOpener::rowsOfUnits(const QList<EditOpen> &units, QList<TextLayout::OriginalLine> &rows,
                             QList<TextLayout::Mark> &marks, bool &marked)
{
    struct Piece { TextLayout::OriginalLine line; QList<TextLayout::Mark> marks; };
    QList<Piece> pieces;
    for (const EditOpen &u : std::as_const(units)) {
        const bool own = !u.scanMarks.isEmpty() && u.scanMarks.size() == u.displayText.size();
        qsizetype at = 0;
        for (const TextLayout::OriginalLine &line : u.scanOriginals) {
            QList<TextLayout::Mark> marks = own ? u.scanMarks.mid(at, line.text.size()) : QList<TextLayout::Mark>();
            marks.resize(line.text.size());
            marked = marked || own;
            pieces.append({ line, marks });
            at += line.text.size() + 1;
        }
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece &a, const Piece &b) { return a.line.baseline < b.line.baseline; });
    for (qsizetype i = 0; i < pieces.size();) {
        qsizetype j = i + 1;
        while (j < pieces.size() && pieces.at(j).line.baseline - pieces.at(i).line.baseline < pieces.at(i).line.rect.height() * 0.4) ++j;
        std::stable_sort(pieces.begin() + i, pieces.begin() + j, [](const Piece &a, const Piece &b) { return a.line.charX.first() < b.line.charX.first(); });
        TextLayout::OriginalLine row = pieces.at(i).line;
        if (!rows.isEmpty()) marks.append(TextLayout::Mark{});
        marks += pieces.at(i).marks;
        for (qsizetype k = i + 1; k < j; ++k) {
            const TextLayout::OriginalLine &next = pieces.at(k).line;
            if (next.charX.first() < row.endX) return false;
            // The gap between the two is one space as wide as the scan has it.
            row.text += u' ' + next.text;
            row.charX.append(row.endX);
            row.charX += next.charX;
            row.objectStart = QList<bool>(row.text.size(), false);
            row.endX = next.endX;
            row.rect = row.rect.united(next.rect);
            marks.append(TextLayout::Mark{});
            marks += pieces.at(k).marks;
        }
        rows.append(row);
        i = j;
    }
    return true;
}

bool EditOpener::framesScanUnits(EditOpen &o, const QList<TextLayout::OriginalLine> &lines, const QPoint &from, const QPoint &to,
                                 int lastCommittedPage, const QRectF &lastCommittedOrigBounds)
{
    // A frame around several things a click on a level scan opens one by one, as a label and the entry far
    // behind it, takes them together as the scan's ink: each fitted as its click fits it, and what stands on
    // one row is one line with the gaps the scan has, so nothing of it is set anew or put below the other.
    PdfBackend *backend = m_src->backend();
    if (!backend || lines.size() < 2 || o.isSessionEdit || o.contentItem.isFormField() || !o.label || o.scale <= 0.0) return false;
    if (!backend->hasScanText(o.page) || backend->hasSelectableText(o.page)) return false;
    const QRectF frame = QRectF((QPointF(from) - QPointF(o.label->pos())) / o.scale, (QPointF(to) - QPointF(o.label->pos())) / o.scale).normalized();
    QList<EditOpen> units;
    if (!scanUnitsIn(o, lines, frame, lastCommittedPage, lastCommittedOrigBounds, units)) return false;
    if (units.size() < 2) return false;

    QList<TextLayout::OriginalLine> rows;
    QList<TextLayout::Mark> marks;
    bool marked = false;
    if (!rowsOfUnits(units, rows, marks, marked)) return false;

    EditOpen all = units.first();
    for (const EditOpen &u : std::as_const(units)) {
        if (u.textOrigin.y() < all.textOrigin.y() - 0.5 || (std::abs(u.textOrigin.y() - all.textOrigin.y()) <= 0.5 && u.textOrigin.x() < all.textOrigin.x())) {
            EditOpen first = u;
            first.bounds = first.bounds.united(all.bounds);
            first.originalBounds = first.originalBounds.united(all.originalBounds);
            first.block.pdfBounds = first.block.pdfBounds.united(all.block.pdfBounds);
            first.roomRight = qMax(first.roomRight, all.roomRight);
            all = first;
        } else {
            all.bounds = all.bounds.united(u.bounds);
            all.originalBounds = all.originalBounds.united(u.originalBounds);
            all.block.pdfBounds = all.block.pdfBounds.united(u.block.pdfBounds);
            all.roomRight = qMax(all.roomRight, u.roomRight);
        }
    }
    all.scanRects.clear();
    for (const EditOpen &u : std::as_const(units)) all.scanRects += u.scanRects;
    all.scanOriginals = rows;
    all.scanMarks = marked ? marks : QList<TextLayout::Mark>();
    all.eraseBounds = QRectF();
    QStringList texts;
    for (const TextLayout::OriginalLine &row : std::as_const(rows)) texts << row.text;
    const QString text = texts.join(u'\n');
    all.block.text = text;
    all.displayText = all.originalText = all.pdfText = all.selectionIn = text;
    all.selStart = all.selEnd = int(text.size());
    all.paragraphBounds = rows.size() > 1;
    all.box.bounds = all.bounds;
    o = all;
    return true;
}

bool EditOpener::scopeToFrame(EditOpen &o, const QList<TextLayout::OriginalLine> &lines)
{
    if (o.isSessionEdit || o.contentItem.isFormField()) return false;

    QRectF bounds;
    QStringList texts;
    for (const TextLayout::OriginalLine &line : lines) {
        bounds = bounds.isNull() ? line.rect : bounds.united(line.rect);
        texts << line.text;
    }
    const QString text = texts.join(QLatin1Char('\n'));
    o.block           = TextBlock{ o.page, bounds, text };
    o.displayText     = text;
    o.pdfPt           = lines.first().rect.center();
    o.paragraphBounds = lines.size() > 1;
    o.framedLines     = lines;
    o.selStart = o.selEnd = int(text.size());
    if (o.contentItem.isValid()) {
        // The frame's text, not the paragraph or cell the detection found there.
        o.contentItem.type       = ContentItem::Type::Text;
        o.contentItem.bounds     = bounds;
        o.contentItem.text       = text;
        o.contentItem.textOrigin = QPointF(lines.first().charX.first(), lines.first().baseline);
    }
    return true;
}

void EditOpener::scopeToCut(EditOpen &o, const QList<TextLayout::OriginalLine> &lines, const Cut &cut)
{
    // The box edited before is opened on the part framed, where it is set; the
    // rest of it becomes a box of its own, every character where it was and in
    // its style, and is saved with the edit.
    QRectF bounds;
    QStringList texts;
    for (const TextLayout::OriginalLine &line : lines) {
        bounds = bounds.isNull() ? line.rect : bounds.united(line.rect);
        texts << line.text;
    }
    const QString text = texts.join(QLatin1Char('\n'));
    o.framedLines   = lines;
    o.framedSources = flatSources(cut.takenSources);
    o.framedMarks   = flatMarks(cut.takenMarks);
    o.displayText   = o.originalText = o.pdfText = o.selectionIn = text;
    o.selStart = o.selEnd = int(text.size());
    o.bounds = o.originalBounds = bounds;
    clampToPage(o, o.bounds);
    o.textOrigin = QPointF(lines.first().charX.first(), lines.first().baseline);
    o.hasOrigin  = true;
    o.laid       = true;

    o.rest.clear();
    if (cut.rest.isEmpty()) return;
    EditSession::Edit rest = cut.edit;
    QStringList restTexts;
    QRectF restBounds;
    for (const TextLayout::OriginalLine &line : cut.rest) {
        restTexts << line.text;
        restBounds = restBounds.isNull() ? line.rect : restBounds.united(line.rect);
    }
    rest.newText          = restTexts.join(QLatin1Char('\n'));
    rest.originalText     = rest.newText;
    rest.originalLines    = cut.rest;
    rest.sources          = flatSources(cut.restSources);
    rest.marks            = flatMarks(cut.restMarks);
    rest.pdfBounds        = restBounds;
    rest.box              = TextBoxProperties{};
    rest.box.bounds       = restBounds;
    rest.hasTextOrigin    = true;
    rest.textOriginOffset = QPointF(cut.rest.first().charX.first(), cut.rest.first().baseline)
                          - restBounds.topLeft();
    rest.sourcePage       = rest.page;
    rest.sourceRect       = QRectF();
    rest.eraseRects.clear();
    rest.laid             = true;
    o.rest = { rest };
}
