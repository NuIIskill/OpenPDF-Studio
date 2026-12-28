#include "ui/view/DocumentTouch.hpp"

#include "engine/document/DocumentWorker.hpp"
#include "ui/DocumentView.hpp"
#include "ui/edit/InlineEditor.hpp"
#include "ui/edit/TextTouch.hpp"
#include "ui/view/HeldShift.hpp"
#include "ui/view/ImageAnnotation.hpp"
#include "ui/view/PageFit.hpp"
#include "ui/view/PinchView.hpp"
#include "ui/view/SignaturePlacement.hpp"
#include "ui/widgets/Finger.hpp"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextEdit>
#include <QTimer>
#include <QTouchEvent>
#include <QVariantAnimation>

#include <cmath>
#include <utility>

namespace {

constexpr int    kSlop       = 10;
constexpr int    kHoldMs     = 450;
constexpr int    kFrameMs    = 8;
constexpr double kGlideDecay = 0.325;
constexpr double kLeastSpeed = 30.0;
constexpr double kMostSpeed  = 6000.0;
constexpr int    kTrailMs    = 100;
constexpr int    kMostZoom   = 300;
constexpr int    kLeastZoom  = 25;
constexpr int    kTypingZoom = 90;
constexpr int    kTwiceMs    = 300;
constexpr int    kTwiceApart = 40;
constexpr int    kZoomMs     = 200;
constexpr int    kSnapMs     = 120;
constexpr double kMarkReach  = 26.0;
constexpr int    kGripReach  = 30;
constexpr int    kPullEdge   = 44;  // how close to the edge a finger that marks pulls the page on
constexpr int    kPullMs     = 16;
constexpr double kMostPull   = 14.0;

}

DocumentTouch::DocumentTouch(DocumentView *view, TextBoxFrame *box)
    : QObject(view)
    , m_view(view)
    , m_pinch(new PinchView(view))
    , m_text(new TextTouch(view, box))
    , m_words(view)
    , m_grips(new MarkGrips(view, &m_words))
    , m_holdTimer(new QTimer(this))
    , m_glideTimer(new QTimer(this))
    , m_pullTimer(new QTimer(this))
    , m_zooming(new QVariantAnimation(this))
{
    m_grips->setParent(this);
    QWidget *viewport = view->viewport();
    viewport->setAttribute(Qt::WA_AcceptTouchEvents);
    viewport->installEventFilter(this);

    m_holdTimer->setSingleShot(true);
    m_holdTimer->setInterval(kHoldMs);
    connect(m_holdTimer, &QTimer::timeout, this, &DocumentTouch::hold);
    m_glideTimer->setTimerType(Qt::PreciseTimer);
    m_glideTimer->setInterval(kFrameMs);
    connect(m_glideTimer, &QTimer::timeout, this, &DocumentTouch::glide);
    m_pullTimer->setInterval(kPullMs);
    connect(m_pullTimer, &QTimer::timeout, this, &DocumentTouch::pullPage);

    m_zooming->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_zooming, &QVariantAnimation::valueChanged, this, [this](const QVariant &percent) {
        m_pinch->stretch(percent.toDouble(), m_last);
    });
    connect(m_zooming, &QVariantAnimation::finished, this, &DocumentTouch::finishZoom);

    const QInputMethod *keyboard = QGuiApplication::inputMethod();
    connect(keyboard, &QInputMethod::cursorRectangleChanged, this, &DocumentTouch::showCaret);
    connect(keyboard, &QInputMethod::keyboardRectangleChanged, this, &DocumentTouch::clearKeyboard);
    connect(keyboard, &QInputMethod::visibleChanged, this, &DocumentTouch::clearKeyboard);
}

bool DocumentTouch::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Resize:
        if (m_pinch->active()) finishZoom();
        QTimer::singleShot(60, this, &DocumentTouch::showCaret);
        return false;
    case QEvent::Gesture:
    case QEvent::GestureOverride:
        return true;
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_glideTimer->stop();
        return false;
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        break;
    default:
        return QObject::eventFilter(watched, event);
    }
    auto *touchEvent = static_cast<QTouchEvent *>(event);
    if (!Finger::is(touchEvent)) return false;
    touchEvent->accept();
    if (!touchEvent->points().isEmpty()) touch(touchEvent);
    return true;
}

void DocumentTouch::touch(QTouchEvent *event)
{
    m_finger = event->pointingDevice();
    if (event->type() == QEvent::TouchCancel) return cancel();

    const QList<QEventPoint> &points = event->points();
    // Every point knows its own widget only, here they count in the viewport.
    const auto place = [this](const QEventPoint &point) {
        return m_view->viewport()->mapFromGlobal(point.globalPosition());
    };
    const QPointF at = place(points.first());
    if (event->type() == QEvent::TouchBegin) begin(at);

    if (points.size() >= 2 && m_state != State::Mouse && singlePages() && event->type() != QEvent::TouchEnd) {
        const QPointF other = place(points.at(1));
        if (m_state != State::Pinching) startPinch(at, other);
        else                            pinchTo(at, other);
        if (points.at(0).state() == QEventPoint::Released || points.at(1).state() == QEventPoint::Released) {
            m_state = State::Done;
            endPinch();
        }
        return;
    }
    if (event->type() == QEvent::TouchUpdate) slideTo(at);
    if (event->type() == QEvent::TouchEnd)    end(at);
}

void DocumentTouch::cancel()
{
    if (m_state == State::Mouse) sendMouse(QEvent::MouseButtonRelease, m_last);
    if (m_state == State::Pinching) finishZoom();
    m_holdTimer->stop();
    m_state = State::Idle;
    endHold();
    m_grips->setBusy(false);
}

bool DocumentTouch::singlePages() const
{
    return m_view->pageCount() > 0 && m_view->viewMode() == DocumentView::ViewMode::Single;
}

bool DocumentTouch::takesFinger(const QPointF &at) const
{
    const QString tool = m_view->activeToolId();
    if (tool == QLatin1String("draw") || tool == QLatin1String("image")
            || tool == QLatin1String("redact") || tool == QLatin1String("form"))
        return true;
    // What lies on the page and is moved or typed into by itself.
    if (m_text->onBox(at)) return true;
    for (QWidget *w = m_view->viewport()->childAt(at.toPoint());
         w && w != m_view->viewport() && w != m_view->canvasWidget(); w = w->parentWidget())
        if (w->objectName() == QLatin1String("NotePopup") || qobject_cast<QAbstractButton *>(w)
                || qobject_cast<QLineEdit *>(w) || qobject_cast<QTextEdit *>(w)
                || qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSlider *>(w))
            return true;
    return false;
}

// The mark of a note is smaller than a fingertip.
QPointF DocumentTouch::aimed(const QPointF &at) const
{
    if (takesFinger(at)) return at;
    QPointF best = at;
    double least = kMarkReach;
    for (const QWidget *mark : m_view->canvasWidget()->findChildren<QWidget *>(
             QStringLiteral("NoteMarker"), Qt::FindDirectChildrenOnly)) {
        if (!mark->isVisible()) continue;
        const QPointF middle = mark->mapTo(m_view->viewport(), QPointF(mark->rect().center()));
        const double far = QLineF(at, middle).length();
        if (far < least) {
            least = far;
            best  = middle;
        }
    }
    return best;
}

// The handles are drawn for a pointer; a finger beside one takes hold of its middle.
DocumentTouch::Aim DocumentTouch::gripAt(const QPointF &at) const
{
    if (const TextTouch::Hold hold = m_text->grabbed(at); hold.target) return { hold.target, hold.at };
    QWidget *canvas = m_view->canvasWidget(), *viewport = m_view->viewport();
    if (auto *picture = qobject_cast<ImageAnnotation *>(m_view->window()->focusWidget());
            picture && canvas->isAncestorOf(picture))
        if (const auto grip = picture->gripNear(picture->mapFrom(viewport, at.toPoint()), kGripReach))
            return { picture, picture->mapTo(viewport, *grip) };
    if (!singlePages()) return {};
    if (const auto grip = m_view->gripNear(canvas->mapFrom(viewport, at.toPoint()), kGripReach)) {
        const QPoint place = canvas->mapTo(viewport, *grip);
        QWidget *child = viewport->childAt(place);
        return { child ? child : viewport, place };
    }
    return {};
}

void DocumentTouch::begin(const QPointF &at)
{
    m_glideTimer->stop();
    if (m_pinch->active()) finishZoom();
    stopWaiting();
    m_clock.start();
    m_lastMs = 0;
    m_start  = at;
    m_aim    = aimed(at);
    m_last   = at;
    m_rest   = {};
    m_speed  = {};
    m_offset = {};
    endHold();
    m_trail.clear();
    mark(at);
    m_end = m_grips->at(at);
    if (m_end != MarkGrips::None) {
        m_words.takeEnd(m_end == MarkGrips::Last);
        m_offset    = m_grips->letter(m_end) - at;
        m_marksPage = true;
        m_state     = State::Marking;
        m_grips->setBusy(true);
        return;
    }
    m_state = State::Waiting;
    m_holdTimer->start();
}

void DocumentTouch::leaveWaiting()
{
    m_holdTimer->stop();
    if (m_held && m_scanRead) {
        stopWaiting();
        endHold();
    }
    // Dragging from beside the text starts at the nearest of it.
    if (m_held && !m_marks && !m_marksPage && m_words.takes(m_start))
        m_marksPage = m_words.mark(m_start, true);
    // Over the text of an open box a finger scrolls like anywhere else.
    if (m_marks || m_marksPage)
        m_state = State::Marking;
    else if (m_held || gripAt(m_start).target || (takesFinger(m_start) && !m_text->onBox(m_start)))
        startDrag();
    else
        m_state = State::Sliding;
    if (m_state != State::Mouse) m_grips->setBusy(true);
}

void DocumentTouch::slideTo(const QPointF &at)
{
    if (m_state == State::Waiting) {
        if ((at - m_start).manhattanLength() < kSlop) return;
        leaveWaiting();
    }
    switch (m_state) {
    case State::Marking:
        if (m_marks) return m_text->markTo(at);
        m_last = at;
        if (!m_pullTimer->isActive()) m_pullTimer->start();
        markOn();
        break;
    case State::Mouse:
        sendMouse(QEvent::MouseMove, at);
        m_last = at;
        break;
    case State::Sliding: {
        const QPointF by = m_last - at;
        m_last = at;
        mark(at);
        scrollBy(by);
        break;
    }
    default:
        break;
    }
}

void DocumentTouch::markOn()
{
    if (m_end == MarkGrips::None) m_words.markTo(m_last);
    else                          m_words.moveEnd(m_last + m_offset);
}

// The page goes on under a finger that marks up to its edge.
void DocumentTouch::pullPage()
{
    if (m_state != State::Marking) return m_pullTimer->stop();
    const auto pull = [](double at, double size) {
        const double over = at < kPullEdge ? at - kPullEdge : qMax(0.0, at - (size - kPullEdge));
        return qRound(qBound(-1.0, over / kPullEdge, 1.0) * kMostPull);
    };
    QScrollBar *across = m_view->horizontalScrollBar(), *down = m_view->verticalScrollBar();
    const QPoint before(across->value(), down->value());
    across->setValue(before.x() + pull(m_last.x(), m_view->viewport()->width()));
    down->setValue(before.y() + pull(m_last.y(), m_view->viewport()->height()));
    if (before != QPoint(across->value(), down->value())) markOn();
}

void DocumentTouch::mark(const QPointF &at)
{
    const qint64 now = m_clock.elapsed();
    m_lastMs = now;
    m_trail.append({ now, at });
    while (m_trail.size() > 2 && now - m_trail.first().first > kTrailMs) m_trail.removeFirst();
}

// Moves may come in bunches, so only the way of the last moments tells the speed.
QPointF DocumentTouch::speed() const
{
    const double seconds = qMax<qint64>(16, m_trail.last().first - m_trail.first().first) / 1000.0;
    const QPointF speed = (m_trail.first().second - m_trail.last().second) / seconds;
    const double length = std::hypot(speed.x(), speed.y());
    return length > kMostSpeed ? speed * (kMostSpeed / length) : speed;
}

void DocumentTouch::startPinch(const QPointF &a, const QPointF &b)
{
    m_holdTimer->stop();
    endHold();
    m_grips->setBusy(true);
    if (m_pinch->active()) finishZoom();
    m_state       = State::Pinching;
    m_pinchLength = qMax(1.0, QLineF(a, b).length());
    m_pinchZoom   = m_view->zoomPercent();
    m_pinchFit    = PageFit::zoom(m_view);
    m_last        = (a + b) / 2.0;
    m_pinch->start(m_last);
}

void DocumentTouch::pinchTo(const QPointF &a, const QPointF &b)
{
    m_last = (a + b) / 2.0;
    const double least   = qMin(kLeastZoom, m_pinchFit);
    const double percent = qBound<double>(least, m_pinchZoom * QLineF(a, b).length() / m_pinchLength, kMostZoom);
    m_pinch->stretch(percent, m_last);
}

// Close to the width of the view it slides in there.
void DocumentTouch::endPinch()
{
    if (!m_pinch->active()) return;
    const double percent = m_pinch->percent();
    if (qAbs(percent - m_pinchFit) <= qMax(2, m_pinchFit / 25)) zoomTo(m_pinchFit, kSnapMs);
    else                                                        finishZoom();
}

void DocumentTouch::finishZoom()
{
    const QSignalBlocker quiet(m_zooming);
    m_zooming->stop();
    m_pinch->finish(qRound(m_pinch->percent()));
}

void DocumentTouch::zoomTo(int percent, int ms)
{
    m_zooming->setDuration(ms);
    m_zooming->setStartValue(m_pinch->percent());
    m_zooming->setEndValue(double(percent));
    m_zooming->start();
}

void DocumentTouch::end(const QPointF &at)
{
    m_holdTimer->stop();
    const State was = std::exchange(m_state, State::Idle);
    switch (was) {
    case State::Mouse: {
        if (m_carries) sendMouse(QEvent::MouseButtonPress, at);
        sendMouse(QEvent::MouseButtonRelease, at);
        // A frame drawn around no text is one for new text.
        if (std::exchange(m_shift, false) && m_text->toolActive() && !m_text->box()) {
            HeldShift::press(m_view, false);
            drawFrame(QRectF(m_start, at).normalized());
        }
        if (m_text->box()) type();
        break;
    }
    case State::Pinching:
        endPinch();
        break;
    case State::Waiting:
        if (!m_held)          tap(m_aim);
        else if (!m_scanRead) rest(m_start);
        break;
    case State::Sliding:
        if (m_clock.elapsed() - m_lastMs >= 60) break;
        m_speed  = speed();
        m_lastMs = m_clock.elapsed();
        if (std::hypot(m_speed.x(), m_speed.y()) > kLeastSpeed) m_glideTimer->start();
        break;
    default:
        break;
    }
    endHold();
    m_grips->setBusy(false);
}

void DocumentTouch::hold()
{
    if (m_state != State::Waiting) return;
    m_held = true;
    if (placing()) {
        // It shows under the finger and lands where that is lifted.
        m_carries = true;
        m_target  = m_view->viewport();
        m_state   = State::Mouse;
        return sendMouse(QEvent::MouseMove, m_start);
    }
    if (m_text->mark(m_start)) {
        m_marks = true;
        return;
    }
    // A scan is read first; by then the finger may have left, the word is marked all the same.
    if (m_words.takes(m_start) && (waitsForScan(m_start) || markWord(m_start))) return;
    m_shift = HeldShift::means(m_view, m_start);
    if (m_shift) HeldShift::press(m_view, true);
}

bool DocumentTouch::markWord(const QPointF &at)
{
    m_grips->setBusy(m_state != State::Idle);
    return m_marksPage = m_words.mark(at);
}

void DocumentTouch::endHold()
{
    if (m_shift) HeldShift::press(m_view, false);
    m_held      = false;
    m_shift     = false;
    m_marks     = false;
    m_marksPage = false;
    m_carries   = false;
}

bool DocumentTouch::waitsForScan(const QPointF &at)
{
    const QPoint onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), at.toPoint());
    const auto [page, label] = m_view->pageAtCanvasPos(onCanvas);
    if (!label || !m_view->scanUnread(page)) return false;
    const QPointF place = QPointF(onCanvas - label->pos()) / m_view->screenScale();
    m_view->setBusy(true);
    m_scanRead = connect(m_view->worker(), &DocumentWorker::scanTextRead, this, [this, page, place](int read) {
        if (read != page) return;
        stopWaiting();
        const QLabel *label = m_view->pageLabel(page);
        if (!label) return;
        const QPointF now = m_view->canvasWidget()->mapTo(m_view->viewport(),
                                                          label->pos() + place * m_view->screenScale());
        if (QRectF(m_view->viewport()->rect()).contains(now) && markWord(now) && m_state == State::Idle) endHold();
    });
    m_view->worker()->readScan(page);
    return true;
}

void DocumentTouch::stopWaiting()
{
    if (!m_scanRead) return;
    disconnect(m_scanRead);
    m_scanRead = {};
    m_view->setBusy(false);
}

// Holding without moving is a click with Shift, then asks for what can be done there.
void DocumentTouch::rest(const QPointF &at)
{
    if (m_marks) return QGuiApplication::inputMethod()->show();
    if (m_marksPage) return;
    if (m_view->activeToolId() == QLatin1String("comment")) return tap(m_aim);
    const QWidget *child = m_view->viewport()->childAt(at.toPoint());
    const bool onlyMenu = child && child->contextMenuPolicy() == Qt::CustomContextMenu;
    if (!onlyMenu) click({ nullptr, at });
    // The menu runs until something is chosen, which this touch must not wait for.
    QMetaObject::invokeMethod(this, [this, at]() { sendMenu(at); }, Qt::QueuedConnection);
}

bool DocumentTouch::reads(const QPointF &at) const
{
    const QString tool = m_view->activeToolId();
    return (tool.isEmpty() || tool == QLatin1String("select") || tool == QLatin1String("pan"))
        && singlePages() && !takesFinger(at);
}

void DocumentTouch::tap(const QPointF &at)
{
    const bool twice = m_tapClock.isValid() && m_tapClock.elapsed() < kTwiceMs
                    && (at - m_tapAt).manhattanLength() < kTwiceApart;
    m_tapAt = at;
    if (twice && reads(at)) {
        m_tapClock.invalidate();
        const int fit = PageFit::zoom(m_view);
        m_last = at;
        m_pinch->start(at);
        return zoomTo(m_view->zoomPercent() > fit * 1.15 ? fit : qMax(100, 2 * fit), kZoomMs);
    }
    const TextTouch::Hold meant = m_text->tapped(at);
    if (twice && meant.target && meant.target != m_view->viewport()) return m_text->selectWord(at);
    m_tapClock.start();

    const bool onPage  = !takesFinger(at);
    const bool wasOpen = m_text->box();
    // Text too small to aim at and to read while typing is brought closer first.
    if (m_text->toolActive() && onPage && m_view->zoomPercent() < kTypingZoom)
        m_view->zoomAt(kTypingZoom, at.toPoint());
    click(meant.target ? Aim { meant.target, meant.at } : Aim { nullptr, at });
    // A tap that closes a box is done with it, the next one starts another.
    if (onPage && !wasOpen && !m_text->box() && m_text->toolActive() && !QApplication::activeModalWidget())
        if (const QRectF frame = m_text->newBox(at); !frame.isEmpty()) drawFrame(frame);
    type();
}

void DocumentTouch::click(const Aim &aim)
{
    startMouse(aim);
    m_state = State::Idle;
    sendMouse(QEvent::MouseButtonRelease, m_last);
}

void DocumentTouch::drawFrame(const QRectF &frame)
{
    startMouse({ m_view->viewport(), frame.topLeft() });
    m_state = State::Idle;
    sendMouse(QEvent::MouseMove, frame.bottomRight());
    sendMouse(QEvent::MouseButtonRelease, frame.bottomRight());
}

void DocumentTouch::startMouse(const Aim &aim)
{
    m_pinch->drop();
    m_state  = State::Mouse;
    m_offset = {};
    m_last   = aim.at;
    QWidget *child = m_view->viewport()->childAt(aim.at.toPoint());
    m_target = aim.target ? aim.target : child ? child : m_view->viewport();
    // Only a real click would select it.
    if (qobject_cast<ImageAnnotation *>(m_target)) m_target->setFocus(Qt::MouseFocusReason);
    sendMouse(QEvent::MouseButtonPress, aim.at);
}

void DocumentTouch::startDrag()
{
    Aim aim = gripAt(m_start);
    const bool grip = aim.target;
    if (!grip) aim.at = m_view->activeToolId() == QLatin1String("comment") ? m_aim : m_start;
    startMouse(aim);
    m_offset = aim.at - m_start;
    m_last   = m_start;
    if (grip) return;
    QWidget *child = m_view->viewport()->childAt(aim.at.toPoint());
    if (child == m_target) return;
    // A picture the press took off the page is what the finger goes on with.
    if (auto *picture = qobject_cast<ImageAnnotation *>(child)) {
        m_target = picture;
        sendMouse(QEvent::MouseButtonPress, m_start);
    }
}

bool DocumentTouch::placing() const
{
    const auto *signature = m_view->findChild<SignaturePlacement *>();
    return signature && signature->isActive();
}

void DocumentTouch::sendMouse(QEvent::Type type, const QPointF &at)
{
    if (!m_target) return;
    const QPointF global = m_view->viewport()->mapToGlobal(at + m_offset);
    const bool moving  = type == QEvent::MouseMove;
    const bool release = type == QEvent::MouseButtonRelease;
    const Qt::KeyboardModifiers keys = m_shift ? Qt::ShiftModifier : Qt::NoModifier;
    const QPointingDevice *device = m_finger ? m_finger.data() : QPointingDevice::primaryPointingDevice();
    QMouseEvent mouse(type, m_target->mapFromGlobal(global), m_target->window()->mapFromGlobal(global), global,
                      moving ? Qt::NoButton : Qt::LeftButton, release ? Qt::NoButton : Qt::LeftButton,
                      keys, Qt::MouseEventSynthesizedByQt, device);
    QApplication::sendEvent(m_target, &mouse);
}

void DocumentTouch::sendMenu(const QPointF &at)
{
    QWidget *viewport = m_view->viewport();
    QWidget *child = viewport->childAt(at.toPoint());
    QWidget *target = child ? child : viewport;
    const QPoint global = viewport->mapToGlobal(at.toPoint());
    QContextMenuEvent menu(QContextMenuEvent::Mouse, target->mapFromGlobal(global), global);
    QApplication::sendEvent(target, &menu);
}

void DocumentTouch::scrollBy(const QPointF &by)
{
    m_rest += by;
    const QPoint whole = m_rest.toPoint();
    m_rest -= whole;
    QScrollBar *across = m_view->horizontalScrollBar();
    QScrollBar *down   = m_view->verticalScrollBar();
    across->setValue(across->value() + whole.x());
    down->setValue(down->value() + whole.y());
}

void DocumentTouch::glide()
{
    const qint64 now = m_clock.elapsed();
    const double seconds = qBound(0.001, (now - m_lastMs) / 1000.0, 0.05);
    m_lastMs = now;
    scrollBy(m_speed * seconds);
    m_speed *= std::exp(-seconds / kGlideDecay);
    if (std::hypot(m_speed.x(), m_speed.y()) < kLeastSpeed) m_glideTimer->stop();
}

// What is typed into on the page: a text box or a form field.
QWidget *DocumentTouch::typedInto() const
{
    QWidget *focus = m_view->window()->focusWidget();
    return focus && focus->testAttribute(Qt::WA_InputMethodEnabled)
            && m_view->canvasWidget()->isAncestorOf(focus) ? focus : nullptr;
}

void DocumentTouch::type()
{
    // A note is typed beside the page.
    const QWidget *focus = m_view->window()->focusWidget();
    if (focus && focus->inputMethodQuery(Qt::ImEnabled).toBool()) QGuiApplication::inputMethod()->show();
    showCaret();
    // Once the zoom has its scroll bars, and once the keyboard is there.
    QTimer::singleShot(0, this, &DocumentTouch::showCaret);
    QTimer::singleShot(250, this, &DocumentTouch::showCaret);
}

// The keyboard may take half the screen; the line being typed stays above it.
void DocumentTouch::showCaret()
{
    if (!Finger::lately() || m_state != State::Idle || m_glideTimer->isActive()) return;
    const QWidget *editor = typedInto();
    if (!editor) return;
    const QRectF caret = editor->inputMethodQuery(Qt::ImCursorRectangle).toRectF();
    const QPoint top = editor->mapTo(m_view->canvasWidget(), caret.topLeft().toPoint());
    const int height = qRound(caret.height());
    const QRect box(editor->mapTo(m_view->canvasWidget(), QPoint()), editor->size());
    if (box.width() + 40 <= m_view->viewport()->width())
        m_view->ensureVisible(box.center().x(), top.y() + height / 2, box.width() / 2 + 20, height / 2 + 30);
    else
        m_view->ensureVisible(top.x(), top.y() + height / 2, 60, height / 2 + 30);
}

// Where the keyboard lies over the window instead of making room, the view ends above it.
void DocumentTouch::clearKeyboard()
{
    const int covered = typedInto() ? Finger::keyboardOver(m_view) : 0;
    m_view->keepClear(covered < m_view->height() / 2 + m_view->height() / 4 ? covered : 0);
}
