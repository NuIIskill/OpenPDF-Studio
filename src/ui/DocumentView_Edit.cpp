

#include "ui/DocumentView.hpp"
#include "ui/edit/EditNotice.hpp"
#include "ui/edit/InlineEditor.hpp"

#include "app/PdfPwStore.hpp"
#include "engine/document/DocumentSource.hpp"
#include "engine/edit/InkMetrics.hpp"
#include "app/SafeWrite.hpp"
#include "ui/view/DocumentInfoLoader.hpp"
#ifndef OPENPDF_MOBILE
#include "ui/view/DocumentTouch.hpp"
#endif
#include "ui/view/ProtectionLayer.hpp"
#include "ui/view/ImageAnnotation.hpp"
#include "ui/view/AnnotationLoader.hpp"
#include "ui/view/ImageAnnotationLayer.hpp"
#include "ui/view/LinkAnnotationLayer.hpp"
#include "ui/view/LoadingSpinner.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/draw/DrawingLayer.hpp"
#include "ui/forms/FormFieldPanel.hpp"
#include "ui/forms/FormLayer.hpp"
#include "ui/redact/RedactionLayer.hpp"
#include "ui/edit/TextToolInput.hpp"
#include "ui/view/StepMark.hpp"
#include "ui/view/HoldKeys.hpp"
#include "ui/view/HoverHighlight.hpp"
#include "ui/view/FindController.hpp"
#include "ui/view/PageLayoutEngine.hpp"
#include "ui/view/PageOverlay.hpp"
#include "ui/view/DigitalSignatureLayer.hpp"
#include "ui/view/SignaturePlacement.hpp"
#include "ui/view/ScrollBarReach.hpp"
#include "ui/view/SignatureStatusLayer.hpp"
#include "ui/view/SmoothScroll.hpp"
#include "ui/view/ZoomController.hpp"
#include "ui/view/TextSelectionController.hpp"
#ifndef OPENPDF_MOBILE
#include "ui/widgets/FingerScroll.hpp"
#endif
#include "ui/widgets/PasswordDialog.hpp"

#include <QFileInfo>

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFrame>
#include <QRubberBand>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QCursor>
#include <QScrollBar>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPalette>
#include <QPainter>
#include <QApplication>
#ifdef OPENPDF_MOBILE
#  include <QInputMethod>
#endif
#include <QClipboard>
#include <QTextEdit>
#include <QStyle>
#include <QTimer>
#include <QDebug>
#include <QMap>
#include <QFileDialog>
#include <QFontMetrics>
#include <QMenu>
#include <QRegularExpression>
#include <QUndoCommand>
#include <QStringList>
#include <QKeyEvent>
#include <algorithm>
#include <limits>

DocumentView::DocumentView(QWidget *parent)
    : QScrollArea(parent)
    , m_src(std::make_unique<DocumentSource>())
    , m_undoStack(new QUndoStack(this))
{
    buildCanvas();
    createLayers();
    createEngine();
    createEditor();
    connectEditing();
}

void DocumentView::buildCanvas()
{
    setObjectName(QStringLiteral("DocumentView"));
#ifndef OPENPDF_MOBILE
    FingerScroll::leaveOut(this);
#endif
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    setAlignment(Qt::AlignCenter);
    setAcceptDrops(true);

    m_canvas = new QWidget(this);
    m_canvas->setObjectName(QStringLiteral("DocumentCanvas"));
    // Filling its own background makes the canvas opaque, so scrolling moves
    // what is on screen and paints only the strip that comes into view.
    m_canvas->setAutoFillBackground(true);

    m_layout = new QVBoxLayout(m_canvas);
    m_layout->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_layout->setContentsMargins(40, 40, 40, 40);
    m_layout->setSpacing(20);

    m_startPage = new QWidget(m_canvas);
    m_startPage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *start = new QVBoxLayout(m_startPage);
    start->setContentsMargins(0, 0, 0, 0);
    start->setSpacing(32);
    start->addStretch(1);
    m_dropHint = new QLabel(tr("Drop a document here or click a tab to open"), m_startPage);
    m_dropHint->setObjectName(QStringLiteral("DropHint"));
    m_dropHint->setAlignment(Qt::AlignCenter);
    start->addWidget(m_dropHint);
    start->addStretch(1);
    m_layout->addWidget(m_startPage);

    setWidget(m_canvas);

    m_gridCanvas = new QWidget();
    m_gridCanvas->setObjectName(QStringLiteral("GridCanvas"));

    // The scroll bars exist before setObjectName() above, so the stylesheet
    // rules keyed on "#DocumentView" were already cached as not matching.
    for (QWidget *bar : { static_cast<QWidget *>(verticalScrollBar()),
                          static_cast<QWidget *>(horizontalScrollBar()) }) {
        bar->style()->unpolish(bar);
        bar->style()->polish(bar);
    }

    connect(verticalScrollBar(), &QScrollBar::valueChanged,
            this, [this]() { reportCurrentPage(); syncVisibleRect(); });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged,
            this, [this]() { syncVisibleRect(); });

    viewport()->installEventFilter(this);
    m_canvas->installEventFilter(this);
    m_rubberBand = new QRubberBand(QRubberBand::Rectangle, viewport());
    retranslateUi();
}

void DocumentView::createLayers()
{
    m_selection = new TextSelectionController(this, this);
    connect(m_selection, &TextSelectionController::focusRequested,
            this, [this]() { setFocus(Qt::MouseFocusReason); });

    m_holdKeys = new HoldKeys(this);
    connect(m_holdKeys, &HoldKeys::shiftChanged, this, [this](bool held) {
        m_textInput->setShift(held);
        Q_EMIT hintChanged(held ? shiftHint() : QString());
    });

    m_find = new FindController(this, viewport(), m_src.get(), this);
    m_info = new DocumentInfoLoader(this);
    connect(m_find, &FindController::matchActivated,
            this, &DocumentView::scrollToSearchMatch);

    m_imageLayer = new ImageAnnotationLayer(this, this);
    m_imageLayer->setRubberBand(m_rubberBand);
    connect(m_holdKeys, &HoldKeys::shiftChanged, m_imageLayer, &ImageAnnotationLayer::setShift);
    connect(m_imageLayer, &ImageAnnotationLayer::pageNeedsRerender,
            this, &DocumentView::rerenderPage);
    connect(m_imageLayer, &ImageAnnotationLayer::takeAhead, this,
            [this](int page, const QRectF &box, std::shared_ptr<const EditSession> without) {
        m_layoutEngine->prepareLift(page, box, std::move(without));
    });
    connect(m_imageLayer, &ImageAnnotationLayer::placeAhead, this,
            [this](int page, const QRectF &box, std::shared_ptr<const EditSession> placed) {
        m_layoutEngine->preparePlace(page, box, std::move(placed));
    });
    connect(m_imageLayer, &ImageAnnotationLayer::imageAdded, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::ImageInserted, page });
    });
    connect(m_imageLayer, &ImageAnnotationLayer::imageRemoved, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::ImageRemoved, page });
    });
    connect(m_imageLayer, &ImageAnnotationLayer::imageChanged, this,
            [this](int page, const QString &what, int fromPage) {
        m_journal.recordChange({ DocumentHistory::Kind::ImageChanged, page, 1, fromPage + 1, what });
    });
    m_signaturePlacement = new SignaturePlacement(this, this, this);
    connect(m_signaturePlacement, &SignaturePlacement::placed,
            m_imageLayer, &ImageAnnotationLayer::placeInRect);
    m_linkLayer = new LinkAnnotationLayer(this, this);
    connect(m_linkLayer, &LinkAnnotationLayer::pageNeedsRerender,
            this, &DocumentView::rerenderPage);
    connect(m_linkLayer, &LinkAnnotationLayer::jumpRequested,
            this, &DocumentView::goToPage, Qt::QueuedConnection);
    connect(m_linkLayer, &LinkAnnotationLayer::linkAdded,
            this, [this](int page, int count) {
        m_journal.recordChange({ DocumentHistory::Kind::LinkAdded, page, count });
    });
    connect(m_linkLayer, &LinkAnnotationLayer::linkEdited, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::LinkEdited, page });
    });
    connect(m_linkLayer, &LinkAnnotationLayer::linkRemoved, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::LinkRemoved, page });
    });
    m_noteLayer = new NoteLayer(this, this);
    m_noteLayer->setSelection(m_selection);
    connect(m_noteLayer, &NoteLayer::pageNeedsRerender, this, &DocumentView::rerenderPage);
    connect(m_noteLayer, &NoteLayer::undoRequested, this, &DocumentView::undo);
    connect(m_noteLayer, &NoteLayer::notesChanged,
            this, &DocumentView::notesChanged);
    connect(m_noteLayer, &NoteLayer::noteActivated, this,
            [this](const QString &id, int page) {
        if (QWidget *marker = m_noteLayer->marker(id)) ensureWidgetVisible(marker, 80, 160);
        else goToPage(page);
        Q_EMIT noteSelected(id);
    });
    connect(m_noteLayer, &NoteLayer::noteAdded, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::NoteAdded, page });
    });
    connect(m_noteLayer, &NoteLayer::noteEdited, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::NoteEdited, page });
    });
    connect(m_noteLayer, &NoteLayer::noteRemoved, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::NoteRemoved, page });
    });
    m_drawingLayer = new DrawingLayer(this, this);
    connect(m_drawingLayer, &DrawingLayer::pageNeedsRerender,
            this, &DocumentView::rerenderPage);
    connect(m_drawingLayer, &DrawingLayer::strokeAdded, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::DrawingAdded, page });
    });
    connect(m_drawingLayer, &DrawingLayer::strokesRemoved, this, [this](int page) {
        m_journal.recordChange({ DocumentHistory::Kind::DrawingRemoved, page });
    });
}

void DocumentView::createEngine()
{
    connect(m_undoStack, &QUndoStack::indexChanged, this,
            [this] { m_journal.undoStackChanged(); });

    m_layoutEngine = new PageLayoutEngine(m_canvas, m_layout, m_gridCanvas, this);
    m_stepMark = new StepMark(this, this, [this](int page) {
        return m_layoutEngine->busy() || !m_layoutEngine->showsLatest(page);
    });
    m_annotations  = new AnnotationLoader(m_linkLayer, m_noteLayer, this);
    m_spinner      = new LoadingSpinner(viewport());
    connect(m_layoutEngine, &PageLayoutEngine::busyChanged,
            m_spinner, &LoadingSpinner::setBusy);
    connect(m_layoutEngine, &PageLayoutEngine::pageShown, m_imageLayer, &ImageAnnotationLayer::pageShown);
    connect(m_layoutEngine, &PageLayoutEngine::placeRendered, m_imageLayer, &ImageAnnotationLayer::placeRendered);

    m_zoomCtl = new ZoomController(this, this, m_layout, m_layoutEngine, this);
    connect(m_zoomCtl, &ZoomController::zoomChanged,
            this, &DocumentView::zoomChanged);
    connect(m_zoomCtl, &ZoomController::viewportChanged,
            this, &DocumentView::syncVisibleRect);
    connect(m_zoomCtl, &ZoomController::zoomApplied,
            this, &DocumentView::repositionForZoom);

    m_smoothScroll = new SmoothScroll(this, this);
    new ScrollBarReach(verticalScrollBar(), this);
    new ScrollBarReach(horizontalScrollBar(), this);
    m_hover = new HoverHighlight(this, this);
    m_textInput = new TextToolInput(&m_edit, m_hover, m_rubberBand, this, this);

    m_overlays = PageOverlays::createAll(this, this);
    m_signatureLayer = new DigitalSignatureLayer(this, this);
    m_overlays.append(m_signatureLayer);
    m_protectionLayer = new ProtectionLayer(this);
    m_overlays.append(m_protectionLayer);
    m_overlays.append(new SignatureStatusLayer(this, m_info, this));
    m_redactionLayer = new RedactionLayer(this, this);
    m_overlays.append(m_redactionLayer);
    m_formLayer = new FormLayer(this, this);
    m_overlays.append(m_formLayer);
    for (PageOverlay *overlay : std::as_const(m_overlays))
        overlay->setChangeReporter([this](const QString &title, int page) {
            m_journal.recordSideChange(
                { DocumentHistory::Kind::OverlayChanged, page, 1, 0, title });
        });

    connect(m_layoutEngine, &PageLayoutEngine::layoutChanged,
            this, &DocumentView::repositionPageOverlays);
    connect(m_layoutEngine, &PageLayoutEngine::pageActivated, this, [this](int page) {
        setViewMode(ViewMode::Single);
        QMetaObject::invokeMethod(this, [this, page]() {
            if (const QLabel *lbl = m_layoutEngine->pageLabel(page))
                verticalScrollBar()->setValue(lbl->mapTo(m_canvas, QPoint(0, 0)).y() - 40);
        }, Qt::QueuedConnection);
    });
}

void DocumentView::createEditor()
{
    m_session     = new EditSession();
    m_editorFrame = new TextBoxFrame(m_canvas);
#ifndef OPENPDF_MOBILE
    new DocumentTouch(this, m_editorFrame);
#endif
    connect(m_editorFrame, &TextBoxFrame::committed, this, &DocumentView::commitCurrentEdit);
    connect(m_editorFrame, &TextBoxFrame::cancelled,  this, &DocumentView::cancelCurrentEdit);
    connect(m_editorFrame, &TextBoxFrame::changed, this, [this]() {
        m_edit.refreshLivePreview();
    });
    connect(m_editorFrame, &TextBoxFrame::lookChanged, this, [this]() { m_edit.showLook(); });
    connect(&m_edit, &EditController::livePreviewChanged, this,
            [this](int page, const QList<EditSession::Edit> &edits) {
        m_layoutEngine->setPreviewEdits(page, edits);
    });

    connect(m_editorFrame, &TextBoxFrame::moveStarted, this, [this]() {
        // The window of turned text moves alone over the page, the text stays put.
        if (m_edit.activeEditTurned) {
            if (const QLabel *lbl = pageLabel(m_edit.activeEditPage))
                m_edit.placeFramePage(lbl, m_edit.activeEditPage);
        }
        m_layoutEngine->setDraggingText(!m_edit.activeEditTurned || m_editorFrame->paintHidden());
    });
    connect(m_editorFrame, &TextBoxFrame::dragEnded, this, [this]() {
        m_layoutEngine->setDraggingText(false);
        m_edit.activeEditMovedByUser = true;
        m_edit.layBack();
        m_edit.refreshAdvanceMeasure();
        repositionEditorFrame();

        if (m_edit.activeEditSourcePage >= 0 && m_edit.activeEditNeedsBlank)
            rerenderPageWithBlank(m_edit.activeEditSourcePage,
                                  m_edit.activeEditEraseBounds.isNull()
                                      ? m_edit.activeEditOriginalBounds
                                      : m_edit.activeEditEraseBounds);
    });
    connect(m_editorFrame, &TextBoxFrame::boundsChanged, this, [this](const QRectF &inner) {
        if (m_edit.activeEditPage < 0) return;

        // Only a drag carries the box to another page; growing text stays on its own,
        // and turned text on its page.
        auto [pg, lbl] = m_editorFrame->dragging() && !m_edit.activeEditTurned
                             ? pageAtCanvasPos(inner.center().toPoint())
                                                   : std::pair<int, QLabel *>(-1, nullptr);
        if (pg < 0 || !lbl) {
            pg  = m_edit.activeEditPage;
            lbl = pageLabel(pg);
            if (!lbl) return;
        }
        if (pg != m_edit.activeEditPage) {
            m_edit.activeEditPage = pg;

            m_edit.placeFramePage(lbl, pg);
        }
        const qreal scale = PdfRenderer::screenScale(m_zoomCtl->zoom());
        QRectF newBounds(
            (inner.topLeft() - QPointF(lbl->pos())) / scale,
            inner.size() / scale);
        m_edit.clampToPdfPage(pg, newBounds);
        m_edit.takeBounds(newBounds);
        if (m_editorFrame->movingBox() && !m_editorFrame->paintHidden()) m_edit.activeEditWindowPlaced = true;
        m_edit.notifyBoundsChanged();
        if (m_edit.activeEditTurned) QTimer::singleShot(0, this, [this] { m_edit.keepWindowOnPage(); });
        m_layoutEngine->setDraggingText(m_editorFrame->movingBox()
                                        && (!m_edit.activeEditTurned || m_editorFrame->paintHidden()));
        m_edit.refreshLivePreview();
    });
    m_hover->setEditorFrame(m_editorFrame);
}

void DocumentView::connectEditing()
{
    m_selection->setSource(m_src->renderer(), m_src.get());
    m_layoutEngine->setSource(m_src->renderer(), m_session, m_src->worker());
    m_annotations->setSource(m_src->backend(), m_src->worker());
    m_linkLayer->setSource(m_src->backend(), m_session, m_undoStack);
    m_noteLayer->setSource(m_src->backend(), m_session, m_undoStack);
    m_drawingLayer->setSource(m_session, m_undoStack);
    m_formLayer->setSource(m_src->backend(), m_session);

    m_ocrEngine = new OcrEngine();

    m_imageLayer->setSource(m_src->renderer(), m_session);

    m_edit.attach(this, m_src.get(), m_editorFrame, m_zoomCtl, m_hover,
                  m_ocrEngine, m_undoStack);

    m_journal.attach(m_src.get(), m_undoStack, [this] { return documentState(); });
    m_journal.setSession(m_session);
    m_edit.setSession(m_session);
    m_editNotice = new EditNotice(viewport());
    connect(&m_edit, &EditController::noticeWanted, m_editNotice, &EditNotice::offer);
    connect(&m_edit, &EditController::fontSizeChanged,
            this, &DocumentView::editorFontSizeChanged);
    connect(&m_edit, &EditController::fontChanged,
            this, &DocumentView::editorFontChanged);
    connect(&m_edit, &EditController::textColorChanged,
            this, &DocumentView::editorTextColorChanged);
    connect(&m_edit, &EditController::lineSpacingChanged,
            this, &DocumentView::editorLineSpacingChanged);
    connect(&m_edit, &EditController::textBoxPropertiesChanged,
            this, &DocumentView::textBoxPropertiesChanged);
    connect(&m_edit, &EditController::textBoxEditingChanged,
            this, &DocumentView::textBoxEditingChanged);
    connect(&m_edit, &EditController::pageNeedsRerender,
            this, &DocumentView::rerenderPage);
    connect(&m_edit, &EditController::pageNeedsBlank,
            this, &DocumentView::rerenderPageWithBlank);

    connect(&m_edit, &EditController::changeRecorded, this,
            [this](const DocumentHistory::Change &c) { m_journal.recordChange(c); });

    // Notes linked to text go with it while it is carried and when it is put down.
    const auto showFollowing = [this] {
        const auto move = m_edit.textMove();
        if (move) m_noteLayer->showFollowing(move->fromPage, move->from, move->toPage, move->by);
        else      m_noteLayer->showFollowing(-1, {}, -1, {});
    };
    connect(m_editorFrame, &TextBoxFrame::boundsChanged, this, showFollowing);
    connect(m_editorFrame, &TextBoxFrame::dragEnded, this, showFollowing);
    connect(&m_edit, &EditController::textBoxEditingChanged, this, [this](bool active) {
        if (!active) m_noteLayer->showFollowing(-1, {}, -1, {});
    });
    m_edit.setMoveFollower([this](const EditController::TextMove &move, QUndoCommand *step) {
        m_noteLayer->follow(move.fromPage, move.from, move.toPage, move.by, move.lines, step);
    });
}

DocumentView::~DocumentView()
{

    m_undoStack->disconnect(this);

    // The layers watch the canvas and must let go of it while the view is still whole.
    qDeleteAll(std::exchange(m_overlays, {}));
    delete m_signaturePlacement;
    delete m_linkLayer;
    delete m_noteLayer;

    delete m_ocrEngine;

    delete m_session;
}

void DocumentView::setEditMode(bool on)
{
    if (m_editMode == on) return;
    commitCurrentEdit(m_editorFrame->currentText());
    m_textInput->leave();
    m_editMode = on;
    m_layoutEngine->setEditMode(on);
    if (!on) setTool(m_tool);
    else if (m_tool == Tool::Text) m_edit.readScansNear(currentPage());
}

void DocumentView::zoomAt(int percent, const QPoint &viewportAnchor)
{
    m_zoomCtl->zoomAt(percent, viewportAnchor);
}

bool DocumentView::scanUnread(int page) const
{
    const PdfBackend *backend = m_src->backend();
    return backend && m_src->worker() && m_ocrEngine && m_ocrEngine->isReady() && !backend->hasScanText(page)
        && (!backend->hasSelectableText(page) || backend->scanBelowText(page));
}

std::optional<QPoint> DocumentView::gripNear(const QPoint &canvasPos, int reach) const
{
    for (const PageOverlay *overlay : m_overlays)
        if (const auto grip = overlay->gripNear(canvasPos, reach)) return grip;
    return {};
}

void DocumentView::keepClear(int belowHeight)
{
    if (viewportMargins().bottom() != belowHeight) setViewportMargins(0, 0, 0, belowHeight);
}

QRectF DocumentView::editBounds() const
{
    return m_edit.activeEditPage >= 0 ? m_edit.activeEditBounds : QRectF();
}

double DocumentView::editFontSizePt() const
{
    return m_edit.activeEditPage >= 0 ? m_edit.currentEditorFontSizePt : 0.0;
}

QRectF DocumentView::editFrameRect() const
{
    if (m_edit.activeEditPage < 0 || !m_editorFrame->isVisible()) return {};
    const QLabel *lbl = pageLabel(m_edit.activeEditPage);
    if (!lbl) return {};
    const qreal scale = PdfRenderer::screenScale(m_zoomCtl->zoom());
    const QRectF inner = m_editorFrame->innerCanvasRect();
    return QRectF((inner.topLeft() - QPointF(lbl->pos())) / scale,
                  inner.size() / scale);
}

void DocumentView::rerenderPageWithBlank(int page, const QRectF &pdfBoundsPts)
{
    m_layoutEngine->rerenderPageWithBlank(page, pdfBoundsPts, m_edit.activeEditEraseRects,
                                          m_edit.activeEditScanned ? m_edit.currentBgColor : QColor());
}

void DocumentView::discardEditHistory()
{
    m_session->clearSuspended();
    m_session->clear();

    m_imageLayer->clear();
    m_noteLayer->clear();
    m_drawingLayer->clear();
    m_undoStack->clear();
    m_journal.editsDiscarded();
}

void DocumentView::undo()
{
    closeEditorBeforeUndo();
    restoreHistoryState(m_journal.history()->currentIndex() - 1);
}

void DocumentView::redo()
{
    closeEditorBeforeUndo();
    restoreHistoryState(m_journal.history()->currentIndex() + 1);
}

void DocumentView::showStep(bool forward)
{
    const DocumentHistory *history = m_journal.history();
    // An open box is taken first and is the step taken back: its page is watched as it shows now.
    int open = -1;
    if (m_editorFrame->isVisible()) open = m_edit.activeEditPage;
    const int steps = history->count();
    // What only follows the pointer is no change of the step.
    m_textInput->leave();
    m_imageLayer->clearPointerMarks();
    if (open >= 0) m_stepMark->watch(open);
    closeEditorBeforeUndo();

    const int to = history->currentIndex() + (forward ? 1 : -1);
    if (!history->canRestore(to)) {
        m_stepMark->stop();
        return;
    }
    const DocumentHistory::Entry &step = history->entries().at(forward ? to : to + 1);
    // An image taken back from another page shows again on the page it came from.
    const bool back = !forward && step.kind == DocumentHistory::Kind::ImageChanged && step.value > 0;
    const int  page = back ? step.value - 1 : step.page;
    const bool across = step.kind == DocumentHistory::Kind::ImageChanged && step.value > 0;
    if (page != open || history->count() == steps)
        m_stepMark->watch(page, across ? (back ? step.page : step.value - 1) : -1);
    restoreHistoryState(to);
}

bool DocumentView::typingInBox() const
{
    return m_editorFrame->isVisible() && m_editorFrame->editor()->hasFocus();
}

void DocumentView::stepInBox(bool forward)
{
    forward ? m_editorFrame->editor()->redo() : m_editorFrame->editor()->undo();
}

void DocumentView::closeEditorBeforeUndo()
{
    commitCurrentEdit(m_editorFrame->currentText());
}

void DocumentView::keepScroll(const std::function<void()> &closing)
{
    const int x = horizontalScrollBar()->value();
    const int y = verticalScrollBar()->value();
    closing();
    horizontalScrollBar()->setValue(x);
    verticalScrollBar()->setValue(y);

    QTimer::singleShot(0, this, [this, x, y]() {
        horizontalScrollBar()->setValue(x);
        verticalScrollBar()->setValue(y);
    });
}

void DocumentView::commitCurrentEdit(const QString &newText)
{
    keepScroll([this, &newText] { m_edit.commit(newText); });
}

void DocumentView::finishTyping()
{
#ifdef OPENPDF_MOBILE
    // The keyboard holds the last word back until something follows it.
    QGuiApplication::inputMethod()->commit();
#endif
    // What is typed beside the page, a note or a form field's name, counts once its field is left.
    QWidget *field = QApplication::focusWidget();
#ifdef OPENPDF_MOBILE
    // Also called as the app is left, a password half typed into a dialog waits there.
    if (field && field->window() != window()) field = nullptr;
#endif
    if (field && !isAncestorOf(field) && field->testAttribute(Qt::WA_InputMethodEnabled)) field->clearFocus();
    if (FormFieldPanel *panel = FormFieldPanel::instance()) panel->finishTyping();
    if (m_edit.activeEditPage >= 0) commitCurrentEdit(m_editorFrame->currentText());
    m_formLayer->finishTyping();
}

void DocumentView::cancelCurrentEdit()
{
    keepScroll([this] { m_edit.cancel(); });
}

void DocumentView::refreshEditorFontLive()                     { m_edit.refreshFontLive(); }
void DocumentView::setEditorFontFamily(const QString &family)  { m_edit.setFontFamily(family); }
void DocumentView::setEditorBold(bool on)                      { m_edit.setBold(on); }
void DocumentView::setEditorItalic(bool on)                    { m_edit.setItalic(on); }
void DocumentView::setEditorUnderline(bool on)                 { m_edit.setUnderline(on); }
void DocumentView::setEditorFontSize(double ptSize)            { m_edit.setFontSize(ptSize); }
void DocumentView::setEditorTextColor(const QColor &color)     { m_edit.setTextColor(color); }
void DocumentView::setTextBoxProperties(const TextBoxProperties &p) { m_edit.setTextBoxProperties(p); }
void DocumentView::setStartWidget(QWidget *widget)
{
    auto *start = static_cast<QVBoxLayout *>(m_startPage->layout());
    start->insertWidget(start->count() - 1, widget, 0, Qt::AlignHCenter);
    m_dropHint->hide();
}

void DocumentView::setTextBoxDefaults(const TextBoxProperties &p) { m_edit.setTextBoxDefaults(p); }
void DocumentView::setEditorAlignment(Qt::Alignment a) { m_edit.setHorizontalAlignment(a); }
void DocumentView::setEditorListStyle(TextBoxProperties::ListStyle s) { m_edit.setListStyle(s); }
void DocumentView::changeEditorIndent(int delta) { m_edit.changeIndent(delta); }
void DocumentView::setEditorLineSpacing(double multiplier) { m_edit.setLineSpacing(multiplier); }
