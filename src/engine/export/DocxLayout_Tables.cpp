#include "engine/export/DocxLayout.hpp"

#include "engine/edit/Statistics.hpp"
#include "engine/export/DocxLayoutParts.hpp"

#include <QHash>
#include <QSet>
#include <QtMath>

#include <algorithm>

using namespace DocxLayoutParts;

namespace {

using Statistics::median;

QColor dominantFill(const Raster &r, QRgb paper, const QRectF &area,
                    double insetPt = 1.2)
{
    if (r.isNull()) return {};
    QRect box = r.toPx(area.adjusted(insetPt, insetPt, -insetPt, -insetPt));
    if (box.isEmpty()) box = r.toPx(area);
    if (box.isEmpty()) return {};

    QHash<QRgb, int> counts;
    const int step = qMax(1, qRound(r.scale()));
    int total = 0;
    for (int y = box.top(); y <= box.bottom(); y += step) {
        for (int x = box.left(); x <= box.right(); x += step) {
            const QRgb c = r.at(x, y);
            const auto quantise = [](int channel) {
                return qMin(255, ((channel + 4) / 8) * 8);
            };
            const QRgb bucket = qRgb(quantise(qRed(c)), quantise(qGreen(c)),
                                     quantise(qBlue(c)));
            ++counts[bucket];
            ++total;
        }
    }
    QRgb best = paper;
    int bestN = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() > bestN) { bestN = it.value(); best = it.key(); }
    if (total == 0 || double(bestN) / total < 0.40
            || colorDist(best, paper) < 30)
        return {};
    return QColor::fromRgb(best);
}

QList<QList<ContentItem>> clusterRows(QList<ContentItem> items)
{
    std::sort(items.begin(), items.end(),
              [](const ContentItem &a, const ContentItem &b) {
        if (qAbs(a.bounds.center().y() - b.bounds.center().y()) > 1.5)
            return a.bounds.center().y() < b.bounds.center().y();
        return a.bounds.left() < b.bounds.left();
    });
    QList<QList<ContentItem>> rows;
    for (const ContentItem &item : items) {
        if (!rows.isEmpty()) {
            const QList<ContentItem> &row = rows.last();
            const double lineH = row.first().bounds.height();
            const double tol   = qMax(lineH, item.bounds.height()) * 0.6;

            // An underline is a fraction of a line high and sits just below the
            // text it belongs to, further away than the usual tolerance allows.
            // Measured from the bottom of the row it is close, while the next
            // line of text is not, so the two stay apart. Left on its own it
            // becomes a row of its own and a table of note fields ends up with
            // twice the rows it has.
            double bottom = 0.0;
            for (const ContentItem &c : row) bottom = qMax(bottom, c.bounds.bottom());
            const bool rule = item.bounds.height() <= qMax(1.5, lineH * 0.3);
            const bool trails = rule && item.bounds.top() >= bottom
                             && item.bounds.top() - bottom <= lineH * 1.5;

            if (trails
                || qAbs(row.first().bounds.center().y() - item.bounds.center().y()) <= tol) {
                rows.last().append(item);
                continue;
            }
        }
        rows.append({ item });
    }
    for (QList<ContentItem> &row : rows)
        std::sort(row.begin(), row.end(),
                  [](const ContentItem &a, const ContentItem &b) {
            return a.bounds.left() < b.bounds.left();
        });
    return rows;
}

double medianHeight(const QList<ContentItem> &items)
{
    QList<double> h;
    for (const ContentItem &i : items) h.append(qMax(4.0, i.bounds.height()));
    return qMax(4.0, median(h));
}

/// A drawn rule: where it runs, how thick and in which colour.
struct Rule {
    double x       { 0.0 };
    double widthPt { 0.0 };
    QColor color;
};

// Thin rules drawn through at least half of an area, across it (vertical) or
// along it (horizontal), in order. Shading wider than a rule does not count.
// A thin rule is spread over partly covered pixels, so a grey one is taken
// for a narrower black one, which looks the same.
QList<Rule> findRules(const Raster &erased, QRgb paper, const QRectF &area, bool vertical)
{
    QList<Rule> found;
    const QRect box = erased.toPx(area);
    if (erased.isNull() || box.width() < 4 || box.height() < 4) return found;
    const int widest = qMax(2, qRound(3.0 * erased.scale()));
    const int from = vertical ? box.left() : box.top();
    const int to   = vertical ? box.right() : box.bottom();
    const int span = vertical ? box.height() : box.width();
    const auto at = [&](int along, int across) {
        return vertical ? erased.at(along, across) : erased.at(across, along);
    };
    const int acrossFrom = vertical ? box.top() : box.left();
    int start = -1;
    for (int k = from; k <= to + 1; ++k) {
        bool inked = false;
        if (k <= to) {
            int hits = 0;
            for (int a = acrossFrom; a < acrossFrom + span; ++a)
                if (colorDist(at(k, a), paper) > 24) ++hits;
            inked = hits * 2 >= span;
        }
        if (inked && start < 0) start = k;
        if (!inked && start >= 0) {
            if (k - start <= widest) {
                QRgb darkest = paper;
                const int middle = acrossFrom + span / 2;
                for (int a = middle - 2; a <= middle + 2; ++a)
                    for (int px = start; px < k; ++px)
                        if (colorDist(at(px, a), paper) > colorDist(darkest, paper))
                            darkest = at(px, a);
                const QColor dark = QColor::fromRgb(darkest);
                const bool neutral = qAbs(dark.red() - dark.green()) < 16
                                  && qAbs(dark.green() - dark.blue()) < 16;
                const QRgb ink = neutral ? qRgb(0, 0, 0) : darkest;
                double cover = 0.0;
                for (int a = middle - 2; a <= middle + 2; ++a)
                    for (int px = start; px < k; ++px)
                        cover += qMin(1.0, double(colorDist(at(px, a), paper))
                                               / qMax(1, colorDist(ink, paper)));
                found.append({ (start + k) / 2.0 / erased.scale(),
                               qMax(0.25, qRound(cover / 5.0 / erased.scale() * 4.0) / 4.0),
                               QColor::fromRgb(ink) });
            }
            start = -1;
        }
    }
    return found;
}

void mergeWrappedRows(QList<QList<ContentItem>> &rows, double fs)
{
    // An underline that trails a row is not a line of text: counted as one it
    // makes the row look fuller and reach further down, and the row below then
    // looks like a wrapped remainder and gets merged into it.
    const auto isRule = [fs](const ContentItem &c) {
        return c.bounds.height() <= qMax(1.5, fs * 0.3);
    };
    const auto textCount = [&isRule](const QList<ContentItem> &row) {
        int n = 0;
        for (const ContentItem &c : row) if (!isRule(c)) ++n;
        return n;
    };

    for (int r = rows.size() - 1; r >= 1; --r) {
        QRectF above, here;
        for (const ContentItem &c : rows[r - 1])
            if (!isRule(c)) above = above.united(c.bounds);
        for (const ContentItem &c : rows[r])
            if (!isRule(c)) here = here.united(c.bounds);
        if (above.isNull() || here.isNull()) continue;
        if (textCount(rows[r]) >= textCount(rows[r - 1])) continue;
        if (here.top() - above.bottom() > fs * 0.6) continue;
        rows[r - 1].append(rows[r]);
        std::sort(rows[r - 1].begin(), rows[r - 1].end(),
                  [](const ContentItem &a, const ContentItem &b) {
            return a.bounds.left() < b.bounds.left();
        });
        rows.removeAt(r);
    }
}

QList<double> columnEdges(const QList<QList<ContentItem>> &rows, const RawTable &raw, double x0, double x1,
                          double fs)
{
    const int    bins = qMax(4, qCeil(x1 - x0));
    QVector<int> occupancy(bins, 0);
    for (const QList<ContentItem> &row : rows) {
        QVector<bool> hit(bins, false);
        for (const ContentItem &c : row) {
            const int a = qBound(0, qFloor(c.bounds.left()  - x0), bins - 1);
            const int b = qBound(0, qCeil (c.bounds.right() - x0), bins - 1);
            for (int i = a; i <= b; ++i) hit[i] = true;
        }
        for (int i = 0; i < bins; ++i) if (hit[i]) ++occupancy[i];
    }

    const int tolerated = rows.size() >= 8 ? rows.size() / 6 : 0;

    QList<double> edges;
    edges.append(raw.measured ? raw.bounds.left() : x0 + fs * 0.5);
    for (int i = 1; i < bins; ) {
        if (occupancy[i] > tolerated) { ++i; continue; }
        int j = i;
        while (j < bins && occupancy[j] <= tolerated) ++j;
        const double gapPt = j - i;

        if (gapPt >= fs * 0.9 && j < bins && occupancy[i - 1] > tolerated)
            edges.append(x0 + (i + j) / 2.0);
        i = j;
    }
    edges.append(qMax(raw.measured ? raw.bounds.right() : x1 - fs * 0.5,
                      edges.last() + fs));
    return edges;
}

/// The vertical rules a table draws, with the ones that stand between its columns.
struct Grid {
    QList<Rule>   rules;
    QList<double> inner;
    QList<double> innerWidths;
    bool          outerLeft  { false };
    bool          outerRight { false };
};

Grid gridOf(const QList<QList<ContentItem>> &rows, const Raster &erased, QRgb paper, double x0, double x1,
            double fs)
{
    Grid grid;
    QRectF textSpan;
    for (const QList<ContentItem> &row : rows)
        for (const ContentItem &c : row) textSpan = textSpan.united(c.bounds);
    grid.rules = findRules(
        erased, paper, QRectF(x0 - fs, textSpan.top(), x1 - x0 + 2.0 * fs, textSpan.height()), true);
    for (const Rule &rule : std::as_const(grid.rules))
        if (rule.x > textSpan.left() + 1.0 && rule.x < textSpan.right() - 1.0) {
            grid.inner.append(rule.x);
            grid.innerWidths.append(rule.widthPt);
        }
    grid.outerLeft  = !grid.rules.isEmpty() && grid.rules.first().x <= textSpan.left() + 1.0;
    grid.outerRight = !grid.rules.isEmpty() && grid.rules.last().x >= textSpan.right() - 1.0;
    return grid;
}

QList<double> rowEdgesOf(const QList<QList<ContentItem>> &rows, const RawTable &raw, const QList<double> &edges,
                         const Raster &erased, QRgb paper, double fs)
{
    QList<QRectF> rowBounds;
    for (const QList<ContentItem> &row : rows) {
        QRectF b;
        for (const ContentItem &c : row) b = b.united(c.bounds);
        rowBounds.append(b);
    }
    QList<double> rowEdges;
    rowEdges.append(qMin(raw.bounds.top(), rowBounds.first().top() - fs * 0.4));
    for (int r = 1; r < rows.size(); ++r)
        rowEdges.append((rowBounds[r - 1].bottom() + rowBounds[r].top()) / 2.0);
    rowEdges.append(qMax(raw.bounds.bottom(),
                         rowBounds.last().bottom() + fs * 0.4));

    // Drawn rules between the rows are where the rows really end.
    const QList<Rule> across = findRules(
        erased, paper, QRectF(edges.first(), rowEdges.first() - fs * 2.5,
                              edges.last() - edges.first(),
                              rowEdges.last() - rowEdges.first() + fs * 5.0), false);
    const auto ruleNear = [&across](double from, double to, double aim) {
        double best = -1.0;
        for (const Rule &rule : across)
            if (rule.x >= from && rule.x <= to
                    && (best < 0.0 || qAbs(rule.x - aim) < qAbs(best - aim)))
                best = rule.x;
        return best;
    };
    if (!across.isEmpty()) {
        if (const double top = ruleNear(rowBounds.first().top() - fs * 2.5,
                                        rowBounds.first().top(), rowBounds.first().top());
                top >= 0.0)
            rowEdges.first() = top;
        for (int r = 1; r < rows.size(); ++r)
            if (const double y = ruleNear(rowBounds[r - 1].bottom() - 1.0, rowBounds[r].top() + 1.0,
                                          rowEdges[r]);
                    y >= 0.0)
                rowEdges[r] = y;
        if (const double bottom = ruleNear(rowBounds.last().bottom(),
                                           rowBounds.last().bottom() + fs * 2.5,
                                           rowBounds.last().bottom());
                bottom >= 0.0)
            rowEdges.last() = bottom;
    }
    return rowEdges;
}

void fillCells(DocxBlock &block, const QList<QList<ContentItem>> &rows, const QList<double> &edges,
               const QList<double> &rowEdges, const Raster &erased, QRgb paper)
{
    const int cols = edges.size() - 1;
    const auto columnOf = [&](const ContentItem &cell) {
        const double cx = cell.bounds.center().x();
        for (int c = 0; c < cols; ++c)
            if (cx >= edges[c] && cx < edges[c + 1]) return c;
        return cx < edges.first() ? 0 : cols - 1;
    };

    for (int r = 0; r < rows.size(); ++r) {
        QSet<int> filled;
        QSet<int> occupied;
        const auto rowColumn = [&](int index) {

            return rows[r].size() == cols ? index : columnOf(rows[r][index]);
        };
        for (int i = 0; i < rows[r].size(); ++i)
            occupied.insert(rowColumn(i));
        for (int i = 0; i < rows[r].size(); ++i) {
            const ContentItem &cell = rows[r][i];
            DocxCell dc;
            dc.item = cell;
            dc.row  = r;
            dc.col  = rowColumn(i);

            if (filled.contains(dc.col)) {
                for (DocxCell &existing : block.table.cells)
                    if (existing.row == r && existing.col == dc.col) {
                        existing.item.text += u' ' + cell.text;
                        break;
                    }
                continue;
            }
            filled.insert(dc.col);

            for (int c = dc.col + 1; c < cols; ++c) {
                if (occupied.contains(c)) break;
                const double covered = qMin(cell.bounds.right(), edges[c + 1])
                                     - qMax(cell.bounds.left(), edges[c]);
                if (covered < (edges[c + 1] - edges[c]) * 0.4) break;
                ++dc.colSpan;
            }
            const int endCol = qMin(cols, dc.col + dc.colSpan);
            const QRectF cellArea(edges[dc.col], rowEdges[r],
                                  edges[endCol] - edges[dc.col],
                                  rowEdges[r + 1] - rowEdges[r]);

            dc.shading = cell.bgColor.isValid()
                ? cell.bgColor : dominantFill(erased, paper, cellArea);
            block.table.cells.append(dc);
        }
    }
}

void alignColumns(DocxBlock &block, int cols, double fs)
{
    for (int c = 0; c < cols; ++c) {
        QList<DocxCell *> body, header;
        for (DocxCell &cell : block.table.cells) {
            if (cell.col != c || cell.colSpan != 1) continue;
            (cell.row == 0 ? header : body).append(&cell);
        }
        enum class Edge { Left, Centre, Right };
        const auto spread = [](const QList<DocxCell *> &group, Edge edge) {
            double lo = 1e18, hi = -1e18;
            for (const DocxCell *cell : group) {
                const QRectF &r = cell->item.bounds;
                const double v = edge == Edge::Left   ? r.left()
                               : edge == Edge::Centre ? r.center().x() : r.right();
                lo = qMin(lo, v);
                hi = qMax(hi, v);
            }
            return hi - lo;
        };
        bool rightAligned = false;
        if (body.size() >= 2) {
            const double left   = spread(body, Edge::Left);
            const double centre = spread(body, Edge::Centre);
            const double right  = spread(body, Edge::Right);
            rightAligned = left >= fs * 0.3 && right < left * 0.5 && right <= centre;
            const Qt::Alignment align = rightAligned ? Qt::AlignRight
                : centre + fs * 0.5 < left ? Qt::AlignHCenter : Qt::AlignLeft;
            for (DocxCell *cell : body) cell->align = align;
        }

        if (body.isEmpty()) continue;
        double bodyLeft = 1e18, bodyRight = -1e18;
        for (const DocxCell *b : body) {
            bodyLeft  = qMin(bodyLeft,  b->item.bounds.left());
            bodyRight = qMax(bodyRight, b->item.bounds.right());
        }

        for (DocxCell *cell : header) {
            if (rightAligned && qAbs(cell->item.bounds.right() - bodyRight) <= fs * 0.5)
                cell->align = Qt::AlignRight;
            else if (cell->item.bounds.left() - bodyLeft >= fs * 1.2)
                cell->align = Qt::AlignHCenter;
        }
    }
}

    // The room a cell keeps to its rules, measured where text is set against them.
void measurePadding(DocxBlock &block, const QList<double> &edges, int cols)
{
    QList<double> lefts, rights;
    for (const DocxCell &cell : std::as_const(block.table.cells)) {
        const int end = qMin(cols, cell.col + cell.colSpan);
        if (cell.align & Qt::AlignRight)
            rights.append(edges[end] - cell.item.bounds.right());
        else if (!(cell.align & Qt::AlignHCenter))
            lefts.append(cell.item.bounds.left() - edges[cell.col]);
    }
    if (!lefts.isEmpty())  block.table.padLeftPt  = qBound(0.0, median(lefts), 12.0);
    if (!rights.isEmpty()) block.table.padRightPt = qBound(0.0, median(rights), 12.0);
}

}

namespace DocxLayoutParts {

QList<RawTable> seedTables(const QList<ContentItem> &cells)
{
    QList<RawTable> tables;
    for (const QList<ContentItem> &row : clusterRows(cells)) {
        QRectF rowBounds;
        for (const ContentItem &c : row) rowBounds = rowBounds.united(c.bounds);

        bool appended = false;
        if (!tables.isEmpty()) {
            RawTable &t = tables.last();
            const double lineH   = qMax(rowBounds.height(), 6.0);
            const double vGap    = rowBounds.top() - t.bounds.bottom();
            const double overlap = qMin(t.bounds.right(), rowBounds.right())
                                 - qMax(t.bounds.left(), rowBounds.left());
            if (vGap > -lineH && vGap < lineH * 3.2
                    && overlap > rowBounds.width() * 0.5) {
                t.items.append(row);
                t.bounds = t.bounds.united(rowBounds);
                appended = true;
            }
        }
        if (!appended) tables.append(RawTable{ row, rowBounds });
    }

    tables.erase(std::remove_if(tables.begin(), tables.end(), [](const RawTable &t) {
                     return clusterRows(t.items).size() < 2;
                 }), tables.end());
    return tables;
}

void absorbRows(RawTable &table, const QList<ContentItem> &pool,
                QList<bool> &taken)
{
    for (bool grew = true; grew; ) {
        grew = false;
        const double lineH = medianHeight(table.items);

        QList<ContentItem> free;
        QList<int>         freeIndex;
        for (int i = 0; i < pool.size(); ++i) {
            if (taken[i]) continue;
            const ContentItem &item = pool[i];
            const double covered = qMin(table.bounds.right(), item.bounds.right())
                                 - qMax(table.bounds.left(),  item.bounds.left());
            if (covered < item.bounds.width() * 0.6) continue;
            free.append(item);
            freeIndex.append(i);
        }
        if (free.isEmpty()) break;

        for (const QList<ContentItem> &row : clusterRows(free)) {
            QRectF rowBounds;
            for (const ContentItem &c : row) rowBounds = rowBounds.united(c.bounds);
            const double gap = qMax(0.0, qMax(rowBounds.top() - table.bounds.bottom(),
                                              table.bounds.top() - rowBounds.bottom()));

            // A single line right above or below the table can be the rest of a
            // cell that wrapped, but it can just as well be the paragraph the
            // table follows. A cell's leftover never grows much wider than the
            // widest cell already in the table, while a paragraph spans the
            // whole width, so that is what tells them apart. Without it the
            // table swallows the text above it and every column with it.
            double widest = 0.0;
            for (const ContentItem &item : table.items)
                widest = qMax(widest, item.bounds.width());

            const bool fullRow      = row.size() >= 2 && gap <= lineH * 2.8;
            const bool continuation = row.size() == 1 && gap <= lineH * 0.6
                                   && rowBounds.width() <= widest * 1.5;
            if (!fullRow && !continuation) continue;

            for (const ContentItem &c : row) {
                for (int k = 0; k < free.size(); ++k) {
                    if (taken[freeIndex[k]]) continue;
                    if (free[k].bounds != c.bounds || free[k].text != c.text) continue;
                    taken[freeIndex[k]] = true;
                    break;
                }
                table.items.append(c);
                table.bounds = table.bounds.united(c.bounds);
            }
            grew = true;
        }
    }
}

void refineTableExtent(const Raster &erased, QRgb paper, RawTable &table,
                       const QRectF &pageText)
{
    if (erased.isNull()) return;

    const double lineH = medianHeight(table.items);
    const QRect box = erased.toPx(table.bounds.adjusted(0.0, -lineH * 3.0,
                                                        0.0,  lineH * 0.5));
    if (box.isEmpty()) return;

    const int spanL = pageText.isNull() ? box.left()
        : qMax(0, qRound((pageText.left() - 6.0) * erased.scale()));
    const int spanR = pageText.isNull() ? box.right()
        : qMin(erased.width() - 1, qRound((pageText.right() + 6.0) * erased.scale()));
    if (spanR - spanL < 8) return;

    int bestLeft = 0, bestRight = 0, bestRun = 0;
    for (int y = box.top(); y <= box.bottom(); ++y) {
        int first = -1, last = -1, inked = 0;
        for (int x = spanL; x <= spanR; ++x) {
            if (colorDist(erased.at(x, y), paper) <= 24) continue;
            if (first < 0) first = x;
            last = x;
            ++inked;
        }
        if (first < 0 || inked * 10 < (spanR - spanL) * 6) continue;
        if (last - first > bestRun) { bestRun = last - first; bestLeft = first; bestRight = last; }
    }
    if (bestRun <= box.width() / 2) return;

    const QRectF found = erased.toPt(QRect(QPoint(bestLeft, box.top()),
                                           QPoint(bestRight, box.bottom())));

    const double limitL = pageText.isNull() ? found.left()
                                            : qMax(found.left(), pageText.left());
    const double limitR = pageText.isNull() ? found.right()
                                            : qMin(found.right(), pageText.right());
    table.bounds.setLeft (qMin(table.bounds.left(),  limitL));
    table.bounds.setRight(qMax(table.bounds.right(), limitR));
    table.measured = true;
}

DocxBlock buildTableBlock(const RawTable &raw, const Raster &erased, QRgb paper)
{
    QList<QList<ContentItem>> rows = clusterRows(raw.items);
    if (rows.size() < 2) return {};

    QList<double> sizes;
    for (const ContentItem &c : raw.items) sizes.append(fontSizeOf(c));
    const double fs = qMax(6.0, median(sizes));

    mergeWrappedRows(rows, fs);

    const double x0 = raw.bounds.left()  - fs;
    const double x1 = raw.bounds.right() + fs;
    QList<double> edges = columnEdges(rows, raw, x0, x1, fs);

    // A table that draws its grid says where its columns are; the gaps between
    // the words only guess, and split a column whose heading and numbers are
    // aligned to opposite sides.
    const Grid grid = gridOf(rows, erased, paper, x0, x1, fs);
    if (!grid.inner.isEmpty()) {
        const double left  = grid.outerLeft  ? grid.rules.first().x : edges.first();
        const double right = grid.outerRight ? grid.rules.last().x  : edges.last();
        edges = { left };
        edges += grid.inner;
        edges.append(right);
    }
    const int cols = edges.size() - 1;
    if (cols < 1) return {};

    const QList<double> rowEdges = rowEdgesOf(rows, raw, edges, erased, paper, fs);

    DocxBlock block;
    block.kind   = DocxBlock::Kind::Table;
    block.bounds = QRectF(edges.first(), rowEdges.first(),
                          edges.last() - edges.first(),
                          rowEdges.last() - rowEdges.first());
    block.table.rowCount = rows.size();
    // A drawn grid keeps its colour and the weight of its frame and its inside.
    if (!grid.inner.isEmpty()) {
        block.table.ruleColor   = grid.rules[grid.rules.size() / 2].color;
        block.table.ruleInnerPt = median(grid.innerWidths);
        block.table.ruleOuterPt = grid.outerLeft ? grid.rules.first().widthPt : block.table.ruleInnerPt;
    }
    for (int c = 0; c < cols; ++c)
        block.table.colWidthsPt.append(qMax(8.0, edges[c + 1] - edges[c]));
    for (int r = 0; r < rows.size(); ++r)
        block.table.rowHeightsPt.append(qMax(6.0, rowEdges[r + 1] - rowEdges[r]));

    fillCells(block, rows, edges, rowEdges, erased, paper);
    alignColumns(block, cols, fs);
    measurePadding(block, edges, cols);
    return block;
}

}
