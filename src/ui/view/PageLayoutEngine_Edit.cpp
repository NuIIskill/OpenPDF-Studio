#include "ui/view/PageLayoutEngine.hpp"
#include "ui/view/PageView.hpp"

#include "engine/document/DocumentWorker.hpp"
#include "engine/document/PdfBackend.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/render/PdfRenderer.hpp"

#include <QLabel>
#include <QPainter>
#include <QTimer>
#include <QWidget>

EditSession PageLayoutEngine::stateFor(int page, bool withPreview) const
{
    // The page under an edit's text laid over it keeps a scan's pixels: the
    // text brings the cover of what it replaces.
    return stateWith(page, withPreview && m_preview.page == page ? m_preview.edits
                                                                  : QList<EditSession::Edit>(),
                     withPreview);
}

EditSession PageLayoutEngine::stateWith(int page, const QList<EditSession::Edit> &preview,
                                        bool scanBlank) const
{
    EditSession state = m_session ? *m_session : EditSession();
    // A preview that brings its own blank, a framed edit going back into its
    // paragraph, stands for what closing gives; the editor's blank is not part of it.
    bool ownBlank = false;
    for (const EditSession::Edit &e : preview) ownBlank |= e.newText.isNull();
    if (m_blank.page == page && !ownBlank && (scanBlank || !m_blank.paper.isValid())) {
        EditSession::Edit blank;
        blank.page       = page;
        blank.pdfBounds  = m_blank.bounds;
        blank.eraseRects = m_blank.rects;
        blank.scanned    = m_blank.paper.isValid();
        blank.bgColor    = m_blank.paper;
        state.addEdit(std::move(blank));
    }
    for (const EditSession::Edit &e : preview)
        state.addEdit(e);
    return state;
}

bool PageLayoutEngine::layersText(int page) const
{
    // A page too slow to render on every key shows the edit's text alone laid
    // over it, rendered once without it; whole pages only, not tiles.
    return m_worker && m_renderer && m_preview.page == page && !m_preview.edits.isEmpty()
#ifndef OPENPDF_MOBILE
        && !tiled(page)
#endif
        && !(m_drag.page == page && m_drag.stripped)
        && (m_slowToPatch.contains(page) || m_wholeRenderMs.value(page) >= kSlowPatchMs * 2);
}

bool PageLayoutEngine::textBaseReady(int page) const
{
    return m_textBase.page == page && m_textBase.zoom == m_zoom && !m_textBase.image.isNull()
#ifdef OPENPDF_MOBILE
        && (tiled(page) ? m_textBase.area.contains(wantedTile(page, false))
                        : m_textBase.image.size() == fullPixels(page))
#else
        && m_textBase.image.size() == fullPixels(page)
#endif
        && m_textBase.state == stateFor(page, false).snapshotEdits();
}

DocumentWorker::Render PageLayoutEngine::askTextBase(int page)
{
    const QList<EditSession::Edit> state = stateFor(page, false).snapshotEdits();
    // A number of its own: the worker keeps a page loaded per number, and one
    // loaded without the edit's text must not serve a render of the page with it.
    if (m_textAsked.page != page || m_textAsked.zoom != m_zoom || m_textAsked.state != state)
        m_textAsked = { page, m_zoom, ++m_versionCounter, state, {}, {}, -1 };
    DocumentWorker::Render render;
#ifdef OPENPDF_MOBILE
    // On a phone nearly every page being edited is tiled: there the tiles in view are the base.
    if (const QRect shown = wantedTile(page, false); tiled(page) && !m_textAsked.area.contains(shown)) {
        QRect area;
        for (const QRect &cell : PageTiles::cells(shown, fullPixels(page))) area = area.united(cell);
        m_textAsked.version = ++m_versionCounter;
        m_textAsked.area    = area;
    }
    render.area    = m_textAsked.area;
#endif
    render.page    = page;
    render.scale   = deviceScale();
    render.zoom    = kTextBaseTag + m_zoom;
    render.version = m_textAsked.version;
    render.session = std::make_shared<EditSession>(stateFor(page, false));
    render.finish  = true;
    return render;
}

DocumentWorker::Render PageLayoutEngine::askTextLayer(int page)
{
    const qreal scale = deviceScale();
    QRectF text;
    double size = 12.0;
    auto session = std::make_shared<EditSession>();
    for (const EditSession::Edit &e : m_preview.edits) {
        const QRectF shown = EditSession::shownBounds(e);
        text = text.isNull() ? shown : text.united(shown);
        // The text of a scan brings the cover of what it replaces, also beyond a box grown shorter.
        for (const QRectF &erased : e.eraseRects)
            if (e.scanned) text = text.united(erased);
        size = qMax(size, e.fontSizePt);
        session->addEdit(e);
    }
    // Room for text running past its box, as at the bottom of the page.
    const QRectF around = text.adjusted(-size * 2.0, -size * 2.0, size * 2.0, size * 2.0);
    DocumentWorker::Render render;
    render.page     = page;
    render.scale    = scale;
    render.zoom     = kTextLayerTag + m_zoom;
    render.version  = m_pageVersions.value(page);
    render.area     = QRectF(around.topLeft() * scale, around.size() * scale).toAlignedRect()
#ifdef OPENPDF_MOBILE
                          .intersected(tiled(page) ? m_textBase.area : QRect(QPoint(), m_textBase.image.size()));
#else
                          .intersected(QRect(QPoint(), m_textBase.image.size()));
#endif
    render.session  = std::move(session);
    render.finish   = true;
    render.textOnly = true;
    return render;
}

void PageLayoutEngine::layText(int page, const QRect &pixels, const QImage &layer, int version)
{
    QLabel *lbl = m_pageLabels.value(page, nullptr);
    if (!lbl) return;
#ifdef OPENPDF_MOBILE
    if (tiled(page)) { layTextOnTiles(lbl, page, pixels, layer, version); return; }
#endif
    const QImage &base = m_textBase.image;
    // Where the picture is still the last one laid, only what the text
    // covered then and now is painted again; else the whole page.
    const auto it = m_rendered.constFind(page);
    const bool laid = it != m_rendered.cend() && it->version == m_textBase.shown
                   && it->zoom == m_zoom && it->pixmap.size() == base.size();
    QPixmap shown;
    QRect patch = pixels;
    if (laid) {
        shown = it->pixmap;
        patch = pixels.united(m_textBase.drawn);
    } else {
        shown = QPixmap::fromImage(base);
        shown.setDevicePixelRatio(m_canvas->devicePixelRatioF());
    }
    QImage merged = base.copy(patch);
    {
        QPainter painter(&merged);
        painter.drawImage(pixels.topLeft() - patch.topLeft(), layer);
    }
    patchPixmap(shown, patch, merged);
    PageView::setPicture(lbl, shown);
    m_textBase.drawn = pixels;
    m_textBase.shown = version;
    m_rendered.insert(page, { shown, m_zoom, version });
    m_staleBase.remove(page);
}

#ifdef OPENPDF_MOBILE
void PageLayoutEngine::wantTextOnTiles(int page, const std::function<DocumentWorker::Render(int)> &request,
                                       PassRenders &pass)
{
    if (!wantedTile(page, false).isEmpty()) {
        if (!textBaseReady(page)) {
            pass.textBases.append(askTextBase(page));
        } else if (m_textBase.shown != m_pageVersions.value(page)) {
            const DocumentWorker::Render layer = askTextLayer(page);
            if (!layer.area.isEmpty()) pass.textBases.append(layer);
            else layText(page, {}, {}, layer.version);
        }
    }
    const auto it = m_rendered.constFind(page);
    if (it != m_rendered.cend() && it->zoom == m_zoom) return;
    pass.changed |= showPlaceholder(page);
    DocumentWorker::Render base = request(page);
    base.scale = baseScale(page);
    pass.bases.append(base);
}

void PageLayoutEngine::layTextOnTiles(QLabel *lbl, int page, const QRect &pixels, const QImage &layer, int version)
{
    const QRect area = m_textBase.area;
    if (m_textBase.shown < 0
            || !m_tiles.covers(page, wantedTile(page, false), fullPixels(page), m_zoom, m_textBase.shown)) {
        m_tiles.keepOnly(page, area);
        for (const QRect &cell : PageTiles::cells(area, fullPixels(page)))
            m_tiles.show(lbl, page, cell, m_textBase.image.copy(cell.translated(-area.topLeft())),
                         m_canvas->devicePixelRatioF(), m_zoom, version);
        m_tiles.dropStandIns(page);
        if (m_drag.picture && page == m_drag.page) m_drag.picture->raise();
        m_textBase.drawn = {};
    }
    const QRect patch = pixels.united(m_textBase.drawn);
    QImage merged = m_textBase.image.copy(patch.translated(-area.topLeft()));
    if (!layer.isNull()) {
        QPainter painter(&merged);
        painter.drawImage(pixels.topLeft() - patch.topLeft(), layer);
    }
    m_tiles.patch(page, patch, merged, version);
    m_textBase.drawn = pixels;
    m_textBase.shown = version;
    // Under the tiles the page keeps its older picture until the edit closes.
    if (const auto it = m_rendered.find(page); it != m_rendered.end() && it->zoom == m_zoom) it->version = version;
    m_staleBase.remove(page);
    m_anchors.remove(page);
}
#endif

std::shared_ptr<const EditSession> PageLayoutEngine::editRenderState(int page, int version)
{
    // All parts of one version show the same text, also when it changed
    // meanwhile and the change waits for them.
    if (m_editRender.page != page || m_editRender.version != version || !m_editRender.state)
        m_editRender = { page, version, std::make_shared<EditSession>(stateFor(page)), false };
    return m_editRender.state;
}

EditSession PageLayoutEngine::renderedState(int page, int version) const
{
    if (m_editRender.page == page && m_editRender.version == version && m_editRender.state)
        return *m_editRender.state;
    return stateFor(page);
}

bool PageLayoutEngine::showsVersion(int page, int version) const
{
    if (tiled(page))
        return m_tiles.covers(page, wantedTile(page, false), fullPixels(page), m_zoom, version);
    const auto it = m_rendered.constFind(page);
    return it != m_rendered.cend() && it->zoom == m_zoom && it->version == version;
}

void PageLayoutEngine::noteChanged(int page, int version, const QRect &pixels, qreal scale)
{
    // Also kept in points, so a render at another zoom knows the area too.
    m_changed.insert(page, { version, pixels });
    if (pixels.isEmpty() || scale <= 0) m_changedPts.remove(page);
    else m_changedPts.insert(page, QRectF(QPointF(pixels.topLeft()) / scale, QSizeF(pixels.size()) / scale));
}

QRect PageLayoutEngine::changedAt(int page, qreal scale) const
{
    const auto it = m_changedPts.constFind(page);
    if (it == m_changedPts.cend()) return {};
    const QRect area = QRectF(it->topLeft() * scale, it->size() * scale).toAlignedRect()
                           .adjusted(-2, -2, 2, 2);
    return area.intersected(QRect(QPoint(), m_renderer->backend()->pixelSize(page, scale)));
}

bool PageLayoutEngine::editedOnPage(int page) const
{
    if (m_blank.page == page || m_preview.page == page) return true;
    return m_session && (m_session->hasEditsOnPage(page) || m_session->hasImageEditsOnPage(page)
                         || m_session->hasDrawEditsOnPage(page)
                         || m_session->hasLinkEditsOnPage(page)
                         || m_session->hasRemovedHighlightsOnPage(page)
                         || m_session->hasFormChangesOnPage(page));
}

// A part of a page rounds text and decodes images a little differently
// from the whole page. The last exactly rendered state is rendered over
// the same part as the new one; where both agree the exact pixels stay,
// so text around the edit does not shift by a pixel.
bool PageLayoutEngine::growAnchor(int page, Anchor &anchor, const QRect &need, qreal scale, const QRect &pageRect,
                                  bool isTiled)
{
    // Room for the text to grow, mostly to the right and down.
    const int pad = qRound(24 * scale);
    const QRect grown = need.united(anchor.area)
                            .adjusted(-pad / 4, -pad / 4, pad * 2, pad / 2)
                            .intersected(pageRect);
    const PdfBackend::AreaRender old = m_renderer->backend()->renderChanges(
        page, scale, &anchor.state, grown, false);
    if (!old.pixels.contains(grown)) return false;
    QImage exact = old.image.copy(grown.translated(-old.pixels.topLeft()));
    if (isTiled) {
        m_tiles.capture(page, grown, exact);
    } else {
        QPainter painter(&exact);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(QPoint(), base(page, grown));
    }
    if (!anchor.exact.isNull()) {
        QPainter painter(&exact);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(anchor.area.topLeft() - grown.topLeft(), anchor.exact);
    }
    anchor.render = old.image.copy(grown.translated(-old.pixels.topLeft()));
    anchor.exact  = exact;
    anchor.area   = grown;
    return true;
}

QImage PageLayoutEngine::mergedWithAnchor(const QImage &image, const QRect &pixels, const Anchor &anchor)
{
    QImage merged = image;
    if (anchor.area == pixels) {
        const QPoint at = pixels.topLeft() - anchor.area.topLeft();
        for (int y = 0; y < merged.height(); ++y) {
            QRgb *out = reinterpret_cast<QRgb *>(merged.scanLine(y));
            const QRgb *was  = reinterpret_cast<const QRgb *>(anchor.render.constScanLine(at.y() + y)) + at.x();
            const QRgb *keep = reinterpret_cast<const QRgb *>(anchor.exact.constScanLine(at.y() + y)) + at.x();
            for (int x = 0; x < merged.width(); ++x)
                if (out[x] == was[x]) out[x] = keep[x];
        }
    }
    return merged;
}

bool PageLayoutEngine::patchPage(int page)
{
    QLabel *lbl = m_pageLabels.value(page, nullptr);
    const auto it = m_rendered.constFind(page);
    const auto known = m_changed.constFind(page);
    const int version = m_pageVersions.value(page);
    if (!lbl || !m_renderer || !m_renderer->backend() || it == m_rendered.cend()
            || known == m_changed.cend() || it->zoom != m_zoom
            || it->version != version || known->version != version)
        return false;
    const bool isTiled = tiled(page);
#ifdef OPENPDF_MOBILE
    if (isTiled) m_tiles.dropOlder(page, wantedTile(page, false), m_zoom, version);
#endif
    if (isTiled && !m_tiles.current(page, m_zoom, version)) return false;
    if (!isTiled && !qFuzzyCompare(it->pixmap.devicePixelRatio(), m_canvas->devicePixelRatioF()))
        return false;

    // Only what differs from the unedited page, now or in the pixmap, is
    // rendered again; everything else on screen is already right.
    if (m_settling) {
        m_settling = false;
        m_settleLeft.clear();
        if (m_worker) m_worker->setRenders({});
        scheduleRender(kScrollRenderDelayMs);
    }
    // A light page, or one where most of it changes, is rendered whole:
    // that is cheaper there and exact.
#ifdef OPENPDF_MOBILE
    constexpr int kWorthPatchingMs = kSyncRenderMs;
#else
    constexpr int kWorthPatchingMs = 60;
#endif
    const QSize full = fullPixels(page);
    if (!isTiled && m_wholeRenderMs.value(page, kWorthPatchingMs) < kWorthPatchingMs)
        return false;
    if (qint64(known->area.width()) * known->area.height() * 2
            > qint64(full.width()) * full.height())
        return false;

    const EditSession state = stateFor(page);
    const qreal scale = deviceScale();
    // The anchor is kept for the text being edited and what overlaps it; a
    // change somewhere else is patched directly and made exact once editing pauses.
    const auto anchorIt = m_anchors.find(page);
    const bool editingHere = m_blank.page == page || m_preview.page == page;
    const bool anchored = anchorIt != m_anchors.end() && qFuzzyCompare(anchorIt->scale, scale)
                       && (editingHere || anchorIt->area.intersects(known->area));
    const QRect pageRect(QPoint(), full);

    if (anchored && !known->area.isEmpty() && !anchorIt->area.contains(known->area))
        growAnchor(page, *anchorIt, known->area, scale, pageRect, isTiled);

    PdfBackend::AreaRender render = m_renderer->backend()->renderChanges(
        page, scale, &state, anchored ? known->area.united(anchorIt->area) : known->area, false);
    if (render.image.isNull() && !render.pixels.isEmpty()) return false;
    if (anchored && !render.image.isNull() && anchorIt->area != render.pixels
            && growAnchor(page, *anchorIt, render.pixels, scale, pageRect, isTiled))
        render = m_renderer->backend()->renderChanges(page, scale, &state, anchorIt->area, false);

    const QImage merged = anchored && !render.image.isNull()
        ? mergedWithAnchor(render.image, render.pixels, *anchorIt) : render.image;

    QPixmap base = it->pixmap;
    const int next = bumpVersion(page);
    if (!merged.isNull()) {
        if (isTiled) {
            m_tiles.patch(page, render.pixels, merged, next);
            // The capped base only shows where the tile does not reach; it
            // catches up once typing pauses or before it could come into view.
            Stale &stale = m_staleBase[page];
            stale.area = stale.area.united(render.pixels);
            m_staleBaseTimer->start();
        } else {
            patchPixmap(base, render.pixels, merged);
            PageView::setPicture(lbl, base);
        }
    } else if (isTiled) {
        m_tiles.patch(page, {}, {}, next);
    }
    m_rendered.insert(page, { base, m_zoom, next });
    noteChanged(page, next, render.changed, scale);
    // Images on a page loaded for a part of it decode at a lower resolution
    // than for the whole page, so the patch can differ slightly from a full
    // render; the worker replaces it once typing pauses.
    m_inexact.insert(page);
    m_settleTimer->start();
    return true;
}

QImage PageLayoutEngine::base(int page, const QRect &pixels) const
{
    // In device pixels; the pixmap's ratio would make a painter scale it.
    QImage image = m_rendered.value(page).pixmap.copy(pixels).toImage()
                       .convertToFormat(QImage::Format_RGB32);
    image.setDevicePixelRatio(1.0);
    return image;
}

void PageLayoutEngine::catchUpBase(int page)
{
    const auto stale = m_staleBase.constFind(page);
    if (stale == m_staleBase.cend()) return;
    const QRect area = stale->area;
    m_staleBase.erase(stale);
    QLabel *lbl = m_pageLabels.value(page, nullptr);
    const auto it = m_rendered.find(page);
    if (!lbl || !m_renderer || it == m_rendered.end() || it->zoom != m_zoom || !tiled(page))
        return;

    const qreal ratio = baseScale(page) / deviceScale();
    const QRect pixels = QRectF(QPointF(area.topLeft()) * ratio, QSizeF(area.size()) * ratio)
                             .toAlignedRect().adjusted(-2, -2, 2, 2);
    const EditSession state = stateFor(page);
    const PdfBackend::AreaRender low = m_renderer->backend()->renderChanges(
        page, baseScale(page), editedOnPage(page) ? &state : nullptr, pixels, false);
    if (low.image.isNull()) return;
    patchPixmap(it->pixmap, low.pixels, low.image);
    PageView::setPicture(lbl, it->pixmap);
    m_inexact.insert(page);
}

void PageLayoutEngine::catchUpBases()
{
    const QList<int> pages = m_staleBase.keys();
    for (int page : pages) catchUpBase(page);
}

void PageLayoutEngine::patchPixmap(QPixmap &pixmap, const QRect &pixels, const QImage &image)
{
    // Painted in device pixels, so the patch lands exactly on the render.
    const qreal dpr = pixmap.devicePixelRatio();
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.setWorldTransform(QTransform::fromScale(1.0 / dpr, 1.0 / dpr));
    painter.drawImage(pixels.topLeft(), image);
}

void PageLayoutEngine::refreshPage(int page)
{
    if (showLifted(page)) return;
    // A page that is slow to render is not patched on the GUI thread: every
    // step of a drag or every key would stall the window. The worker renders
    // the new state and the picture on screen stays until it is there. A
    // newer change waits for a render on its way instead of cancelling it,
    // or typing faster than the page renders would show nothing at all.
    if (layersText(page)) {
#ifdef OPENPDF_MOBILE
        // Closing the edit must not render the page on the window's thread either.
        m_slowToPatch.insert(page);
#endif
        // The worker renders the new text alone; the window never waits for PDFium.
        if (textBaseReady(page)) bumpVersion(page);
        scheduleRender(0);
        return;
    }
#ifdef OPENPDF_MOBILE
    // A letter has to show together with its caret, so on a phone too what
    // changed is drawn at once as long as that stays quick.
    if (m_worker && !m_slowToPatch.contains(page)) {
        QElapsedTimer clock;
        clock.start();
        const bool patched = patchPage(page);
        // The first one after a pause is slow anywhere and says little.
        const bool typing = m_preview.page == page && !m_preview.edits.isEmpty();
        m_slowPatches = clock.elapsed() >= (typing ? kSyncRenderMs : kSlowPatchMs) ? m_slowPatches + 1 : 0;
        if (m_slowPatches >= (typing ? 2 : 3)) m_slowToPatch.insert(page);
        if (patched) { Q_EMIT pageShown(page); return; }
    }
#endif
    if (m_worker && (m_slowToPatch.contains(page)
                     || (!tiled(page) && m_wholeRenderMs.value(page) >= kSyncRenderMs))) {
        const int version = m_pageVersions.value(page);
        if (m_editRender.page == page && m_editRender.version == version
                && !showsVersion(page, version)) {
            m_editRender.newer = true;
            return;
        }
        bumpVersion(page);
        scheduleRender(0);
        return;
    }
    QElapsedTimer clock;
    clock.start();
    const bool patched = patchPage(page);
    // A patch longer than a frame stutters a drag: the worker takes the page from then on.
    if (patched && clock.elapsed() >= kSyncRenderMs) m_slowToPatch.insert(page);
    if (patched) { Q_EMIT pageShown(page); return; }
    // Without a render of the page at this zoom yet, as while zooming, it is
    // rendered on the worker like after any zoom step; the stand-in from the
    // zoom before shows until then.
    const auto it = m_rendered.constFind(page);
    if (m_worker && (it == m_rendered.cend() || it->zoom != m_zoom
                     || it->version != m_pageVersions.value(page))) {
        bumpVersion(page);
        scheduleRender(0);
        return;
    }
    m_rendered.remove(page);
    renderNow(page);
    if (showsVersion(page, m_pageVersions.value(page))) Q_EMIT pageShown(page);
}

void PageLayoutEngine::rerenderPageWithBlank(int page, const QRectF &pdfBoundsPts,
                                             const QList<QRectF> &eraseRects, const QColor &paper)
{
    if (page < 0 || page >= m_pageLabels.size()) return;
    // Zoom levels being prepared would hold the worker while text is edited.
    if (m_blank.page < 0 && m_preview.page < 0) scheduleRender(0);
    m_blank = { page, pdfBoundsPts, eraseRects, paper };
    refreshSoon(page);
}

void PageLayoutEngine::setPreviewEdits(int page, const QList<EditSession::Edit> &given)
{
    QList<EditSession::Edit> edits = given;
    if (m_draggingText || m_drag.page >= 0) followDrag(page, edits);
    if (m_preview.page == page && m_preview.edits == edits) return;
    const int was = m_preview.page;
    if (page != was) m_textBase = m_textAsked = {};
    if (was < 0 && m_blank.page < 0 && page >= 0) scheduleRender(0);
    m_preview = { page, edits };
    if (was >= 0 && was != page) refreshSoon(was);
    if (page >= 0) refreshSoon(page);
    if (page >= 0 && !m_draggingText) {
        if (!m_prepareDragTimer) {
            m_prepareDragTimer = new QTimer(this);
            m_prepareDragTimer->setSingleShot(true);
#ifdef OPENPDF_MOBILE
            // Longer than between two letters typed by thumb, which would wait for it.
            m_prepareDragTimer->setInterval(900);
#else
            m_prepareDragTimer->setInterval(300);
#endif
            connect(m_prepareDragTimer, &QTimer::timeout, this, &PageLayoutEngine::prepareDrag);
        }
        m_prepareDragTimer->start();
    }
}

void PageLayoutEngine::refreshSoon(int page)
{
    // Changes of one event round, such as the blank and the first preview
    // of an edit or keys typed quickly, are rendered together.
#ifdef OPENPDF_MOBILE
    // Posted events come before the next repaint and timers after it, and a
    // letter belongs in the same picture as its caret.
    if (m_refreshQueue.isEmpty())
        QMetaObject::invokeMethod(this, &PageLayoutEngine::refreshQueued, Qt::QueuedConnection);
    m_refreshQueue.insert(page);
#else
    m_refreshQueue.insert(page);
    if (!m_refreshTimer->isActive()) m_refreshTimer->start(0);
#endif
}

void PageLayoutEngine::refreshQueued()
{
    const QSet<int> pages = std::exchange(m_refreshQueue, {});
    for (int page : pages)
        if (page >= 0 && page < m_pageLabels.size()) refreshPage(page);
    if (pages.contains(m_drag.page)) checkDrag();
}
