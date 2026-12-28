#pragma once

#include <functional>

#include <QHash>
#include <QPixmap>
#include <QScrollArea>
#include <QUndoStack>

#include <memory>

QT_BEGIN_NAMESPACE
class QContextMenuEvent;
class QMouseEvent;
class QLabel;
class QVBoxLayout;
class QRubberBand;
class QFrame;
QT_END_NAMESPACE

class DigitalSignatureLayer;
class DocumentInfoLoader;
class ProtectionLayer;
class FormLayer;
class RedactionLayer;
struct SignatureAppearance;
class ImageAnnotationLayer;
class SignaturePlacement;
class LinkAnnotationLayer;
class AnnotationLoader;
class LoadingSpinner;
class NoteLayer;
class DrawingLayer;
class PageOverlay;
class PageLayoutEngine;
class HoldKeys;
class StepMark;
class TextToolInput;
class HoverHighlight;
class FindController;
class TextSelectionController;
class SmoothScroll;
class ZoomController;

#include "engine/historymanager/DocumentJournal.hpp"
#include "engine/sign/SignatureManager.hpp"
#include "engine/document/PdfBookmark.hpp"
#include "engine/document/WriteGrant.hpp"
#include "ui/view/WriteGate.hpp"
#include "engine/document/DocumentSource.hpp"
#include "engine/document/ProtectionWriter.hpp"
#include "ui/edit/EditController.hpp"
#include "engine/historymanager/DocumentHistory.hpp"
#include "engine/ocr/OcrEngine.hpp"
#include "engine/export/DocxExporter.hpp"
#include "engine/export/DocumentExporter.hpp"
#include "ui/view/PageCanvas.hpp"
#include "ui/notes/Note.hpp"
#include "ui/draw/DrawTool.hpp"

#include "engine/render/PdfRenderer.hpp"
#include "engine/edit/EditSession.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "engine/edit/TextBlock.hpp"
#include "engine/edit/ContentModel.hpp"
#include <memory>

class DocumentView : public QScrollArea, public PageCanvas
{
    Q_OBJECT

public:
    enum class Tool     { Select, Pan, Text, Comment, Draw, Image, Attach };
    enum class ViewMode { Single, Grid };

    explicit DocumentView(QWidget *parent = nullptr);
    ~DocumentView() override;

    bool   openFile(const QString &path, const QString &suggestedPath = QString());

    bool   openWorkingCopy(const QString &contentPath, const QString &targetPath,
                           const DocumentHistory::Change &change = {},
                           const QString &suggestedPath = QString());
    bool   removeSignature(const QString &field);
    void   clearDocument();
    void   setZoom(int percent);
    void   zoomAt(int percent, const QPoint &viewportAnchor);
    void   zoomSharply(int percent);
    int    zoomPercent() const;
    void   setZoomSettings(int step, bool ctrlWheel, bool toPointer,
                           const QString &wheelAction);
    void   setTool(Tool tool);

    void   setActiveToolId(const QString &toolId);
    QString activeToolId() const { return m_activeToolId; }
    void   setEditMode(bool on);
    void   setViewMode(ViewMode mode);
    bool   saveToFile(const QString &path);
    bool   writeRecoveryCopy(const QString &path);
    WriteGrant newWorkingCopy() const;
    void   writeRecoveryCopyInBackground(const QString &path,
                                         const std::function<void(bool)> &done);
    void   retranslateUi();
    void   refreshTheme();

    void   setEditorFontSize(double ptSize);

    void   setEditorTextColor(const QColor &color);

    void   setEditorFontFamily(const QString &family);
    void   setEditorBold(bool on);
    void   setEditorItalic(bool on);
    void   setEditorUnderline(bool on);
    void   setTextBoxProperties(const TextBoxProperties &properties);
    void   setTextBoxDefaults(const TextBoxProperties &properties);
    void   setStartWidget(QWidget *widget);
    void   setEditorAlignment(Qt::Alignment alignment);
    void   setEditorListStyle(TextBoxProperties::ListStyle style);
    void   changeEditorIndent(int delta);
    void   setEditorLineSpacing(double multiplier);
    void   setDrawTool(DrawTool tool);
    void   setDrawColor(const QColor &color);
    void   setDrawWidth(qreal widthPt);
    void   placeSignature(const QImage &image);
    void   placeSignatureField(const QImage &preview,
                               std::function<void(int page, const QRectF &pdfBounds)> onPlaced);
    void   addDigitalSignature(const SignRequest &request, const SignatureAppearance &appearance);
    SignError signatureError() const;
    QString   saveRefusal() const;

    QString     currentFile()      const { return m_journal.currentFile(); }

    QString     contentFile()      const { return m_src->contentPath(); }

    QString     suggestedSavePath() const { return m_journal.suggestedPath(); }

    QString     displayName() const;
    DocumentInfoLoader *documentInfo() const { return m_info; }
    void setProtection(const PdfProtection &protection);
    const std::optional<PdfProtection> &pendingProtection() const;
    DocumentInfo::Permissions permissions() const;
    bool        unlockPermissions(const QString &ownerPassword);
    QString     permissionsPassword() const;
    int         pageCount()        const override { return m_src->pageCount(); }

    int         currentPage()      const;

    void        goToPage(int page);
    const QList<PdfBookmark> &bookmarks() const { return m_bookmarks; }
    void        setBookmarks(const QList<PdfBookmark> &bookmarks);
    bool        bookmarkEditingAvailable() const;
    ViewMode    viewMode()         const { return m_viewMode; }
    QUndoStack *undoStack()        const { return m_undoStack; }

    void        undo();
    void        redo();
    void        showStep(bool forward);
    bool        typingInBox() const;
    void        stepInBox(bool forward);
    QRectF editBounds() const;
    QRectF editFrameRect() const;
    double editFontSizePt() const;

    const DocumentHistory *history() const { return m_journal.history(); }

    bool        restoreHistoryState(int index);
    void        clearHistory();
    bool        writeTimeline(const QString &path);
    bool        adoptTimeline(const QString &path);
    bool        resumeTimeline(const QString &archive, const QString &target);
#ifdef OPENPDF_MOBILE
    bool        hasUnsavedEdits()  const { return m_unsent || m_journal.hasUnsavedEdits(); }
    // Saved here, but the document it came from did not take it.
    void        setUnsent(bool on) { m_unsent = on; }
#else
    bool        hasUnsavedEdits()  const { return m_journal.hasUnsavedEdits(); }
#endif
    bool        hasEditsBesideSignatures() const;
    const QList<PageOverlay *> &overlays() const { return m_overlays; }
    bool        pdfRenderingAvailable() const;
    QList<DocxPage> allPageContent(const QList<int> &pages, const DocxExportOptions &options,
                                   const std::function<bool(int, int)> &progress = {});
    bool exportPagesToImages(const QString &outputPath, int quality = 85,
                             const QList<int> &pages = {},
                             const std::function<bool(int, int)> &progress = {});
    void setBusy(bool busy);

    void        rerenderPage(int page);

    QString     selectedText() const;
    bool        hasTextAt(const QPoint &canvasPos) const { return m_edit.hasTextAt(canvasPos); }
    bool        scanUnread(int page) const;
    DocumentWorker *worker() const { return m_src->worker(); }
    std::optional<QPoint> gripNear(const QPoint &canvasPos, int reach) const;
    void        keepClear(int belowHeight);
    void        linkSelection();
    void        copySelectedText();
#ifdef OPENPDF_MOBILE
    void        finishTyping();
#endif
    void        openFind();
    QList<NoteData> notes() const;
    NoteLayer *noteLayer() const { return m_noteLayer; }
    void selectNote(const QString &id);
    void updateNote(const QString &id, const QString &title, const QString &text);
    void deleteNote(const QString &id);
    void setNotePinned(const QString &id, bool pinned);

    QWidget *canvasWidget()   const override { return m_canvas; }
    QLabel  *pageLabel(int page) const override;
    int      pageLabelCount() const override;
    qreal    screenScale()    const override;
    std::pair<int, QLabel *> pageAtCanvasPos(const QPoint &canvasPos) const override;

Q_SIGNALS:
    void fileOpened(const QString &path, int pageCount);

    void fileDropped(const QString &path);
    void pageChanged(int current, int total);
    void viewModeChanged(ViewMode mode);
    void zoomChanged(int percent);

    void editorFontSizeChanged(double ptSize);

    void editorFontChanged(const QString &family, bool bold, bool italic,
                           bool underline);
    void editorTextColorChanged(const QColor &color);
    void editorLineSpacingChanged(double multiplier);
    void textBoxPropertiesChanged(const TextBoxProperties &properties);
    void textBoxEditingChanged(bool active);
    void bookmarkDataChanged();
    void notesChanged(const QList<NoteData> &notes);
    void noteSelected(const QString &id);
    void hintChanged(const QString &text);
    void toolResetRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *e) override;
    bool pressOnPage(QMouseEvent *me, const QPoint &cvsPos, bool textTool);
    bool contextMenuOnPage(QContextMenuEvent *ce, const QPoint &cvsPos);
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void changeEvent(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:

    void   rerenderPageWithBlank(int page, const QRectF &pdfBoundsPts);

    QString shiftHint() const;

    QRect  visibleCanvasRect() const;
    void   syncVisibleRect();

    void   repositionForZoom();
    void   repositionEditorFrame();

    void   repositionPageOverlays();
    void   scrollToSearchMatch(int page, const QRectF &bounds);

    DocumentExporter::Sources exportSources() const;

    void   showGeneralContextMenu(const QPoint &globalPos);

    int    firstVisiblePage() const;

    void   closeEditorBeforeUndo();

    void   buildCanvas();
    void   createLayers();
    void   createEngine();
    void   createEditor();
    void   connectEditing();
    void   keepScroll(const std::function<void()> &closing);
    void   commitCurrentEdit(const QString &newText);
    void   cancelCurrentEdit();

    struct EditOpen;

    bool   resolveEditTarget(const QPoint &canvasPos, EditOpen &o);

    void   applyEditTargetBounds(EditOpen &o);

    void   chooseEditorFont(EditOpen &o);

    void   anchorEditOrigin(EditOpen &o);

    void   fitEditHeight(EditOpen &o);

    void   sampleEditColors(EditOpen &o);

    void   fitEditWidth(EditOpen &o);

    void   presentEditor(EditOpen &o);

    DocumentSource::PasswordAsker askPassword();

    void   resetContentProvider();

    void   refreshEditorFontLive();

    void reportCurrentPage();
    void scrollToPage(int page, bool allowRetry);

    bool   openContent(const QString &path, const QString &suggestedPath,
                       const DocumentHistory::Change &change);

    DocumentHistory::DocumentState documentState() const;
    void   applyState(const DocumentHistory::DocumentState &state);

    QWidget     *m_canvas    { nullptr };
    QVBoxLayout *m_layout    { nullptr };
    QWidget     *m_startPage { nullptr };
    QLabel      *m_dropHint  { nullptr };
    QRubberBand *m_rubberBand{ nullptr };

    PageLayoutEngine *m_layoutEngine { nullptr };

    ImageAnnotationLayer *m_imageLayer { nullptr };
    SignaturePlacement   *m_signaturePlacement { nullptr };
    DigitalSignatureLayer *m_signatureLayer { nullptr };
    LinkAnnotationLayer  *m_linkLayer  { nullptr };
    NoteLayer            *m_noteLayer  { nullptr };
    AnnotationLoader     *m_annotations { nullptr };
    LoadingSpinner       *m_spinner    { nullptr };
    DrawingLayer         *m_drawingLayer { nullptr };

    HoverHighlight *m_hover { nullptr };
    HoldKeys       *m_holdKeys { nullptr };
    StepMark       *m_stepMark { nullptr };
    TextToolInput  *m_textInput { nullptr };

    QList<PageOverlay *> m_overlays;

    ViewMode  m_viewMode   { ViewMode::Single };
    QWidget  *m_gridCanvas { nullptr };

    std::unique_ptr<DocumentSource> m_src;

    DocumentJournal m_journal;

    QList<PdfBookmark> m_bookmarks;
    bool               m_bookmarksDirty { false };

    int     m_lastReportedPage { -1 };
    Tool    m_tool      { Tool::Select };
    QString m_activeToolId;
    bool    m_editMode  { false };

    ZoomController *m_zoomCtl { nullptr };
    SmoothScroll   *m_smoothScroll { nullptr };


    TextSelectionController *m_selection { nullptr };

    FindController *m_find { nullptr };

    DocumentInfoLoader *m_info { nullptr };
    ProtectionLayer    *m_protectionLayer { nullptr };
    RedactionLayer     *m_redactionLayer { nullptr };
    FormLayer          *m_formLayer { nullptr };
    WriteGate           m_writeGate;


    EditController m_edit;

    QUndoStack *m_undoStack      { nullptr };

    OcrEngine *m_ocrEngine { nullptr };
#ifdef OPENPDF_MOBILE
    bool m_unsent { false };
#endif

    void discardEditHistory();

    QString stageDocument(const QString &path);
    bool    writeEditsAndWait(const QString &staging);
    bool    finishStaging(const QString &staging, bool conform);

    bool detachSourceFrom(const QString &saveTarget);
    QString copyContent(const QString &path) const;

    EditSession  *m_session     { nullptr };
    TextBoxFrame *m_editorFrame { nullptr };
    EditNotice   *m_editNotice  { nullptr };
};
