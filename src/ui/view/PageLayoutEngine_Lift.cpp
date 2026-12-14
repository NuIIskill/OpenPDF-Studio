#include "ui/view/PageLayoutEngine.hpp"
#include "ui/view/PageView.hpp"

#include "engine/document/DocumentWorker.hpp"
#include "engine/edit/EditSession.hpp"

#include <QLabel>
#include <QPainter>
#include <QtMath>
#include <QTimer>

#include <algorithm>

namespace {

bool sameImageEdits(const QList<EditSession::ImageEdit> &a, const QList<EditSession::ImageEdit> &b)
{
    return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(),
                      [](const EditSession::ImageEdit &x, const EditSession::ImageEdit &y) {
        return x.page == y.page && x.pdfBounds == y.pdfBounds && x.image.cacheKey() == y.image.cacheKey();
    });
}

bool samePictures(const EditSession &a, const EditSession &b)
{
    return a.imageChanges() == b.imageChanges() && sameImageEdits(a.imageEdits(), b.imageEdits());
}

}

void PageLayoutEngine::prepareLift(int page, const QRectF &pdfBox, std::shared_ptr<const EditSession> without)
{
    prepareArea(m_lift, page, pdfBox, std::move(without), m_pageVersions.value(page));
}

void PageLayoutEngine::preparePlace(int page, const QRectF &pdfBox, std::shared_ptr<const EditSession> placed)
{
    // Its places are of a kin with the page it was taken from, which the worker keeps loaded.
    const int version = m_pageVersions.value(page);
    const bool lifted = m_liftedKin.page == page && m_liftedKin.version == version;
    prepareArea(m_place, page, pdfBox, std::move(placed), lifted ? m_liftedKin.kin : version);
}

void PageLayoutEngine::prepareArea(LiftBase &slot, int page, const QRectF &pdfBox,
                                   std::shared_ptr<const EditSession> state, int kin)
{
    if (!m_worker || !state || page < 0 || page >= m_pageLabels.size()) return;
    const qreal scale = deviceScale();
    const QRect pixels = QRectF(pdfBox.topLeft() * scale, pdfBox.size() * scale).toAlignedRect()
                             .adjusted(-2, -2, 2, 2).intersected(QRect(QPoint(), fullPixels(page)));
    const int version = m_pageVersions.value(page);
    if (pixels.isEmpty()) return;
    if (slot.page == page && slot.zoom == m_zoom && slot.version == version
            && slot.pixels == pixels && samePictures(*slot.state, *state))
        return;
    slot = { page, m_zoom, ++m_versionCounter, version, std::move(state), pixels, {}, false, kin };
    if (&slot == &m_place) {
        m_placesAsked.append({ slot.id, page, pdfBox, pixels, kin });
        if (m_placesAsked.size() > 8) m_placesAsked.removeFirst();
    }
    scheduleRender(0);
}

QList<DocumentWorker::Render> PageLayoutEngine::askLiftRenders() const
{
    QList<DocumentWorker::Render> renders;
    for (const LiftBase *slot : { &m_lift, &m_place }) {
        if (slot->page < 0 || !slot->base.isNull() || slot->zoom != m_zoom) continue;
        DocumentWorker::Render render;
        render.page    = slot->page;
        render.scale   = deviceScale();
        render.zoom    = kLiftBaseTag + slot->zoom;
        render.version = slot->id;
        render.area    = slot->pixels;
        render.session = slot->state;
        // A picture's places share the page the worker keeps loaded for its kin. What loads it
        // is finished, and so is a place rendered quickly from it: one frame behind, it still
        // shows the picture as the page will. A slow one passed over as the picture moves on is not.
        constexpr int kQuickMs = 120;
        render.kin     = slot->kin;
        render.finish  = slot == &m_lift || slot->awaited || m_placeLoaded != slot->kin || m_placeMs < kQuickMs;
        renders.append(render);
    }
    return renders;
}

void PageLayoutEngine::takeLiftRender(int zoom, int version, const QImage &image, int milliseconds)
{
    if (image.isNull() || zoom != kLiftBaseTag + m_zoom) return;
    if (version == m_lift.id) {
        m_lift.base   = image;
        m_placeLoaded = m_lift.kin;
        m_placeMs     = 0;
        // It loaded the page, as a patch on this thread would have to: one slower than a frame
        // leaves the page's next changes to the worker.
        if (milliseconds >= kSyncRenderMs) m_slowToPatch.insert(m_lift.page);
        return;
    }
    const auto asked = std::find_if(m_placesAsked.cbegin(), m_placesAsked.cend(),
                                    [version](const PlaceAsked &a) { return a.id == version; });
    if (asked == m_placesAsked.cend()) return;
    m_placeLoaded = asked->kin;
    m_placeMs     = milliseconds;
    if (version == m_place.id) {
        m_place.base = image;
        if (m_place.awaited) {
            const int page = m_place.page;
            if (!showLifted(page)) refreshSoon(page);
            return;
        }
    }
    // A place the picture has moved on from still shows it as the page will, a moment behind.
    Q_EMIT placeRendered(asked->page, asked->box, asked->pixels, image);
}

bool PageLayoutEngine::preparedFor(int page, const LiftBase &prepared) const
{
    return prepared.page == page && prepared.zoom == m_zoom && m_session
        && m_pageVersions.value(page) == prepared.version && showsVersion(page, prepared.version)
        && !m_refreshQueue.contains(page) && samePictures(*m_session, *prepared.state);
}

bool PageLayoutEngine::showLifted(int page)
{
    // A picture dropped where it was rendered ahead goes in at once, one on its
    // way is waited for; one taken out leaves its place rendered without it.
    if (m_place.page == page && preparedFor(page, m_place)) {
        if (m_place.base.isNull()) {
            m_place.awaited = true;
            if (!m_placeWait) {
                m_placeWait = new QTimer(this);
                m_placeWait->setSingleShot(true);
                m_placeWait->setInterval(600);
                connect(m_placeWait, &QTimer::timeout, this, [this] {
                    if (!m_place.awaited) return;
                    const int waited = m_place.page;
                    m_place = {};
                    refreshSoon(waited);
                });
            }
            m_placeWait->start();
            scheduleRender(0);
            return true;
        }
        if (m_placeWait) m_placeWait->stop();
        if (layIn(page, std::exchange(m_place, {}))) return true;
    } else if (m_place.page == page) {
        m_place = {};
    }
    if (m_lift.page != page) return false;
    const LiftBase lift = std::exchange(m_lift, {});
    if (!preparedFor(page, lift) || lift.base.isNull() || !layIn(page, lift)) return false;
    m_liftedKin = { page, m_pageVersions.value(page), lift.kin };
    return true;
}

bool PageLayoutEngine::layIn(int page, const LiftBase &prepared)
{
    // The worker makes the page exact once it rests.
    QLabel *lbl = m_pageLabels.value(page, nullptr);
    const auto it = m_rendered.find(page);
    if (!lbl || it == m_rendered.end() || it->zoom != m_zoom) return false;
    const bool isTiled = tiled(page);
    if (isTiled && !m_tiles.current(page, m_zoom, it->version)) return false;
    if (!isTiled && (it->pixmap.size() != fullPixels(page)
                     || !qFuzzyCompare(it->pixmap.devicePixelRatio(), m_canvas->devicePixelRatioF())))
        return false;
    const QRect changed = changedAt(page, deviceScale()).united(prepared.pixels);
    const int next = bumpVersion(page);
    QPixmap shown = it->pixmap;
    if (isTiled) {
        m_tiles.patch(page, prepared.pixels, prepared.base, next);
        // The base under the tiles takes the same picture scaled down: a render of it here
        // would wait for the worker, which may be busy with a whole page.
        const qreal ratio = baseScale(page) / deviceScale();
        const QRectF under(QPointF(prepared.pixels.topLeft()) * ratio, QSizeF(prepared.pixels.size()) * ratio);
        const QRect inside(QPoint(qCeil(under.left()), qCeil(under.top())),
                           QPoint(qFloor(under.right()) - 1, qFloor(under.bottom()) - 1));
        if (!inside.isEmpty()) {
            const qreal dpr = shown.devicePixelRatio();
            QPainter painter(&shown);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.setWorldTransform(QTransform::fromScale(1.0 / dpr, 1.0 / dpr));
            painter.drawImage(QRectF(inside), prepared.base,
                              QRectF(QPointF(inside.topLeft()) / ratio - QPointF(prepared.pixels.topLeft()),
                                     QSizeF(inside.size()) / ratio));
        }
        PageView::setPicture(lbl, shown);
    } else {
        patchPixmap(shown, prepared.pixels, prepared.base);
        PageView::setPicture(lbl, shown);
    }
    m_rendered.insert(page, { shown, m_zoom, next });
    noteChanged(page, next, changed, deviceScale());
    m_inexact.insert(page);
    m_settleTimer->start();
    Q_EMIT pageShown(page);
    return true;
}
