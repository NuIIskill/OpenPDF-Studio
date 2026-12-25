// SPDX-License-Identifier: LicenseRef-OpenPDF-Business
#pragma once

#include "rich-media/engine/MediaAsset.hpp"
#include "rich-media/engine/MediaSession.hpp"
#include "rich-media/engine/MediaSpec.hpp"
#include "ui/view/PageOverlay.hpp"

#include <QHash>
#include <QList>
#include <QStringList>
#include <QObject>
#include <QPoint>
#include <QImage>
#include <QPointer>
#include <QRectF>

QT_BEGIN_NAMESPACE
class QLabel;
class QRubberBand;
QT_END_NAMESPACE

class MediaFrame;
class PageCanvas;
class RichMediaPanel;
class MediaPlayerFrame;

/// The media layer over the pages of one document view, built through PageOverlays.
class MediaLayer : public QObject, public PageOverlay
{
    Q_OBJECT

public:
    explicit MediaLayer(PageCanvas *canvas, QObject *parent = nullptr);
    ~MediaLayer() override;

    void setDocument(const QString &path) override;
    void setActiveTool(const QString &toolId) override;
    void relayout() override;
    void present(const PageOverlay *shownInView) override;
    bool writeTo(const WriteGrant &staging) override;
    QString writeProblem() const override;
    bool acceptsDroppedFile(const QString &path) const override;
    bool handleDroppedFile(const QString &path, int page,
                           const QPoint &canvasPosition,
                           const WriteGrant &workingCopy, bool *wroteWorkingCopy) override;
    QString stateKey() const override;
    QByteArray state() const override;
    void restoreState(const QByteArray &state) override;

    static QString ensurePlayableSource(const QString &source, QStringList *tempFiles);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Placed {
        MediaAsset  asset;
        MediaSpec   spec;
        bool        pending { false };
        bool        own { false };

        bool        removed { false };
        int         page { -1 };
        QRectF      bounds;
        MediaFrame *frame { nullptr };
        QLabel     *backgroundPatch { nullptr };
    };

    void rebuildFrames();
    void clearFrames();
    void loadFrames();
    void addFrame(Placed placed);
    void markRemoved(Placed &placed, const QImage &cleanBackground);
    void noteChanged(const QString &title, int page);

    void positionFrame(const Placed &placed) const;
    void ensureBackgroundPatch(Placed &placed);
    QImage backgroundWithoutMedia(const MediaAsset &asset) const;

    QString chooseMediaFile();
    static void useSource(MediaSpec &spec, const QString &path);
    void insertAt(int page, const QRectF &pdfBounds);
    void replaceMedia(MediaFrame *frame);
    void selectFrame(MediaFrame *frame);
    void clearSelection(bool resetPanel = true);
    void applyPanel(const MediaSpec &spec);
    void commitInsert(const MediaSpec &spec);

    void showMenuFor(MediaFrame *frame, const QPoint &globalPos);
    void removeFrame(MediaFrame *frame);
    void saveMediaAs(const Placed &placed);

    QImage pageExcerpt(int page, const QRectF &pdfBounds) const;
    QImage posterOnPage(const MediaAsset &asset) const;
    QWidget *dialogParent() const;

    bool confirmPlayback(const Placed &placed);

    void reportPlaybackFailure(const QString &filePath, const QString &message,
                               const Placed &placed);

    QString playbackDiagnostics(const QString &filePath,
                                const QString &message) const;

    void playSmallerCopy(const QString &filePath, const Placed &placed);
    void startPageMedia();
    void playPlaced(const Placed &placed);
    void playFile(const QString &filePath, const Placed &placed);
    void closePlayer();

    QRectF canvasToPdf(int page, const QRect &canvasRect) const;
    QRect  pdfToCanvas(int page, const QRectF &pdfBounds) const;

    void bindPanel();
    void unbindPanel();

    PageCanvas *m_canvas { nullptr };
    QString     m_documentPath;

    QList<Placed>  m_placed;

    QStringList    m_tempFiles;

    QHash<QString, QString> m_smallerCopies;
    MediaSession   m_session;
    mutable QByteArray m_stateCache;
    mutable bool       m_stateCached { true };

    bool m_toolActive { false };

    bool m_playbackTrusted { false };

    bool m_presenting    { false };
    bool m_startsAlone   { false };
    bool m_sharesCache   { false };
    int  m_presentedPage { -1 };

    bool m_reportingFailure { false };

    QRubberBand *m_band      { nullptr };
    bool         m_dragging  { false };
    QPoint       m_dragStart;
    int          m_dragPage  { -1 };

    MediaFrame *m_selected      { nullptr };

    QPointer<RichMediaPanel> m_panel;

    QPointer<MediaPlayerFrame> m_player;
    QPointer<QWidget>          m_focusBefore;
};
