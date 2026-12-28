#include "ui/view/ImageAnnotationLayer.hpp"

#include "ui/view/ImageAnnotation.hpp"
#include "ui/widgets/ContextMenu.hpp"

#include "engine/document/PdfBackend.hpp"
#include "engine/edit/EditCodec.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/render/PdfRenderer.hpp"
#include "engine/import/ImageImport.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#ifdef OPENPDF_MOBILE
#include "FileAccess.hpp"
#else
#include <QFileDialog>
#endif
#include <QFrame>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QMimeData>
#include <QPointer>
#include <QRubberBand>
#include <QPixmap>
#include <QTransform>
#include <QWidget>

#include <algorithm>

namespace {

// QKeySequence names the key through this; Qt's own catalogue is not loaded.
[[maybe_unused]] const char *const DelKeyName = QT_TRANSLATE_NOOP("QShortcut", "Del");

// A moved image kept on the page, along each axis on which it lay within its page before.
QRect onPage(QRect rect, const QRect &page, const QRect &was, const QRect &wasPage)
{
    if (was.left() >= wasPage.left() && was.right() <= wasPage.right() && rect.width() <= page.width())
        rect.moveLeft(qBound(page.left(), rect.left(), page.right() + 1 - rect.width()));
    if (was.top() >= wasPage.top() && was.bottom() <= wasPage.bottom() && rect.height() <= page.height())
        rect.moveTop(qBound(page.top(), rect.top(), page.bottom() + 1 - rect.height()));
    return rect;
}

}

bool ImageAnnotationLayer::samePlace(const QRectF &a, const QRectF &b)
{
    // Copies of a picture stacked in one place, as for a blend, are one picture.
    return qAbs(a.left() - b.left()) < 0.05 && qAbs(a.top() - b.top()) < 0.05
        && qAbs(a.right() - b.right()) < 0.05 && qAbs(a.bottom() - b.bottom()) < 0.05;
}

ImageAnnotationLayer::ImageAnnotationLayer(PageCanvas *canvas, QObject *parent)
    : QObject(parent)
    , m_canvas(canvas)
{
    connect(qApp, &QApplication::focusChanged, this, &ImageAnnotationLayer::updateLayers,
            Qt::QueuedConnection);
}

void ImageAnnotationLayer::setSource(PdfRenderer *renderer, EditSession *session)
{
    m_renderer = renderer;
    m_session  = session;
    clearDetectedHighlights();
}

void ImageAnnotationLayer::setToolActive(bool active)
{
    m_toolActive = active;
    if (!active) clearDetectedHighlights();
    for (const Entry &e : m_placed)
        if (e.widget)
            static_cast<ImageAnnotation *>(e.widget)->setEditActive(active);
    updateLayers();
}

QList<ImageAnnotationLayer::Placed> ImageAnnotationLayer::placedImages() const
{
    QList<Placed> out;
    out.reserve(m_placed.size());
    for (const Entry &e : m_placed)
        if (e.key.isEmpty()) out.append({ e.page, e.pdfBounds, e.image });
    return out;
}

void ImageAnnotationLayer::place(const QImage &img, const QPoint &canvasPos)
{
    if (img.isNull() || m_canvas->pageLabelCount() == 0) return;

    auto [pageIdx, lbl] = m_canvas->pageAtCanvasPos(canvasPos);
    if (pageIdx < 0 || !lbl) {

        pageIdx = 0;
        lbl = m_canvas->pageLabel(0);
        if (!lbl) return;
    }

    const qreal scale = m_canvas->screenScale();

    const QPoint localPx = canvasPos - lbl->pos();
    const qreal ptX = localPx.x() / scale;
    const qreal ptY = localPx.y() / scale;

    qreal ptW = img.width()  / scale;
    qreal ptH = img.height() / scale;
    if (m_renderer && m_canvas->pageCount() > 0) {
        const QSizeF pagePts = m_renderer->pageDisplaySize(pageIdx, 100);
        const qreal  maxW    = pagePts.width() - ptX;
        if (ptW > maxW) { ptH *= maxW / ptW; ptW = maxW; }
    }
    const QRectF pdfBounds(ptX, ptY, ptW, ptH);

    addEntry(pageIdx, pdfBounds, img);

    if (m_session) m_session->addImageEdit(pageIdx, pdfBounds, img);
    Q_EMIT pageNeedsRerender(pageIdx);
    Q_EMIT imageAdded(pageIdx);
}

void ImageAnnotationLayer::addEntry(int page, const QRectF &pdfBounds,
                                    const QImage &img, const QRect &canvasRect,
                                    const QList<int> &key)
{
    const QLabel *lbl = page >= 0 && page < m_canvas->pageLabelCount()
                            ? m_canvas->pageLabel(page) : nullptr;
    if (!lbl) return;

    const qreal scale = m_canvas->screenScale();
    const QRect geo = canvasRect.isNull()
        ? QRect(lbl->pos().x() + qRound(pdfBounds.left() * scale),
                lbl->pos().y() + qRound(pdfBounds.top()  * scale),
                qRound(pdfBounds.width()  * scale),
                qRound(pdfBounds.height() * scale))
        : canvasRect;

    auto *ann = new ImageAnnotation(QString(), m_canvas->canvasWidget());
    ann->setOriginalPixmap(QPixmap::fromImage(img));
    ann->setEditActive(m_toolActive);
    ann->setDragArea(pagesRect());
    ann->setGeometry(geo);
    ann->show();

    m_placed.append({ page, pdfBounds, img, ann, key, pdfBounds });
    connectAnnotation(ann);
}

void ImageAnnotationLayer::dropEntries(const std::function<bool(const Entry &)> &which)
{
    // Out of the list before they go: each widget that goes tells what is under the pointer now.
    QList<QWidget *> gone;
    m_placed.removeIf([&](const Entry &e) {
        if (!which(e)) return false;
        gone.append(e.widget);
        return true;
    });
    qDeleteAll(gone);
}

void ImageAnnotationLayer::restoreImages(const QList<Placed> &images)
{
    QList<int> touched;
    for (const Entry &e : std::as_const(m_placed))
        if (e.key.isEmpty() && !touched.contains(e.page)) touched.append(e.page);

    dropEntries([](const Entry &e) { return e.key.isEmpty(); });

    if (m_session) m_session->clearImageEdits();

    for (const Placed &p : images) {
        addEntry(p.page, p.pdfBounds, p.image);
        if (!touched.contains(p.page)) touched.append(p.page);
        if (m_session) m_session->addImageEdit(p.page, p.pdfBounds, p.image);
    }

    for (int page : std::as_const(touched))
        Q_EMIT pageNeedsRerender(page);
}

void ImageAnnotationLayer::placeInRect(const QImage &img, const QRect &canvasRect)
{
    if (img.isNull() || m_canvas->pageLabelCount() == 0) return;

    auto [pageIdx, lbl] = m_canvas->pageAtCanvasPos(canvasRect.topLeft());
    if (pageIdx < 0 || !lbl) {
        pageIdx = 0;
        lbl = m_canvas->pageLabel(0);
        if (!lbl) return;
    }

    const qreal  scale   = m_canvas->screenScale();
    const QPoint localTL = canvasRect.topLeft() - lbl->pos();
    const QRectF pdfBounds(localTL.x() / scale, localTL.y() / scale,
                           canvasRect.width() / scale, canvasRect.height() / scale);

    addEntry(pageIdx, pdfBounds, img, canvasRect);

    if (m_session) m_session->addImageEdit(pageIdx, pdfBounds, img);
    Q_EMIT pageNeedsRerender(pageIdx);
    Q_EMIT imageAdded(pageIdx);
}

void ImageAnnotationLayer::connectAnnotation(ImageAnnotation *ann)
{
    connect(ann, &ImageAnnotation::deleteRequested, this, [this, ann]() {
        for (int i = 0; i < m_placed.size(); ++i) {
            if (m_placed[i].widget != ann) continue;
            if (!m_placed[i].key.isEmpty())
                changeOriginal(m_placed[i], [](EditSession::ImageChange &c) { c.removed = true; });
            else if (m_session)
                m_session->removeImageEdit(m_placed[i].page, m_placed[i].pdfBounds);
            Q_EMIT pageNeedsRerender(m_placed[i].page);
            Q_EMIT imageRemoved(m_placed[i].page);
            m_placed.removeAt(i);
            break;
        }
        ann->deleteLater();
    });

    connect(ann, &ImageAnnotation::taken, this, [this, ann]() { take(ann); });
    connect(ann, &ImageAnnotation::pointedAt, this, [this, ann]() {
        if (const Entry *e = entryFor(ann)) prepareTake(*e);
    });
    connect(ann, &ImageAnnotation::lookWanted, this, [this, ann]() { preparePlace(ann); });
    connect(ann, &ImageAnnotation::geometryChanged, this, [this, ann](const QRect &at) {
        dropped(ann, at);
    });

    ann->setPluck([this](const QPoint &at) { return pluck(m_canvas->canvasWidget()->mapFromGlobal(at)); });

    connect(ann, &ImageAnnotation::copyRequested, this, [this, ann]() {
        copyImage(ann);
    });
    connect(ann, &ImageAnnotation::cutRequested, this, [this, ann]() {
        copyImage(ann);
        ann->deleteRequested();
    });

    connect(ann, &ImageAnnotation::pasteRequested, this, [this, ann]() {
        pasteImage(ann, {});
    });

    connect(ann, &ImageAnnotation::contextMenuRequested, this,
            [this, ann](const QPoint &globalPos) {
        showContextMenu(ann, globalPos);
    });
}

void ImageAnnotationLayer::pageShown(int page)
{
    for (const Entry &e : std::as_const(m_placed)) {
        if (e.page != page || !e.widget) continue;
        auto *ann = static_cast<ImageAnnotation *>(e.widget);
        ann->settle();
        if (ann->isPointedAt()) prepareTake(e);
    }
    // A page shown anew leaves the place prepared on it behind.
    if (ImageAnnotation *ann = m_resting.ann; ann && m_resting.page == page && ann->geometry() == m_resting.geo)
        preparePlace(ann);
}

void ImageAnnotationLayer::take(ImageAnnotation *ann)
{
    // While it is moved or resized the page leaves it out, or it would show twice.
    Entry *e = entryFor(ann);
    if (!e || !m_session || e->taken) return;
    e->taken = true;
    e->changesBefore = m_session->imageChanges();
    setAside(*m_session, *e);
    Q_EMIT pageNeedsRerender(e->page);
    updateLayers();
}

void ImageAnnotationLayer::prepareTake(const Entry &e)
{
    // The page without the picture is rendered while the pointer rests on it.
    if (!m_session || e.taken) return;
    auto without = std::make_shared<EditSession>(*m_session);
    setAside(*without, e);
    Q_EMIT takeAhead(e.page, e.pdfBounds, std::move(without));
}

void ImageAnnotationLayer::setAside(EditSession &session, const Entry &e) const
{
    // A picture of the document is moved off its page rather than taken out, so the page the
    // worker keeps loaded for it only has to move it to where it is held.
    if (e.key.isEmpty()) {
        leaveOut(session, e);
        return;
    }
    const QRectF off = e.pdfBounds.translated(-e.pdfBounds.right() - 100.0, 0.0);
    changeOriginal(session, e, [off](EditSession::ImageChange &c) { c.to = off; });
}

void ImageAnnotationLayer::leaveOut(EditSession &session, const Entry &e) const
{
    if (!e.key.isEmpty())
        changeOriginal(session, e, [](EditSession::ImageChange &c) { c.removed = true; });
    else
        session.removeImageEdit(e.page, e.pdfBounds);
}

std::optional<ImageAnnotationLayer::Place> ImageAnnotationLayer::placeFor(const Entry &e, const QRect &at) const
{
    const QLabel *home = m_canvas->pageLabel(e.page);
    if (!home) return std::nullopt;
    const QRect oldGeo  = canvasRect(e.page, e.pdfBounds);
    const bool  resized = at.size() != oldGeo.size();
    // A resized image stays with its page, a moved one lands on the page its middle is over.
    const int     page  = resized ? e.page : pageNearest(at.center());
    const QLabel *label = page >= 0 ? m_canvas->pageLabel(page) : nullptr;
    if (!label) return std::nullopt;
    const QRect  geo   = resized ? at : onPage(at, label->geometry(), oldGeo, home->geometry());
    const qreal  sc    = m_canvas->screenScale();
    const QPoint local = geo.topLeft() - label->pos();
    // A move keeps the size the pixels only round.
    const QRectF to = resized
        ? QRectF(local.x() / sc, local.y() / sc, geo.width() / sc, geo.height() / sc)
        : QRectF(QPointF(local.x() / sc, local.y() / sc), e.pdfBounds.size());
    return Place { page, geo, to, resized };
}

void ImageAnnotationLayer::putBack(EditSession &session, const Entry &e) const
{
    if (!e.key.isEmpty()) session.replaceImageChanges(e.changesBefore);
    else                  session.addImageEdit(e.page, e.pdfBounds, e.image);
}

void ImageAnnotationLayer::moveIn(EditSession &session, const Entry &e, const Place &place) const
{
    if (place.page != e.page) {
        // On another page an image of the document is a new one there, and gone here.
        leaveOut(session, e);
        session.addImageEdit(place.page, place.to, e.image);
    } else if (!e.key.isEmpty()) {
        changeOriginal(session, e, [to = place.to](EditSession::ImageChange &c) { c.to = to; });
    } else {
        session.removeImageEdit(e.page, e.pdfBounds);
        session.addImageEdit(place.page, place.to, e.image);
    }
}

void ImageAnnotationLayer::preparePlace(ImageAnnotation *ann)
{
    // Wherever the picture is held, the page is rendered with it there.
    showHome(ann);
    const Entry *e = entryFor(ann);
    if (!e || !e->taken || !m_session) return;
    const std::optional<Place> place = placeFor(*e, ann->geometry());
    if (!place) return;
    auto placed = std::make_shared<EditSession>(*m_session);
    putBack(*placed, *e);
    moveIn(*placed, *e, *place);
    m_resting = { ann, place->page, place->geo };
    Q_EMIT placeAhead(place->page, place->to, std::move(placed));
}

void ImageAnnotationLayer::placeRendered(int page, const QRectF &pdfBox, const QRect &pixels, const QImage &image)
{
    // The picture in the hand shows what the page will once it is dropped.
    ImageAnnotation *ann = m_resting.ann;
    const QLabel *label = m_canvas->pageLabel(page);
    const Entry *e = ann ? entryFor(ann) : nullptr;
    if (!e || !e->taken || !label || m_resting.page != page) return;
    const qreal dpr = ann->devicePixelRatioF();
    const QRect geo = canvasRect(page, pdfBox);
    const QRect shown = QRectF(QPointF(geo.topLeft() - label->pos()) * dpr,
                               QSizeF(geo.size()) * dpr).toRect().translated(-pixels.topLeft());
    if (!image.rect().contains(shown)) return;
    QPixmap look = QPixmap::fromImage(image.copy(shown));
    look.setDevicePixelRatio(dpr);
    ann->showLook(look);
}

void ImageAnnotationLayer::dropped(ImageAnnotation *ann, const QRect &at)
{
    Entry *placed = entryFor(ann);
    m_resting = {};
    if (m_home) m_home->hide();
    // Taken out for the move, it is back on its page before the move is made.
    const bool taken = placed && placed->taken;
    if (taken) {
        placed->taken = false;
        if (m_session) putBack(*m_session, *placed);
    }
    // A picture in the hand goes in where it lands, the page rendered only there.
    const auto showAt = [&](int page, const QRectF &box) {
        if (taken && m_session) Q_EMIT placeAhead(page, box, std::make_shared<EditSession>(*m_session));
        Q_EMIT pageNeedsRerender(page);
    };
    const auto unchanged = [&] {
        if (taken) showAt(placed->page, placed->pdfBounds);
        else       ann->settle();
    };
    if (!placed || !m_canvas->pageLabel(placed->page)) { ann->settle(); return; }
    std::optional<Place> place = placeFor(*placed, at);
    if (!place) { unchanged(); return; }
    // Dropped on the place of its stack, a copy goes back into it.
    scanPage(placed->page);
    const std::optional<Home> home = place->resized || place->page != placed->page
        ? std::nullopt : homeFor(*placed, place->geo, false);
    if (home) { place->geo = home->geo; place->to = home->to; }
    if (place->geo != at) ann->setGeometry(place->geo);
    // A click is no change, but a copy lying on its stack is in it.
    const int from = placed->page;
    if (place->page == from && place->geo == canvasRect(from, placed->pdfBounds)) {
        if (!home) { unchanged(); return; }
        const QList<EditSession::ImageChange> before = m_session ? m_session->imageChanges() : QList<EditSession::ImageChange>();
        const QRectF box = placed->pdfBounds;
        rejoin(ann, *home);
        if (taken) showAt(from, box);
        if (m_session && m_session->imageChanges() != before) Q_EMIT imageChanged(from, tr("Copy put back"));
        updateLayers();
        return;
    }

    if (m_session) moveIn(*m_session, *placed, *place);
    placed->pdfBounds = place->to;
    if (place->page != from) {
        placed->key.clear();
        placed->copies.clear();
        placed->page = place->page;
        Q_EMIT pageNeedsRerender(from);
    }
    if (home) rejoin(ann, *home);
    showAt(place->page, place->to);
    Q_EMIT imageChanged(place->page, home ? tr("Copy put back") : place->resized ? tr("Image resized") : tr("Image moved"),
                        place->page != from ? from : -1);
    updateLayers();
}

void ImageAnnotationLayer::showContextMenu(ImageAnnotation *ann, const QPoint &globalPos)
{

    const auto dvTr = [](const char *s) {
        return QCoreApplication::translate("DocumentView", s);
    };
    const QPoint canvasPos = m_canvas->canvasWidget()->mapFromGlobal(globalPos);
    int          region    = ann ? -1 : detectedAt(canvasPos);
    const bool   onPage    = ann || m_canvas->pageAtCanvasPos(canvasPos).first >= 0;
    const QMimeData *clip  = QGuiApplication::clipboard()->mimeData();

    ContextMenu menu(m_canvas->canvasWidget());
    QAction *copy  = menu.addAction("copy",
                                    dvTr(QT_TRANSLATE_NOOP("DocumentView", "Copy")));
    copy->setShortcut(QKeySequence::Copy);
    copy->setEnabled(ann || region >= 0);
    QAction *paste = menu.addAction("clipboard-paste",
                                    dvTr(QT_TRANSLATE_NOOP("DocumentView", "Paste")));
    paste->setShortcut(QKeySequence::Paste);
    paste->setEnabled(onPage && clip && clip->hasImage());
    menu.addSeparator();
    QAction *replace = menu.addAction("image", tr("Replace image"));
    menu.addSeparator();
    QAction *left  = menu.addAction("rotate-ccw", tr("Rotate 90° left"));
    QAction *right = menu.addAction("rotate-cw",  tr("Rotate 90° right"));
    menu.addSeparator();
    QAction *del   = menu.addDangerAction("trash-2",
                                          dvTr(QT_TRANSLATE_NOOP("DocumentView", "Delete")));
    del->setShortcut(QKeySequence(Qt::Key_Delete));
    for (QAction *a : { replace, left, right, del })
        a->setEnabled(ann || region >= 0);

    QAction *triggered = menu.exec(globalPos);
    if (!triggered) return;

    // An image of the page itself is taken out of it before it changes.
    if (region >= 0 && (triggered == copy || triggered == del)) {
        if (triggered == copy) QGuiApplication::clipboard()->setImage(detectedImage(region));
        else                   removeDetected(region);
        return;
    }
    if (region >= 0 && (triggered == replace || triggered == left || triggered == right))
        ann = liftDetected(region);
    if (!ann && triggered != paste) return;

    if (triggered == copy)
        copyImage(ann);
    else if (triggered == paste)
        pasteImage(ann, canvasPos);
    else if (triggered == del)
        ann->deleteRequested();
    else if (triggered == replace)
        replaceImage(ann);
    else if (triggered == left || triggered == right)
        rotateImage(ann, triggered == left ? -90 : 90);
}

void ImageAnnotationLayer::changeOriginal(const Entry &e,
                                          const std::function<void(EditSession::ImageChange &)> &edit)
{
    if (m_session) changeOriginal(*m_session, e, edit);
}

void ImageAnnotationLayer::changeOriginal(EditSession &session, const Entry &e,
                                          const std::function<void(EditSession::ImageChange &)> &edit)
{
    QList<EditSession::ImageChange> changes = session.imageChanges();
    for (const QList<int> &key : QList<QList<int>>{ e.key } + e.copies) {
        auto it = std::find_if(changes.begin(), changes.end(), [&](const EditSession::ImageChange &c) {
            return c.page == e.page && c.key == key;
        });
        if (it == changes.end()) {
            changes.append({ e.page, key, e.from, e.from });
            it = changes.end() - 1;
        }
        edit(*it);
    }
    session.replaceImageChanges(std::move(changes));
}

ImageAnnotationLayer::Entry *ImageAnnotationLayer::entryFor(const ImageAnnotation *ann)
{
    for (Entry &e : m_placed)
        if (e.widget == ann) return &e;
    return nullptr;
}

void ImageAnnotationLayer::copyImage(const ImageAnnotation *ann)
{
    if (const Entry *e = entryFor(ann))
        QGuiApplication::clipboard()->setImage(e->image);
}

void ImageAnnotationLayer::pasteImage(const ImageAnnotation *ann, const QPoint &canvasPos)
{
    const QImage img = QGuiApplication::clipboard()->image();
    if (img.isNull()) return;
    if (!ann) { place(img, canvasPos); return; }
    QSize size = img.size();
    size.scale(ann->size(), Qt::KeepAspectRatio);
    placeInRect(img, QRect(ann->pos() + QPoint(20, 20), size));
}

void ImageAnnotationLayer::rotateImage(ImageAnnotation *ann, int degrees)
{
    Entry *e = entryFor(ann);
    const QLabel *lbl = e && e->page < m_canvas->pageLabelCount()
                            ? m_canvas->pageLabel(e->page) : nullptr;
    if (!lbl) return;

    // The box turns about its centre and keeps its size; one that lay on the page stays on it where it fits.
    const QSizeF page = QSizeF(lbl->size()) / m_canvas->screenScale();
    const bool   kept = QRectF(QPointF(), page).adjusted(-0.5, -0.5, 0.5, 0.5).contains(e->pdfBounds);
    QRectF bounds(QPointF(), e->pdfBounds.size().transposed());
    bounds.moveCenter(e->pdfBounds.center());
    if (kept && bounds.width() <= page.width())
        bounds.moveLeft(qBound(0.0, bounds.left(), page.width()  - bounds.width()));
    if (kept && bounds.height() <= page.height())
        bounds.moveTop (qBound(0.0, bounds.top(),  page.height() - bounds.height()));

    changeEntry(*e, bounds, e->image.transformed(QTransform().rotate(degrees)),
                [degrees](EditSession::ImageChange &c) {
        if (c.replacement.isNull()) c.quarterTurns = (c.quarterTurns + degrees / 90 + 4) % 4;
        else c.replacement = c.replacement.transformed(QTransform().rotate(degrees));
    });
    Q_EMIT imageChanged(e->page, tr("Image rotated"));
}

void ImageAnnotationLayer::replaceImage(ImageAnnotation *ann)
{
    const QPointer<ImageAnnotation> guard(ann);
#ifdef OPENPDF_MOBILE
    const QString path = FileAccess::openFile(m_canvas->canvasWidget(),
#else
    const QString path = QFileDialog::getOpenFileName(m_canvas->canvasWidget(),
#endif
        tr("Replace image"), {},
        ImageImport::nameFilter() + QStringLiteral(";;") + tr("All files (*)"));
    if (path.isEmpty() || !guard) return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage img = reader.read();
    Entry *e = entryFor(ann);
    if (img.isNull() || !e) return;

    // The new image fills the old box as far as its proportions allow.
    QSizeF size(img.size());
    size.scale(e->pdfBounds.size(), Qt::KeepAspectRatio);
    QRectF bounds(QPointF(), size);
    bounds.moveCenter(e->pdfBounds.center());

    changeEntry(*e, bounds, img, [img](EditSession::ImageChange &c) {
        c.replacement  = img;
        c.quarterTurns = 0;
    });
    Q_EMIT imageChanged(e->page, tr("Image replaced"));
}

void ImageAnnotationLayer::changeEntry(Entry &e, const QRectF &pdfBounds, const QImage &img,
                                       const std::function<void(EditSession::ImageChange &)> &original)
{
    if (!e.key.isEmpty()) {
        changeOriginal(e, [&](EditSession::ImageChange &c) { original(c); c.to = pdfBounds; });
    } else if (m_session) {
        m_session->removeImageEdit(e.page, e.pdfBounds);
        m_session->addImageEdit(e.page, pdfBounds, img);
    }
    e.pdfBounds = pdfBounds;
    e.image     = img;

    auto *ann = static_cast<ImageAnnotation *>(e.widget);
    ann->setOriginalPixmap(QPixmap::fromImage(img));
    if (const QLabel *lbl = m_canvas->pageLabel(e.page)) {
        const qreal scale = m_canvas->screenScale();
        ann->setGeometry(lbl->pos().x() + qRound(pdfBounds.left()   * scale),
                         lbl->pos().y() + qRound(pdfBounds.top()    * scale),
                         qRound(pdfBounds.width()  * scale),
                         qRound(pdfBounds.height() * scale));
    }
    Q_EMIT pageNeedsRerender(e.page);
}

#ifdef OPENPDF_MOBILE
// At most half the page wide and high, whole on the page and selected to be resized.
void ImageAnnotationLayer::placeAround(const QImage &img, const QPoint &canvasPos)
{
    const QSize most = m_dragPageRect.size() / 2;
    QRect rect(QPoint(), img.size());
    if (rect.width() > most.width() || rect.height() > most.height())
        rect.setSize(img.size().scaled(most, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    rect.moveCenter(canvasPos);
    rect.moveLeft(qBound(m_dragPageRect.left(), rect.left(), m_dragPageRect.right() + 1 - rect.width()));
    rect.moveTop(qBound(m_dragPageRect.top(), rect.top(), m_dragPageRect.bottom() + 1 - rect.height()));
    const qsizetype before = m_placed.size();
    placeInRect(img, rect);
    if (m_placed.size() > before) m_placed.last().widget->setFocus(Qt::OtherFocusReason);
}
#endif

bool ImageAnnotationLayer::handlePress(const QPoint &canvasPos)
{
    if (pluck(canvasPos)) return true;
    auto [pageIdx, lbl] = m_canvas->pageAtCanvasPos(canvasPos);
    if (pageIdx < 0 || !lbl) return false;
    m_dragPageRect = lbl->geometry();
    m_dragStart = QPoint(
        qBound(m_dragPageRect.left(), canvasPos.x(), m_dragPageRect.right()),
        qBound(m_dragPageRect.top(),  canvasPos.y(), m_dragPageRect.bottom()));
    m_tracking = true;
    m_dragging = false;
    updateLayers();
    return true;
}

bool ImageAnnotationLayer::handleMove(const QPoint &canvasPos, const QPoint &scroll)
{
    if (!m_tracking) return false;
    QPoint pos = canvasPos;
    if (!m_dragPageRect.isEmpty()) {
        pos.setX(qBound(m_dragPageRect.left(), pos.x(), m_dragPageRect.right()));
        pos.setY(qBound(m_dragPageRect.top(),  pos.y(), m_dragPageRect.bottom()));
    }
    if (!m_dragging && (pos - m_dragStart).manhattanLength() > 6)
        m_dragging = true;
    if (m_dragging) {
        m_band->setGeometry(QRect(m_dragStart - scroll, pos - scroll).normalized());
        m_band->show();
    }
    return true;
}

bool ImageAnnotationLayer::handleRelease(const QPoint &scroll)
{
    if (!m_tracking) return false;
    m_tracking = false;
#ifdef OPENPDF_MOBILE
    const bool tapped = !m_dragging && m_tapInserts;
    if (!m_dragging && !tapped) return true;
#else
    if (!m_dragging) return true;
#endif
    m_dragging = false;

    const QRect band = m_band->geometry();
    m_band->hide();
#ifdef OPENPDF_MOBILE
    if (!tapped)
#endif
    if (band.width() <= 20 || band.height() <= 20) return true;
#ifdef OPENPDF_MOBILE
    const QString path = FileAccess::openFile(m_canvas->canvasWidget(),
#else
    const QString path = QFileDialog::getOpenFileName(m_canvas->canvasWidget(),
#endif
        tr("Insert image"), {},
        ImageImport::nameFilter() + QStringLiteral(";;") + tr("All files (*)"));
    if (path.isEmpty()) return true;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage img = reader.read();
#ifdef OPENPDF_MOBILE
    if (tapped) {
        if (!img.isNull()) placeAround(img, m_dragStart);
        return true;
    }
#endif
    if (!img.isNull()) placeInRect(img, band.translated(scroll));
    return true;
}

void ImageAnnotationLayer::relayout()
{
    if (m_hovered >= 0)
        m_hoverFrame->setGeometry(canvasRect(m_detected[m_hovered].page,
                                             m_detected[m_hovered].pdfRect));
    if (m_placed.isEmpty()) {
        updateLayers();
        return;
    }
    const qreal scale = m_canvas->screenScale();
    const QRect pages = pagesRect();
    for (const Entry &e : m_placed) {
        if (!e.widget || e.page >= m_canvas->pageLabelCount()) continue;
        const QLabel *lbl = m_canvas->pageLabel(e.page);
        if (!lbl) continue;
        static_cast<ImageAnnotation *>(e.widget)->setDragArea(pages);
        // A picture in the hand stays where the pointer has it.
        if (e.taken) continue;
        const int x = lbl->pos().x() + qRound(e.pdfBounds.left() * scale);
        const int y = lbl->pos().y() + qRound(e.pdfBounds.top()  * scale);
        const int w = qRound(e.pdfBounds.width()  * scale);
        const int h = qRound(e.pdfBounds.height() * scale);
        e.widget->setGeometry(x, y, w, h);
    }
    updateLayers();
}

void ImageAnnotationLayer::clear()
{
    dropEntries([](const Entry &) { return true; });
    clearDetectedHighlights();
    if (m_home) m_home->hide();
    updateLayers();
}

void ImageAnnotationLayer::clearDetectedHighlights()
{
    m_detected.clear();
    m_scanned.clear();
    m_hovered = -1;
    if (m_hoverFrame) m_hoverFrame->hide();
}

void ImageAnnotationLayer::clearPointerMarks()
{
    clearDetectedHighlights();
    for (const Entry &e : std::as_const(m_placed))
        if (e.widget) static_cast<ImageAnnotation *>(e.widget)->unmark();
    pointAt(QPoint(-1, -1));
}

QRect ImageAnnotationLayer::canvasRect(int page, const QRectF &pdfRect) const
{
    const QLabel *lbl = page < m_canvas->pageLabelCount() ? m_canvas->pageLabel(page) : nullptr;
    if (!lbl) return {};
    const qreal scale = m_canvas->screenScale();
    return QRect(lbl->pos().x() + qRound(pdfRect.left() * scale),
                 lbl->pos().y() + qRound(pdfRect.top()  * scale),
                 qRound(pdfRect.width()  * scale),
                 qRound(pdfRect.height() * scale));
}

QRect ImageAnnotationLayer::pagesRect() const
{
    QRect all;
    for (int i = 0; i < m_canvas->pageLabelCount(); ++i)
        if (const QLabel *label = m_canvas->pageLabel(i); label && !label->isHidden()) all |= label->geometry();
    return all;
}

int ImageAnnotationLayer::pageNearest(const QPoint &canvasPos) const
{
    int best = -1;
    int bestAway = 0;
    for (int i = 0; i < m_canvas->pageLabelCount(); ++i) {
        const QLabel *label = m_canvas->pageLabel(i);
        if (!label || label->isHidden()) continue;
        const QRect r = label->geometry();
        const int away = qMax(0, qMax(r.left() - canvasPos.x(), canvasPos.x() - r.right()))
                       + qMax(0, qMax(r.top()  - canvasPos.y(), canvasPos.y() - r.bottom()));
        if (best < 0 || away < bestAway) { best = i; bestAway = away; }
    }
    return best;
}

void ImageAnnotationLayer::scanPage(int page)
{
    if (page < 0 || m_scanned.contains(page) || !m_renderer || !m_renderer->backend()) return;
    m_scanned.insert(page);

    // A picture filling the page is its background, not an image on it.
    const QSizeF size = m_renderer->backend()->pageSizePts(page);
    const qreal  pageArea = size.width() * size.height();
    for (const PdfBackend::PageImage &image : m_renderer->backend()->pageImages(page)) {
        if (pageArea > 0 && image.bounds.width() * image.bounds.height() > 0.9 * pageArea)
            continue;
        const bool changed = m_session && std::any_of(
            m_session->imageChanges().cbegin(), m_session->imageChanges().cend(),
            [&](const EditSession::ImageChange &c) { return c.page == page && c.key == image.key; });
        const bool lifted = std::any_of(m_placed.cbegin(), m_placed.cend(), [&](const Entry &e) {
            return e.page == page && (e.key == image.key || e.copies.contains(image.key));
        });
        if (changed || lifted) continue;
        const auto same = std::find_if(m_detected.begin(), m_detected.end(), [&](const Detected &d) {
            return d.page == page && samePlace(d.pdfRect, image.bounds);
        });
        if (same != m_detected.end()) same->copies.append(image.key);
        else m_detected.append({ page, image.bounds, image.key });
    }
}

void ImageAnnotationLayer::scanVisiblePage(int firstVisiblePage)
{
    clearDetectedHighlights();
    scanPage(firstVisiblePage);
}

int ImageAnnotationLayer::detectedAt(const QPoint &canvasPos)
{
    scanPage(m_canvas->pageAtCanvasPos(canvasPos).first);
    // Of nested images the innermost.
    int    best = -1;
    qreal  bestArea = 0;
    for (int i = 0; i < m_detected.size(); ++i) {
        if (!canvasRect(m_detected[i].page, m_detected[i].pdfRect).contains(canvasPos)) continue;
        const qreal area = m_detected[i].pdfRect.width() * m_detected[i].pdfRect.height();
        if (best < 0 || area < bestArea) { best = i; bestArea = area; }
    }
    return best;
}

QImage ImageAnnotationLayer::detectedImage(int index) const
{
    if (index < 0 || index >= m_detected.size() || !m_renderer) return {};
    const Detected &d = m_detected[index];
    if (m_renderer->backend()) {
        const QImage own = m_renderer->backend()->pageImage(d.page, d.key);
        if (!own.isNull()) return own;
    }
    const qreal  scale = qMax(m_canvas->screenScale(), 2.0);
    const QImage page  = m_renderer->renderPage(d.page, scale);
    const QRectF px(d.pdfRect.topLeft() * scale, d.pdfRect.size() * scale);
    return page.isNull() ? QImage() : page.copy(px.toAlignedRect());
}

bool ImageAnnotationLayer::hoverAt(const QPoint &canvasPos)
{
    // A picture taken out lies on top; what is under it is not pointed at.
    const bool onTaken = std::any_of(m_placed.cbegin(), m_placed.cend(), [&](const Entry &e) {
        return e.widget && e.widget->isVisible() && e.widget->geometry().contains(canvasPos);
    });
    const int hit = m_tracking || onTaken ? -1 : detectedAt(canvasPos);
    if (hit == m_hovered) return hit >= 0;
    m_hovered = hit;
    if (hit < 0) { if (m_hoverFrame) m_hoverFrame->hide(); return false; }
    if (!m_hoverFrame) {
        m_hoverFrame = new QFrame(m_canvas->canvasWidget());
        m_hoverFrame->setObjectName(QStringLiteral("ImageRegionOverlay"));
        m_hoverFrame->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    m_hoverFrame->setGeometry(canvasRect(m_detected[hit].page, m_detected[hit].pdfRect));
    m_hoverFrame->raise();
    m_hoverFrame->show();
    return true;
}

ImageAnnotation *ImageAnnotationLayer::liftDetected(int index)
{
    const QImage image = detectedImage(index);
    if (image.isNull()) return nullptr;
    const Detected d = m_detected.takeAt(index);
    m_hovered = -1;
    if (m_hoverFrame) m_hoverFrame->hide();
    addEntry(d.page, d.pdfRect, image, QRect(), d.key);
    m_placed.last().copies = d.copies;
    return static_cast<ImageAnnotation *>(m_placed.last().widget);
}

void ImageAnnotationLayer::removeDetected(int index)
{
    if (ImageAnnotation *ann = liftDetected(index)) ann->deleteRequested();
}

bool ImageAnnotationLayer::takeDetectedRegionAt(const QPoint &canvasPos)
{
    const int hit = detectedAt(canvasPos);
    if (hit < 0) return false;
    if (ImageAnnotation *ann = liftDetected(hit)) ann->setFocus(Qt::MouseFocusReason);
    return true;
}

QByteArray ImageAnnotationLayer::changeState() const
{
    if (m_session) return EditCodec::encode(m_session->imageChanges());
    return {};
}

void ImageAnnotationLayer::restoreChanges(const QByteArray &data)
{
    if (!m_session) return;
    QList<EditSession::ImageChange> changes;
    if (!data.isEmpty() && !EditCodec::decode(data, &changes)) return;
    if (changes == m_session->imageChanges()) return;

    QList<int> touched;
    for (const auto *list : { &m_session->imageChanges(), &std::as_const(changes) })
        for (const EditSession::ImageChange &c : *list)
            if (!touched.contains(c.page)) touched.append(c.page);
    dropEntries([](const Entry &e) { return !e.key.isEmpty(); });
    m_session->replaceImageChanges(changes);
    for (const EditSession::ImageChange &c : std::as_const(changes)) {
        if (c.removed) continue;
        const auto group = std::find_if(m_placed.begin(), m_placed.end(), [&](const Entry &e) {
            return !e.key.isEmpty() && e.page == c.page && samePlace(e.from, c.from) && e.pdfBounds == c.to;
        });
        if (group != m_placed.end()) { group->copies.append(c.key); continue; }
        addEntry(c.page, c.to, imageOf(c.page, c.key), QRect(), c.key);
        m_placed.last().from = c.from;
    }
    clearDetectedHighlights();
    updateLayers();
    for (int page : std::as_const(touched)) Q_EMIT pageNeedsRerender(page);
}
