#include "ui/edit/EditController.hpp"

#include "engine/document/DocumentSource.hpp"
#include "engine/edit/ContentModel.hpp"
#include "engine/render/PdfRenderer.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/view/ZoomController.hpp"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kSnapPx = 6.0;

QPointF penOf(const EditSession::Edit &e)
{
    return e.pdfBounds.topLeft() + e.textOriginOffset;
}

// The same text in the same look, wherever it stands and whichever copies it is.
bool alike(EditSession::Edit a, const EditSession::Edit &b)
{
    a.pdfBounds        = b.pdfBounds;
    a.box.bounds       = b.box.bounds;
    a.textOriginOffset = b.textOriginOffset;
    a.layers           = b.layers;
    if (!a.colorChanged && !b.colorChanged) a.textColor = b.textColor;
    return a == b;
}

bool onSpot(const EditSession::Edit &a, const EditSession::Edit &b)
{
    return (penOf(a) - penOf(b)).manhattanLength() < 0.05;
}

QList<int> topFirst(QList<int> layers)
{
    std::sort(layers.begin(), layers.end(), std::greater<int>());
    return layers;
}

QList<int> allOf(int copies)
{
    QList<int> layers;
    for (int i = 0; i < copies; ++i) layers.append(i);
    return layers;
}

}

bool EditController::hasTextOf(int page) const
{
    return !m_src->contentProvider() || m_src->contentProvider()->hasPage(page);
}

void EditController::readTextOf(int page)
{
    if (m_src->contentProvider()) m_src->contentProvider()->pageItems(page);
}

int EditController::copiesIn(int page, const QRectF &area) const
{
    ContentProvider *provider = m_src->contentProvider();
    if (!provider || !provider->hasPage(page)) return 1;
    return provider->itemAt(page, area.center(), kTextualContentTypes, 0.0).copies;
}

EditController::Stack EditController::stackAt(int page, const QPointF &pdfPt) const
{
    ContentProvider *provider = m_src->contentProvider();
    if (!m_session || !provider || !provider->hasPage(page)) return {};
    Stack stack;
    EditSession::Edit edit;
    if (m_session->findEditAt(page, pdfPt, &edit)) {
        if (edit.sourceRect.isNull() || edit.scanned || !edit.formField.isEmpty() || !qFuzzyIsNull(edit.box.rotationDeg))
            return {};
        stack = { page, edit.pdfBounds, edit.layers, edit.sourcePage >= 0 ? edit.sourcePage : page, edit.sourceRect };
        if (edit.layers.isEmpty()) stack.layers = allOf(copiesIn(stack.sourcePage, stack.source));
        // Copies taken apart that still lie there are listed with it.
        for (const EditSession::Edit &e : m_session->edits())
            if (EditSession::copiesOfOne(e, edit) && e.layers != edit.layers && onSpot(e, edit)) stack.layers += e.layers;
    } else {
        // Where the open box was taken from, its page still has the text.
        if (m_session->isBlankAt(page, pdfPt) || (page == activeEditSourcePage && activeEditEraseBounds.contains(pdfPt))) return {};
        const ContentItem item = provider->itemAt(page, pdfPt, kTextualContentTypes, 0.0);
        if (!item.isValid() || m_session->isBlankCovering(page, item.bounds)) return {};
        stack = { page, item.bounds, allOf(item.copies), page, item.bounds };
    }
    stack.layers = topFirst(stack.layers);
    return stack.layers.size() > 1 ? stack : Stack();
}

EditController::Stack EditController::openStack() const
{
    // The copies the open box holds, all of which its changes go for.
    if (activeEditPage < 0 || !m_frame->isVisible() || !activeEditNeedsBlank || activeEditTurned || activeEditScanned) return {};
    const int source = activeEditSourcePage >= 0 ? activeEditSourcePage : activeEditPage;
    const QList<int> held = activeEditLayers.isEmpty() ? allOf(copiesIn(source, activeEditEraseBounds)) : activeEditLayers;
    if (held.size() < 2) return {};
    return { activeEditPage, activeEditBounds, topFirst(held), source, activeEditEraseBounds };
}

QList<PdfBackend::TextCopy> EditController::looksOf(const Stack &stack) const
{
    const QList<PdfBackend::TextCopy> drawn = m_src->backend() ? m_src->backend()->textCopies(stack.sourcePage, stack.source)
                                                               : QList<PdfBackend::TextCopy>();
    QList<PdfBackend::TextCopy> looks;
    for (const int layer : stack.layers) {
        PdfBackend::TextCopy look = drawn.value(layer);
        for (const EditSession::Edit &e : m_session->edits())
            if (e.page == stack.page && e.sourceRect == stack.source && e.colorChanged && !e.newText.isNull()
                    && e.layers.contains(layer))
                look.color = e.textColor;
        looks.append(look);
    }
    return looks;
}

void EditController::takeCopy(const QPoint &canvasPos, int layer, const QPoint &globalPos)
{
    // One copy is taken up as a box of its own; the others stay where they lie.
    if (activeEditPage >= 0) commit(m_frame->currentText());
    lastCommittedPage = -1;
    m_opener.takeLayer(layer);
    openAt(canvasPos, canvasPos, false);
    m_opener.takeLayer(-1);
    if (activeEditPage < 0 || !m_frame->isVisible()) return;

    Stack stack = openStack();
    if (stack.layers.removeOne(layer)) {
        std::reverse(stack.layers.begin(), stack.layers.end());
        const QList<PdfBackend::TextCopy> drawn = m_src->backend()->textCopies(stack.sourcePage, stack.source);
        EditSession::Edit others = makeSessionEdit(activeEditPage, activeEditBounds, activeEditEraseBounds, m_frame->currentText());
        if (m_fromPage) {
            others.layers.clear();
            m_asFound.append(others);
        }
        others.layers = stack.layers;
        m_rest.append(others);
        activeEditLayers = { layer };
        if (const QColor own = drawn.value(layer).color; own.isValid() && !editorColorChangedByUser) {
            currentEditorColor = own;
            m_frame->setTextColor(own);
        }
        refreshAdvanceMeasure();
        refreshLivePreview();
        m_opened    = m_frame->appearances();
        m_presented = currentLook();
        showLook();
    }
    m_frame->pickUp(globalPos);
}

void EditController::layBack()
{
    // Let go next to the copies it was taken from, one that still looks like them lies on them again.
    if (activeEditPage < 0 || activeEditLayers.isEmpty() || !m_frame->isVisible()) return;
    const double reach = kSnapPx / PdfRenderer::screenScale(m_zoom->zoom());
    const EditSession::Edit own = makeSessionEdit(activeEditPage, activeEditBounds, activeEditEraseBounds, m_frame->currentText());
    for (const EditSession::Edit &e : m_rest + m_session->edits()) {
        const QPointF by = penOf(e) - penOf(own);
        if (by.isNull() || std::max(std::abs(by.x()), std::abs(by.y())) > reach || !EditSession::copiesOfOne(e, own) || !alike(own, e))
            continue;
        TextBoxProperties box = textBoxProperties();
        box.bounds.translate(by);
        setTextBoxProperties(box);
        return;
    }
}

void EditController::joinCopies()
{
    // Copies that lie on one spot and look alike again are one text again; one put back
    // whole with nothing else done to it is as the page has it.
    const auto asFound = [this](const EditSession::Edit &e) {
        return std::any_of(m_asFound.cbegin(), m_asFound.cend(),
                           [&e](const EditSession::Edit &found) { return onSpot(found, e) && alike(found, e); });
    };
    QList<EditSession::Edit> edits = m_session->snapshotEdits();
    for (qsizetype i = 0; i < edits.size(); ++i) {
        for (qsizetype j = edits.size() - 1; j > i; --j) {
            if (!EditSession::copiesOfOne(edits.at(i), edits.at(j)) || !onSpot(edits.at(i), edits.at(j)) || !alike(edits.at(i), edits.at(j)))
                continue;
            edits[i].layers += edits.at(j).layers;
            edits.removeAt(j);
        }
        EditSession::Edit &e = edits[i];
        if (e.layers.isEmpty()) continue;
        std::sort(e.layers.begin(), e.layers.end());
        if (e.layers.size() < copiesIn(e.sourcePage, e.sourceRect)) continue;
        e.layers.clear();
        if (!asFound(e)) continue;
        const int    page   = e.sourcePage;
        const QRectF source = e.sourceRect;
        edits.removeAt(i);
        edits.removeIf([&](const EditSession::Edit &x) { return x.newText.isNull() && x.page == page && x.pdfBounds == source; });
        break;
    }
    m_session->restoreEdits(std::move(edits));
}
