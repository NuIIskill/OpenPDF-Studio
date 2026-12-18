#include "TextTouch.hpp"

#include "BoxGrip.hpp"
#include "ui/DocumentView.hpp"
#include "ui/edit/InlineEditor.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/edit/TurnedFrame.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLabel>
#include <QTextCursor>
#include <QTimer>

namespace {

constexpr int kNear = 4;  // around the text of the open box a tap always means it
constexpr double kNewWidthPt   = 240;
constexpr double kLeastWidthPt = 120;
constexpr double kNewHeightPt  = 16;

}

TextTouch::TextTouch(DocumentView *view)
    : QObject(view)
    , m_view(view)
    , m_grip(new BoxGrip(view->canvasWidget()))
{
    QTimer::singleShot(0, this, &TextTouch::takeBox);
    // Android may end an app that is not in front, so what was typed is taken over first.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) m_view->finishTyping();
    });
}

void TextTouch::takeBox()
{
    auto *box = m_view->canvasWidget()->findChild<TextBoxFrame *>(Qt::FindDirectChildrenOnly);
    if (!box) return;
    m_grip->follow(box);
    box->editor()->installEventFilter(this);
}

bool TextTouch::eventFilter(QObject *watched, QEvent *event)
{
    // A menu or list takes the keyboard away, the text gets it back with the focus.
    if (event->type() == QEvent::FocusIn)
        QTimer::singleShot(0, watched, [editor = static_cast<QWidget *>(watched)]() {
            if (editor->hasFocus()) QGuiApplication::inputMethod()->show();
        });
    return false;
}

// Any change of focus folds Android's keyboard away, even one to another text.
void TextTouch::holdKeyboard()
{
    if (!box() || !box()->editor()->hasFocus() || !QGuiApplication::inputMethod()->isVisible()) return;
    QGuiApplication::inputMethod()->commit();
    box()->keepFocusHidden(true);
    m_view->setFocusProxy(box()->editor());
}

void TextTouch::letKeyboard()
{
    if (!m_view->focusProxy()) return;
    m_view->setFocusProxy(nullptr);
    m_grip->box()->keepFocusHidden(false);
    if (box()) QGuiApplication::inputMethod()->reset();
    else       m_view->setFocus();
}

TextBoxFrame *TextTouch::box() const
{
    TextBoxFrame *box = m_grip->box();
    return box && box->isVisible() ? box : nullptr;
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

QWidget *TextTouch::grabbed(const QPointF &at) const
{
    TextBoxFrame *open = box();
    if (!open) return nullptr;
    const QPoint point = at.toPoint();
    if (m_grip->isVisible() && m_grip->rect().contains(m_grip->mapFrom(m_view->viewport(), point))) {
        open->moveNext();
        return m_grip->shownFrame();
    }
    QWidget *shown = m_grip->shownFrame();
    if (shown != open) return onBox(at) ? shown : nullptr;
    return open->sizesAt(open->mapFrom(m_view->viewport(), point)) ? open : nullptr;
}

QWidget *TextTouch::tapped(const QPointF &at) const
{
    TextBoxFrame *open = box();
    if (!open || !onBox(at) || m_grip->shownFrame() != open) return nullptr;
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    const bool near = open->innerCanvasRect().adjusted(-kNear, -kNear, kNear, kNear).contains(onCanvas);
    return !near && m_view->hasTextAt(onCanvas) ? m_view->viewport() : open->editor()->viewport();
}

int TextTouch::positionAt(const QPointF &at) const
{
    InlineEditor *editor = box()->editor();
    return editor->positionAt(editor->viewport()->mapFrom(m_view->viewport(), at.toPoint()));
}

void TextTouch::select(int anchor, int position)
{
    InlineEditor *editor = box()->editor();
    QTextCursor cursor(editor->document());
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->viewport()->update();
}

void TextTouch::selectWord(const QPointF &at)
{
    InlineEditor *editor = box()->editor();
    QTextCursor word(editor->document());
    word.setPosition(positionAt(at));
    word.select(QTextCursor::WordUnderCursor);
    select(word.anchor(), word.position());
}

bool TextTouch::mark(const QPointF &at)
{
    if (!box() || tapped(at) != box()->editor()->viewport()) return false;
    const QTextCursor marked = box()->editor()->textCursor();
    const int position = positionAt(at);
    if (!marked.hasSelection())                   selectWord(at);
    else if (position < marked.selectionStart())  select(marked.selectionEnd(), position);
    else if (position > marked.selectionEnd())    select(marked.selectionStart(), position);
    const QTextCursor now = box()->editor()->textCursor();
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
