#include "ui/notes/NoteLayer.hpp"

#include "ui/notes/NoteColorRow.hpp"
#include "ui/view/TextSelectionController.hpp"

#include "engine/document/PdfBackend.hpp"
#include "engine/edit/EditSession.hpp"

#include <QLabel>
#include <QPainter>

#include <utility>
#include <QPushButton>

namespace {

/// A text highlight drawn as the page draws one from the file: the note's color multiplied onto it.
class Highlight : public QWidget
{
public:
    Highlight(const QColor &color, QWidget *parent) : QWidget(parent), m_color(color) {}

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
        painter.fillRect(rect(), m_color);
    }

private:
    QColor m_color;
};

}

void NoteLayer::relayout()
{
    const qreal scale = m_canvas->screenScale();
    for (const Entry &entry : std::as_const(m_entries)) {
        const NoteData note = shown(entry.data);
        if (!entry.marker || note.page < 0 || note.page >= m_canvas->pageLabelCount()) continue;
        const QLabel *label = m_canvas->pageLabel(note.page);
        if (!label) continue;
        const QPointF topLeft = note.pdfBounds.topLeft() * scale + QPointF(label->pos());
        entry.marker->move(topLeft.toPoint());
    }
    showHighlights();
    if (!m_activeId.isEmpty()) showPopup(m_activeId);
}

QList<QWidget *> NoteLayer::paint(int page, const QList<QRectF> &rects, const QString &name,
                                  const QColor &color) const
{
    QList<QWidget *> marks;
    const QLabel *label = page >= 0 && page < m_canvas->pageLabelCount()
        ? m_canvas->pageLabel(page) : nullptr;
    if (!label) return marks;
    const qreal scale = m_canvas->screenScale();
    for (const QRectF &rect : rects) {
        QWidget *mark = color.isValid() ? new Highlight(color, m_canvas->canvasWidget())
                                        : new QWidget(m_canvas->canvasWidget());
        mark->setObjectName(name);
        mark->setAttribute(Qt::WA_StyledBackground, !color.isValid());
        mark->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        const QRectF shown(rect.topLeft() * scale + QPointF(label->pos()), rect.size() * scale);
        mark->setGeometry(shown.toAlignedRect());
        mark->show();
        marks.append(mark);
    }
    for (const Entry &entry : m_entries) if (entry.marker) entry.marker->raise();
    if (m_popup) m_popup->raise();
    return marks;
}

void NoteLayer::showHighlights()
{
    // What the file already has is drawn by the page itself.
    qDeleteAll(m_highlights);
    m_highlights.clear();
    for (const Entry &entry : std::as_const(m_entries)) {
        const NoteData note = shown(entry.data);
        if (!note.existing && !note.removed && !note.textRects.isEmpty())
            m_highlights += paint(note.page, note.textRects,
                                  QStringLiteral("NoteHighlight"), note.color);
    }
    for (const Entry &entry : std::as_const(m_entries)) if (entry.marker) entry.marker->raise();
}
