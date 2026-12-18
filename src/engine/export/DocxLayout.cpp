#include "engine/export/DocxLayout.hpp"

#include "engine/export/DocxLayoutParts.hpp"
#include "engine/export/DocxXml.hpp"

#include <QHash>
#include <QPainter>
#include <QSet>
#include <QStack>

#include <algorithm>
#include <cstdio>

using namespace DocxLayoutParts;

static bool layoutDebug()
{
    static const bool on = !qEnvironmentVariable("OPENPDF_DEBUG_LAYOUT").isEmpty();
    return on;
}

namespace {

QRgb paperColor(const Raster &r)
{
    if (r.isNull()) return qRgb(255, 255, 255);
    QHash<QRgb, int> counts;
    const int stepX = qMax(1, r.width() / 60);
    const int stepY = qMax(1, r.height() / 80);
    for (int y = 0; y < r.height(); y += stepY)
        for (int x = 0; x < r.width(); x += stepX)
            ++counts[r.at(x, y)];
    QRgb best = qRgb(255, 255, 255);
    int bestN = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() > bestN) { bestN = it.value(); best = it.key(); }
    return best;
}

QColor dominantInkColor(const Raster &r, QRgb paper, const QRectF &area)
{
    if (r.isNull()) return {};
    const QRect box = r.toPx(area);
    if (box.isEmpty()) return {};
    QHash<QRgb, int> counts;
    const int step = qMax(1, qRound(r.scale() / 2.0));
    for (int y = box.top(); y <= box.bottom(); y += step) {
        for (int x = box.left(); x <= box.right(); x += step) {
            const QRgb c = r.at(x, y);
            if (colorDist(c, paper) < 30) continue;
            const auto quantise = [](int channel) {
                return qMin(255, ((channel + 4) / 8) * 8);
            };
            ++counts[qRgb(quantise(qRed(c)), quantise(qGreen(c)),
                          quantise(qBlue(c)))];
        }
    }
    QRgb best = paper;
    int bestN = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() > bestN) { bestN = it.value(); best = it.key(); }
    return bestN > 0 ? QColor::fromRgb(best) : QColor{};
}

bool sameTextStyle(const ContentItem &a, const ContentItem &b)
{
    if (a.bold != b.bold || a.italic != b.italic) return false;
    if (!a.fontFamily.isEmpty() && !b.fontFamily.isEmpty()
            && a.fontFamily != b.fontFamily)
        return false;
    if (a.textColor.isValid() && b.textColor.isValid()
            && colorDist(a.textColor.rgb(), b.textColor.rgb()) > 40)
        return false;
    const double fa = fontSizeOf(a), fb = fontSizeOf(b);
    return qMin(fa, fb) / qMax(fa, fb) > 0.86;
}

bool overdrawn(const QImage &own, const QImage &seen, QRgb paper)
{
    if (own.isNull() || seen.isNull()) return true;
    QImage flat(seen.size(), QImage::Format_RGB32);
    flat.fill(paper);
    QPainter painter(&flat);
    painter.drawImage(flat.rect(), own);
    painter.end();
    const QImage page = seen.convertToFormat(QImage::Format_RGB32);
    qint64 differing = 0, total = 0;
    for (int y = 0; y < flat.height(); y += 2)
        for (int x = 0; x < flat.width(); x += 2) {
            ++total;
            if (colorDist(flat.pixel(x, y), page.pixel(x, y)) > 60) ++differing;
        }
    return total == 0 || differing * 20 > total;
}

QList<ContentRun> runsOf(const ContentItem &item)
{
    if (!item.runs.isEmpty()) return item.runs;
    return { { 0, int(item.text.size()), item.fontFamily, item.bold, item.italic,
               item.fontSizePt, item.textColor, item.textOrigin.x(), false } };
}

// Lines that stand side by side on one baseline, a label and its value or a
// heading and its date, share one line: the later ones are reached with a tab
// at the place they started. Apart they would be stacked below each other.
void joinSideBySide(QList<DocxBlock> &paragraphs)
{
    std::sort(paragraphs.begin(), paragraphs.end(), [](const DocxBlock &a, const DocxBlock &b) {
        return a.bounds.left() < b.bounds.left();
    });
    for (int i = 0; i < paragraphs.size(); ++i) {
        DocxBlock &left = paragraphs[i];
        if (left.lines.size() != 1 || left.lines.first().textOrigin.y() <= 0.0) continue;
        for (int j = i + 1; j < paragraphs.size();) {
            const DocxBlock &right = paragraphs[j];
            ContentItem &line = left.lines.first();
            const ContentItem &next = right.lines.first();
            if (right.lines.size() != 1 || next.textOrigin.y() <= 0.0
                    || qAbs(next.textOrigin.y() - line.textOrigin.y()) > 1.0
                    || next.bounds.left() <= line.bounds.right()) {
                ++j;
                continue;
            }
            QList<ContentRun> runs = runsOf(line);
            const int offset = int(line.text.size()) + 1;
            QList<ContentRun> added = runsOf(next);
            added.first().x     = next.textOrigin.x() > 0.0 ? next.textOrigin.x()
                                                            : next.bounds.left();
            added.first().apart = true;
            for (ContentRun &run : added) {
                run.start += offset;
                runs.append(run);
            }
            line.text  += u' ' + next.text;
            line.runs   = runs;
            line.bounds = line.bounds.united(next.bounds);
            left.bounds = left.bounds.united(right.bounds);
            paragraphs.removeAt(j);
        }
    }
}

QList<DocxBlock> buildParagraphs(const QList<ContentItem> &lines)
{
    QList<ContentItem> sorted = lines;
    std::sort(sorted.begin(), sorted.end(),
              [](const ContentItem &a, const ContentItem &b) {
        if (qAbs(a.bounds.top() - b.bounds.top()) > 1.0)
            return a.bounds.top() < b.bounds.top();
        return a.bounds.left() < b.bounds.left();
    });

    // A line that opens with a bullet starts its own paragraph, whatever the
    // spacing says. Without this a whole list reads as one run-on block.
    const auto startsListItem = [](const ContentItem &line) {
        const QString text = line.text.trimmed();
        if (text.isEmpty()) return false;
        const QChar first = text.at(0);
        static const QString bullets =
            QStringLiteral("\u2022\u2023\u2043\u2219\u25AA\u25CF\u25E6\u00B7");
        if (bullets.contains(first)) return true;
        // Symbol and Wingdings keep their bullets in the private use area.
        const ushort code = first.unicode();
        return code >= 0xF000 && code <= 0xF0FF;
    };

    QList<DocxBlock> blocks;
    for (const ContentItem &line : sorted) {
        bool merged = false;
        if (!blocks.isEmpty()) {
            DocxBlock &prev = blocks.last();
            const ContentItem &tail = prev.lines.last();
            const double fs   = qMax(fontSizeOf(tail), fontSizeOf(line));
            const double vGap = line.bounds.top() - tail.bounds.bottom();
            const bool   flows = vGap > -fs * 0.5 && vGap < fs * 0.75;
            const bool   leftAligned =
                qAbs(tail.bounds.left() - line.bounds.left()) < fs * 0.5;
            const bool   centred =
                qAbs(tail.bounds.center().x() - line.bounds.center().x()) < fs * 0.8
                && qAbs(tail.bounds.left() - line.bounds.left()) > fs * 0.5;
            const double xOverlap = qMin(tail.bounds.right(), line.bounds.right())
                                  - qMax(tail.bounds.left(),  line.bounds.left());
            if (flows && (leftAligned || centred) && xOverlap > 1.0
                    && sameTextStyle(tail, line) && !startsListItem(line)) {
                prev.lines.append(line);
                prev.bounds = prev.bounds.united(line.bounds);
                merged = true;
            }
        }
        if (!merged) {
            DocxBlock b;
            b.kind   = DocxBlock::Kind::Paragraph;
            b.lines  = { line };
            b.bounds = line.bounds;
            blocks.append(b);
        }
    }
    return blocks;
}

struct Region {
    QRect  px;
    int    inkCells { 0 };
};

QList<Region> findGraphicRegions(const Raster &erased, QRgb paper,
                                 const QList<QRectF> &claimed)
{
    QList<Region> regions;
    if (erased.isNull()) return regions;

    const int cell = qMax(1, qRound(2.0 * erased.scale()));
    const int gw = (erased.width()  + cell - 1) / cell;
    const int gh = (erased.height() + cell - 1) / cell;
    if (gw <= 0 || gh <= 0) return regions;

    QVector<quint8> ink(size_t(gw) * gh, 0);
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            bool found = false;
            for (int y = gy * cell; y < (gy + 1) * cell && !found; ++y)
                for (int x = gx * cell; x < (gx + 1) * cell && !found; ++x)
                    if (colorDist(erased.at(x, y), paper) > 26) found = true;
            ink[size_t(gy) * gw + gx] = found ? 1 : 0;
        }
    }

    for (const QRectF &rect : claimed) {
        const QRect px = erased.toPx(rect);
        for (int gy = px.top() / cell; gy <= px.bottom() / cell; ++gy)
            for (int gx = px.left() / cell; gx <= px.right() / cell; ++gx)
                if (gx >= 0 && gy >= 0 && gx < gw && gy < gh)
                    ink[size_t(gy) * gw + gx] = 0;
    }

    QVector<quint8> seen(size_t(gw) * gh, 0);
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            const size_t start = size_t(gy) * gw + gx;
            if (!ink[start] || seen[start]) continue;
            QStack<QPoint> stack;
            stack.push(QPoint(gx, gy));
            seen[start] = 1;
            Region region;
            region.px = QRect(gx * cell, gy * cell, cell, cell);
            while (!stack.isEmpty()) {
                const QPoint p = stack.pop();
                ++region.inkCells;
                region.px = region.px.united(QRect(p.x() * cell, p.y() * cell,
                                                   cell, cell));

                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx) {
                        const int nx = p.x() + dx, ny = p.y() + dy;
                        if (nx < 0 || ny < 0 || nx >= gw || ny >= gh) continue;
                        const size_t n = size_t(ny) * gw + nx;
                        if (ink[n] && !seen[n]) { seen[n] = 1; stack.push(QPoint(nx, ny)); }
                    }
            }
            regions.append(region);
        }
    }

    regions.erase(std::remove_if(regions.begin(), regions.end(),
                                 [&](const Region &r) {
                                     const double w = r.px.width()  / erased.scale();
                                     const double h = r.px.height() / erased.scale();
                                     return r.inkCells < 2 || w * h < 36.0;
                                 }),
                  regions.end());
    return regions;
}

bool isFlatFill(const Raster &erased, QRgb paper, const QRect &box,
                const QList<QRectF> &claimed, QRgb *fillOut)
{
    if (box.width() < 4 || box.height() < 4) return false;

    QHash<QRgb, int> counts;
    const int step = qMax(1, qMin(box.width(), box.height()) / 40);
    for (int y = box.top(); y <= box.bottom(); y += step)
        for (int x = box.left(); x <= box.right(); x += step)
            ++counts[erased.at(x, y)];
    QRgb fill = paper;
    int  bestN = 0, total = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        total += it.value();
        if (it.value() > bestN) { bestN = it.value(); fill = it.key(); }
    }
    if (total == 0 || colorDist(fill, paper) < 12) return false;
    if (double(bestN) / total < 0.55) return false;

    const int band = qMax(2, qRound(2.5 * erased.scale()));
    const QRect inner = box.adjusted(band, band, -band, -band);
    int strayInterior = 0, interior = 0;
    for (int y = box.top(); y <= box.bottom(); y += step) {
        for (int x = box.left(); x <= box.right(); x += step) {
            const QRgb c = erased.at(x, y);
            if (colorDist(c, fill) <= 40) continue;
            if (!inner.contains(x, y)) continue;
            bool inText = false;
            for (const QRectF &r : claimed)
                if (erased.toPx(r).adjusted(-2, -2, 2, 2).contains(x, y)) { inText = true; break; }
            if (inText) continue;
            ++strayInterior;
        }
        interior += (box.width() / qMax(1, step));
    }
    if (interior > 0 && double(strayInterior) / interior > 0.012) return false;

    if (fillOut) *fillOut = fill;
    return true;
}

void sortItems(const QList<ContentItem> &items, QList<ContentItem> &text, QList<ContentItem> &cells,
               QList<DocxBlock> &fields)
{
    for (const ContentItem &item : items) {
        if (!item.isTextual() || item.text.trimmed().isEmpty()) continue;
        if (item.type == ContentItem::Type::FormField) {
            // A field's value sits at the field, beside its label, not in the
            // flow below it; the field shows it centred on its height.
            const double fs = fontSizeOf(item);
            DocxBlock value;
            value.kind   = DocxBlock::Kind::TextBox;
            value.bounds = QRectF(item.bounds.left() + 2.0, item.bounds.center().y() - fs * 0.6,
                                  qMax(1.0, item.bounds.width() - 4.0), fs * 1.2);
            value.lines  = { item };
            fields.append(value);
        } else if (item.type == ContentItem::Type::TableCell) {
            cells.append(item);
        } else {
            text.append(item);
        }
    }
}

void dumpItems(const QList<ContentItem> &items)
{
    std::fprintf(stderr, "── items\n");
    for (const ContentItem &it : items) {
        if (!it.isTextual() || it.text.trimmed().isEmpty()) continue;
        std::fprintf(stderr, "  %-9s %6.1f,%6.1f %6.1fx%-5.1f fs=%4.1f | %s\n",
                     it.type == ContentItem::Type::TableCell ? "CELL"
                     : it.type == ContentItem::Type::Paragraph ? "PARA" : "TEXT",
                     it.bounds.left(), it.bounds.top(),
                     it.bounds.width(), it.bounds.height(),
                     it.fontSizePt, qUtf8Printable(it.text.left(40)));
    }
}

bool holds(const RawTable &table, const ContentItem &cell)
{
    return std::any_of(table.items.cbegin(), table.items.cend(), [&cell](const ContentItem &item) {
        return item.bounds == cell.bounds && item.text == cell.text;
    });
}

// A row that made no table of its own, as a heading may, belongs to the table it lies in.
void adoptCells(QList<RawTable> &tables, const QList<ContentItem> &cells)
{
    for (const ContentItem &cell : cells) {
        if (std::any_of(tables.cbegin(), tables.cend(), [&cell](const RawTable &t) { return holds(t, cell); }))
            continue;
        for (RawTable &table : tables)
            if (table.bounds.contains(cell.bounds.center())) {
                table.items.append(cell);
                break;
            }
    }
}

void keepLooseText(QList<ContentItem> &text, const QList<ContentItem> &cells,
                   const QList<const RawTable *> &tables, const QList<bool> &taken)
{
    for (const ContentItem &c : cells)
        if (std::none_of(tables.cbegin(), tables.cend(), [&c](const RawTable *t) { return holds(*t, c); }))
            text.append(c);

    {
        QList<ContentItem> rest;
        for (int i = 0; i < text.size(); ++i)
            if (i >= taken.size() || !taken[i]) rest.append(text[i]);
        text = rest;
    }
}

// Text over a picture goes into a box of its own on top of it. Where all
// of it is short, as on a chart, the picture is also kept as the page shows
// it, with the labels in it, for the exports that let text flow.
struct Labels {
    const QList<ContentItem> &text;
    QSet<int>                &baked;
    QList<DocxBlock>         &pictures;
    const DocxLayoutInput    &in;
    const Raster             &erased;

    DocxImage add(const QRectF &area) const
    {
        bool any = false;
        bool allShort = true;
        for (int i = 0; i < text.size(); ++i) {
            if (baked.contains(i) || !area.contains(text[i].bounds.center())) continue;
            DocxBlock label;
            label.kind   = DocxBlock::Kind::TextBox;
            label.bounds = text[i].bounds;
            label.lines  = { text[i] };
            pictures.append(label);
            baked.insert(i);
            any = true;
            allShort = allShort && text[i].text.trimmed().size() <= 60;
        }
        if (!any || !allShort || in.original.isNull()) return DocxImage{};
        return DocxXml::encodePicture(in.original.copy(erased.toPx(area)), in.options);
    }
};

double areaOf(const QRectF &r) { return r.width() * r.height(); }

// Every image object stays a picture of its own at its own place, also one
// too pale to stand out from the paper, in its own pixels where it shows
// uncut and as the rendered page where it is cropped or turned. They go on
// top of what the rendered page gives around them.
QList<DocxBlock> imagePicturesOf(const DocxLayoutInput &in, const Raster &erased, QRgb paper,
                                 const Labels &labels, QList<QRectF> &keptImages)
{
    QList<DocxBlock> imagePictures;
    for (const DocxSourceImage &source : in.images) {
        const QRectF box = source.bounds.intersected(QRectF(QPointF(0.0, 0.0), in.pageSizePt));
        if (areaOf(box) < 4.0) continue;
        const bool uncut = !source.image.isNull()
            && qAbs(double(source.image.width()) / source.image.height()
                    - box.width() / box.height()) < box.width() / box.height() * 0.03;
        // Something drawn over the image, a panel or a frame, is only on the
        // rendered page; there the region takes the image with all on top of it.
        if (uncut && overdrawn(source.image, erased.crop(erased.toPx(box)), paper)) continue;
        keptImages.append(box);
        DocxBlock pic;
        pic.kind    = DocxBlock::Kind::Picture;
        pic.bounds  = box;
        pic.picture = DocxXml::encodePicture(uncut ? source.image : erased.crop(erased.toPx(box)),
                                             in.options);
        if (pic.picture.isNull()) continue;
        pic.withLabels = labels.add(box);
        imagePictures.append(pic);
    }
    return imagePictures;
}

/// Turns the graphic regions of a page into pictures and shapes and notes the tables they replace.
struct RegionPictures {
    const DocxLayoutInput         &in;
    const Raster                  &erased;
    QRgb                           paper;
    const QList<QRectF>           &claimed;
    const QList<QRectF>           &tableAreas;
    const QList<const RawTable *> &tableSources;
    qsizetype                      tableBlocks;
    const QList<QRectF>           &keptImages;
    const Labels                  &labels;
    QList<DocxBlock>              &pictures;
    QSet<int>                      droppedTables;
    QSet<int>                      overlaidTables;

    bool decoratesTable(const QRectF &boundsPt, double regionArea)
    {
        bool isTableDecoration = false;
        for (int t = 0; t < tableAreas.size(); ++t) {
            const QRectF hit = tableAreas[t].intersected(boundsPt);
            const double share = hit.width() * hit.height();
            const double tableArea = tableAreas[t].width() * tableAreas[t].height();
            if (tableArea <= 0.0 || share <= 0.0) continue;

            if (share >= regionArea * 0.8 && regionArea <= tableArea * 1.6) {
                isTableDecoration = true;
                break;
            }

            if (share >= tableArea * 0.8 && regionArea > tableArea * 1.15) {
                droppedTables.insert(t);
                if (!overlaidTables.contains(t) && t < tableBlocks) {
                    overlaidTables.insert(t);
                    // The pieces the table was built from, not the cells it was
                    // built into: where the columns could not be told apart a
                    // whole row ends up in one cell, and written into the box of
                    // its first column the rest of the row reads as empty. The
                    // raw pieces also still hold the heading and the header row,
                    // which were absorbed into the table and exist nowhere else
                    // by now. All of them are kept, not only the ones the
                    // picture covers.
                    for (const ContentItem &piece : tableSources[t]->items) {
                        DocxBlock label;
                        label.kind   = DocxBlock::Kind::TextBox;
                        label.bounds = piece.bounds;
                        label.lines  = { piece };
                        pictures.append(label);
                    }
                }
            }
        }
        return isTableDecoration;
    }

    void add(const Region &region)
    {
        QRgb fill = paper;
        const QRectF boundsPt = erased.toPt(region.px);
        const double regionArea = boundsPt.width() * boundsPt.height();

        if (decoratesTable(boundsPt, regionArea)) return;

        // Image objects are pictures of their own already; of a region they
        // cover only what lies outside them comes from the rendered page.
        double covered = 0.0;
        for (const QRectF &kept : std::as_const(keptImages))
            covered += areaOf(kept.intersected(boundsPt));
        if (covered >= regionArea * 0.85) return;
        if (covered > 0.0) {
            QImage rest = erased.crop(region.px).convertToFormat(QImage::Format_ARGB32);
            QPainter blank(&rest);
            blank.setCompositionMode(QPainter::CompositionMode_Source);
            for (const QRectF &kept : std::as_const(keptImages)) {
                const QRect px = erased.toPx(kept).intersected(region.px);
                if (!px.isEmpty()) blank.fillRect(px.translated(-region.px.topLeft()), Qt::transparent);
            }
            blank.end();
            DocxBlock pic;
            pic.kind    = DocxBlock::Kind::Picture;
            pic.bounds  = boundsPt;
            pic.picture = DocxXml::encodePicture(rest, in.options);
            const qsizetype at = pictures.size();
            if (!pic.picture.isNull()) pictures.append(pic);
            const DocxImage labelled = labels.add(boundsPt);
            if (!pic.picture.isNull()) pictures[at].withLabels = labelled;
            return;
        }

        const bool thinRule = boundsPt.height() <= 3.5 || boundsPt.width() <= 3.5;
        const QColor ruleFill = thinRule ? dominantInkColor(erased, paper, boundsPt)
                                         : QColor{};
        if ((thinRule && ruleFill.isValid())
                || isFlatFill(erased, paper, region.px, claimed, &fill)) {

            DocxBlock shape;
            shape.kind      = DocxBlock::Kind::Shape;
            shape.bounds    = boundsPt;
            shape.fillColor = ruleFill.isValid() ? ruleFill : QColor::fromRgb(fill);
            pictures.append(shape);
            return;
        }
        DocxBlock pic;
        pic.kind    = DocxBlock::Kind::Picture;
        pic.bounds  = boundsPt;

        pic.picture = DocxXml::encodePicture(erased.crop(region.px), in.options);
        if (pic.picture.isNull()) return;
        const qsizetype at = pictures.size();
        pictures.append(pic);
        const DocxImage labelled = labels.add(boundsPt);
        pictures[at].withLabels = labelled;
    }
};

QRectF flowingContent(const QList<DocxBlock> &blocks)
{
    QRectF content;
    for (const DocxBlock &b : blocks)
        if (b.kind != DocxBlock::Kind::Picture
                && b.kind != DocxBlock::Kind::Shape
                && b.kind != DocxBlock::Kind::TextBox)
            content = content.united(b.bounds.adjusted(
                0.0, qMin(0.0, DocxXml::flowTop(b) - b.bounds.top()), 0.0, 0.0));
    if (content.isNull())
        for (const DocxBlock &b : blocks) content = content.united(b.bounds);
    return content;
}

double wrapSlackOf(const QList<DocxBlock> &blocks)
{
    // Line extents are measured on the ink, which is a little narrower than the
    // advance widths a word processor wraps by. Flowing text gets that much more
    // room on the right, or its last word drops to the next line.
    double largestFont = 0.0;
    for (const DocxBlock &b : blocks)
        if (b.kind == DocxBlock::Kind::Paragraph)
            for (const ContentItem &line : b.lines)
                largestFont = qMax(largestFont, line.fontSizePt);
    double wrapSlack = qBound(2.0, largestFont * 0.3, 5.0);
    // Full-width characters keep their ink to one side of their box, so a line
    // ending in one, like "。", runs up to a whole size past its ink.
    for (const DocxBlock &b : blocks)
        if (b.kind == DocxBlock::Kind::Paragraph)
            for (const ContentItem &line : b.lines) {
                const QString t = line.text.trimmed();
                if (!t.isEmpty() && t.back().unicode() >= 0x2E80)
                    wrapSlack = qMax(wrapSlack, qMin(line.fontSizePt, 24.0));
            }
    return wrapSlack;
}

void dumpBlocks(const QList<DocxBlock> &blocks, const QMarginsF &margins)
{
    std::fprintf(stderr, "── page blocks (margins l=%.0f t=%.0f r=%.0f b=%.0f)\n",
          margins.left(), margins.top(), margins.right(), margins.bottom());
    for (const DocxBlock &b : blocks) {
        const QRectF &r = b.bounds;
        switch (b.kind) {
        case DocxBlock::Kind::Table:
            std::fprintf(stderr, "  TABLE   %6.1f,%6.1f %6.1fx%-6.1f cols=%lld rows=%d cells=%lld\n",
                  r.left(), r.top(), r.width(), r.height(),
                  b.table.colWidthsPt.size(), b.table.rowCount,
                  b.table.cells.size());
            break;
        case DocxBlock::Kind::Picture:
            std::fprintf(stderr, "  PICTURE %6.1f,%6.1f %6.1fx%-6.1f\n",
                  r.left(), r.top(), r.width(), r.height());
            break;
        case DocxBlock::Kind::Shape:
            std::fprintf(stderr, "  SHAPE   %6.1f,%6.1f %6.1fx%-6.1f fill=%s\n",
                  r.left(), r.top(), r.width(), r.height(),
                  qUtf8Printable(b.fillColor.name().mid(1)));
            break;
        case DocxBlock::Kind::TextBox:
            std::fprintf(stderr, "  TEXTBOX %6.1f,%6.1f %6.1fx%-6.1f | %s\n",
                  r.left(), r.top(), r.width(), r.height(),
                  qUtf8Printable(b.lines.first().text.left(46)));
            break;
        case DocxBlock::Kind::Paragraph:
            std::fprintf(stderr, "  PARA    %6.1f,%6.1f %6.1fx%-6.1f n=%lld | %s\n",
                  r.left(), r.top(), r.width(), r.height(), b.lines.size(),
                  qUtf8Printable(b.lines.first().text.left(46)));
            break;
        }
    }
}

void alignBlocks(QList<DocxBlock> &blocks, const QMarginsF &margins, double wrapSlack, const QSizeF &page)
{
    const double textLeft  = margins.left();
    const double textRight = page.width() - margins.right();
    for (DocxBlock &b : blocks) {
        if (b.kind == DocxBlock::Kind::Table) {
            b.table.indentPt = qMax(0.0, b.bounds.left() - textLeft);
            continue;
        }
        if (b.kind != DocxBlock::Kind::Paragraph) continue;
        const double leftGap  = b.bounds.left() - textLeft;
        const double rightGap = textRight - b.bounds.right();
        // Lines that all start at one edge are set flush left or justified,
        // however evenly the block sits between the margins.
        double leftMost = b.bounds.right();
        double leftLeast = b.bounds.left();
        for (const ContentItem &line : b.lines) {
            leftMost  = qMin(leftMost, line.bounds.left());
            leftLeast = qMax(leftLeast, line.bounds.left());
        }
        const bool sharedEdge = b.lines.size() > 1 && leftLeast - leftMost < 2.0;

        // Centred and right-aligned text is given indents that put its middle or
        // its end exactly where it was, whatever was left over from the guess.
        // A single line in the middle of the page is centred there, even where
        // the margins found are not even.
        const bool pageMiddle = b.lines.size() == 1
            && qAbs(b.bounds.center().x() - page.width() / 2.0) < 2.0;
        if (!sharedEdge && leftGap > 6.0 && rightGap > 6.0
                && (pageMiddle
                    || qAbs(leftGap - rightGap) < qMax(4.0, (leftGap + rightGap) * 0.06))) {
            b.align = Qt::AlignHCenter;
            b.indentPt      = qMax(0.0, leftGap - rightGap);
            b.rightIndentPt = wrapSlack + qMax(0.0, rightGap - leftGap);
        } else if (leftGap > 6.0 && rightGap < 3.0 && b.lines.size() == 1) {
            b.align = Qt::AlignRight;
            b.rightIndentPt = wrapSlack + qMax(0.0, rightGap);
        } else {
            b.align    = Qt::AlignLeft;
            b.indentPt = qMax(0.0, leftGap);
            b.slackPt  = wrapSlack;
            // A wrapped paragraph keeps the width it was wrapped to, so text set
            // beside a picture stays beside it.
            if (b.lines.size() > 1) b.rightIndentPt = qMax(0.0, rightGap);
        }
    }
}

}

QList<DocxBlock> buildDocxBlocks(const DocxLayoutInput &in, QMarginsF *marginsOut)
{
    QList<ContentItem> text, cells;
    QList<DocxBlock> fields;
    sortItems(in.items, text, cells, fields);
    if (text.isEmpty() && cells.isEmpty() && fields.isEmpty()) return {};

    if (layoutDebug()) dumpItems(in.items);

    const Raster erased(in.erased, in.scale);
    const QRgb   paper = paperColor(erased);

    QRectF pageText;
    for (const ContentItem &i : text)  pageText = pageText.united(i.bounds);
    for (const ContentItem &i : cells) pageText = pageText.united(i.bounds);

    QList<RawTable> raw = seedTables(cells);

    for (RawTable &t : raw) refineTableExtent(erased, paper, t, pageText);

    QList<bool> taken(text.size(), false);
    for (RawTable &t : raw) absorbRows(t, text, taken);
    adoptCells(raw, cells);

    QList<QRectF>          claimed;
    QList<QRectF>          tableAreas;
    QList<const RawTable *> tableSources;
    QList<DocxBlock>       blocks;
    for (RawTable &t : raw) {
        DocxBlock block = buildTableBlock(t, erased, paper);
        if (block.table.colWidthsPt.isEmpty()) continue;

        blocks.append(block);
        tableAreas.append(block.bounds.united(t.bounds));
        tableSources.append(&t);
    }

    keepLooseText(text, cells, tableSources, taken);
    for (const ContentItem &t : text)
        claimed.append(t.bounds.adjusted(-1.0, -1.0, 1.0, 1.0));

    QSet<int>  bakedText;
    QList<DocxBlock> pictures;
    const Labels labels { text, bakedText, pictures, in, erased };

    QList<QRectF> keptImages;
    const QList<DocxBlock> imagePictures = imagePicturesOf(in, erased, paper, labels, keptImages);

    RegionPictures regions { in, erased, paper, claimed, tableAreas, tableSources, blocks.size(),
                             keptImages, labels, pictures, {}, {} };
    for (const Region &region : findGraphicRegions(erased, paper, claimed)) regions.add(region);
    pictures += imagePictures;

    for (int t = tableAreas.size() - 1; t >= 0; --t)
        if (regions.droppedTables.contains(t) && t < blocks.size()) blocks.removeAt(t);
    blocks.append(pictures);

    QList<ContentItem> flowing;
    for (int i = 0; i < text.size(); ++i)
        if (!bakedText.contains(i)) flowing.append(text[i]);

    QList<DocxBlock> paragraphs = buildParagraphs(flowing);
    joinSideBySide(paragraphs);
    blocks.append(paragraphs);
    blocks.append(fields);

    std::sort(blocks.begin(), blocks.end(),
              [](const DocxBlock &a, const DocxBlock &b) {
        if (qAbs(a.bounds.top() - b.bounds.top()) > 1.0)
            return a.bounds.top() < b.bounds.top();
        return a.bounds.left() < b.bounds.left();
    });

    const QRectF content = flowingContent(blocks);
    QMarginsF margins(qBound(12.0, content.left(), in.pageSizePt.width() / 3.0),
                      qBound(12.0, content.top(),  in.pageSizePt.height() / 3.0),
                      qBound(12.0, in.pageSizePt.width() - content.right(),
                             in.pageSizePt.width() / 3.0),
                      12.0);
    const double wrapSlack = wrapSlackOf(blocks);
    if (marginsOut)
        *marginsOut = QMarginsF(margins.left(), margins.top(),
                                qMax(0.0, margins.right() - wrapSlack), margins.bottom());

    if (layoutDebug()) dumpBlocks(blocks, margins);

    alignBlocks(blocks, margins, wrapSlack, in.pageSizePt);
    return blocks;
}
