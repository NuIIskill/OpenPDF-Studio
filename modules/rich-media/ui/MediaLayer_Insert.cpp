// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#include "rich-media/ui/MediaLayer.hpp"

#include "rich-media/engine/MediaDrop.hpp"
#include "rich-media/engine/MediaConvert.hpp"
#include "rich-media/engine/MediaFormat.hpp"
#include "rich-media/engine/MediaScanner.hpp"
#include "rich-media/engine/PosterFrame.hpp"
#include "rich-media/engine/RichMediaWriter.hpp"
#include "rich-media/ui/MediaFrame.hpp"
#include "rich-media/ui/RichMediaPanel.hpp"

#include "engine/document/PdfBackend.hpp"
#include "ui/settings/AddOns.hpp"
#include "ui/view/PageCanvas.hpp"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QPushButton>
#include <QLabel>
#include <QMessageBox>
#include <QDir>
#include <QProgressDialog>
#include <QWidget>

QString MediaLayer::chooseMediaFile()
{
    const QString filter =
        tr("Media files (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.mp3 *.m4a *.wav *.ogg *.opus *.flac);;All files (*)");
    return QFileDialog::getOpenFileName(m_canvas ? m_canvas->canvasWidget() : nullptr,
                                        tr("Choose media"), QString(), filter);
}

void MediaLayer::useSource(MediaSpec &spec, const QString &path)
{
    spec.source = path;
    spec.mimeType = MediaDrop::mimeTypeFor(path);
    spec.type = spec.mimeType.startsWith(QLatin1String("audio/"))
        ? MediaSpec::Type::Audio : MediaSpec::Type::Video;
    spec.displayName = QFileInfo(path).fileName();
}

void MediaLayer::insertAt(int page, const QRectF &pdfBounds)
{
    const QString path = chooseMediaFile();
    if (path.isEmpty() || pdfBounds.isEmpty()) return;

    bindPanel();
    MediaSpec spec = m_panel ? m_panel->spec() : MediaSpec();
    useSource(spec, path);
    spec.page   = page;
    spec.bounds = pdfBounds;
    commitInsert(spec);
}

void MediaLayer::replaceMedia(MediaFrame *frame)
{
    const QPointer<MediaFrame> guard(frame);
    const QString path = chooseMediaFile();
    if (path.isEmpty() || !guard) return;

    selectFrame(frame);
    if (!m_panel || m_selected != frame) return;
    MediaSpec media = m_panel->spec();
    useSource(media, path);
    media.poster = QImage();
    applyPanel(media);
}

QString MediaLayer::ensurePlayableSource(const QString &source, QStringList *tempFiles)
{
    const MediaFormat::Info info = MediaFormat::inspect(source);
    if (!info.readable || info.playsEverywhere()) return source;

    QWidget *parent = QApplication::activeWindow();
    // An H.264 MP4 gets here only because of its sound.
    const bool soundOnly = info.container == QLatin1String("mp4") && info.videoIsH264();
    const QString what = soundOnly
        ? tr("%1 with %2 sound").arg(info.videoCodec.toUpper(), info.audioCodec.toUpper())
        : info.videoCodec.isEmpty()
        ? tr("%1, an unsupported format").arg(info.container.toUpper())
        : tr("%1 in %2").arg(info.videoCodec.toUpper(), info.container.toUpper());

    if (!MediaConvert::available()) {
        QMessageBox warning(QMessageBox::Warning, tr("Rich Media"),
            (soundOnly
                ? tr("This file is %1. Many PDF viewers play only AAC sound, so for "
                     "many people the video will be silent.\n\nInstall ffmpeg to "
                     "convert it, or embed it as it is.")
                : tr("This file is %1. Most PDF viewers play only H.264 video in an "
                     "MP4 container, so for many people the video will be a still "
                     "image.\n\nInstall ffmpeg to convert it, or embed it as it is."))
                .arg(what),
            QMessageBox::Ok | QMessageBox::Cancel, parent);
        warning.setDefaultButton(QMessageBox::Cancel);
        // The video is inserted again once ffmpeg is there.
        QAbstractButton *install = AddOns::supported()
            ? warning.addButton(tr("Install ffmpeg…"), QMessageBox::ActionRole) : nullptr;
        warning.exec();
        if (install && warning.clickedButton() == install) {
            AddOns::open(parent);
            return QString();
        }
        return warning.clickedButton() == warning.button(QMessageBox::Ok) ? source : QString();
    }

    QMessageBox question(parent);
    question.setIcon(QMessageBox::Question);
    question.setWindowTitle(tr("Rich Media"));
    question.setText(tr("This file is %1.").arg(what));
    question.setInformativeText(soundOnly
        ? tr("AAC is the sound that plays everywhere: in PDF viewers, in browsers "
             "and on phones. Convert it now so the video works for everyone who "
             "opens the document?")
        : tr("H.264 in an MP4 container is what plays everywhere: in PDF "
           "viewers, in browsers and on phones. Convert it now so the video "
           "works for everyone who opens the document?"));
    QAbstractButton *convert = question.addButton(tr("Convert"), QMessageBox::AcceptRole);
    QAbstractButton *asIs    = question.addButton(tr("Embed as is"), QMessageBox::DestructiveRole);
    question.addButton(QMessageBox::Cancel);
    question.setDefaultButton(qobject_cast<QPushButton *>(convert));
    question.exec();

    if (question.clickedButton() == asIs)  return source;
    if (question.clickedButton() != convert) return QString();

    // Numbered, for two sources may share a name.
    static int converted = 0;
    const QString target = QDir(QDir::tempPath()).filePath(
        QStringLiteral("openpdf-media-%1-%2-%3.mp4")
            .arg(QString::number(QCoreApplication::applicationPid()),
                 QString::number(++converted), QFileInfo(source).completeBaseName()));

    QProgressDialog progress(tr("Converting %1...").arg(QFileInfo(source).fileName()),
                             tr("Cancel"), 0, 100, parent);
    progress.setWindowTitle(tr("Rich Media"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    const bool ok = MediaConvert::run(source, target, [&progress](int percent) {
        progress.setValue(percent);
        QApplication::processEvents();
        return !progress.wasCanceled();
    });
    // Closing a QProgressDialog marks it canceled, so ask before.
    const bool cancelled = progress.wasCanceled();
    progress.close();

    if (!ok) {
        if (!cancelled)
            QMessageBox::warning(parent, tr("Rich Media"),
                                 tr("The file could not be converted."));
        return QString();
    }

    if (tempFiles) *tempFiles << target;
    return target;
}

void MediaLayer::commitInsert(const MediaSpec &requested)
{
    MediaSpec spec = requested;
    if (!spec.isValid()) return;

    if (spec.type == MediaSpec::Type::Video) {
        const QString playable = ensurePlayableSource(spec.source, &m_tempFiles);
        if (playable.isEmpty()) return;
        if (playable != spec.source) {
            spec.displayName = MediaDrop::displayNameFor(spec.source, playable);
            spec.source      = playable;
            spec.mimeType    = QStringLiteral("video/mp4");
        }
    }

    if (spec.poster.isNull() && spec.type == MediaSpec::Type::Video)
        spec.poster = PosterFrame::grab(spec.source, 960);
    if (spec.poster.isNull())
        spec.poster = PosterFrame::placeholder(QSize(960, 540));

    m_session.addInsert(spec);

    Placed placed;
    placed.pending = true;
    placed.spec    = spec;
    placed.page    = spec.page;
    placed.bounds  = spec.bounds;
    addFrame(std::move(placed));
    if (m_toolActive && !m_placed.isEmpty())
        selectFrame(m_placed.constLast().frame);
    noteChanged(tr("Media inserted"), spec.page);
}

bool MediaLayer::acceptsDroppedFile(const QString &path) const
{
    return !m_documentPath.isEmpty() && RichMediaWriter::available()
        && MediaDrop::isVideoFile(path);
}

bool MediaLayer::handleDroppedFile(const QString &path, int page,
                                   const QPoint &canvasPosition,
                                   const WriteGrant &workingCopy, bool *wroteWorkingCopy)
{
    if (!acceptsDroppedFile(path)) return false;
    if (wroteWorkingCopy) *wroteWorkingCopy = false;

    const QString source = ensurePlayableSource(path, &m_tempFiles);
    if (source.isEmpty()) return true;

    if (page >= 0 && m_canvas) {
        const QLabel *label = m_canvas->pageLabel(page);
        const qreal scale = m_canvas->screenScale();
        if (label && scale > 0.0) {
            QImage poster = PosterFrame::grab(source, 1280);
            const MediaFormat::Info mediaInfo = MediaFormat::inspect(source);
            const QSize mediaPixels = mediaInfo.size.isValid() ? mediaInfo.size
                                                               : poster.size();
            if (poster.isNull())
                poster = PosterFrame::placeholder(QSize(960, 540));

            const QSizeF pageSize(label->width() / scale, label->height() / scale);
            const QPointF dropPoint((canvasPosition.x() - label->x()) / scale,
                                    (canvasPosition.y() - label->y()) / scale);

            MediaSpec spec;
            spec.type = MediaSpec::Type::Video;
            spec.source = source;
            spec.displayName = MediaDrop::displayNameFor(path, source);
            spec.mimeType = MediaDrop::mimeTypeFor(source);
            spec.poster = poster;
            spec.page = page;
            spec.bounds = MediaDrop::placementBoundsFor(pageSize, mediaPixels,
                                                        dropPoint);
            if (!spec.isValid()) return true;

            m_session.addInsert(spec);
            Placed placed;
            placed.pending = true;
            placed.spec = spec;
            placed.page = page;
            placed.bounds = spec.bounds;
            addFrame(std::move(placed));
            if (m_toolActive && !m_placed.isEmpty())
                selectFrame(m_placed.constLast().frame);
            noteChanged(tr("Media inserted"), page);
            return true;
        }
    }

    if (!MediaDrop::addAsOwnPage(m_documentPath, source,
                                 page >= 0 ? page : m_canvas->pageCount() - 1, workingCopy,
                                 MediaDrop::displayNameFor(path, source))) {
        QMessageBox::warning(QApplication::activeWindow(), tr("Rich Media"),
                             tr("The video could not be added as a new page."));
        return true;
    }
    if (wroteWorkingCopy) *wroteWorkingCopy = true;
    return true;
}
