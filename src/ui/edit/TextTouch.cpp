#include "ui/edit/TextTouch.hpp"

#include "ui/DocumentView.hpp"
#include "ui/edit/BoxGrip.hpp"
#include "ui/edit/InlineEditor.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/edit/TurnedFrame.hpp"
#include "ui/widgets/Finger.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLabel>
#include <QTextCursor>
#include <QTimer>

namespace {

constexpr int kNear      = 4;   // around the text of the open box a tap always means it
constexpr int kRim       = 4;
constexpr int kGripReach = 26;
constexpr double kNewWidthPt   = 240;
constexpr double kLeastWidthPt = 120;
constexpr double kNewHeightPt  = 16;

}

TextTouch::TextTouch(DocumentView *view, TextBoxFrame *box)
    : QObject(view)
    , m_view(view)
    , m_box(box)
    , m_grip(new BoxGrip(view->canvasWidget(), box))
{
    box->editor()->installEventFilter(this);
}

bool TextTouch::eventFilter(QObject *watched, QEvent *event)
{
    // A menu or list takes the on-screen keyboard away, the text gets it back with the focus.
    if (event->type() == QEvent::FocusIn && Finger::lately())
        QTimer::singleShot(0, watched, [editor = static_cast<QWidget *>(watched)]() {
            if (editor->hasFocus()) QGuiApplication::inputMethod()->show();
        });
    return false;
}

TextBoxFrame *TextTouch::box() const
{
    return m_box->isVisible() ? m_box : nullptr;
}

bool TextTouch::toolActive() const
{
    return m_view->activeToolId() == QLatin1String("text") && m_view->pageCount() > 0
        && m_view->viewMode() == DocumentView::ViewMode::Single;
}

bool TextTouch::onBox(const QPointF &at) const
{
    for (QWidget *w = m_view->viewport()->childAt(at.toPoint()); w; w = w->parentWidget())
        if (qobject_cast<TextBoxFrame *>(w) || dynamic_cast<TurnedFrame *>(w) || w == m_grip) return true;
    return false;
}

TextTouch::Hold TextTouch::grabbed(const QPointF &at) const
{
    if (!box()) return {};
    TurnedFrame *turned = m_grip->turned();
    QWidget *target = turned ? static_cast<QWidget *>(turned) : m_box;
    const QTransform toCanvas = turned ? turned->toCanvas() : QTransform::fromTranslate(m_box->x(), m_box->y());
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    const auto hold = [this, target, &toCanvas](const QPoint &inFrame) {
        return Hold { target, m_view->canvasWidget()->mapTo(m_view->viewport(), toCanvas.map(QPointF(inFrame))) };
    };
    if (m_grip->isVisible() && m_grip->geometry().contains(onCanvas)) return hold(m_box->movePoint());
    const std::optional<QPoint> grip = m_box->gripNear(toCanvas.inverted().map(onCanvas), kGripReach);
    return grip ? hold(*grip) : Hold();
}

TextTouch::Hold TextTouch::tapped(const QPointF &at) const
{
    if (!box() || !onBox(at) || m_grip->turned()) return {};
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    const QRectF text = m_box->innerCanvasRect();
    if (!text.adjusted(-kNear, -kNear, kNear, kNear).contains(onCanvas) && m_view->hasTextAt(onCanvas))
        return { m_view->viewport(), at };
    // The rim of the text belongs to the frame.
    const double in = qMin<double>(kRim, qMin(text.width(), text.height()) / 2 - 1);
    const QPointF inside(qBound(text.left() + in, double(onCanvas.x()), text.right() - in),
                         qBound(text.top() + in, double(onCanvas.y()), text.bottom() - in));
    return { m_box->editor()->viewport(), m_view->canvasWidget()->mapTo(m_view->viewport(), inside) };
}

int TextTouch::positionAt(const QPointF &at) const
{
    InlineEditor *editor = m_box->editor();
    return editor->positionAt(editor->viewport()->mapFrom(m_view->viewport(), at.toPoint()));
}

void TextTouch::select(int anchor, int position)
{
    InlineEditor *editor = m_box->editor();
    QTextCursor cursor(editor->document());
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->viewport()->update();
}

void TextTouch::selectWord(const QPointF &at)
{
    InlineEditor *editor = m_box->editor();
    QTextCursor word(editor->document());
    word.setPosition(positionAt(at));
    word.select(QTextCursor::WordUnderCursor);
    select(word.anchor(), word.position());
}

bool TextTouch::mark(const QPointF &at)
{
    if (!box() || tapped(at).target != m_box->editor()->viewport()) return false;
    const QTextCursor marked = m_box->editor()->textCursor();
    const int position = positionAt(at);
    if (!marked.hasSelection())                   selectWord(at);
    else if (position < marked.selectionStart())  select(marked.selectionEnd(), position);
    else if (position > marked.selectionEnd())    select(marked.selectionStart(), position);
    const QTextCursor now = m_box->editor()->textCursor();
    m_from = now.selectionStart();
    m_to   = now.selectionEnd();
    return true;
}

void TextTouch::markTo(const QPointF &at)
{
    if (!box()) return;
    const int position = positionAt(at);
    if (position < m_from) select(m_to, position);
    else                   select(m_from, qMax(m_to, position));
}

QRectF TextTouch::newBox(const QPointF &at) const
{
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    const QLabel *page = m_view->pageAtCanvasPos(onCanvas).second;
    if (!page) return {};
    const double scale = m_view->screenScale();
    const QRectF paper = QRectF(page->geometry())
                             .translated(m_view->canvasWidget()->mapTo(m_view->viewport(), QPoint()))
                             .adjusted(8, 8, -8, -8);
    QRectF frame(0, 0, qMin(kNewWidthPt * scale, qMax(kLeastWidthPt * scale, paper.right() - at.x())),
                 kNewHeightPt * scale);
    frame.moveTopLeft(QPointF(at.x(), at.y() - frame.height() / 2));
    frame.moveRight(qMin(frame.right(), paper.right()));
    frame.moveTop(qBound(paper.top(), frame.top(), paper.bottom() - frame.height()));
    return frame;
}
