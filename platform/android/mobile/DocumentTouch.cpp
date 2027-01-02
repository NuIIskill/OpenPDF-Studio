#include "DocumentTouch.hpp"

#include "Feel.hpp"
#include "HeldShift.hpp"
#include "PageFit.hpp"
#include "PageHandle.hpp"
#include "PinchView.hpp"
#include "ReadingNote.hpp"
#include "TextTouch.hpp"
#include "ui/DocumentView.hpp"
#include "ui/edit/EditNotice.hpp"
#include "ui/edit/InlineEditor.hpp"
#include "ui/edit/TurnedFrame.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/view/ImageAnnotation.hpp"
#include "ui/view/SignaturePlacement.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextEdit>
#include <QTimer>
#include <QTouchEvent>
#include <QTransform>
#include <QVariantAnimation>

#include <cmath>

namespace {

constexpr int    kSlop       = 10;
constexpr int    kHoldMs     = 450;
constexpr int    kFrameMs    = 8;
constexpr double kGlideDecay = 0.325;
constexpr double kLeastSpeed = 30.0;
constexpr double kMostSpeed  = 6000.0;
constexpr int    kTrailMs    = 100;
constexpr int    kMostZoom   = 400;
constexpr int    kLeastZoom  = 25;
constexpr int    kTypingZoom = 90;
constexpr int    kTwiceMs    = 300;
constexpr int    kTwiceApart = 40;
constexpr int    kZoomMs     = 200;
constexpr int    kSnapMs     = 120;
constexpr double kMarkReach  = 26.0;
constexpr int    kPullEdge   = 44;  // how close to the edge a finger that marks pulls the page on
constexpr int    kPullMs     = 16;
constexpr double kMostPull   = 14.0;

}

DocumentTouch::DocumentTouch(DocumentView *view)
    : QObject(view)
    , m_view(view)
    , m_handle(new PageHandle(view))
    , m_pinch(new PinchView(view))
    , m_text(new TextTouch(view))
    , m_words(view)
{
    QWidget *viewport = view->viewport();
    viewport->setAttribute(Qt::WA_AcceptTouchEvents);
    viewport->installEventFilter(this);

    m_holdTimer = new QTimer(this);
    m_holdTimer->setSingleShot(true);
    m_holdTimer->setInterval(kHoldMs);
    connect(m_holdTimer, &QTimer::timeout, this, &DocumentTouch::hold);

    m_glideTimer = new QTimer(this);
    m_glideTimer->setTimerType(Qt::PreciseTimer);
    m_glideTimer->setInterval(kFrameMs);
    connect(m_glideTimer, &QTimer::timeout, this, &DocumentTouch::glide);

    m_grips = new MarkGrips(view, &m_words);
    m_pullTimer = new QTimer(this);
    m_pullTimer->setInterval(kPullMs);
    connect(m_pullTimer, &QTimer::timeout, this, &DocumentTouch::pullPage);

    m_zooming = new QVariantAnimation(this);
    m_zooming->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_zooming, &QVariantAnimation::valueChanged, this, [this](const QVariant &percent) {
        m_pinch->stretch(percent.toDouble(), m_last);
        m_handle->showZoom(qRound(percent.toDouble()));
    });
    connect(m_zooming, &QVariantAnimation::finished, this, &DocumentTouch::finishZoom);

    connect(QGuiApplication::inputMethod(), &QInputMethod::cursorRectangleChanged,
            this, &DocumentTouch::showCaret);
}

DocumentTouch::~DocumentTouch() = default;

bool DocumentTouch::eventFilter(QObject *watched, QEvent *event)
{
    // Android marks the word under a resting finger by itself; here holding means Shift.
    if (m_editor && watched == m_editor) {
        if (event->type() != QEvent::InputMethod) return false;
        const auto *input = static_cast<QInputMethodEvent *>(event);
        return input->commitString().isEmpty() && input->preeditString().isEmpty();
    }
    switch (event->type()) {
    case QEvent::Resize:
        if (m_pinch->active()) finishZoom();
        QTimer::singleShot(60, this, &DocumentTouch::showCaret);
        return false;
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        break;
    default:
        return QObject::eventFilter(watched, event);
    }

    if (event->type() == QEvent::TouchBegin) m_reading.reset();
    auto *touch = static_cast<QTouchEvent *>(event);
    touch->accept();
    const QList<QEventPoint> &points = touch->points();
    if (points.isEmpty()) return true;
    // Every point knows its own widget only, here they count in the viewport.
    const auto place = [this](const QEventPoint &point) {
        return m_view->viewport()->mapFromGlobal(point.globalPosition());
    };
    const QPointF at = place(points.first());

    if (event->type() == QEvent::TouchCancel) {
        if (m_state == State::Mouse) sendMouse(QEvent::MouseButtonRelease, m_last);
        if (m_state == State::Pinching) finishZoom();
        m_holdTimer->stop();
        m_state = State::Idle;
        endLift();
        endHold();
        m_grips->setBusy(false);
        return true;
    }
    if (event->type() == QEvent::TouchBegin) begin(at);

    if (m_view->pageCount() > 0 && points.size() >= 2 && m_state != State::Mouse
            && m_view->viewMode() == DocumentView::ViewMode::Single && event->type() != QEvent::TouchEnd) {
        const QPointF other = place(points.at(1));
        if (m_state != State::Pinching) startPinch(at, other);
        else                            pinchTo(at, other);
        if (points.at(0).state() == QEventPoint::Released
                || points.at(1).state() == QEventPoint::Released) {
            m_state = State::Done;
            endPinch();
        }
        return true;
    }
    if (event->type() == QEvent::TouchUpdate) slideTo(at);
    if (event->type() == QEvent::TouchEnd)    end(at);
    return true;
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
                || qobject_cast<QComboBox *>(w))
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

void DocumentTouch::begin(const QPointF &at)
{
    m_glideTimer->stop();
    if (m_pinch->active()) finishZoom();
    m_clock.start();
    m_lastMs = 0;
    m_start  = at;
    m_aim    = aimed(at);
    m_last   = at;
    m_rest   = {};
    m_speed  = {};
    endHold();
    m_editor = qobject_cast<InlineEditor *>(m_view->window()->focusWidget());
    if (m_editor) m_editor->installEventFilter(this);
    m_trail.clear();
    mark(at);
    m_end = m_grips->at(at);
    if (m_end != MarkGrips::None) {
        m_words.takeEnd(m_end == MarkGrips::Last);
        m_toLetter  = m_grips->letter(m_end) - at;
        m_marksPage = true;
        m_state     = State::Marking;
        m_grips->setBusy(true);
        return;
    }
    m_state  = State::Waiting;
    m_holdTimer->start();
}

void DocumentTouch::slideTo(const QPointF &at)
{
    if (m_state == State::Waiting) {
        if ((at - m_start).manhattanLength() < kSlop) return;
        m_holdTimer->stop();
        if (m_held && m_reading) {
            m_reading.reset();
            endHold();
        }
        // Dragging from beside the text starts at the nearest of it.
        if (m_held && !m_marks && !m_marksPage && m_words.takes(m_start))
            m_marksPage = m_words.mark(m_start, true);
        const bool notes = m_view->activeToolId() == QLatin1String("comment");
        const QPointF from = notes ? m_aim : m_start;
        QWidget *const grabbed = m_marks ? nullptr : m_text->grabbed(m_start);
        // Over the text of an open box a finger scrolls like anywhere else.
        if (m_marks || m_marksPage)                                     m_state = State::Marking;
        else if (grabbed || m_held || (takesFinger(from) && !m_text->onBox(m_start))) startDrag(from, grabbed);
        else                                                            m_state = State::Sliding;
        if (m_state != State::Mouse) m_grips->setBusy(true);
    }
    if (m_state == State::Marking) {
        if (m_marks) return m_text->markTo(at);
        m_last = at;
        if (!m_pullTimer->isActive()) m_pullTimer->start();
        return markOn();
    }
    if (m_state == State::Mouse) {
        sendMouse(QEvent::MouseMove, at);
        m_last = at;
        return;
    }
    if (m_state != State::Sliding) return;

    const QPointF by = m_last - at;
    m_last = at;
    mark(at);
    scrollBy(by);
}

void DocumentTouch::markOn()
{
    if (m_end == MarkGrips::None) m_words.markTo(m_last);
    else                          m_words.moveEnd(m_last + m_toLetter);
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

// Android hands over moves in bunches, so only the way of the last moments tells the speed.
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
    const double before  = m_pinch->percent();
    const double least   = qMin(kLeastZoom, m_pinchFit);
    const double percent = qBound<double>(least, m_pinchZoom * QLineF(a, b).length() / m_pinchLength, kMostZoom);
    m_pinch->stretch(percent, m_last);
    if (percent == before) return;
    m_handle->showZoom(qRound(percent));
    if ((before - m_pinchFit) * (percent - m_pinchFit) < 0 || percent == least || percent == kMostZoom)
        Feel::pulse(Feel::Step);
}

// Close to the width of the screen it slides in there.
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
    moveHandle();
}

void DocumentTouch::end(const QPointF &at)
{
    m_holdTimer->stop();
    const State was = m_state;
    m_state = State::Idle;
    if (was == State::Mouse) {
        if (m_carries) sendMouse(QEvent::MouseButtonPress, at);
        sendMouse(QEvent::MouseButtonRelease, at);
        endLift();
        // A frame drawn around no text is one for new text.
        if (m_shift == Words::FrameText && m_text->toolActive() && !m_text->box()) {
            m_shift.reset();
            drawFrame(QRectF(m_start, at).normalized());
        }
        if (m_text->box()) type();
        moveHandle();
    } else if (was == State::Pinching) {
        endPinch();
    } else if (was == State::Waiting && m_held) {
        if (!m_reading) rest(m_start);
    } else if (was == State::Waiting) {
        tap(m_aim);
    } else if (was == State::Sliding && m_clock.elapsed() - m_lastMs < 60) {
        m_speed  = speed();
        m_lastMs = m_clock.elapsed();
        if (std::hypot(m_speed.x(), m_speed.y()) > kLeastSpeed) m_glideTimer->start();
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
        Feel::pulse(Feel::Hold);
        m_carries = true;
        m_target  = m_view->viewport();
        m_state   = State::Mouse;
        sendMouse(QEvent::MouseMove, m_start);
        return;
    }
    if (m_text->mark(m_start)) {
        m_marks = true;
        Feel::pulse(Feel::Hold);
        return;
    }
    if (m_words.takes(m_start)) {
        // A scan is read first. By then the finger may have left, the word is marked all the same.
        if (waitsForText(m_start, [this](const QPointF &now) {
                if (markWord(now) && m_state == State::Idle) endHold();
            })) return Feel::pulse(Feel::Hold);
        if (markWord(m_start)) return Feel::pulse(Feel::Hold);
    }
    m_shift = HeldShift::at(m_view, m_start);
    if (m_view->pageCount() > 0 && (m_shift || !takesFinger(m_start))) Feel::pulse(Feel::Hold);
    if (!m_shift) return;
    HeldShift::press(m_view, true);
    m_handle->showHint(Words::get(*m_shift));
}

bool DocumentTouch::markWord(const QPointF &at)
{
    m_grips->setBusy(m_state != State::Idle);
    return m_marksPage = m_words.mark(at);
}

void DocumentTouch::endHold()
{
    if (m_shift) HeldShift::press(m_view, false);
    if (m_editor) m_editor->removeEventFilter(this);
    m_editor = nullptr;
    m_held  = false;
    m_marks = false;
    m_marksPage = false;
    m_shift.reset();
}

// Holding without moving is a click with Shift, then asks for what can be done there.
void DocumentTouch::rest(const QPointF &at)
{
    if (m_marks) return QGuiApplication::inputMethod()->show();
    if (m_marksPage) return;
    const QWidget *child = m_view->viewport()->childAt(at.toPoint());
    const bool onlyMenu = child && child->contextMenuPolicy() == Qt::CustomContextMenu;
    if (!onlyMenu) {
        startMouse(at);
        m_state = State::Idle;
        sendMouse(QEvent::MouseButtonRelease, at);
    }
    endHold();
    sendMenu(at);
}

bool DocumentTouch::reads(const QPointF &at) const
{
    const QString tool = m_view->activeToolId();
    return (tool.isEmpty() || tool == QLatin1String("select") || tool == QLatin1String("pan"))
        && m_view->viewMode() == DocumentView::ViewMode::Single && m_view->pageCount() > 0
        && !takesFinger(at);
}

void DocumentTouch::zoomTo(int percent, int ms)
{
    m_zooming->setDuration(ms);
    m_zooming->setStartValue(m_pinch->percent());
    m_zooming->setEndValue(double(percent));
    m_zooming->start();
}

// A scan is read first, which may take a while: nothing is held up, and the tap is
// made up for once there is text to open. Any other touch in between drops it.
bool DocumentTouch::waitsForText(const QPointF &at, const std::function<void(const QPointF &)> &then)
{
    QWidget *canvas = m_view->canvasWidget(), *viewport = m_view->viewport();
    const QPoint onCanvas = canvas->mapFrom(viewport, at.toPoint());
    const auto [page, label] = m_view->pageAtCanvasPos(onCanvas);
    if (!label || !m_view->scanUnread(page) || m_view->hasTextAt(onCanvas)) return false;
    const QPointF place = QPointF(onCanvas - label->pos()) / m_view->screenScale();
    m_reading = std::make_unique<ReadingNote>(m_view, m_handle, page);
    connect(m_reading.get(), &ReadingNote::read, this, [this, page, place, then]() {
        m_reading.release()->deleteLater();
        m_handle->hide();
        const QLabel *label = m_view->pageLabel(page);
        if (!label) return;
        const QPointF now = m_view->canvasWidget()->mapTo(m_view->viewport(),
                                                          label->pos() + place * m_view->screenScale());
        if (QRectF(m_view->viewport()->rect()).contains(now)) then(now);
    });
    m_view->worker()->readScan(page);
    return true;
}

void DocumentTouch::tap(const QPointF &at, bool waited)
{
    // A signature lands where it was tapped, whatever lies there and whichever tool is in hand.
    if (placing()) {
        startMouse(m_start, m_view->viewport());
        m_state = State::Idle;
        sendMouse(QEvent::MouseButtonRelease, m_start);
        Q_EMIT tapped();
        return;
    }
    const bool twice = !waited && m_tapClock.isValid() && m_tapClock.elapsed() < kTwiceMs
                    && (at - m_tapAt).manhattanLength() < kTwiceApart;
    m_tapAt = at;
    if (twice && reads(at)) {
        m_tapClock.invalidate();
        const int fit = PageFit::zoom(m_view);
        m_last = at;
        m_pinch->start(at);
        zoomTo(m_view->zoomPercent() > fit * 1.15 ? fit : qMax(100, 2 * fit), kZoomMs);
        Feel::pulse(Feel::Step);
        return;
    }
    QWidget *const meant = m_text->tapped(at);
    if (twice && m_text->box() && meant == m_text->box()->editor()->viewport()) {
        m_text->selectWord(at);
        return;
    }
    m_tapClock.start();
    Q_EMIT tapped();
    if (!takesFinger(at)) m_view->noteLayer()->closeBox();
    const bool wasOpen = m_text->box();
    // Text too small to aim at and to read while typing is brought closer first.
    if (m_view->activeToolId() == QLatin1String("text") && !takesFinger(at)
            && m_view->viewMode() == DocumentView::ViewMode::Single
            && m_view->pageCount() > 0 && m_view->zoomPercent() < kTypingZoom)
        m_view->zoomAt(kTypingZoom, at.toPoint());
    const bool onPage = !takesFinger(at);
    if (m_text->toolActive() && onPage && !waited && waitsForText(at, [this](const QPointF &now) {
            if (m_text->toolActive()) tap(now, true);
        })) return;
    if (m_text->toolActive() && (onPage || meant == m_view->viewport())) m_text->holdKeyboard();
    startMouse(at, meant);
    m_state = State::Idle;
    sendMouse(QEvent::MouseButtonRelease, at);
    // A tap that closes a box is done with it, the next one starts another.
    if (onPage && !wasOpen && !m_text->box() && m_text->toolActive() && !QApplication::activeModalWidget())
        if (const QRectF frame = m_text->newBox(at); !frame.isEmpty()) drawFrame(frame);
    m_text->letKeyboard();
    type();
}

void DocumentTouch::drawFrame(const QRectF &frame)
{
    startMouse(frame.topLeft(), m_view->viewport());
    m_state = State::Idle;
    sendMouse(QEvent::MouseMove, frame.bottomRight());
    const ReadingNote note(m_view, m_handle, m_view->currentPage());
    sendMouse(QEvent::MouseButtonRelease, frame.bottomRight());
}

// Brings the keyboard for an open box or field, and its line above it.
void DocumentTouch::type()
{
    if (typedInto()) QGuiApplication::inputMethod()->show();
    showCaret();
    // Once the zoom has its scroll bars, and once the keyboard is there.
    QTimer::singleShot(0, this, &DocumentTouch::showCaret);
    QTimer::singleShot(250, this, &DocumentTouch::showCaret);
}

void DocumentTouch::startMouse(const QPointF &at, QWidget *target)
{
    m_pinch->drop();
    m_state  = State::Mouse;
    QWidget *viewport = m_view->viewport();
    QWidget *child = viewport->childAt(at.toPoint());
    m_target = target ? target : child ? child : viewport;
    m_last   = at;
    // Only a real click would select it.
    if (qobject_cast<ImageAnnotation *>(m_target)) m_target->setFocus(Qt::MouseFocusReason);
    sendMouse(QEvent::MouseButtonPress, at);
}

bool DocumentTouch::placing() const
{
    const auto *signature = m_view->findChild<SignaturePlacement *>();
    return signature && signature->isActive();
}

void DocumentTouch::endLift()
{
    m_carries = false;
    if (m_lifted) m_lifted->setEditActive(false);
    m_lifted = nullptr;
}

void DocumentTouch::startDrag(const QPointF &at, QWidget *grabbed)
{
    auto *placed = m_held ? qobject_cast<ImageAnnotation *>(m_view->viewport()->childAt(at.toPoint())) : nullptr;
    if (placed && !placed->isEditActive()) {
        m_lifted = placed;
        placed->setEditActive(true);
    }
    startMouse(at, grabbed);
    if (grabbed) return;
    QWidget *const pressed = m_target;
    QWidget *child = m_view->viewport()->childAt(at.toPoint());
    if (child == pressed) return;
    // A picture the press took off the page is what the finger goes on with.
    if (auto *picture = qobject_cast<ImageAnnotation *>(child)) {
        m_target = picture;
        sendMouse(QEvent::MouseButtonPress, at);
    }
}

void DocumentTouch::sendMouse(QEvent::Type type, const QPointF &at)
{
    if (!m_target) return;
    QWidget *viewport = m_view->viewport();
    const QPointF global = viewport->mapToGlobal(at);
    const QPointF local  = m_target->mapFromGlobal(global);
    const bool moving  = type == QEvent::MouseMove;
    const bool release = type == QEvent::MouseButtonRelease;
    QMouseEvent mouse(type, local, m_target->window()->mapFromGlobal(global), global,
                      moving ? Qt::NoButton : Qt::LeftButton,
                      release ? Qt::NoButton : Qt::LeftButton,
                      m_shift ? Qt::ShiftModifier : Qt::NoModifier);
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
    const int before = down->value();
    down->setValue(before + whole.y());
    moveHandle();
    if (down->value() == before) return;
    m_handle->showPlace();
    Q_EMIT slid(down->value() - before);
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

void DocumentTouch::showCaret()
{
    // The keyboard takes half the screen; the line being typed stays above it.
    const QWidget *editor = typedInto();
    if (m_quiet || m_state != State::Idle || !editor) return;
    const QRectF caret = editor->inputMethodQuery(Qt::ImCursorRectangle).toRectF();
    const QPoint top = editor->mapTo(m_view->canvasWidget(), caret.topLeft().toPoint());
    const int height = qRound(caret.height());
    const QRect box(editor->mapTo(m_view->canvasWidget(), QPoint()), editor->size());
    const int room = m_view->viewport()->width();
    if (box.width() + 40 <= room)
        m_view->ensureVisible(box.center().x(), top.y() + height / 2, box.width() / 2 + 20, height / 2 + 30);
    else
        m_view->ensureVisible(top.x(), top.y() + height / 2, 60, height / 2 + 30);
    if (auto *notice = m_view->findChild<EditNotice *>(); notice && notice->isVisible()) notice->reposition();
    moveHandle();
}

// Qt tells Android where the text is only when the editor moves within its parent,
// not when the whole box or the page does.
void DocumentTouch::moveHandle()
{
    const QWidget *editor = typedInto();
    if (!editor) return;
    const QPoint at = editor->mapTo(editor->window(), QPoint());
    const QTransform to = QTransform::fromTranslate(at.x(), at.y());
    QInputMethod *method = QGuiApplication::inputMethod();
    if (method->inputItemTransform() == to) return;
    const QScopedValueRollback quiet(m_quiet, true);
    method->setInputItemTransform(to);
}
