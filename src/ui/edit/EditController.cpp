#include "ui/edit/EditController.hpp"
#include "ui/edit/EditCallout.hpp"
#include "ui/edit/TurnedFrame.hpp"

#include <QTimer>

#include "ui/view/PageCanvas.hpp"

#include "engine/document/DocumentSource.hpp"
#include "engine/edit/EditCodec.hpp"
#include "engine/document/PdfBackend.hpp"
#include "engine/render/PdfRenderer.hpp"
#include "engine/edit/SourcedText.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/view/HoverHighlight.hpp"
#include "ui/view/ZoomController.hpp"

#include <QApplication>
#include <QLabel>
#include <cmath>
#include <QUndoStack>

/// Stores undo/redo snapshots for a text edit command.
class EditUndoCmd : public QUndoCommand
{
    EditSession              *m_session;
    EditController           *m_ctl;
    int                       m_srcPage, m_dstPage;
    QList<EditSession::Edit>  m_before, m_after;
    bool                      m_firstRedo { true };
public:
    EditUndoCmd(EditSession *s, EditController *v, int srcPage, int dstPage,
                QList<EditSession::Edit> before,
                QList<EditSession::Edit> after)
        : QUndoCommand(EditController::tr("Edit text"))
        , m_session(s), m_ctl(v), m_srcPage(srcPage), m_dstPage(dstPage)
        , m_before(std::move(before)), m_after(std::move(after)) {}

    void undo() override {
        QUndoCommand::undo();
        m_session->restoreEdits(m_before);
        rerender();
    }
    void redo() override {
        QUndoCommand::redo();
        if (m_firstRedo) { m_firstRedo = false; return; }
        m_session->restoreEdits(m_after);
        rerender();
    }
private:
    void rerender() {
        Q_EMIT m_ctl->pageNeedsRerender(m_srcPage);
        if (m_dstPage != m_srcPage)
            Q_EMIT m_ctl->pageNeedsRerender(m_dstPage);
    }
};

QByteArray EditController::encodedEdits() const
{
    return m_session ? EditCodec::encode(m_session->edits()) : QByteArray();
}

void EditController::restoreEncodedEdits(const QByteArray &data)
{
    QList<EditSession::Edit> edits;
    if (!m_session || !EditCodec::decode(data, &edits) || edits == m_session->edits()) return;
    QList<int> pages;
    for (const auto *list : { &m_session->edits(), &std::as_const(edits) })
        for (const EditSession::Edit &e : *list)
            for (int page : { e.page, e.sourcePage })
                if (page >= 0 && !pages.contains(page)) pages.append(page);
    m_session->restoreEdits(std::move(edits));
    for (int page : std::as_const(pages)) Q_EMIT pageNeedsRerender(page);
}

EditController::Look EditController::currentLook() const
{
    Look look;
    look.page      = activeEditPage;
    look.family    = currentEditorFontFamily;
    look.bold      = currentEditorBold;
    look.italic    = currentEditorItalic;
    look.underline = currentEditorUnderline;
    look.sizePt    = currentEditorFontSizePt;
    look.color     = currentEditorColor;
    look.bounds    = activeEditBounds;
    look.box       = textBoxProperties();
    look.familyChanged = editorFamilyChangedByUser;
    look.boldChanged   = editorBoldChangedByUser;
    look.italicChanged = editorItalicChangedByUser;
    look.colorChanged  = editorColorChangedByUser;
    look.marks         = m_frame->charMarks();
    return look;
}

bool EditController::Look::sameStyle(const Look &o) const
{
    TextBoxProperties withBounds = box;
    withBounds.bounds = o.box.bounds;
    return page == o.page && family == o.family && bold == o.bold && italic == o.italic
        && underline == o.underline && qFuzzyCompare(sizePt + 1.0, o.sizePt + 1.0)
        && color == o.color && withBounds == o.box && familyChanged == o.familyChanged
        && boldChanged == o.boldChanged && italicChanged == o.italicChanged
        && colorChanged == o.colorChanged;
}

TextBoxProperties EditController::textBoxProperties() const
{
    TextBoxProperties p = currentBox;
    p.bounds = activeEditBounds;
    return p;
}

void EditController::refreshAdvanceMeasure()
{
    auto *backend = m_src->backend();
    const bool ownFace = editorFamilyChangedByUser || editorBoldChangedByUser
                     || editorItalicChangedByUser || activeEditPdfText.isEmpty();
    m_frame->setStandardFace(ownFace && !(backend && backend->canEmbedFont(
        currentEditorFontFamily, currentEditorBold, currentEditorItalic)));
    if (!backend) { m_frame->setMetricsSource({}); return; }
    m_frame->setMetricsSource([this, backend](const QString &text) {
        if (activeEditPage < 0) return TextLayout::Metrics();
        const QRectF eraseAt = activeEditEraseBounds.isNull() ? activeEditOriginalBounds
                                                              : activeEditEraseBounds;
        m_metricsPage   = activeEditPage;
        m_metricsBounds = activeEditBounds;
        EditSession::Edit e = makeSessionEdit(activeEditPage, activeEditBounds, eraseAt, text);
        if (activeEditTurned) e.box.rotationDeg = 0.0;
        return backend->editMetrics(e);
    });
}

#ifdef OPENPDF_MOBILE
bool EditController::framePlaced() const
{
    const QLabel *lbl = activeEditPage >= 0 && !activeEditTurned && m_frame->isVisible()
                            ? m_canvas->pageLabel(activeEditPage) : nullptr;
    if (!lbl) return false;
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    return m_frame->placedAt(QRectF(activeEditBounds.topLeft() * scale + QPointF(lbl->pos()),
                                    activeEditBounds.size() * scale),
                             lbl->geometry(), qMax(1.0, currentEditorFontSizePt * scale), currentBox, scale);
}
#endif

void EditController::syncBoundsFromFrame()
{
    if (activeEditPage < 0 || !m_frame->isVisible()) return;
    const QLabel *lbl = m_canvas->pageLabel(activeEditPage);
    if (!lbl) return;
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    const QRectF inner = m_frame->innerCanvasRect();
    QRectF b((inner.topLeft() - QPointF(lbl->pos())) / scale,
             inner.size() / scale);
    clampToPdfPage(activeEditPage, b);
    takeBounds(b);
}

void EditController::takeBounds(const QRectF &bounds)
{
    // The window of turned text moves alone: the text starts where it did. Resized,
    // or dragged by its frame on the text, the pivot stays and the text follows the box.
    const bool sameSize = qAbs(bounds.width() - activeEditBounds.width()) < 0.01
                       && qAbs(bounds.height() - activeEditBounds.height()) < 0.01;
    if (activeEditTurned && sameSize && !m_frame->paintHidden())
        activeEditTurnPivot += EditOpener::turnedPivotShift(currentBox.rotationDeg,
                                                            bounds.topLeft() - activeEditBounds.topLeft());
    // A scan lying askew keeps what it turns about while its box grows, and takes it along when the box is moved.
    if (scanAskew()) activeEditTurnPivot += bounds.topLeft() - activeEditBounds.topLeft();
    activeEditBounds  = bounds;
    currentBox.bounds = bounds;
}

QRectF EditController::frameRoom(int page) const
{
    const QRectF sheet(QPointF(), m_src->renderer()->pageSizePts(page));
    // The upright frame of turned text has the page turned back as its room;
    // its window moved alone has the page.
    const bool windowMoves = m_frame->movingBox() && !m_frame->paintHidden();
    return activeEditTurned && !windowMoves ? turnToShown().inverted().mapRect(sheet) : sheet;
}

void EditController::keepWindowOnPage(std::optional<QPointF> at)
{
    // The window of turned text stays on the page and beside its text; the text stays put.
    if (!activeEditTurned || activeEditPage < 0 || !m_frame->isVisible()) return;
    if (m_frame->dragging()) {
        QTimer::singleShot(150, this, [this, at] { keepWindowOnPage(at); });
        return;
    }
    const QLabel *lbl = m_canvas->pageLabel(activeEditPage);
    if (!lbl) return;
    const QSizeF pageSize = m_src->renderer()->pageSizePts(activeEditPage);
    QRectF on = activeEditBounds;
    if (at) on.moveTopLeft(*at);
    EditOpener::clampTo(QRectF(QPointF(), pageSize.expandedTo(on.size())), on);
    // Grown over its text, a window the user did not place finds room beside it again.
    const QRectF shown = turnToShown().mapRect(activeEditBounds);
    if (!activeEditWindowPlaced && on.intersects(shown.adjusted(-10.0, -10.0, 10.0, 10.0)))
        on.moveTopLeft(EditOpener::windowSpot(shown, on.size(), pageSize));
    if ((on.topLeft() - activeEditBounds.topLeft()).manhattanLength() < 0.01) return;
    takeBounds(on);
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    placeFramePage(lbl, activeEditPage);
    m_frame->repositionForZoom(QRectF(on.topLeft() * scale + QPointF(lbl->pos()), on.size() * scale),
                               qMax(1.0, currentEditorFontSizePt * scale), currentBox, scale);
    refreshLivePreview();
}

void EditController::notifyBoundsChanged()
{
    if (activeEditPage >= 0)
        Q_EMIT textBoxPropertiesChanged(textBoxProperties());
}

void EditController::refreshLivePreview()
{
    if (activeEditPage < 0) { Q_EMIT livePreviewChanged(-1, {}); return; }

    for (int i = 0; i < 4 && m_frame->isVisible() && !m_refreshingMetrics
                    && (m_metricsPage != activeEditPage || m_metricsBounds != activeEditBounds); ++i) {
        m_refreshingMetrics = true;
        m_metricsPage   = activeEditPage;
        m_metricsBounds = activeEditBounds;
        m_frame->invalidateMetrics();
        m_refreshingMetrics = false;
    }
    const QString text = m_frame->currentText();
    QList<EditSession::Edit> edits;
    // A framed edit shows as what closing it gives: the paragraph or box it
    // goes back into.
    const std::optional<EditSession::Edit> merged =
        m_hasUnit && !activeEditMovedByUser && currentLook().sameStyle(m_presented)
            ? mergedFrameEdit(text) : std::nullopt;
    if (merged) {
        EditSession::Edit blank;
        blank.page       = activeEditSourcePage >= 0 ? activeEditSourcePage : activeEditPage;
        blank.sourcePage = blank.page;
        blank.pdfBounds  = merged->sourceRect;
        blank.eraseRects = activeEditEraseRects;
        for (const QRectF &r : m_unit.eraseRects)
            if (!blank.eraseRects.contains(r)) blank.eraseRects.append(r);
        edits.append(blank);
        if (!merged->newText.trimmed().isEmpty()) edits.append(*merged);
        Q_EMIT livePreviewChanged(activeEditPage, edits);
        return;
    }
    std::optional<EditSession::Edit> window;
    if (activeEditFieldName.isEmpty() && !text.isEmpty()) {
        const QRectF eraseAt = activeEditEraseBounds.isNull()
                                   ? activeEditOriginalBounds : activeEditEraseBounds;
        edits.append(makeSessionEdit(activeEditPage, activeEditBounds, eraseAt, text));
        // Turned text is typed in an upright window beside it and shown turned where it is.
        // The window is drawn by its card over the page, so marks on the page stay under it.
        if (activeEditTurned) {
            window = edits.last();
            window->box.rotationDeg = 0.0;
            EditSession::turnAbout(edits.last(), activeEditTurnPivot);
        } else if (scanAskew()) {
            EditSession::turnAbout(edits.last(), activeEditTurnPivot);
        }
    }
    edits += m_rest;
    showTurnedFrame(window);
    Q_EMIT livePreviewChanged(activeEditPage, edits);
}

void EditController::setTextBoxProperties(const TextBoxProperties &properties)
{
    if (activeEditPage < 0 || !m_frame->isVisible()) {

        const QRectF defaultBounds = defaultBox.bounds;
        defaultBox = properties;
        defaultBox.bounds = defaultBounds;
        return;
    }
    // A scan's box that lay level turns about its own middle from now on.
    if (activeEditScanned && !activeEditTurned && qFuzzyIsNull(currentBox.rotationDeg) && !qFuzzyIsNull(properties.rotationDeg))
        activeEditTurnPivot = activeEditBounds.center();
    QRectF bounds = properties.bounds.normalized();
    // A scan's text stays where the scan has it: an inset makes its box that much larger around it.
    if (const double more = properties.paddingPt - currentBox.paddingPt; activeEditScanned && activeEditHasOrigin && !qFuzzyIsNull(more)) {
        bounds.adjust(-more, -more, more, more);
        activeEditOriginOffset += QPointF(more, more);
        m_frame->setTextAnchor(true, activeEditOriginOffset);
    }
    currentBox = properties;
    currentBox.bounds = bounds;
    refreshAdvanceMeasure();
    if (bounds.width() < 1.0) bounds.setWidth(1.0);
    if (bounds.height() < 1.0) bounds.setHeight(1.0);
    clampToPdfPage(activeEditPage, bounds);
    takeBounds(bounds);

    const QLabel *lbl = m_canvas->pageLabel(activeEditPage);
    if (!lbl) return;
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    placeFramePage(lbl, activeEditPage);
    const QRectF cb(activeEditBounds.topLeft() * scale + QPointF(lbl->pos()),
                    activeEditBounds.size() * scale);
    m_frame->repositionForZoom(
        cb, qMax(1.0, currentEditorFontSizePt * scale),
        currentBox, scale);
    syncBoundsFromFrame();
    refreshLivePreview();
    Q_EMIT textBoxPropertiesChanged(textBoxProperties());
}

void EditController::setHorizontalAlignment(Qt::Alignment alignment)
{
    TextBoxProperties p = activeEditPage >= 0 ? textBoxProperties() : defaultBox;
    if (alignment & Qt::AlignJustify) p.horizontalAlign = TextBoxProperties::HorizontalAlign::Justify;
    else if (alignment & Qt::AlignHCenter) p.horizontalAlign = TextBoxProperties::HorizontalAlign::Center;
    else if (alignment & Qt::AlignRight) p.horizontalAlign = TextBoxProperties::HorizontalAlign::Right;
    else p.horizontalAlign = TextBoxProperties::HorizontalAlign::Left;
    setTextBoxProperties(p);
}

void EditController::setListStyle(TextBoxProperties::ListStyle style)
{
    TextBoxProperties p = activeEditPage >= 0 ? textBoxProperties() : defaultBox;
    p.listStyle = style;
    setTextBoxProperties(p);
}

void EditController::changeIndent(int delta)
{
    TextBoxProperties p = activeEditPage >= 0 ? textBoxProperties() : defaultBox;
    p.indentLevel = qBound(0, p.indentLevel + delta, 8);
    setTextBoxProperties(p);
}

void EditController::setLineSpacing(double multiplier)
{
    TextBoxProperties p = activeEditPage >= 0 ? textBoxProperties() : defaultBox;
    p.lineSpacingMultiplier = qBound(0.5, multiplier, 4.0);
    activeEditLineSpacingPt = currentEditorFontSizePt * p.lineSpacingMultiplier;
    if (activeEditPage >= 0) m_frame->setLineSpacingPt(activeEditLineSpacingPt);
    setTextBoxProperties(p);
}

void EditController::clampToPdfPage(int page, QRectF &r) const
{
    if (!m_src->renderer() || page < 0) return;
    const QRectF room = frameRoom(page);
    EditOpener::clampTo(QRectF(room.topLeft(), room.size().expandedTo(r.size())), r);
}

void EditController::placeFramePage(const QLabel *label, int page)
{
    if (!activeEditTurned) {
        m_frame->setPageRect(label->geometry(), m_src->renderer()->pageSizePts(page));
        return;
    }
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    const QRectF area = frameRoom(page);
    m_frame->setPageRect(QRectF(area.topLeft() * scale + QPointF(label->pos()),
                                area.size() * scale).toAlignedRect(),
                         area.size());
}

QTransform EditController::turnToShown() const
{
    if (!activeEditTurned) return {};
    const QPointF &p = activeEditTurnPivot;
    return QTransform().translate(p.x(), p.y()).rotate(currentBox.rotationDeg).translate(-p.x(), -p.y());
}

std::optional<EditController::TextMove> EditController::textMove() const
{
    // Only text taken out of the page has something linked to it; a new box does not,
    // nor does one copy of a text whose others stay.
    if (activeEditPage < 0 || activeEditOriginalPage < 0 || !activeEditNeedsBlank
            || !(activeEditMovedByUser || m_frame->dragging()) || !activeEditLayers.isEmpty())
        return std::nullopt;
    const QTransform shown = turnToShown();
    const QPointF by = shown.map(activeEditBounds.topLeft())
                     - shown.map(activeEditOriginalBounds.topLeft());
    if (activeEditPage == activeEditOriginalPage && by.isNull()) return std::nullopt;
    return TextMove { activeEditOriginalPage, shown.mapRect(activeEditOriginalBounds),
                      activeEditPage, by };
}

EditSession::Edit EditController::makeSessionEdit(int page, const QRectF &bounds,
                                                const QRectF &sourceRect,
                                                const QString &text) const
{
    EditSession::Edit e;
    e.page        = page;
    e.sourcePage  = activeEditSourcePage >= 0 ? activeEditSourcePage : page;
    e.pdfBounds   = bounds;
    e.sourceRect  = activeEditNeedsBlank ? sourceRect : QRectF();
    e.newText     = text;
    e.fontSizePt  = currentEditorFontSizePt;
    e.textOriginOffset = activeEditOriginOffset;
    e.hasTextOrigin    = activeEditHasOrigin;
    e.lineSpacingPt    = activeEditLineSpacingPt;
    e.originalText     = activeEditPdfText;
    e.textColor   = currentEditorColor;
    e.bgColor     = currentBgColor;
    e.fontFamily  = currentEditorFontFamily;
    e.bold        = currentEditorBold;
    e.italic      = currentEditorItalic;
    e.underline   = currentEditorUnderline;
    e.familyChanged = editorFamilyChangedByUser;
    e.boldChanged   = editorBoldChangedByUser;
    e.italicChanged = editorItalicChangedByUser;
    e.baseSizePt    = activeEditBaseSizePt;
    e.sizeChanged = editorSizeChangedByUser;
    e.colorChanged = editorColorChangedByUser;
    e.formField   = activeEditFieldName;
    e.laid        = activeEditLaid;
    e.scanned     = activeEditScanned;
    e.scanMarks   = activeScanMarks;
    e.scanSpacingPt = activeScanSpacingPt;
    e.scanFitted  = activeScanFitted;
    if (activeEditNeedsBlank) {
        e.eraseRects = activeEditEraseRects;
        if (activeEditSourcePage < 0 || activeEditSourcePage == page)
            e.originalLines = activeEditOriginalLines;
    }
    // Lines where the text was set belong to the page it is on.
    if (activeEditLaid) e.originalLines = activeEditOriginalLines;
    e.sources     = TextLayout::alignSources(text, m_frame->charSources());
    e.marks       = TextLayout::alignMarks(text, m_frame->charMarks());
    if (!text.isNull()) e.layers = activeEditLayers;
    e.box         = currentBox;
    e.box.bounds  = bounds;
    return e;
}

bool EditController::closeUntouched(const QString &newText, int page, int srcPage, const QRectF &bounds)
{
    if (activeEditInPlace) {

        const double tol = qMax(1.0, 2.0 / PdfRenderer::screenScale(m_zoom->zoom()));
        const auto nearly = [tol](const QRectF &a, const QRectF &b) {
            return std::abs(a.left()   - b.left())   < tol
                && std::abs(a.top()    - b.top())    < tol
                && std::abs(a.width()  - b.width())  < tol
                && std::abs(a.height() - b.height()) < tol;
        };
        // Spaces taken out are a change too.
        const bool textUntouched = newText.isNull()
            ? activeEditOriginalPlain.isEmpty()
            : m_frame->plainText() == activeEditOriginalPlain;
        Look now = currentLook();
        now.page = page;
        const bool untouched = textUntouched && now.sameStyle(m_presented)
            && now.marks == m_presented.marks
            && (!activeEditMovedByUser || nearly(bounds, m_presented.bounds));
        if (untouched) {
            activeEditInPlace = false;
            activeEditFieldName.clear();
            m_rest.clear();
            m_session->restoreSuspended();
            lastCommittedPage = -1;
            Q_EMIT pageNeedsRerender(srcPage);
            if (page != srcPage) Q_EMIT pageNeedsRerender(page);
            return true;
        }
    }
    return false;
}

void EditController::addBlanks(const std::optional<EditSession::Edit> &merged,
                               const std::optional<EditSession::Edit> &left, int srcPage, bool needBlank,
                               const QRectF &eraseAt)
{
    if (merged) {
        if (needBlank) {
            EditSession::Edit blank = makeSessionEdit(srcPage, merged->sourceRect,
                                                      merged->sourceRect, QString());
            blank.sourcePage = srcPage;
            blank.eraseRects = activeEditEraseRects;
            for (const QRectF &r : m_unit.eraseRects)
                if (!blank.eraseRects.contains(r)) blank.eraseRects.append(r);
            m_session->addEdit(std::move(blank));
        }
        if (!merged->newText.trimmed().isEmpty()) m_session->addEdit(*merged);
        m_rest.clear();
    } else if (left) {
        EditSession::Edit blank = makeSessionEdit(srcPage, left->sourceRect, left->sourceRect, QString());
        blank.sourcePage = srcPage;
        blank.eraseRects = activeEditEraseRects;
        for (const QRectF &r : m_unit.eraseRects)
            if (!blank.eraseRects.contains(r)) blank.eraseRects.append(r);
        m_session->addEdit(std::move(blank));
        if (!left->newText.trimmed().isEmpty()) m_session->addEdit(*left);
        m_rest.clear();
    } else if (needBlank) {
        EditSession::Edit blank = makeSessionEdit(srcPage, eraseAt, eraseAt,
                                                  QString());
        blank.sourcePage = srcPage;
        blank.eraseRects = activeEditEraseRects;
        m_session->addEdit(std::move(blank));
    }
}

void EditController::commit(const QString &newText)
{
    if (activeEditPage < 0) return;

    const int    page       = activeEditPage;
    const int    srcPage    = activeEditSourcePage >= 0 ? activeEditSourcePage
                                                          : activeEditPage;
    const QRectF bounds     = activeEditBounds;
    const QRectF origBounds = activeEditOriginalBounds;
    std::optional<TextMove> move = textMove();
    // A framed edit goes back into the paragraph or box it was cut from.
    const std::optional<EditSession::Edit> merged =
        m_hasUnit && !activeEditMovedByUser && currentLook().sameStyle(m_presented)
            ? mergedFrameEdit(newText) : std::nullopt;
    // A framed part moved away leaves its line closed up behind it.
    const std::optional<EditSession::Edit> left =
        m_hasUnit && activeEditMovedByUser ? mergedFrameEdit(QString()) : std::nullopt;
    m_hasUnit = false;
    activeEditPage       = -1;
    activeEditSourcePage = -1;

    hideFrame();
    Q_EMIT livePreviewChanged(-1, {});
    Q_EMIT textBoxEditingChanged(false);

    const QString trimNew = newText.trimmed();

    if (closeUntouched(newText, page, srcPage, bounds)) return;
    activeEditInPlace = false;

    const auto snapBefore = undoSnapBefore;

    m_session->clearSuspended();

    m_session->removeEdit(srcPage, origBounds, activeEditLayers);
    if (page != srcPage || !bounds.intersects(origBounds))
        m_session->removeEdit(page, bounds, activeEditLayers);

    const bool needBlank = activeEditNeedsBlank;
    const QRectF eraseAt = activeEditEraseBounds.isNull() ? origBounds
                                                          : activeEditEraseBounds;
    addBlanks(merged, left, srcPage, needBlank, eraseAt);

    if (!merged && !trimNew.isEmpty()) {
        EditSession::Edit text = makeSessionEdit(page, bounds, eraseAt, newText);
        if (activeEditTurned || scanAskew()) EditSession::turnAbout(text, activeEditTurnPivot);
        // The original lines describe glyphs of the source page; on another
        // page the same spot holds other text.
        text.sourcePage = srcPage;
        if (page != srcPage && !text.laid) text.originalLines.clear();
        // Set anew, the text may break or space its lines otherwise than before.
        if (move && !activeEditTurned && m_src->backend())
            move->lines = m_src->backend()->editLines(text, nullptr);
        m_session->addEdit(std::move(text));
    }
    for (EditSession::Edit &rest : m_rest) m_session->addEdit(std::move(rest));
    m_rest.clear();
    activeEditFieldName.clear();
    if (!activeEditLayers.isEmpty()) joinCopies();

    const auto snapAfter = m_session->snapshotEdits();
    if (snapAfter != snapBefore) {
        auto *step = new EditUndoCmd(m_session, this, srcPage, page, snapBefore, snapAfter);
        // What is linked to the moved text goes with it, in the same step.
        if (move && !merged && !trimNew.isEmpty() && m_moveFollower) m_moveFollower(*move, step);
        m_undo->push(step);

        Q_EMIT changeRecorded({ trimNew.isEmpty() ? DocumentHistory::Kind::TextRemoved
                                         : DocumentHistory::Kind::TextEdited,
                       page });
    }

    lastCommittedPage       = srcPage;
    lastCommittedOrigBounds = activeEditTurned ? eraseAt : origBounds;

    Q_EMIT pageNeedsRerender(srcPage);
    if (page != srcPage)
        Q_EMIT pageNeedsRerender(page);
}

void EditController::cancel()
{
    const int page    = activeEditPage;
    const int srcPage = activeEditSourcePage;
    activeEditPage       = -1;
    activeEditSourcePage = -1;
    activeEditInPlace    = false;
    m_rest.clear();
    m_hasUnit = false;
    m_session->restoreSuspended();
    hideFrame();
    Q_EMIT livePreviewChanged(-1, {});
    Q_EMIT textBoxEditingChanged(false);
    if (page >= 0)
        Q_EMIT pageNeedsRerender(page);
    if (srcPage >= 0 && srcPage != page)
        Q_EMIT pageNeedsRerender(srcPage);
}

void EditController::hideFrame()
{
    // Keys the box held go back to the page view (the viewport's focus proxy), not to a panel.
    if (m_frame->isAncestorOf(QApplication::focusWidget()))
        m_canvas->canvasWidget()->parentWidget()->setFocus(Qt::OtherFocusReason);
    if (m_turned) m_turned->leave();
    if (m_callout) m_callout->hide();
    m_frame->hide();
}

void EditController::showTurnedFrame(const std::optional<EditSession::Edit> &window)
{
    const QLabel *lbl = activeEditPage >= 0 ? m_canvas->pageLabel(activeEditPage) : nullptr;
    if (!activeEditTurned || !lbl || !m_frame->isVisible()) {
        if (m_turned) m_turned->leave();
        if (m_callout) m_callout->hide();
        return;
    }
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    if (!m_turned) {
        m_turned = new TurnedFrame(m_frame);
        // Dragged by its frame on the text, the window is hidden and comes back
        // as far from the text as it was.
        m_turned->setOnDrag([this](bool on) {
            const QPointF textAt = turnToShown().mapRect(activeEditBounds).topLeft();
            if (on) m_windowFromText = activeEditBounds.topLeft() - textAt;
            m_frame->setPaintHidden(on);
            refreshLivePreview();
            if (!on) keepWindowOnPage(textAt + m_windowFromText);
        });
    }
    const QPointF pivot = QPointF(lbl->pos()) + activeEditTurnPivot * scale;
    m_turned->place(QTransform().translate(pivot.x(), pivot.y()).rotate(currentBox.rotationDeg)
                                .translate(-pivot.x(), -pivot.y()),
                    currentBox.rotationDeg);
    if (m_frame->paintHidden()) {
        if (m_callout) m_callout->hide();
        return;
    }
    if (!m_callout) m_callout = new EditCallout(m_frame->parentWidget());
    const QTransform toCanvas = turnToShown() * QTransform::fromScale(scale, scale)
                              * QTransform::fromTranslate(lbl->x(), lbl->y());
    QImage text;
    if (window && m_src->backend()) {
        const qreal dpr = m_frame->devicePixelRatioF();
        const QRectF px(activeEditBounds.topLeft() * scale * dpr, activeEditBounds.size() * scale * dpr);
        text = m_src->backend()->renderEditText(activeEditPage, scale * dpr, { *window },
                                                px.toAlignedRect());
        text.setDevicePixelRatio(dpr);
    }
    m_callout->point(QRectF(activeEditBounds.topLeft() * scale + QPointF(lbl->pos()),
                            activeEditBounds.size() * scale),
                     toCanvas.map(QPolygonF(activeEditBounds)), currentBox.rotationDeg, text);
    // Over the page's marks and notes, under its own frame.
    m_frame->raise();
    m_callout->stackUnder(m_frame);
}

void EditController::createTextFrame(const QRect &viewportDragRect)
{
    const QPoint scroll = -m_canvas->canvasWidget()->pos();
    const QRect canvasRect = viewportDragRect.translated(scroll);

    auto [pageIdx, pageLbl] = m_canvas->pageAtCanvasPos(canvasRect.center());
    if (pageIdx < 0) return;

    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    activeEditPage       = pageIdx;
    activeEditSourcePage = pageIdx;
    activeEditTurned     = false;
    activeEditBounds = QRectF(
        (QPointF(canvasRect.topLeft()) - QPointF(pageLbl->pos())) / scale,
        QSizeF(canvasRect.size()) / scale);
    clampToPdfPage(pageIdx, activeEditBounds);
    activeEditOriginalBounds = activeEditBounds;
    activeEditOriginalText  = QString();
    activeEditPdfText       = QString();
    activeEditInPlace       = false;
    activeEditNeedsBlank    = false;
    activeEditEraseRects.clear();
    activeEditFieldName.clear();
    undoSnapBefore          = m_session->snapshotEdits();

    currentEditorColor = QColor(0x11, 0x11, 0x11);
    currentBgColor     = Qt::white;

    currentEditorFontFamily.clear();
    currentEditorBold       = false;
    currentEditorItalic     = false;
    currentEditorUnderline  = false;
    editorFamilyChangedByUser = false;
    editorBoldChangedByUser   = false;
    editorItalicChangedByUser = false;
    activeEditBaseSizePt      = 12.0;
    editorSizeChangedByUser  = false;
    editorColorChangedByUser = false;
    currentEditorFontSizePt  = 12.0;

    activeEditHasOrigin     = false;
    activeEditOriginOffset  = QPointF();
    activeEditLineSpacingPt = 0.0;
    activeEditLaid          = false;
    activeEditScanned       = false;
    activeScanMarks.clear();
    activeScanSpacingPt = 0.0;
    activeScanFitted    = false;
    activeEditLayers.clear();
    m_rest.clear();
    m_hasUnit = false;
    currentBox = defaultBox;
    currentBox.bounds = activeEditBounds;
    m_opened.clear();

    m_hover->hide();
    const qreal fontSize = qMax(1.0, currentEditorFontSizePt * scale);
    m_frame->setDecorations(true);
    m_frame->setGlyphsVisible(false);
    m_frame->setRoomRightPt(0.0);
    m_frame->setGrowHorizontal(false);
    m_frame->setTextAnchor(false, QPointF());
    m_frame->setLineSpacingPt(activeEditLineSpacingPt);
    activeEditPdfPt = activeEditBounds.topLeft();
    refreshAdvanceMeasure();
    m_frame->setBoxProperties(currentBox, scale);
    m_frame->setPageRect(pageLbl->geometry(), m_src->renderer()->pageSizePts(pageIdx));
    m_frame->setForbiddenZones({});
    m_frame->resetCommitGuard();
    m_frame->setDocumentKey(documentKey());
    m_frame->present(QString(),
                     QRectF(activeEditBounds.topLeft() * scale + QPointF(pageLbl->pos()),
                            activeEditBounds.size() * scale),
                     fontSize, currentEditorColor);
    m_presented = currentLook();
    showLook();
    Q_EMIT textBoxPropertiesChanged(m_presented.box);
    emitLineSpacing();
    Q_EMIT textBoxEditingChanged(true);
}
