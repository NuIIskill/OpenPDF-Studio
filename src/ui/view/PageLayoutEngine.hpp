#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QElapsedTimer>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QRectF>

#include <functional>
#include <utility>

QT_BEGIN_NAMESPACE
class QFrame;
class QLabel;
class QTimer;
class QVBoxLayout;
class QWidget;
QT_END_NAMESPACE

#include "engine/document/DocumentWorker.hpp"
#include "engine/edit/EditSession.hpp"
class PdfRenderer;

#include <QSet>

#include "ui/view/PageTiles.hpp"

/// Builds and maintains the page widgets for single column and grid.
class PageLayoutEngine : public QObject
{
    Q_OBJECT

public:
    PageLayoutEngine(QWidget *canvas, QVBoxLayout *layout, QWidget *gridCanvas,
                     QObject *parent = nullptr);

    void setSource(PdfRenderer *renderer, EditSession *session, DocumentWorker *worker);
    void setPageCount(int count) { m_pageCount = count; }

    void setZoom(int percent);
    void setZoomStep(int step) { m_zoomStep = qMax(1, step); }
    void setEditMode(bool on) { m_editMode = on; }
    int  zoom() const { return m_zoom; }
    bool sharpAt(int percent, const QPoint &canvasAnchor) const;
    void prepareZoom(int percent, const QPoint &canvasAnchor = {});

    void setVisibleRect(const QRect &canvasRect);

    void buildPages();
    void clearPages();
    void rerenderAll();
    void rerenderPage(int page);

    void rerenderPageWithBlank(int page, const QRectF &pdfBoundsPts,
                               const QList<QRectF> &eraseRects, const QColor &paper);

    void setPreviewEdits(int page, const QList<EditSession::Edit> &edits);
    void setDraggingText(bool on);
    void prepareLift(int page, const QRectF &pdfBox, std::shared_ptr<const EditSession> without);
    void preparePlace(int page, const QRectF &pdfBox, std::shared_ptr<const EditSession> placed);

    QLabel *pageLabel(int page) const { return m_pageLabels.value(page, nullptr); }
    int     pageLabelCount()    const { return static_cast<int>(m_pageLabels.size()); }

    bool busy() const { return !m_pending.isEmpty(); }
    bool showsLatest(int page) const { return showsVersion(page, m_pageVersions.value(page)); }

    void buildGridItems();

    void relayoutGrid(int availableWidth);
    void clearGrid();
    bool gridActive() const { return m_gridActive; }
    void setGridVisibleRect(const QRect &rect);
#ifdef OPENPDF_MOBILE
    [[nodiscard]] QRect gridCard(int page) const;
#endif

Q_SIGNALS:

    void layoutChanged();

    void busyChanged(bool busy);

    void zoomPrepared();

    void pageActivated(int page);

    void pageShown(int page);

    void placeRendered(int page, const QRectF &pdfBox, const QRect &pixels, const QImage &image);

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;

private:
    static constexpr int kScrollRenderDelayMs = 30;

    void resizePages();

    void renderPending();

    void renderNow(int page);
    void renderTileNow(int page);
    void refreshPage(int page);
    void refreshSoon(int page);
    void refreshQueued();
    bool patchPage(int page);
    static void patchPixmap(QPixmap &pixmap, const QRect &pixels, const QImage &image);
    void catchUpBase(int page);
    QImage base(int page, const QRect &pixels) const;
    void catchUpBases();
    bool editedOnPage(int page) const;
    void noteChanged(int page, int version, const QRect &pixels, qreal scale);
    QRect changedAt(int page, qreal scale) const;
    EditSession stateFor(int page, bool withPreview = true) const;
    EditSession stateWith(int page, const QList<EditSession::Edit> &preview, bool scanBlank = true) const;
    qreal deviceScale() const;
    bool  tiled(int page) const;
    bool  tiledAt(int page, qreal scale) const;
    qreal baseScale(int page) const;
    QRect wantedTile(int page, bool withMargin) const;
    QSize fullPixels(int page) const;
    QList<QRect> missingCells(int page, bool withMargin) const;
    void restoreTiles(int page, const QRect &pixels);
    bool holdTile(int page, int zoom, int version, const QRect &area, const QImage &image);
    void releaseTiles(int page);
    bool  sharp(int page) const;
    bool  blank(int page) const;
    void  showBase(int page, QImage image);
    void scheduleRender(int delayMs);
    void showRendered(int page, int zoom, int version, const QRect &area, const QImage &image,
                      int milliseconds);
    bool showPlaceholder(int page);
    void keepPreview(int page, const QImage &image);
    void evictRendered(int first, int last);
    void setPending(QSet<int> pages);
    int  bumpVersion(int page);

    std::pair<int, int> visibleRange(int slackDivisor = 2) const;

    QWidget     *m_canvas     { nullptr };
    QVBoxLayout *m_layout     { nullptr };
    QWidget     *m_gridCanvas { nullptr };

    QList<QLabel *> m_pageLabels;

    /// Caches a page render with the zoom and page version it was made for.
    struct Rendered { QPixmap pixmap; int zoom = 0; int version = 0; };
    QHash<int, Rendered> m_rendered;
    QHash<int, QPixmap>  m_previews;
    QList<int>           m_pageVersions;

    /// The part of a page's render that differs from the unedited page.
    struct Changed { int version = 0; QRect area; };
    QHash<int, Changed>  m_changed;
    QHash<int, QRectF>   m_changedPts;

    /// The last exactly rendered state of a page, its pixels over the edited
    /// area and a partial render of it over the same area.
    struct Anchor { qreal scale = 0; EditSession state; QRect area; QImage exact; QImage render; };
    QHash<int, Anchor>   m_anchors;
    bool growAnchor(int page, Anchor &anchor, const QRect &need, qreal scale, const QRect &pageRect, bool isTiled);
    static QImage mergedWithAnchor(const QImage &image, const QRect &pixels, const Anchor &anchor);

    /// The visible part of a page rendered at the zoom levels one wheel step
    /// away, shown unscaled the moment the zoom reaches them.
    struct Level { int version = -1; QRect pixels; QImage image; };
    QHash<quint64, Level> m_levels;
    QHash<quint64, Level> m_levelAsked;
    QRect levelArea(int page, int zoom) const;
    QRect pagePixels(int page, const QRect &canvasRect, qreal scale) const;
    QRect zoomView(int percent, const QPoint &canvasAnchor, int margin = 24) const;
    QPoint pointerAnchor() const;
    bool  adoptLevel(int page);
    QList<int> zoomPath() const;
    QRect wantedArea(int page, const QRect &canvasRect, qreal scale) const;

    // Renders of a neighbouring zoom level carry this plus their zoom.
    static constexpr int kLevelTag = 100000;
    // Renders for the grid of thumbnails carry this and the grid's generation.
    static constexpr int kGridTag = -2;
    static quint64 levelKey(int page, int zoom) { return (quint64(page) << 16) | quint64(zoom); }

    struct ZoomRenders {
        QList<DocumentWorker::Render> wanted, levelsNear, levelsFar;
    };
    /// The renders one pass asks for, by how soon the view needs them.
    struct PassRenders {
        QList<DocumentWorker::Render> textBases, tilesNow, tilesSoon, bases;
        bool changed { false };
    };
    void wantPage(int page, const std::function<DocumentWorker::Render(int)> &request, PassRenders &pass);
    QList<DocumentWorker::Render> neighbourRenders(int first, int last,
                                                   const std::function<DocumentWorker::Render(int)> &request);
    QList<DocumentWorker::Render> settleRenders(const QList<int> &order);
    ZoomRenders planZoomRenders(int first, int last, int shownFirst, int shownLast,
                                bool viewDone, bool idle,
                                const std::function<DocumentWorker::Render(int)> &request);
    bool keepZoomRender(int page, int zoom, int version, const QRect &area, const QImage &image);
    void trimLevels(const QList<int> &path, int first, int last);
    QHash<int, int>      m_wholeRenderMs;
    QSet<int>            m_slowToPatch;
#ifdef OPENPDF_MOBILE
    int                  m_slowPatches { 0 };  // in a row
#endif

    static constexpr int kSlowPatchMs = 40;
    // A page rendered on every key on the window's thread must take less than a frame.
    static constexpr int kSyncRenderMs = 16;
    // Renders of the edited page without the edit's text, and of that text
    // alone, carry these plus their zoom.
    static constexpr int kTextBaseTag  = 1000000;
    static constexpr int kTextLayerTag = 2000000;
    static constexpr int kDragTextTag  = 3000000;
    static constexpr int kDragBaseTag  = 4000000;
    static constexpr int kLiftBaseTag  = 5000000;
    /// The page being edited rendered once without the edit's text, which is laid over it.
    struct TextBase {
        int page = -1;
        int zoom = 0;
        int version = -1;
        QList<EditSession::Edit> state;
        QImage image;
        QRect  drawn;
        int    shown = -1;
#ifdef OPENPDF_MOBILE
        QRect  area;  // of a tiled page, in its pixels
#endif
    };
    TextBase m_textBase;
    TextBase m_textAsked;
    bool layersText(int page) const;
    bool textBaseReady(int page) const;
    DocumentWorker::Render askTextBase(int page);
    DocumentWorker::Render askTextLayer(int page);
    void layText(int page, const QRect &pixels, const QImage &layer, int version);
#ifdef OPENPDF_MOBILE
    void wantTextOnTiles(int page, const std::function<DocumentWorker::Render(int)> &request, PassRenders &pass);
    void layTextOnTiles(QLabel *lbl, int page, const QRect &pixels, const QImage &layer, int version);
#endif

    /// The state the renders of the edited page show; a newer one waits until they are on screen.
    struct EditRender { int page = -1; int version = 0; std::shared_ptr<const EditSession> state; bool newer = false; };
    EditRender m_editRender;
    std::shared_ptr<const EditSession> editRenderState(int page, int version);
    EditSession renderedState(int page, int version) const;
    bool showsVersion(int page, int version) const;

    /// The text of a box being moved, shown as a picture that follows the frame over the page rendered once without it.
    struct DragText {
        int page = -1;
        int zoom = 0;
        int id = 0;
        QList<EditSession::Edit> start;
        QList<EditSession::Edit> without;
        QPointF delta;
        QRect   pixels;
        QImage  image;
        QImage  base;
        bool    stripped = false;
        bool    ending = false;
        QPointer<QLabel> picture;
        QElapsedTimer since;
    };
    DragText m_drag;
    bool     m_draggingText { false };
    QTimer  *m_dragTimer { nullptr };
    void followDrag(int page, QList<EditSession::Edit> &edits);
    void beginDrag(int page, const QPointF &delta);
    void prepareDrag();
    QTimer  *m_prepareDragTimer { nullptr };
    void finishDrag();
    void giveTextBack();
    void clearDrag();
    void placeDragPicture();
    void checkDrag();
    bool shownMatchesState(int page) const;
    QList<DocumentWorker::Render> askDragRenders() const;
    /// A picture's place rendered without it, ready before the picture is taken out.
    struct LiftBase {
        int page = -1;
        int zoom = 0;
        int id = 0;
        int version = -1;
        std::shared_ptr<const EditSession> state;
        QRect  pixels;
        QImage base;
        bool   awaited = false;
        int    kin = 0;
    };
    LiftBase m_lift;
    LiftBase m_place;
    QTimer  *m_placeWait { nullptr };
    int      m_placeLoaded { -1 };
    int      m_placeMs { 0 };
    struct PlaceAsked { int id; int page; QRectF box; QRect pixels; int kin; };
    QList<PlaceAsked> m_placesAsked;
    void prepareArea(LiftBase &slot, int page, const QRectF &pdfBox, std::shared_ptr<const EditSession> state, int kin);
    struct { int page = -1; int version = -1; int kin = 0; } m_liftedKin;
    bool preparedFor(int page, const LiftBase &prepared) const;
    bool layIn(int page, const LiftBase &prepared);
    QList<DocumentWorker::Render> askLiftRenders() const;
    void takeLiftRender(int zoom, int version, const QImage &image, int milliseconds);
    bool showLifted(int page);
    void takeDragRender(int zoom, int version, const QImage &image);
    void stripDragText();
    PageTiles            m_tiles;

    /// Where a tiled page's capped base still shows an older state.
    struct Stale { QRect area; };
    QHash<int, Stale>    m_staleBase;
    QTimer              *m_staleBaseTimer { nullptr };
    struct HeldTile { int page; int zoom; int version; QRect area; QImage image; };
    QList<HeldTile>      m_heldTiles;
    QTimer              *m_holdTimer { nullptr };
    QElapsedTimer        m_holdSince;
    bool                 m_releasing { false };
    QSet<int>            m_inexact;
    QTimer              *m_settleTimer { nullptr };
    QTimer              *m_refreshTimer { nullptr };
    QSet<int>            m_refreshQueue;
    bool                 m_settling { false };
    QHash<int, QList<QRect>> m_settleLeft;
    void settled(int page, const QRect &part);
    int                  m_versionCounter { 0 };
    QSet<int>            m_pending;

    QRect   m_visibleRect;
    QPoint  m_scrollDirection;
    QTimer *m_renderTimer { nullptr };

    /// Stores the persistent erase area for one page.
    struct Blank { int page = -1; QRectF bounds; QList<QRectF> rects; QColor paper; };
    Blank m_blank;

    struct Preview { int page = -1; QList<EditSession::Edit> edits; };
    Preview m_preview;

    struct GridItem { QFrame *card; QLabel *thumb; QLabel *label; QPixmap original; };
    QList<GridItem>       m_gridItems;
    QHash<QObject *, int> m_gridCardIndex;
    bool                  m_gridActive { false };

    int                   m_gridGeneration { 0 };
    QRect m_gridVisible;
    void renderGrid();
    void showThumbnail(int index, int generation, const QImage &image);

    int m_pageCount { 0 };
    int m_zoom      { 100 };
    int    m_zoomStep   { 10 };
    int    m_zoomDirection { 1 };
    bool   m_levelShown { false };
    bool   m_editMode   { false };
    int    m_zoomWanted { 0 };
    QPoint m_zoomAnchor;

    PdfRenderer    *m_renderer { nullptr };
    EditSession    *m_session  { nullptr };
    DocumentWorker *m_worker   { nullptr };
};
