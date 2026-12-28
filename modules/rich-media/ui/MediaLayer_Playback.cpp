// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/ui/MediaLayer.hpp"

#include "rich-media/engine/ExternalPlayer.hpp"
#include "rich-media/engine/MediaExtractor.hpp"
#include "rich-media/engine/MediaConvert.hpp"
#include "rich-media/engine/MediaFormat.hpp"
#include "rich-media/engine/MediaScanner.hpp"
#include "rich-media/engine/PosterFrame.hpp"
#include "rich-media/engine/RichMediaWriter.hpp"
#include "rich-media/ui/MediaFrame.hpp"
#include "rich-media/ui/RichMediaPanel.hpp"

#include "app/AppSettings.hpp"
#include "engine/document/PdfBackend.hpp"
#include "ui/view/PageCanvas.hpp"

#include "rich-media/ui/MediaPlayerFrame.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QDebug>
#include <QMessageBox>
#include <QDir>
#include <QProgressDialog>
#include <QScopeGuard>
#include <QTimer>
#include <QSysInfo>
#include <QVariant>
#include <QWidget>
#include <QPushButton>

#include <algorithm>

QString MediaLayer::playbackDiagnostics(const QString &filePath,
                                        const QString &message) const
{
    const MediaFormat::Info info = MediaFormat::inspect(filePath);
    QStringList lines;
    lines << QStringLiteral("OpenPDF Studio %1").arg(QLatin1String(APP_VERSION))
          << QStringLiteral("Qt %1 on %2").arg(QLatin1String(qVersion()),
                                               QSysInfo::prettyProductName())
          << QStringLiteral("error: %1").arg(message)
          << QStringLiteral("file: %1 / %2, %3x%4, %5 s")
                 .arg(info.container, info.videoCodec)
                 .arg(info.size.width()).arg(info.size.height())
                 .arg(info.durationSec, 0, 'f', 1);
    if (m_player) lines << m_player->engineReport();
    lines << QStringLiteral("ffmpeg: %1")
                 .arg(MediaConvert::available() ? MediaConvert::toolPath()
                                                : QStringLiteral("<not found>"));
    return lines.join(QLatin1Char('\n'));
}

QWidget *MediaLayer::dialogParent() const
{
    const QWidget *canvas = m_canvas ? m_canvas->canvasWidget() : nullptr;
    return canvas ? canvas->window() : QApplication::activeWindow();
}

void MediaLayer::reportPlaybackFailure(const QString &filePath,
                                       const QString &message, const Placed &placed)
{

    if (m_reportingFailure) return;
    m_reportingFailure = true;
    const auto done = qScopeGuard([this] { m_reportingFailure = false; });

    const MediaFormat::Info info = MediaFormat::inspect(filePath);
    const bool large = info.size.height() > 1080;

    QStringList sentences;
    if (info.readable && !info.videoCodec.isEmpty()) {
        sentences << (info.size.isValid()
            ? tr("%1 in %2, %3 by %4 pixels.")
                  .arg(info.videoCodec.toUpper(), info.container.toUpper())
                  .arg(info.size.width()).arg(info.size.height())
            : tr("%1 in %2.").arg(info.videoCodec.toUpper(),
                                  info.container.toUpper()));
    }
    if (large)
        sentences << tr("Video this large is more than some systems will "
                        "decode. A smaller copy usually plays, and the "
                        "document keeps the original.");
    const QString facts = sentences.join(QLatin1Char(' '));

    QMessageBox box(dialogParent());
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Rich Media"));
    box.setText(tr("This video could not be played here: %1").arg(message));
    box.setInformativeText(facts);

    box.setDetailedText(playbackDiagnostics(filePath, message));

    QAbstractButton *smaller = nullptr;
    if (large && MediaConvert::available())
        smaller = box.addButton(tr("Play a smaller copy"), QMessageBox::AcceptRole);
    QAbstractButton *outside =
        box.addButton(tr("Open in system player"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Close);
    box.setDefaultButton(QMessageBox::Close);
    box.exec();

    if (box.clickedButton() == outside) {
        if (!ExternalPlayer::play(filePath, QString()))
            QMessageBox::warning(dialogParent(), tr("Rich Media"),
                                 tr("No media player was found on this system."));
        return;
    }
    if (smaller && box.clickedButton() == smaller) playSmallerCopy(filePath, placed);
}

void MediaLayer::playSmallerCopy(const QString &filePath, const Placed &placed)
{
    QWidget *parent = dialogParent();
    const QString target = QDir(QFileInfo(filePath).absolutePath())
        .filePath(QFileInfo(filePath).completeBaseName() + QStringLiteral("-1080p.mp4"));

    if (!QFileInfo::exists(target)) {
        QProgressDialog progress(tr("Preparing a smaller copy..."), tr("Cancel"),
                                 0, 100, parent);
        progress.setWindowTitle(tr("Rich Media"));
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.setValue(0);

        const bool ok = MediaConvert::run(filePath, target,
                                          [&progress](int percent) {
            progress.setValue(percent);
            QApplication::processEvents();
            return !progress.wasCanceled();
        },  1080);
        const bool cancelled = progress.wasCanceled();
        progress.close();

        if (!ok) {
            if (!cancelled)
                QMessageBox::warning(parent, tr("Rich Media"),
                                     tr("The smaller copy could not be made."));
            return;
        }
        m_tempFiles << target;
    }

    m_smallerCopies.insert(filePath, target);
    playFile(filePath, placed);
}

bool MediaLayer::confirmPlayback(const Placed &placed)
{

    if (placed.pending || placed.own || m_playbackTrusted) return true;

    QMessageBox question(dialogParent());
    question.setIcon(QMessageBox::Question);
    question.setWindowTitle(tr("Rich Media"));
    question.setText(tr("Play \"%1\" from this document?").arg(placed.asset.name));
    question.setInformativeText(
        tr("Media in a PDF is chosen by whoever made the file. Playing it "
           "hands the data to a decoder, in this build possibly to a player "
           "outside OpenPDF Studio. Play it only if you trust the document."));
    QAbstractButton *trust = question.addButton(tr("Trust"), QMessageBox::AcceptRole);
    question.addButton(QMessageBox::Cancel);

    question.setDefaultButton(QMessageBox::Cancel);
    question.exec();

    m_playbackTrusted = question.clickedButton() == trust;
    return m_playbackTrusted;
}

void MediaLayer::playPlaced(const Placed &placed)
{
    if (!confirmPlayback(placed)) return;

    if (placed.pending) {

        playFile(placed.spec.source, placed);
        return;
    }

    if (!placed.asset.isEmbedded()) {
        QMessageBox::information(
            dialogParent(), tr("Rich Media"),
            tr("This media points to a file outside the document, "
               "so OpenPDF Studio does not open it."));
        return;
    }

    const QString file = MediaExtractor::extract(m_documentPath, placed.asset);
    if (file.isEmpty()) {
        QMessageBox::warning(dialogParent(), tr("Rich Media"),
                             tr("The media could not be read from the document."));
        return;
    }
    playFile(file, placed);
}

void MediaLayer::playFile(const QString &filePath, const Placed &placed)
{

    const QString playable = m_smallerCopies.value(filePath, filePath);

    AppSettings settings;
    const QString mode = settings.mediaPlayback();

    const bool wantsInApp = (mode == QLatin1String("inapp"));
    const QString command = mode == QLatin1String("custom")
                          ? settings.customPlayerCommand() : QString();

    if (wantsInApp) {
        closePlayer();
        QWidget *canvasWidget = m_canvas ? m_canvas->canvasWidget() : nullptr;
        const QRect canvasRect = pdfToCanvas(placed.page, placed.bounds);
        if (!canvasWidget || canvasRect.isNull()) {
            QMessageBox::warning(dialogParent(), tr("Rich Media"),
                                 tr("The page this media sits on is not on "
                                    "screen, so it cannot be played here."));
            return;
        }

        m_player = new MediaPlayerFrame(canvasWidget);
        m_player->setProperty("mediaFrame",
                              QVariant::fromValue<QObject *>(placed.frame));
        m_player->setGeometry(canvasRect);
        connect(m_player, &MediaPlayerFrame::closeRequested,
                this, &MediaLayer::closePlayer);
        connect(m_player, &MediaPlayerFrame::failed, this,
                [this, playable, placed](const QString &message) {
            qWarning() << "[rich-media] in-app playback failed:" << message;
            closePlayer();
            reportPlaybackFailure(playable, message, placed);
        });

        if (placed.pending && !placed.spec.poster.isNull())
            m_player->setPoster(placed.spec.poster);
        else
            m_player->setPoster(pageExcerpt(placed.page, placed.bounds));
        // The keys keep turning the pages of a presentation; only Escape is the player's.
        if (m_presenting)
            for (QWidget *control : m_player->findChildren<QWidget *>())
                control->setFocusPolicy(Qt::NoFocus);
        m_player->show();
        m_player->raise();
        if (!m_startsAlone) {
            m_focusBefore = m_player->window()->focusWidget();
            m_player->setFocus(Qt::OtherFocusReason);
        }
        m_player->play(playable,
                       placed.pending ? placed.spec.showControls : placed.asset.showControls,
                       placed.pending ? placed.spec.loop  : placed.asset.loop,
                       placed.pending ? placed.spec.muted : placed.asset.muted);
        return;
    }

    if (ExternalPlayer::play(playable, command)) return;

    QMessageBox::warning(
        dialogParent(), tr("Rich Media"),
        tr("No media player was found. Install VLC or mpv, or set a custom "
           "player under Settings, Media Playback."));
}

void MediaLayer::closePlayer()
{
    if (!m_player) return;
    const QWidget *focused = m_player->window()->focusWidget();
    if (m_focusBefore && focused && (focused == m_player || m_player->isAncestorOf(focused)))
        m_focusBefore->setFocus(Qt::OtherFocusReason);
    m_player->stop();
    m_player->deleteLater();
    m_player = nullptr;
}

void MediaLayer::present(const PageOverlay *shownInView)
{
    m_presenting = true;
    for (const Placed &placed : std::as_const(m_placed))
        placed.frame->setMode(MediaFrame::Mode::Presented);

    const auto *view = dynamic_cast<const MediaLayer *>(shownInView);
    if (!view) return;
    m_playbackTrusted = view->m_playbackTrusted;
    m_sharesCache     = view->m_documentPath == m_documentPath;
    // What the user put in a moment ago needs no question here either.
    for (Placed &placed : m_placed)
        for (const MediaSpec &spec : view->m_session.inserts())
            if (spec.page == placed.page && spec.displayName == placed.asset.name
                && (spec.bounds.topLeft() - placed.bounds.topLeft()).manhattanLength() < 0.1)
                placed.own = true;
}

void MediaLayer::startPageMedia()
{
    const auto startsAlone = [](const Placed &placed) {
        return placed.asset.isEmbedded()
            && (placed.asset.activateOnPageOpen || placed.asset.autoPlay);
    };
    // Turning a page never opens a player outside this program.
    if (AppSettings().mediaPlayback() != QLatin1String("inapp")) return;

    QWidget *canvas = m_canvas->canvasWidget();
    const int page = m_canvas->pageAtCanvasPos(canvas->rect().center()).first;
    if (page < 0 || page == m_presentedPage) return;
    const bool begins = m_presentedPage < 0;
    m_presentedPage = page;
    closePlayer();

    // Later, for a question must not open while the window is still being laid out.
    QTimer::singleShot(0, this, [this, page, begins, startsAlone]() {
        // Asked at the start, so no question interrupts the presentation later.
        if (begins) {
            const auto asks = std::find_if(m_placed.cbegin(), m_placed.cend(),
                [&](const Placed &placed) { return startsAlone(placed) && !placed.own; });
            if (asks != m_placed.cend()) confirmPlayback(*asks);
        }
        if (page != m_presentedPage) return;
        for (const Placed &placed : std::as_const(m_placed)) {
            if (placed.page != page || !startsAlone(placed)) continue;
            if (!placed.own && !m_playbackTrusted) continue;
            m_startsAlone = true;
            playPlaced(placed);
            m_startsAlone = false;
            return;
        }
    });
}
