// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/ui/MediaLayer.hpp"

#include "rich-media/engine/ExternalPlayer.hpp"
#include "rich-media/engine/MediaDrop.hpp"
#include "rich-media/engine/MediaExtractor.hpp"
#include "rich-media/engine/MediaConvert.hpp"
#include "rich-media/engine/MediaScanner.hpp"
#include "rich-media/engine/PosterFrame.hpp"
#include "rich-media/engine/RichMediaWriter.hpp"
#include "rich-media/ui/MediaFrame.hpp"
#include "rich-media/ui/RichMediaPanel.hpp"

#include "app/AppSettings.hpp"
#include "app/PdfPwStore.hpp"
#include "engine/document/PdfBackend.hpp"
#include "ui/DocumentView.hpp"
#include "ui/protect/PermissionGate.hpp"
#include "ui/settings/AddOns.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/view/PageCanvas.hpp"
#include "ui/view/PageView.hpp"

#include "rich-media/ui/MediaPlayerFrame.hpp"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QPixmap>
#include <QDebug>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QStyleOptionMenuItem>
#include <QScopeGuard>
#include <QRubberBand>
#include <QWidget>
#include <QtMath>

#include <optional>

namespace {

const QLatin1String kToolId { "video" };

constexpr int kMinDrag = 12;

/// Media context menu that draws its destructive entry in the danger colour.
class MediaMenu : public QMenu
{
public:
    using QMenu::QMenu;
    QAction *danger { nullptr };

protected:
    void initStyleOption(QStyleOptionMenuItem *option, const QAction *action) const override
    {
        QMenu::initStyleOption(option, action);
        if (!action->isEnabled()) return;
        const QColor text = action == danger ? Theme::dangerColor()
                                             : option->palette.color(QPalette::ButtonText);
        for (const QPalette::ColorRole role : { QPalette::Text, QPalette::ButtonText,
                                                QPalette::WindowText, QPalette::HighlightedText })
            option->palette.setColor(role, text);
    }
};

}

RichMediaPanel *richMediaPanel();

MediaLayer::MediaLayer(PageCanvas *canvas, QObject *parent)
    : QObject(parent)
    , m_canvas(canvas)
{
    if (QWidget *widget = m_canvas ? m_canvas->canvasWidget() : nullptr) {

        widget->installEventFilter(this);
        m_band = new QRubberBand(QRubberBand::Rectangle, widget);
    }
}

MediaLayer::~MediaLayer()
{

    if (m_player) {
        m_player->stop();
        delete m_player.data();
    }
    closePlayer();
    if (!m_sharesCache) MediaExtractor::clearCache(m_documentPath);
    for (const QString &temp : std::as_const(m_tempFiles))
        QFile::remove(temp);
}

void MediaLayer::setDocument(const QString &path)
{
    closePlayer();
    clearSelection();
    clearFrames();
    m_session.clear();
    m_stateCache.clear();
    m_stateCached = true;

    if (!m_documentPath.isEmpty() && m_documentPath != path)
        MediaExtractor::clearCache(m_documentPath);

    m_documentPath = path;

    m_playbackTrusted = false;
    if (path.isEmpty()) {
        if (m_panel) m_panel->resetForInsert();
        return;
    }

    loadFrames();
}

void MediaLayer::loadFrames()
{
    const QList<MediaAsset> assets = MediaScanner::scan(m_documentPath);
    for (const MediaAsset &asset : assets) {
        Placed placed;
        placed.asset  = asset;
        placed.page   = asset.page;
        placed.bounds = asset.bounds;
        addFrame(std::move(placed));
    }
    if (!assets.isEmpty())
        qInfo() << "[rich-media] found" << assets.size() << "media in" << m_documentPath;

    for (const MediaAsset &removal : m_session.removals())
        for (Placed &placed : m_placed)
            if (!placed.removed && placed.asset.annotObject == removal.annotObject)
                markRemoved(placed, backgroundWithoutMedia(placed.asset));

    for (const MediaSpec &spec : m_session.inserts()) {
        Placed placed;
        placed.pending = true;
        placed.spec    = spec;
        placed.page    = spec.page;
        placed.bounds  = spec.bounds;
        addFrame(std::move(placed));
    }
}

QString MediaLayer::stateKey() const
{
    return kToolId;
}

QByteArray MediaLayer::state() const
{
    if (!m_stateCached) {
        m_stateCache  = m_session.isEmpty() ? QByteArray() : m_session.toBytes();
        m_stateCached = true;
    }
    return m_stateCache;
}

void MediaLayer::restoreState(const QByteArray &state)
{
    if (state == this->state() || m_documentPath.isEmpty()) return;

    closePlayer();
    clearSelection();
    clearFrames();
    m_session     = state.isEmpty() ? MediaSession() : MediaSession::fromBytes(state);
    m_stateCache  = state;
    m_stateCached = true;
    loadFrames();
}

void MediaLayer::noteChanged(const QString &title, int page)
{
    m_stateCached = false;
    reportChange(title, page);
}

void MediaLayer::markRemoved(Placed &placed, const QImage &cleanBackground)
{
    delete placed.backgroundPatch;
    placed.backgroundPatch = nullptr;
    placed.pending = false;
    placed.removed = true;
    placed.page = placed.asset.page;
    placed.bounds = placed.asset.bounds;
    placed.frame->setInteractive(false);
    placed.frame->setPoster(cleanBackground);
    placed.frame->setMode(MediaFrame::Mode::Removed);
    positionFrame(placed);
}

void MediaLayer::setActiveTool(const QString &toolId)
{
    const bool active = (toolId == kToolId);
    if (active == m_toolActive) return;
    m_toolActive = active;

    for (const Placed &placed : m_placed)
        if (placed.frame) placed.frame->setInteractive(active && !placed.removed);

    if (QWidget *canvasWidget = m_canvas ? m_canvas->canvasWidget() : nullptr) {
        if (active) canvasWidget->setCursor(Qt::CrossCursor);
        else        canvasWidget->unsetCursor();
    }

    if (active) {
        bindPanel();
    } else {
        clearSelection();
        unbindPanel();
    }
}

void MediaLayer::showMenuFor(MediaFrame *frame, const QPoint &globalPos)
{
    int index = -1;
    for (int i = 0; i < m_placed.size(); ++i)
        if (m_placed.at(i).frame == frame) { index = i; break; }
    if (index < 0) return;
    const Placed placed = m_placed.at(index);
    if (placed.removed) return;

    const auto icon = [](const char *name) {
        return Theme::makeIcon(QString::fromLatin1(name));
    };
    const bool playable = placed.pending || placed.asset.isEmbedded();

    MediaMenu menu(m_canvas ? m_canvas->canvasWidget() : nullptr);
    menu.setObjectName(QStringLiteral("ImageMenu"));
    QAction *play = menu.addAction(icon("play"), tr("Play"));
    play->setEnabled(playable);
    QAction *save = menu.addAction(icon("save"), tr("Save media as..."));
    save->setEnabled(playable);
    menu.addSeparator();
    QAction *replace = menu.addAction(icon("film"), tr("Replace media"));
    replace->setEnabled(m_toolActive);
    menu.addSeparator();
    QAction *remove = menu.addAction(
        Theme::makeIcon(QStringLiteral("trash-2"), Theme::dangerColor(), Theme::dangerColor()),
        QCoreApplication::translate("DocumentView", "Delete"));
    remove->setShortcut(QKeySequence(Qt::Key_Delete));
    menu.danger = remove;

    QAction *chosen = menu.exec(globalPos);
    if (chosen == play)          playPlaced(placed);
    else if (chosen == save)     saveMediaAs(placed);
    else if (chosen == replace)  replaceMedia(frame);
    else if (chosen == remove)   removeFrame(frame);
}

void MediaLayer::removeFrame(MediaFrame *frame)
{
    if (!PermissionGate::request(dynamic_cast<DocumentView *>(m_canvas),
                                 PermissionGate::Action::Annotate, dialogParent()))
        return;

    for (int i = 0; i < m_placed.size(); ++i) {
        Placed &placed = m_placed[i];
        if (placed.frame != frame || placed.removed) continue;

        if (placed.asset.annotObject > 0) {
            QImage cleanBackground;
            if (placed.backgroundPatch) {
                const QPixmap patch = placed.backgroundPatch->pixmap();
                if (!patch.isNull()) cleanBackground = patch.toImage();
            }
            if (cleanBackground.isNull())
                cleanBackground = backgroundWithoutMedia(placed.asset);

            if (placed.pending)
                m_session.dropInsert(placed.spec);
            m_session.addRemoval(placed.asset);

            if (m_selected == frame) {
                frame->setSelected(false);
                m_selected = nullptr;
                if (m_panel) m_panel->resetForInsert();
            }
            markRemoved(placed, cleanBackground);
            noteChanged(tr("Media removed"), placed.page);
            return;
        }

        if (placed.pending) {
            const int page = placed.page;
            m_session.dropInsert(placed.spec);
            if (m_selected == frame) clearSelection();
            frame->deleteLater();
            m_placed.removeAt(i);
            noteChanged(tr("Media removed"), page);
            return;
        }
    }
}

QImage MediaLayer::pageExcerpt(int page, const QRectF &pdfBounds) const
{
    if (!m_canvas) return {};
    const QLabel *label = m_canvas->pageLabel(page);
    if (!label) return {};
    const auto *view = dynamic_cast<const PageView *>(label);
    const QPixmap pixmap = view ? view->picture() : label->pixmap();
    if (pixmap.isNull()) return {};

    const qreal scale = m_canvas->screenScale() * pixmap.devicePixelRatio();
    const QRect inPixels(qRound(pdfBounds.left()   * scale),
                         qRound(pdfBounds.top()    * scale),
                         qRound(pdfBounds.width()  * scale),
                         qRound(pdfBounds.height() * scale));
    const QRect clipped = inPixels.intersected(pixmap.rect());
    if (clipped.isEmpty()) return {};
    return pixmap.copy(clipped).toImage();
}

QImage MediaLayer::posterOnPage(const MediaAsset &asset) const
{
    if (!asset.hasPoster || asset.bounds.isEmpty()) return {};
    const QString password = PdfPwStore::get(m_documentPath);
    std::unique_ptr<PdfBackend> backend = PdfBackend::create();
    if (!backend || !backend->open(m_documentPath,
            [password](const QString &, bool) -> std::optional<QString> { return password; }))
        return {};

    // Only whole pixels of the picture, so no strip of the page comes along.
    const qreal scale = qMin(16.0, 1280.0 / qMax(asset.bounds.width(), asset.bounds.height()));
    const QRect pixels(QPoint(qCeil(asset.bounds.left() * scale), qCeil(asset.bounds.top() * scale)),
                       QPoint(qFloor(asset.bounds.right() * scale) - 1,
                              qFloor(asset.bounds.bottom() * scale) - 1));
    return backend->renderPageInBackground(asset.page, scale, nullptr, [] { return false; }, pixels);
}

QImage MediaLayer::backgroundWithoutMedia(const MediaAsset &asset) const
{
    if (!m_canvas || m_documentPath.isEmpty() || asset.annotObject <= 0) return {};

    // Only for painting the page without the medium; a scratch file never opens as a document.
    const WriteGrant clean = WriteGrant::scratch(QStringLiteral("media-background.pdf"));
    const QString cleanPath = clean.path();
    const auto removeClean = qScopeGuard([&cleanPath] { QFile::remove(cleanPath); });
    if (!QFile::copy(m_documentPath, cleanPath)) return {};

    MediaSession removal;
    removal.addRemoval(asset);
    const QString password = PdfPwStore::get(m_documentPath);
    if (!RichMediaWriter::apply(clean, removal, password)) return {};

    std::unique_ptr<PdfBackend> backend = PdfBackend::create();
    if (!backend || !backend->open(cleanPath,
            [password](const QString &, bool) -> std::optional<QString> {
                return password;
            }))
        return {};

    const qreal scale = m_canvas->screenScale();
    const QImage page = backend->renderPage(asset.page, scale);
    if (page.isNull()) return {};
    const QRect pixels(qRound(asset.bounds.left() * scale),
                       qRound(asset.bounds.top() * scale),
                       qRound(asset.bounds.width() * scale),
                       qRound(asset.bounds.height() * scale));
    const QRect clipped = pixels.intersected(page.rect());
    return clipped.isEmpty() ? QImage() : page.copy(clipped);
}

void MediaLayer::ensureBackgroundPatch(Placed &placed)
{
    if (placed.pending || placed.asset.annotObject <= 0 || placed.backgroundPatch)
        return;
    const QImage cleanBackground = backgroundWithoutMedia(placed.asset);
    if (cleanBackground.isNull()) return;

    QWidget *canvasWidget = m_canvas ? m_canvas->canvasWidget() : nullptr;
    if (!canvasWidget) return;
    auto *patch = new QLabel(canvasWidget);
    patch->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    patch->setScaledContents(true);
    patch->setPixmap(QPixmap::fromImage(cleanBackground));
    placed.backgroundPatch = patch;
    positionFrame(placed);
}

void MediaLayer::saveMediaAs(const Placed &placed)
{
    QString source = placed.pending ? placed.spec.source : QString();
    if (source.isEmpty() && placed.asset.isEmbedded())
        source = MediaExtractor::extract(m_documentPath, placed.asset);
    if (source.isEmpty()) return;

    const QString suggested = placed.pending ? placed.spec.displayName
                                             : placed.asset.name;
    const QString target = QFileDialog::getSaveFileName(
        QApplication::activeWindow(), tr("Save media as"), suggested);
    if (target.isEmpty()) return;

    QFile::remove(target);
    if (!QFile::copy(source, target))
        QMessageBox::warning(QApplication::activeWindow(), tr("Rich Media"),
                             tr("Could not write \"%1\".").arg(target));
}

void MediaLayer::clearFrames()
{
    m_selected = nullptr;
    for (Placed &placed : m_placed) {
        delete placed.backgroundPatch;
        delete placed.frame;
    }
    m_placed.clear();
}

void MediaLayer::addFrame(Placed placed)
{
    QWidget *canvasWidget = m_canvas ? m_canvas->canvasWidget() : nullptr;
    if (!canvasWidget) return;

    auto *frame = new MediaFrame(MediaFrame::Mode::Existing, canvasWidget);
    frame->setCaption(placed.pending ? placed.spec.displayName : placed.asset.name);
    if (placed.pending && !placed.spec.poster.isNull())
        frame->setPoster(placed.spec.poster);
    else if (placed.pending)
        frame->setPoster(PosterFrame::placeholder(QSize(320, 180)));

    placed.frame = frame;
    m_placed.append(placed);

    frame->setInteractive(m_toolActive);

    connect(frame, &MediaFrame::activated, this, [this, frame]() {
        for (const Placed &placed : m_placed)
            if (placed.frame == frame) { playPlaced(placed); return; }
    });
    connect(frame, &MediaFrame::selected, this,
            [this, frame]() { selectFrame(frame); });
    connect(frame, &MediaFrame::geometryEdited, this,
            [this, frame](const QRect &geometry) {
        for (Placed &placed : m_placed) {
            if (placed.frame != frame || placed.removed) continue;
            placed.bounds = canvasToPdf(placed.page, geometry);
            if (m_panel && m_selected == frame)
                m_panel->setPlacement(placed.page, placed.bounds);
            return;
        }
    });
    connect(frame, &MediaFrame::geometryEditFinished, this,
            [this, frame](const QRect &geometry) {
        for (Placed &placed : m_placed) {
            if (placed.frame != frame || placed.removed) continue;
            placed.bounds = canvasToPdf(placed.page, geometry);
            if (m_panel && m_selected == frame) {
                m_panel->setPlacement(placed.page, placed.bounds);
                const MediaSpec media = m_panel->spec();
                if (media.isValid()) {
                    applyPanel(media);
                    return;
                }
            }
            placed.bounds = placed.pending ? placed.spec.bounds : placed.asset.bounds;
            positionFrame(placed);
            return;
        }
    });
    connect(frame, &MediaFrame::contextMenuRequested, this,
            [this, frame](const QPoint &globalPos) { showMenuFor(frame, globalPos); });
    connect(frame, &MediaFrame::deleteRequested, this,
            [this, frame]() { removeFrame(frame); });

    positionFrame(m_placed.last());
    frame->show();
}

void MediaLayer::positionFrame(const Placed &placed) const
{
    if (!placed.frame || !m_canvas) return;
    if (placed.backgroundPatch) {
        const QRect patchRect = pdfToCanvas(placed.asset.page, placed.asset.bounds);
        if (patchRect.isNull()) {
            placed.backgroundPatch->hide();
        } else {
            placed.backgroundPatch->setGeometry(patchRect);
            placed.backgroundPatch->show();
            placed.backgroundPatch->raise();
        }
    }
    const QRect canvasRect = pdfToCanvas(placed.page, placed.bounds);
    if (canvasRect.isNull()) {
        placed.frame->hide();
        return;
    }
    placed.frame->setGeometry(canvasRect);
    if (QLabel *label = m_canvas->pageLabel(placed.page))
        placed.frame->setPageRect(label->geometry());
    placed.frame->show();
    placed.frame->raise();
}

void MediaLayer::rebuildFrames()
{
    for (const Placed &placed : m_placed)
        positionFrame(placed);
}

void MediaLayer::relayout()
{
    rebuildFrames();

    if (m_player) {
        for (const Placed &placed : m_placed) {
            if (placed.frame != m_player->property("mediaFrame").value<QObject *>())
                continue;
            const QRect canvasRect = pdfToCanvas(placed.page, placed.bounds);
            if (!canvasRect.isNull()) m_player->setGeometry(canvasRect);
            m_player->raise();
        }
    }
    if (m_presenting) startPageMedia();
}

QRect MediaLayer::pdfToCanvas(int page, const QRectF &pdfBounds) const
{
    if (!m_canvas || page < 0 || page >= m_canvas->pageLabelCount()) return {};
    const QLabel *label = m_canvas->pageLabel(page);
    if (!label) return {};
    // Every pixel the picture on the page touches, or a strip of it would show beside the player.
    constexpr qreal kNoise = 0.001;
    const qreal scale = m_canvas->screenScale();
    const QPoint topLeft(qFloor(pdfBounds.left() * scale + kNoise),
                         qFloor(pdfBounds.top()  * scale + kNoise));
    const QPoint beyond(qCeil(pdfBounds.right()  * scale - kNoise),
                        qCeil(pdfBounds.bottom() * scale - kNoise));
    return QRect(label->pos() + topLeft,
                 QSize(qMax(1, beyond.x() - topLeft.x()), qMax(1, beyond.y() - topLeft.y())));
}

QRectF MediaLayer::canvasToPdf(int page, const QRect &canvasRect) const
{
    if (!m_canvas) return {};
    const QLabel *label = m_canvas->pageLabel(page);
    if (!label) return {};
    const qreal scale = m_canvas->screenScale();
    if (scale <= 0.0) return {};
    return QRectF((canvasRect.x() - label->pos().x()) / scale,
                  (canvasRect.y() - label->pos().y()) / scale,
                  canvasRect.width()  / scale,
                  canvasRect.height() / scale);
}

bool MediaLayer::eventFilter(QObject *watched, QEvent *event)
{
    QWidget *canvasWidget = m_canvas ? m_canvas->canvasWidget() : nullptr;
    if (!m_toolActive || watched != canvasWidget) return false;

    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        const QPoint pos = mouse->pos();
        auto [page, label] = m_canvas->pageAtCanvasPos(pos);
        if (page < 0 || !label) return false;
        if (m_selected) clearSelection();
        m_dragging  = true;
        m_dragStart = pos;
        m_dragPage  = page;
        m_band->setGeometry(QRect(pos, QSize()));
        m_band->show();
        return true;
    }
    case QEvent::MouseMove: {
        if (!m_dragging) return false;
        auto *mouse = static_cast<QMouseEvent *>(event);
        m_band->setGeometry(QRect(m_dragStart, mouse->pos()).normalized());
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!m_dragging) return false;
        auto *mouse = static_cast<QMouseEvent *>(event);
        m_dragging = false;
        m_band->hide();
        const QRect dragged = QRect(m_dragStart, mouse->pos()).normalized();
        if (dragged.width() < kMinDrag || dragged.height() < kMinDrag) return true;

        QRect clamped = dragged;
        if (const QLabel *label = m_canvas->pageLabel(m_dragPage))
            clamped = dragged.intersected(label->geometry());
        if (clamped.width() < kMinDrag || clamped.height() < kMinDrag) return true;

        insertAt(m_dragPage, canvasToPdf(m_dragPage, clamped));
        return true;
    }
    default:
        break;
    }
    return false;
}

void MediaLayer::clearSelection(bool resetPanel)
{
    if (m_selected) m_selected->setSelected(false);
    for (Placed &placed : m_placed) {
        if (placed.frame != m_selected || placed.pending || placed.removed) continue;
        placed.frame->setPoster(QImage());
        delete placed.backgroundPatch;
        placed.backgroundPatch = nullptr;
        placed.page = placed.asset.page;
        placed.bounds = placed.asset.bounds;
        positionFrame(placed);
        break;
    }
    m_selected = nullptr;
    if (resetPanel && m_panel) m_panel->resetForInsert();
}

void MediaLayer::selectFrame(MediaFrame *frame)
{
    if (!frame) return;
    for (const Placed &placed : std::as_const(m_placed))
        if (placed.frame && placed.frame != frame) placed.frame->setSelected(false);

    for (Placed &placed : m_placed) {
        if (placed.frame != frame || placed.removed) continue;
        m_selected = frame;
        frame->setSelected(true);

        MediaSpec media;
        if (placed.pending) {
            media = placed.spec;
        } else {
            ensureBackgroundPatch(placed);
            media.type = placed.asset.mimeType.startsWith(QLatin1String("audio/"))
                ? MediaSpec::Type::Audio : MediaSpec::Type::Video;
            media.source = placed.asset.isEmbedded()
                ? MediaExtractor::extract(m_documentPath, placed.asset) : QString();
            media.displayName = placed.asset.name;
            media.mimeType = placed.asset.mimeType;
            media.poster = posterOnPage(placed.asset);
            if (media.poster.isNull() && media.type == MediaSpec::Type::Video
                && !media.source.isEmpty())
                media.poster = PosterFrame::grab(media.source, 1280);
            media.activateOnPageOpen = placed.asset.activateOnPageOpen;
            media.autoPlay = placed.asset.autoPlay;
            media.muted = placed.asset.muted;
            media.loop = placed.asset.loop;
            media.showControls = placed.asset.showControls;
            media.floating = placed.asset.floating;
            media.page = placed.page;
            media.bounds = placed.bounds;
        }
        if (!media.poster.isNull()) frame->setPoster(media.poster);
        bindPanel();
        if (m_panel) m_panel->editMedia(media);
        return;
    }
}

void MediaLayer::bindPanel()
{
    RichMediaPanel *panel = richMediaPanel();
    if (!panel || m_panel == panel) return;

    unbindPanel();
    m_panel = panel;
    connect(panel, &RichMediaPanel::applyRequested,
            this, &MediaLayer::applyPanel, Qt::UniqueConnection);

    if (m_selected) {
        selectFrame(m_selected);
    } else {
        panel->resetForInsert();
    }
}

void MediaLayer::unbindPanel()
{
    if (m_panel) disconnect(m_panel, nullptr, this, nullptr);
    m_panel = nullptr;
}

void MediaLayer::applyPanel(const MediaSpec &requested)
{
    if (!m_selected) return;

    for (Placed &placed : m_placed) {
        if (placed.frame != m_selected || placed.removed) continue;

        MediaSpec media = requested;
        const QString previousSource = placed.pending ? placed.spec.source
            : (placed.asset.isEmbedded()
                ? MediaExtractor::extract(m_documentPath, placed.asset) : QString());
        const bool sourceChanged = media.source != previousSource;
        if (media.type == MediaSpec::Type::Video && sourceChanged) {
            const QString playable = ensurePlayableSource(media.source, &m_tempFiles);
            if (playable.isEmpty()) return;
            if (playable != media.source) {
                media.displayName = MediaDrop::displayNameFor(media.source, playable);
                media.source = playable;
                media.mimeType = QStringLiteral("video/mp4");
            }
        }
        if (media.poster.isNull() && media.type == MediaSpec::Type::Video)
            media.poster = PosterFrame::grab(media.source, 960);
        if (media.poster.isNull())
            media.poster = PosterFrame::placeholder(QSize(960, 540));

        if (placed.pending) {
            m_session.dropInsert(placed.spec);
        } else {
            m_session.addRemoval(placed.asset);
        }
        m_session.addInsert(media);

        placed.pending = true;
        placed.spec = media;
        placed.page = media.page;
        placed.bounds = media.bounds;
        placed.frame->setCaption(media.displayName);
        placed.frame->setPoster(media.poster);
        placed.frame->setSelected(true);
        positionFrame(placed);
        if (m_panel) m_panel->editMedia(media);
        noteChanged(tr("Media changed"), placed.page);
        return;
    }
}

bool MediaLayer::writeTo(const WriteGrant &staging)
{
    if (m_session.isEmpty()) return true;
    if (!RichMediaWriter::available()) {
        qWarning() << "[rich-media] nothing can be written without qpdf";
        return false;
    }

    return RichMediaWriter::apply(staging, m_session,
                                  PdfPwStore::get(m_documentPath));
}

QString MediaLayer::writeProblem() const
{
    for (const MediaSpec &spec : m_session.inserts())
        if (!QFileInfo::exists(spec.source))
            return tr("The media file \"%1\" was moved or deleted before the document was "
                      "saved.\n\nPut it back or remove the media from page %2, then save again.")
                .arg(QDir::toNativeSeparators(spec.source), QString::number(spec.page + 1));
    return {};
}
