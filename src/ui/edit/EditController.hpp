#pragma once

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QString>

#include <functional>
#include <optional>

#include "engine/edit/TextBoxProperties.hpp"
#include "engine/edit/TextLayout.hpp"

class DocumentSource;
class EditCallout;
class TurnedFrame;
class QUndoCommand;
class QUndoStack;
class HoverHighlight;
class OcrEngine;
class PageCanvas;
class TextBoxFrame;
class ZoomController;

#include "engine/historymanager/DocumentHistory.hpp"
#include "ui/edit/EditNotice.hpp"

#include "engine/document/PdfBackend.hpp"
#include "engine/edit/EditSession.hpp"
#include "engine/edit/SourcedText.hpp"
#include "engine/ocr/OcrEngine.hpp"
#include "ui/edit/EditOpener.hpp"

/// State of the one edit that is currently open, plus what the last commit left behind.
class EditController : public QObject
{
    Q_OBJECT

public:
    explicit EditController(QObject *parent = nullptr) : QObject(parent) {}

    void attach(PageCanvas *canvas, DocumentSource *src, TextBoxFrame *frame,
                ZoomController *zoom, HoverHighlight *hover, OcrEngine *ocr,
                QUndoStack *undo)
    { m_canvas = canvas; m_src = src; m_frame = frame; m_zoom = zoom;
      m_hover = hover; m_ocr = ocr; m_undo = undo;
      m_opener.attach(canvas, src, zoom, ocr);
    }

    void setSession(EditSession *session) { m_session = session; m_opener.setSession(session); }
    void forgetScans() { m_opener.forgetScans(); }
    void readScansNear(int page) { m_opener.readScansNear(page); }

    QByteArray encodedEdits() const;
    void       restoreEncodedEdits(const QByteArray &data);

    void refreshFontLive();
    void setFontFamily(const QString &family);
    void setBold(bool on);
    void setItalic(bool on);
    void setUnderline(bool on);

    void setFontSize(double ptSize);
    void setTextColor(const QColor &color);
    void setTextBoxProperties(const TextBoxProperties &properties);
    TextBoxProperties textBoxProperties() const;
    void notifyBoundsChanged();

    void syncBoundsFromFrame();
    void takeBounds(const QRectF &bounds);
    void keepWindowOnPage(std::optional<QPointF> at = std::nullopt);
    QRectF frameRoom(int page) const;

    void refreshAdvanceMeasure();

    void refreshLivePreview();
    void showLook();
    void setTextBoxDefaults(const TextBoxProperties &properties) { defaultBox = properties; }
    void setHorizontalAlignment(Qt::Alignment alignment);
    void setListStyle(TextBoxProperties::ListStyle style);
    void changeIndent(int delta);
    void setLineSpacing(double multiplier);

    void clampToPdfPage(int page, QRectF &r) const;
    void placeFramePage(const QLabel *label, int page);
#ifdef OPENPDF_MOBILE
    bool framePlaced() const;
#endif

    void handleClick(const QPoint &canvasPos);
    void handleFrame(const QPoint &from, const QPoint &to);
    QList<QRect> framedText(const QPoint &from, const QPoint &to);
    void startFrame() { m_opener.forgetFrameLines(); }

    void commit(const QString &newText);

    void cancel();

    /// Where the open edit's text sits on its page and where the user carried it.
    struct TextMove {
        int     fromPage { -1 };
        QRectF  from;
        int     toPage { -1 };
        QPointF by;
        QList<TextLayout::OriginalLine> lines;
    };
    std::optional<TextMove> textMove() const;
    void setMoveFollower(std::function<void(const TextMove &, QUndoCommand *)> follower)
    { m_moveFollower = std::move(follower); }

    /// Copies of one text lying on one spot, the top one first, and where the page draws them.
    struct Stack {
        int        page { -1 };
        QRectF     bounds;
        QList<int> layers;
        int        sourcePage { -1 };
        QRectF     source;
    };
    bool  hasTextOf(int page) const;
    void  readTextOf(int page);
    Stack stackAt(int page, const QPointF &pdfPt) const;
    Stack openStack() const;
    QList<PdfBackend::TextCopy> looksOf(const Stack &stack) const;
    void takeCopy(const QPoint &canvasPos, int layer, const QPoint &globalPos);
    void layBack();

    void createTextFrame(const QRect &viewportDragRect);
    bool pasteBox(const QPoint &canvasPos);
    bool hasTextAt(const QPoint &canvasPos) const;
    bool copyBoxAt(const QPoint &canvasPos);

Q_SIGNALS:

    void fontSizeChanged(double ptSize);
    void fontChanged(const QString &family, bool bold, bool italic,
                     bool underline);
    void textColorChanged(const QColor &color);
    void lineSpacingChanged(double multiplier);
    void textBoxPropertiesChanged(const TextBoxProperties &properties);
    void textBoxEditingChanged(bool active);

    void pageNeedsRerender(int page);

    void pageNeedsBlank(int page, const QRectF &bounds);
    void livePreviewChanged(int page, const QList<EditSession::Edit> &edits);

    void changeRecorded(const DocumentHistory::Change &change);
    void noticeWanted(EditNotice::Kind kind);

public:
    int     activeEditPage { -1 };

    int     activeEditSourcePage { -1 };
    QRectF  activeEditBounds;
    QRectF  activeEditOriginalBounds;
    int     activeEditOriginalPage { -1 };

    QList<QRectF> activeEditEraseRects;
    QRectF        activeEditEraseBounds;

    bool    activeEditNeedsBlank { false };

    bool    activeEditInPlace { false };
    QString activeEditOriginalText;
    QString activeEditOriginalPlain;
    QList<TextLayout::OriginalLine> activeEditOriginalLines;
    bool    activeEditMovedByUser { false };

    QString activeEditPdfText;
    QList<int> activeEditLayers;
    bool    activeEditLaid { false };
    bool    activeEditScanned { false };
    QList<TextLayout::Mark> activeScanMarks;
    double activeScanSpacingPt { 0.0 };
    bool   activeScanFitted { false };

    QString activeEditFieldName;

    QPointF activeEditOriginOffset;

    QPointF activeEditPdfPt;
    bool    activeEditHasOrigin { false };
    bool    activeEditTurned { false };
    bool    activeEditWindowPlaced { false };
    QPointF activeEditTurnPivot;
    bool    scanAskew() const { return activeEditScanned && !activeEditTurned && !qFuzzyIsNull(currentBox.rotationDeg); }

    double  activeEditLineSpacingPt { 0.0 };

    double  currentEditorFontSizePt   { 12.0 };
    bool    editorSizeChangedByUser   { false };
    QColor  currentEditorColor     { 0x11, 0x11, 0x11 };
    bool    editorColorChangedByUser  { false };
    QColor  currentBgColor;

    QString currentEditorFontFamily;
    bool    currentEditorBold   { false };
    bool    currentEditorItalic { false };
    bool    currentEditorUnderline { false };
    bool    editorFamilyChangedByUser { false };
    bool    editorBoldChangedByUser   { false };
    bool    editorItalicChangedByUser { false };
    double  activeEditBaseSizePt      { 12.0 };
    TextBoxProperties currentBox;
    TextBoxProperties defaultBox;

    int    lastCommittedPage { -1 };
    QRectF lastCommittedOrigBounds;

    QList<EditSession::Edit> undoSnapBefore;

private:
    /// How the open edit looks; one that still looks as it did when opened closes without a change.
    struct Look {
        int     page { -1 };
        QString family;
        bool    bold { false };
        bool    italic { false };
        bool    underline { false };
        double  sizePt { 0.0 };
        QColor  color;
        QRectF  bounds;
        TextBoxProperties box;
        bool    familyChanged { false };
        bool    boldChanged { false };
        bool    italicChanged { false };
        bool    colorChanged { false };
        QList<TextLayout::Mark> marks;

        bool sameStyle(const Look &o) const;
    };
    Look currentLook() const;
    Look m_presented;

    bool openedAll(const std::function<bool(const TextLayout::Appearance &)> &has,
                   bool boxHad) const;
    bool markSelection(const TextLayout::Mark &mark);
    void unmark(const TextLayout::Mark &fields);
    void emitLineSpacing();
    QList<TextLayout::Appearance> m_opened;
    QList<EditSession::Edit>      m_rest;
    QList<EditSession::Edit>      m_asFound;
    bool                          m_fromPage { false };
    bool                              m_hasUnit { false };
    EditSession::Edit                 m_unit;
    QList<QList<TextLayout::Source>>  m_unitSources;
    QList<QList<TextLayout::Mark>>    m_unitMarks;
    TextLayout::Appearance        m_shown;

    int    m_metricsPage { -1 };
    QRectF m_metricsBounds;
    bool   m_refreshingMetrics { false };

    void openAt(const QPoint &from, const QPoint &to, bool framed);
    void openTarget(const EditTarget &t);
    bool pasteLaid(int page, const QLabel *label, const QPoint &canvasPos, const SourcedText::Box &box);
    void hideFrame();
    void resizeText(double ptSize);
    QString documentKey() const;
    void presentEditor(const EditTarget &t);
    void takeEraseRects(const EditTarget &t);
    void takeOriginalLines(const EditTarget &t);
    void giveCharStyles(const EditTarget &t);
    QTransform turnToShown() const;
    void showTurnedFrame(const std::optional<EditSession::Edit> &window);

    EditSession::Edit makeSessionEdit(int page, const QRectF &bounds,
                                      const QRectF &sourceRect,
                                      const QString &text) const;
    bool closeUntouched(const QString &newText, int page, int srcPage, const QRectF &bounds);
    void addBlanks(const std::optional<EditSession::Edit> &merged, const std::optional<EditSession::Edit> &left,
                   int srcPage, bool needBlank, const QRectF &eraseAt);
    std::optional<EditSession::Edit> mergedFrameEdit(const QString &text) const;
    int  copiesIn(int page, const QRectF &area) const;
    void joinCopies();
    /// How the rest of a line follows a replaced part: its shift and the space kept between two words.
    struct Tail {
        double        shift { 0.0 };
        QString       spaces;
        QList<double> spaceX;
    };
    Tail tailAfter(const TextLayout::OriginalLine &line, int first, int end, const TextLayout::OriginalLine &f,
                   const QString &part, double from, double oldWidth, double newWidth) const;
    EditSession::Edit unitWith(const QList<TextLayout::OriginalLine> &lines,
                               const QList<QList<TextLayout::Source>> &sources,
                               const QList<QList<TextLayout::Mark>> &marks) const;

    EditSession *m_session { nullptr };
    QUndoStack  *m_undo    { nullptr };
    EditOpener   m_opener;
    std::function<void(const TextMove &, QUndoCommand *)> m_moveFollower;
    PageCanvas     *m_canvas { nullptr };
    DocumentSource *m_src    { nullptr };
    TextBoxFrame   *m_frame  { nullptr };
    ZoomController *m_zoom   { nullptr };
    HoverHighlight *m_hover  { nullptr };
    OcrEngine      *m_ocr    { nullptr };
    TurnedFrame    *m_turned { nullptr };
    EditCallout    *m_callout { nullptr };
    QPointF         m_windowFromText;
};
