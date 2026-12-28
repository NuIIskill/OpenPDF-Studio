#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QRectF>
#include <QSet>
#include <QString>

#include "engine/edit/EditSession.hpp"
#include "ui/view/PageCanvas.hpp"

#include <functional>
#include <memory>
#include <optional>

QT_BEGIN_NAMESPACE
class QFrame;
class QRubberBand;
class QWidget;
QT_END_NAMESPACE

class ImageAnnotation;
class CopyList;
class CopyBadge;

class PdfRenderer;

/// Placed images and detected image regions as an overlay layer over the canvas.
class ImageAnnotationLayer : public QObject
{
    Q_OBJECT

public:
    explicit ImageAnnotationLayer(PageCanvas *canvas, QObject *parent = nullptr);

    void setSource(PdfRenderer *renderer, EditSession *session);

    void setToolActive(bool active);
    bool toolActive() const { return m_toolActive; }

    void place(const QImage &img, const QPoint &canvasPos);
    void placeInRect(const QImage &img, const QRect &canvasRect);

    bool takeDetectedRegionAt(const QPoint &canvasPos);
    bool hoverAt(const QPoint &canvasPos);
    void pointAt(const QPoint &canvasPos);

    void setShift(bool held);

    void setRubberBand(QRubberBand *band) { m_band = band; }
    bool handlePress(const QPoint &canvasPos);
    bool handleMove(const QPoint &canvasPos, const QPoint &scroll);
    bool handleRelease(const QPoint &scroll);
#ifdef OPENPDF_MOBILE
    void setTapInserts(bool inserts) { m_tapInserts = inserts; }
#endif

    void showContextMenu(ImageAnnotation *ann, const QPoint &globalPos);

    void relayout();
    void pageShown(int page);
    void placeRendered(int page, const QRectF &pdfBox, const QRect &pixels, const QImage &image);

    void clear();

    void scanVisiblePage(int firstVisiblePage);
    void clearDetectedHighlights();
    void clearPointerMarks();

    /// Stores an image placement for document saving.
    struct Placed { int page; QRectF pdfBounds; QImage image; };
    QList<Placed> placedImages() const;
    bool          isEmpty() const { return m_placed.isEmpty(); }

    void restoreImages(const QList<Placed> &images);

    static QString changesKey() { return QStringLiteral("image-changes"); }
    QByteArray changeState() const;
    void       restoreChanges(const QByteArray &data);

Q_SIGNALS:

    void pageNeedsRerender(int page);
    void takeAhead(int page, const QRectF &pdfBounds, std::shared_ptr<const EditSession> without);
    void placeAhead(int page, const QRectF &pdfBounds, std::shared_ptr<const EditSession> placed);

    void imageAdded(int page);
    void imageRemoved(int page);
    void imageChanged(int page, const QString &what, int fromPage = -1);

private:
    void connectAnnotation(ImageAnnotation *ann);
#ifdef OPENPDF_MOBILE
    void placeAround(const QImage &img, const QPoint &canvasPos);
#endif

    void addEntry(int page, const QRectF &pdfBounds, const QImage &img,
                  const QRect &canvasRect = QRect(), const QList<int> &key = {});

    struct Entry {
        int        page;
        QRectF     pdfBounds;
        QImage     image;
        QWidget   *widget { nullptr };
        QList<int> key;
        QRectF     from;
        QList<QList<int>> copies;
        bool       taken { false };
        QList<EditSession::ImageChange> changesBefore;
    };

    struct Detected {
        int        page;
        QRectF     pdfRect;
        QList<int> key;
        QList<QList<int>> copies;
    };

    void dropEntries(const std::function<bool(const Entry &)> &which);

    static bool samePlace(const QRectF &a, const QRectF &b);

    struct Home {
        int    entry    = -1;
        int    detected = -1;
        QRect  geo;
        QRectF to;
    };
    std::optional<Home> homeFor(const Entry &e, const QRect &at, bool anywhere) const;
    void   rejoin(ImageAnnotation *ann, const Home &home);
    void   showHome(ImageAnnotation *ann);

    struct Stack {
        int              page = -1;
        QRect            geo;
        QList<QList<int>> keys;
        ImageAnnotation *ann = nullptr;
    };
    Stack  stackInView() const;
    int    detectedStack(int page, const QList<QList<int>> &keys) const;
    void   updateLayers();
    void   pullOut(int row, const QPoint &globalPos);
    bool   pluck(const QPoint &canvasPos);
    QImage imageOf(int page, const QList<int> &key) const;

    QRect  canvasRect(int page, const QRectF &pdfRect) const;
    QRect  pagesRect() const;
    int    pageNearest(const QPoint &canvasPos) const;
    void   take(ImageAnnotation *ann);
    void   prepareTake(const Entry &e);
    void   leaveOut(EditSession &session, const Entry &e) const;
    void   setAside(EditSession &session, const Entry &e) const;

    struct Place {
        int    page = -1;
        QRect  geo;
        QRectF to;
        bool   resized = false;
    };
    std::optional<Place> placeFor(const Entry &e, const QRect &at) const;
    void   putBack(EditSession &session, const Entry &e) const;
    void   moveIn(EditSession &session, const Entry &e, const Place &place) const;
    void   preparePlace(ImageAnnotation *ann);

    struct Resting {
        QPointer<ImageAnnotation> ann;
        int   page = -1;
        QRect geo;
    };
    Resting m_resting;
    void   dropped(ImageAnnotation *ann, const QRect &at);
    void   scanPage(int page);
    int    detectedAt(const QPoint &canvasPos);
    QImage detectedImage(int index) const;
    ImageAnnotation *liftDetected(int index);
    void   removeDetected(int index);

    Entry *entryFor(const ImageAnnotation *ann);
    void   copyImage(const ImageAnnotation *ann);
    void   pasteImage(const ImageAnnotation *ann, const QPoint &canvasPos);
    void   rotateImage(ImageAnnotation *ann, int degrees);
    void   replaceImage(ImageAnnotation *ann);
    void   changeEntry(Entry &e, const QRectF &pdfBounds, const QImage &img,
                       const std::function<void(EditSession::ImageChange &)> &original);
    void   changeOriginal(const Entry &e,
                          const std::function<void(EditSession::ImageChange &)> &edit);
    static void changeOriginal(EditSession &session, const Entry &e,
                               const std::function<void(EditSession::ImageChange &)> &edit);

    PageCanvas *m_canvas { nullptr };

    QList<Entry>    m_placed;
    QList<Detected> m_detected;
    QSet<int>       m_scanned;
    QFrame         *m_hoverFrame { nullptr };
    int             m_hovered    { -1 };
    bool            m_toolActive { false };

    CopyBadge           *m_badge  { nullptr };
    CopyList               *m_layers { nullptr };
    QPointer<ImageAnnotation>  m_layersFor;
    int                        m_layersPage { -1 };
    QList<QList<int>>          m_layerKeys;
    QPoint                     m_pointer { -1, -1 };
    QFrame                    *m_home  { nullptr };
    bool                       m_shift { false };

    QRubberBand *m_band { nullptr };
    bool   m_tracking { false };
    bool   m_dragging { false };
#ifdef OPENPDF_MOBILE
    bool m_tapInserts { true };
#endif
    QPoint m_dragStart;
    QRect  m_dragPageRect;

    PdfRenderer *m_renderer { nullptr };
    EditSession *m_session  { nullptr };
};
