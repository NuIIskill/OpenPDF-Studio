#include "ui/widgets/FingerScroll.hpp"

#include "ui/widgets/Finger.hpp"
#include "ui/widgets/PickList.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QInputMethod>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSlider>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>

namespace {

constexpr int  kHoldMs  = 450;
constexpr int  kKnob    = 16;
constexpr int  kAbove   = 12;  // between what is typed and the on-screen keyboard
constexpr auto kDrags   = "fingerDrags";
constexpr auto kLeftOut = "fingerLeftOut";

}

FingerScroll::FingerScroll()
    : QObject(qApp)
    , m_wait(new QTimer(this))
{
    m_wait->setSingleShot(true);
    m_wait->setInterval(kHoldMs);
    connect(m_wait, &QTimer::timeout, this, &FingerScroll::rest);
    qApp->installEventFilter(this);

    const QInputMethod *keyboard = QGuiApplication::inputMethod();
    connect(keyboard, &QInputMethod::keyboardRectangleChanged, this, &FingerScroll::clearKeyboard);
    connect(keyboard, &QInputMethod::visibleChanged, this, &FingerScroll::clearKeyboard);
    connect(qApp, &QApplication::focusChanged, this, &FingerScroll::clearKeyboard);
}

void FingerScroll::start()
{
    if (!s_self) s_self = new FingerScroll;
}

void FingerScroll::setDrags(QWidget *widget, Drags drags)
{
    widget->setProperty(kDrags, int(drags));
}

void FingerScroll::leaveOut(QWidget *scrollArea)
{
    scrollArea->setProperty(kLeftOut, true);
}

void FingerScroll::grab(QWidget *viewport)
{
    if (QScroller::hasScroller(viewport)) return;
    QScroller::grabGesture(viewport, QScroller::TouchGesture);
    connect(QScroller::scroller(viewport), &QScroller::stateChanged, this,
            [this](QScroller::State state) { if (state == QScroller::Dragging) letGo(); });
}

FingerScroll::Drags FingerScroll::drags(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget()) {
        if (const QVariant own = w->property(kDrags); own.isValid()) return Drags(own.toInt());
        if (qobject_cast<const QAbstractSlider *>(w)) return Drags::AtOnce;
        if (const auto *list = qobject_cast<const QAbstractItemView *>(w->parentWidget());
                list && list->viewport() == w && list->dragDropMode() == QAbstractItemView::InternalMove)
            return slides(w) ? Drags::Rested : Drags::AtOnce;
        if (qobject_cast<const QAbstractButton *>(w) || qobject_cast<const QLineEdit *>(w)
                || qobject_cast<const QTextEdit *>(w))
            return Drags::Never;
    }
    return Drags::Never;
}

bool FingerScroll::slides(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget())
        if (const auto *area = qobject_cast<const QAbstractScrollArea *>(w);
                area && QScroller::hasScroller(area->viewport())
                && (area->verticalScrollBar()->maximum() > 0 || area->horizontalScrollBar()->maximum() > 0))
            return true;
    return false;
}

void FingerScroll::stopSliding(QWidget *widget)
{
    for (QWidget *w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget())
        if (QScroller::hasScroller(w)) QScroller::scroller(w)->stop();
}

void FingerScroll::press(QWidget *widget, const QPoint &global)
{
    m_first = widget;
    m_from  = global;
    const Drags drags = FingerScroll::drags(widget);
    m_waits = drags == Drags::Rested && slides(widget);
    // A list to pick from has the place, its menu would lie over it.
    const bool field = qobject_cast<const QLineEdit *>(widget)
                    || qobject_cast<const QTextEdit *>(widget->parentWidget());
    const Qt::ContextMenuPolicy policy = widget->contextMenuPolicy();
    m_menu  = (policy == Qt::CustomContextMenu && !qobject_cast<QComboBox *>(widget))
                   || (policy == Qt::DefaultContextMenu && field) ? widget : nullptr;
    if (drags == Drags::AtOnce)                stopSliding(widget);
    else if (drags == Drags::Rested || m_menu) m_wait->start();
}

void FingerScroll::rest()
{
    if (!m_first) return;
    if (m_menu) {
        const QPointer<QWidget> widget = m_menu;
        letGo();
        QContextMenuEvent menu(QContextMenuEvent::Mouse, widget->mapFromGlobal(m_from), m_from);
        QApplication::sendEvent(widget, &menu);
        return;
    }
    stopSliding(m_first);
    m_waits  = false;
    m_rested = true;
}

void FingerScroll::letGo()
{
    m_wait->stop();
    if (!m_first) return;
    QWidget *widget = m_first;
    m_first = nullptr;
    const QPointF away(-10000, -10000);
    QMouseEvent release(QEvent::MouseButtonRelease, away, away, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &release);
    m_letGo = widget;
}

bool FingerScroll::move(QWidget *widget, const QPoint &global)
{
    if (widget == m_letGo) return true;
    if (widget != m_first) return false;
    const QPoint way = global - m_from;
    if (way.manhattanLength() <= QApplication::startDragDistance()) return m_waits;
    // Lists run up and down, so going sideways means the thing itself.
    if (m_waits && qAbs(way.x()) > 2 * qAbs(way.y())) {
        stopSliding(widget);
        m_waits = false;
    }
    if (m_waits) return true;
    m_wait->stop();
    return false;
}

bool FingerScroll::release(QWidget *widget, const QMouseEvent *event)
{
    m_wait->stop();
    if (auto *slider = qobject_cast<QSlider *>(widget); slider && slider->isSliderDown()) pull(slider, event);
    const bool swallow = m_letGo && widget == m_letGo;
    m_letGo = nullptr;
    m_first = nullptr;
    return swallow;
}

// What is typed into in a panel or dialog goes above the keyboard, the page sees to that by itself.
void FingerScroll::clearKeyboard()
{
    QWidget *field = QApplication::focusWidget();
    QScrollArea *area = nullptr;
    for (QWidget *w = field; w && !area; w = w->isWindow() ? nullptr : w->parentWidget())
        area = qobject_cast<QScrollArea *>(w);
    if (area && area->property(kLeftOut).isValid()) area = nullptr;
    const int covered = area && Finger::lately() ? Finger::keyboardOver(area->viewport()) : 0;
    QWidget *lifted = covered > 0 ? area->widget() : nullptr;
    if (m_lifted && m_lifted != lifted) m_lifted->setContentsMargins({});
    m_lifted = lifted;
    if (!lifted) return;
    lifted->setContentsMargins(0, 0, 0, covered);
    // Once the area knows of the room below.
    QTimer::singleShot(0, field, [field, area = QPointer(area), covered] {
        if (!area || !area->isAncestorOf(field)) return;
        const int top  = field->mapTo(area->viewport(), QPoint()).y();
        const int over = top + field->height() + kAbove - (area->viewport()->height() - covered);
        if (over > 0) area->verticalScrollBar()->setValue(area->verticalScrollBar()->value() + qMin(over, top));
    });
}

// Knob and groove are a few points high, so the knob comes to the finger.
bool FingerScroll::pull(QSlider *slider, const QMouseEvent *event)
{
    if (slider->orientation() != Qt::Horizontal || !slider->isEnabled()) return false;
    slider->setSliderDown(event->type() != QEvent::MouseButtonRelease);
    if (slider->isSliderDown())
        slider->setSliderPosition(QStyle::sliderValueFromPosition(slider->minimum(), slider->maximum(),
            qRound(event->position().x()) - kKnob / 2, slider->width() - kKnob));
    return true;
}

bool FingerScroll::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Polish:
        if (auto *area = qobject_cast<QAbstractScrollArea *>(watched);
                area && !area->property(kLeftOut).isValid() && !qobject_cast<QTextEdit *>(area)
                && area->window()->windowType() != Qt::Popup)
            grab(area->viewport());
        else if (auto *list = qobject_cast<QComboBox *>(watched))
            PickList::fit(list);
        return false;
    case QEvent::TouchBegin:
        m_wait->stop();
        m_first = m_letGo = nullptr;
        m_waits = m_rested = false;
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        break;
    default:
        return false;
    }
    auto *widget = qobject_cast<QWidget *>(watched);
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (!widget || !Finger::is(mouse)) return false;

    if (event->type() == QEvent::MouseButtonPress) {
        // A list that pops up slides by itself, see PickList.
        if (widget->window()->windowType() == Qt::Popup) return false;
        // Offered to the parents too when the widget itself does not want it.
        if (!m_first) press(widget, mouse->globalPosition().toPoint());
        m_letGo = nullptr;
        auto *slider = qobject_cast<QSlider *>(widget);
        return slider && pull(slider, mouse);
    }
    if (event->type() == QEvent::MouseButtonRelease) return release(widget, mouse);
    if (auto *slider = qobject_cast<QSlider *>(widget); slider && slider->isSliderDown()) return pull(slider, mouse);
    return move(widget, mouse->globalPosition().toPoint());
}
