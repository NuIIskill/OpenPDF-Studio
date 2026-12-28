#include "FingerScroll.hpp"

#include "Feel.hpp"
#include "RowDrag.hpp"
#include "ui/notes/NoteDrag.hpp"
#include "ui/organizer/PageCard.hpp"
#include "ui/sign/SignaturePad.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScrollBar>
#include <QScroller>
#include <QSlider>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>

#include <utility>

namespace {

constexpr int kHoldMs = 450;
constexpr int kKnob   = 16;

}

FingerScroll::FingerScroll()
    : QObject(qApp)
    , m_wait(new QTimer(this))
{
    m_wait->setSingleShot(true);
    m_wait->setInterval(kHoldMs);
    connect(m_wait, &QTimer::timeout, this, &FingerScroll::rest);
    qApp->installEventFilter(this);
}

void FingerScroll::grab(QWidget *viewport)
{
    static auto *self = new FingerScroll;
    if (auto *list = qobject_cast<QAbstractItemView *>(viewport->parentWidget())) RowDrag::adopt(list);
    QScroller::grabGesture(viewport, QScroller::TouchGesture);
    QObject::connect(QScroller::scroller(viewport), &QScroller::stateChanged, self,
                     [](QScroller::State state) { if (state == QScroller::Dragging) self->letGo(); });
}

FingerScroll::Drags FingerScroll::drags(const QWidget *widget)
{
    for (const QWidget *w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget()) {
        if (qobject_cast<const SignaturePad *>(w) || qobject_cast<const QAbstractSlider *>(w)
                || dynamic_cast<const DragDots *>(w) || w->objectName() == QLatin1String("NoteGrip"))
            return Drags::AtOnce;
        if (qobject_cast<const PageCard *>(w) || w->findChild<NoteDrag *>(Qt::FindDirectChildrenOnly))
            return Drags::Rested;
        if (const QAbstractItemView *list = RowDrag::listAt(w))
            return slides(list->viewport()) ? Drags::Rested : Drags::AtOnce;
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
    m_sorts = drags == Drags::AtOnce && RowDrag::listAt(widget);
    m_waits = drags == Drags::Rested && slides(widget);
    // A list to pick from opens at the press, its menu would lie over it.
    m_menu  = widget->contextMenuPolicy() == Qt::CustomContextMenu && !qobject_cast<QComboBox *>(widget)
            ? widget : nullptr;
    if (drags == Drags::AtOnce)                stopSliding(widget);
    else if (drags == Drags::Rested || m_menu) m_wait->start();
}

void FingerScroll::rest()
{
    if (!m_first) return;
    if (m_menu) {
        const QPointer<QWidget> widget = m_menu;
        letGo();
        Feel::pulse(Feel::Hold);
        QContextMenuEvent menu(QContextMenuEvent::Mouse, widget->mapFromGlobal(m_from), m_from);
        QApplication::sendEvent(widget, &menu);
        return;
    }
    stopSliding(m_first);
    m_waits  = false;
    m_rested = true;
    m_sorts  = RowDrag::listAt(m_first);
    Feel::pulse(Feel::Hold);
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
    if (std::exchange(m_sorts, false)) new RowDrag(RowDrag::listAt(widget), m_from);
    return false;
}

// The desktop's knob and groove are a few points high. Here the knob comes to the finger.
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
    case QEvent::TouchBegin:
        m_wait->stop();
        m_first = m_letGo = nullptr;
        m_waits = m_rested = m_sorts = false;
        return false;
    case QEvent::MouseButtonPress: {
        auto *widget = qobject_cast<QWidget *>(watched);
        // A list that pops up slides by itself, see PickList.
        if (!widget || widget->window()->windowType() == Qt::Popup) return false;
        // Offered to the parents too when the widget itself does not want it.
        if (!m_first) press(widget, static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
        m_letGo = nullptr;
        if (auto *slider = qobject_cast<QSlider *>(widget)) return pull(slider, static_cast<QMouseEvent *>(event));
        return false;
    }
    case QEvent::MouseMove:
        if (auto *slider = qobject_cast<QSlider *>(watched); slider && slider->isSliderDown())
            return pull(slider, static_cast<QMouseEvent *>(event));
        return watched->isWidgetType()
            && move(static_cast<QWidget *>(watched), static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
    case QEvent::MouseButtonRelease: {
        m_wait->stop();
        // A page the finger rested on is clicked as with Shift: all pages up to it are taken.
        if (auto *card = qobject_cast<PageCard *>(watched); card && std::exchange(m_rested, false)) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            QMouseEvent shifted(mouse->type(), mouse->position(), mouse->globalPosition(), mouse->button(),
                                mouse->buttons(), Qt::ShiftModifier);
            QApplication::sendEvent(card, &shifted);
            return true;
        }
        if (!watched->isWidgetType()) return false;
        if (auto *slider = qobject_cast<QSlider *>(watched); slider && slider->isSliderDown())
            pull(slider, static_cast<QMouseEvent *>(event));
        const bool swallow = m_letGo && watched == m_letGo;
        m_letGo = nullptr;
        m_first = nullptr;
        return swallow;
    }
    default:
        return false;
    }
}
