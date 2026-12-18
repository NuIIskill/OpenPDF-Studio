#include "ui/edit/EditController.hpp"

#include "ui/view/PageCanvas.hpp"

#include "engine/document/DocumentSource.hpp"
#include "engine/document/PdfBackend.hpp"
#include "engine/render/PdfRenderer.hpp"
#include "engine/edit/SourcedText.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/view/HoverHighlight.hpp"
#include "ui/view/ZoomController.hpp"

#include <QLabel>
#include <type_traits>

void EditController::takeEraseRects(const EditTarget &t)
{
    if (t.isSessionEdit) {
        activeEditEraseRects = t.sessionEdit.eraseRects;
    } else {
        activeEditEraseRects.clear();
        if (t.scanned) {
            activeEditEraseRects = t.scanRects;
        } else if (!t.framedLines.isEmpty()) {
            // A frame takes out exactly the text it took, not all lines in its bounds.
            for (const TextLayout::OriginalLine &line : t.framedLines)
                activeEditEraseRects.append(line.rect);
        } else if (activeEditNeedsBlank) {
            if (auto *backend = m_src->backend())
                activeEditEraseRects = backend->glyphRects(
                    t.block.page, turnToShown().mapRect(activeEditOriginalBounds), t.erasedZones);
        }
        activeEditEraseBounds = turnToShown().mapRect(activeEditOriginalBounds);
    }
}

void EditController::takeOriginalLines(const EditTarget &t)
{
    activeEditOriginalLines.clear();
    if (t.laid) {
        activeEditOriginalLines = t.framedLines;
    } else if (t.isSessionEdit) {
        activeEditOriginalLines = t.sessionEdit.originalLines;
        // Lines of a turned box move with its upright frame.
        const QPointF toPivot = activeEditTurnPivot - t.sessionEdit.pdfBounds.center();
        const QPointF by = activeEditTurned
            ? toPivot - QTransform().rotate(-currentBox.rotationDeg).map(toPivot) : QPointF();
        for (TextLayout::OriginalLine &line : activeEditOriginalLines) {
            line.rect.translate(by);
            line.baseline += by.y();
            for (double &x : line.charX) x += by.x();
            line.endX += by.x();
        }
    } else if (t.scanned && !t.framedLines.isEmpty()) {
        // A frame on a scan goes back into its paragraph; nothing of the
        // invisible text layer is kept, all of it is set anew.
        activeEditOriginalLines = t.framedLines;
        for (TextLayout::OriginalLine &line : activeEditOriginalLines)
            line.objectStart = QList<bool>(line.text.size(), false);
    } else if (t.scanned) {
        activeEditOriginalLines = t.scanOriginals;
    } else if (activeEditNeedsBlank && activeEditFieldName.isEmpty()) {
        if (auto *backend = m_src->backend()) {
            const QList<TextLayout::OriginalLine> lines = !t.framedLines.isEmpty()
                ? t.framedLines
                : backend->originalLines(t.block.page, activeEditOriginalBounds, t.erasedZones,
                                         turnToShown().inverted());
            if (!lines.isEmpty() && TextLayout::originalText(lines) == t.displayText)
                activeEditOriginalLines = lines;
        }
        // The layout keeps the original glyphs where they are only while the
        // box puts the first of them exactly on its own origin.
        if (!activeEditOriginalLines.isEmpty() && !activeEditOriginalLines.first().charX.isEmpty()) {
            const TextLayout::OriginalLine &first = activeEditOriginalLines.first();
            activeEditHasOrigin    = true;
            activeEditOriginOffset = QPointF(first.charX.first(), first.baseline)
                                   - activeEditBounds.topLeft();
        }
    }
}

void EditController::giveCharStyles(const EditTarget &t)
{
    // Pasted characters keep their source and marked ones their mark; the
    // editor's text has no soft breaks.
    const auto unbroken = [&t](const auto &list) {
        std::remove_cvref_t<decltype(list)> out;
        for (qsizetype i = 0; i < list.size(); ++i)
            if (i >= t.sessionEdit.newText.size()
                    || t.sessionEdit.newText.at(i) != QChar(TextLayout::kSoftBreak))
                out.append(list.at(i));
        return out;
    };
    if (t.laid) {
        m_frame->setCharSources(t.framedSources);
        if (!t.framedMarks.isEmpty()) m_frame->setCharMarks(t.framedMarks);
    } else if (t.isSessionEdit) {
        if (!t.sessionEdit.sources.isEmpty()) m_frame->setCharSources(unbroken(t.sessionEdit.sources));
        if (!t.sessionEdit.marks.isEmpty()) m_frame->setCharMarks(unbroken(t.sessionEdit.marks));
    } else if (t.scanned && !t.scanMarks.isEmpty()) {
        m_frame->setCharMarks(t.scanMarks);
    }
}

void EditController::presentEditor(const EditTarget &t)
{

    activeEditOriginOffset = activeEditHasOrigin
                                   ? t.textOrigin - activeEditBounds.topLeft()
                                   : QPointF();

    m_hover->hide();

    takeEraseRects(t);
    takeOriginalLines(t);

    // A scan's lines fitted to its ink start where the box has its origin: they stay those lines wherever the box goes.
    activeScanFitted = t.isSessionEdit ? t.sessionEdit.scanFitted
        : activeEditScanned && EditSession::startsOnFirstLine(activeEditBounds, activeEditHasOrigin, activeEditOriginOffset,
                                                              activeEditOriginalLines);

    // The zoom may have moved on since the click, as while the steps of a wheel still follow each other.
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    const QRectF canvasBounds(
        activeEditBounds.topLeft() * scale + QPointF(t.label->pos()),
        activeEditBounds.size() * scale);
    const qreal fontSize = qMax(1.0, currentEditorFontSizePt * scale);

    m_frame->setDecorations(true);
    m_frame->setGlyphsVisible(!activeEditFieldName.isEmpty());
    m_frame->setLineSpacingPt(activeEditLineSpacingPt);
    activeEditPdfPt = t.pdfPt;
    refreshAdvanceMeasure();
    m_frame->setTextAnchor(activeEditHasOrigin, activeEditOriginOffset);
    m_frame->setForbiddenZones({});
    placeFramePage(t.label, t.editPage);
    m_frame->setRoomRightPt(t.scanned && !activeEditTurned ? t.roomRight : 0.0);
    m_frame->setGrowHorizontal(!t.isSessionEdit
                               || (!t.sessionEdit.originalLines.isEmpty()
                                   && !t.sessionEdit.newText.contains(QChar(TextLayout::kSoftBreak))));
    currentBox.bounds = activeEditBounds;
    m_frame->setBoxProperties(currentBox, scale);
    m_frame->resetCommitGuard();
    undoSnapBefore = m_session->snapshotEdits();
    m_session->suspendEditsAt(t.block.page, t.isSessionEdit ? t.sessionEdit.pdfBounds : t.block.pdfBounds,
                              t.blankPage, activeEditEraseBounds, activeEditLayers);
    if (activeEditNeedsBlank)
        Q_EMIT pageNeedsBlank(activeEditPage, activeEditEraseBounds);
    else
        Q_EMIT pageNeedsRerender(activeEditPage);
    m_frame->setDocumentKey(documentKey());
    m_frame->present(t.displayText, canvasBounds, fontSize,
                           currentEditorColor, currentEditorFontFamily,
                           currentEditorBold, currentEditorItalic,
                           currentEditorUnderline);
    giveCharStyles(t);
    // Undo in the box takes back what the user does there, never the look the text opened with.
    m_frame->forgetUndo();

    activeEditOriginalText        = m_frame->currentText();
    activeEditOriginalPlain       = m_frame->plainText();
    activeEditMovedByUser         = false;
    refreshLivePreview();
    activeEditInPlace             = true;
    m_presented                   = currentLook();
    refreshAdvanceMeasure();
    refreshLivePreview();
    Q_EMIT textBoxPropertiesChanged(m_presented.box);
    emitLineSpacing();
    Q_EMIT textBoxEditingChanged(true);
}

void EditController::handleClick(const QPoint &canvasPos)
{
    openAt(canvasPos, canvasPos, false);
}

QString EditController::documentKey() const
{
    return SourcedText::documentKey(m_src);
}

void EditController::handleFrame(const QPoint &from, const QPoint &to)
{
    // A frame is drawn on purpose, also over the text just closed.
    lastCommittedPage = -1;
    openAt(from, to, true);
}

QList<QRect> EditController::framedText(const QPoint &from, const QPoint &to)
{
    QList<QRect> out;
    int page = -1;
    const QList<TextLayout::OriginalLine> lines = m_opener.linesInFrame(from, to, nullptr, &page);
    const QLabel *label = page >= 0 ? m_canvas->pageLabel(page) : nullptr;
    if (!label) return out;
    const qreal scale = PdfRenderer::screenScale(m_zoom->zoom());
    for (const TextLayout::OriginalLine &line : lines)
        out.append(QRectF(line.rect.topLeft() * scale + QPointF(label->pos()),
                          line.rect.size() * scale).toAlignedRect());
    return out;
}

void EditController::openAt(const QPoint &from, const QPoint &to, bool framed)
{
    EditTarget t;
    t.color = currentEditorColor;
    if (!m_opener.open(from, to, framed, lastCommittedPage, lastCommittedOrigBounds, t)) {
        if (m_opener.ocrMissing()) Q_EMIT noticeWanted(EditNotice::Kind::Ocr);
        return;
    }
    openTarget(t);
    if (!framed && m_frame->isVisible()) {
        // The caret stands where the text was clicked, as in any text editor; a
        // scan lying askew is laid level in its box, turned about the box's middle.
        if (t.selStart < 0 && !activeEditTurned) {
            QPointF at(from);
            if (const QLabel *label = m_canvas->pageLabel(activeEditPage); label && !qFuzzyIsNull(currentBox.rotationDeg)) {
                const QPointF about = scanAskew() ? activeEditTurnPivot : activeEditBounds.center();
                const QPointF middle = QPointF(label->pos()) + about * PdfRenderer::screenScale(m_zoom->zoom());
                at = QTransform().translate(middle.x(), middle.y()).rotate(-currentBox.rotationDeg)
                                 .translate(-middle.x(), -middle.y()).map(at);
            }
            m_frame->placeCaretAt(at.toPoint());
        }
        m_frame->showLookAt(from);
    }
    showLook();
    // Text that cannot be set exactly as it looks is said to be so.
    if (!t.isSessionEdit && activeEditPage >= 0) {
        if (t.scanned) Q_EMIT noticeWanted(EditNotice::Kind::Scan);
        else if (!t.exactFont) Q_EMIT noticeWanted(EditNotice::Kind::Font);
    }
}

void EditController::openTarget(const EditTarget &t)
{
    activeEditPage           = t.editPage;
    activeEditSourcePage     = t.sourcePage;
    activeEditBounds         = t.bounds;
    activeEditOriginalBounds = t.originalBounds;
    activeEditOriginalPage   = t.editPage;
    activeEditNeedsBlank     = t.needsBlank;
    activeEditEraseBounds    = t.eraseBounds;
    currentBox               = t.box;
    activeEditFieldName      = t.fieldName;
    activeEditOriginalText   = t.originalText;
    activeEditPdfText        = t.pdfText;
    activeEditLineSpacingPt  = t.lineSpacingPt;
    activeEditHasOrigin      = t.hasOrigin;
    currentEditorFontSizePt   = t.fontSizePt;
    editorSizeChangedByUser   = t.sizeChangedByUser;
    editorColorChangedByUser  = t.colorChangedByUser;
    currentEditorFontFamily   = t.fontFamily;
    currentEditorBold         = t.bold;
    currentEditorItalic       = t.italic;
    currentEditorUnderline    = t.underline;
    editorFamilyChangedByUser = t.familyChangedByUser;
    editorBoldChangedByUser   = t.boldChangedByUser;
    editorItalicChangedByUser = t.italicChangedByUser;
    activeEditBaseSizePt      = t.baseSizePt;
    activeEditTurned          = !qFuzzyIsNull(t.turn);
    activeEditWindowPlaced    = false;
    activeEditTurnPivot       = t.turnPivot;
    currentEditorColor        = t.color;
    currentBgColor            = t.bgColor;
    activeEditLaid            = t.laid || (t.isSessionEdit && t.sessionEdit.laid);
    activeEditScanned         = t.scanned;
    activeScanMarks           = t.isSessionEdit ? t.sessionEdit.scanMarks : t.scanned ? t.scanMarks : QList<TextLayout::Mark>();
    activeScanSpacingPt       = t.isSessionEdit ? t.sessionEdit.scanSpacingPt : t.scanned ? t.box.characterSpacingPt : 0.0;
    activeEditLayers          = t.isSessionEdit ? t.sessionEdit.layers : QList<int>();
    m_fromPage                = !t.isSessionEdit;
    m_rest                    = t.rest;
    m_hasUnit                 = t.hasUnit;
    m_unit                    = t.unit;
    m_unitSources             = t.unitSources;
    m_unitMarks               = t.unitMarks;

    presentEditor(t);
    m_opened = m_frame->appearances();
    if (t.selStart >= 0 && m_frame->isVisible() && m_frame->plainText() == t.selectionIn)
        m_frame->selectRange(t.selStart, t.selEnd);
}
