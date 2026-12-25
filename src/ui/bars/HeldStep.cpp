#include "ui/bars/HeldStep.hpp"

#include "ui/view/HeldShift.hpp"
#include "ui/widgets/Finger.hpp"
#include "ui/DocumentView.hpp"

#include <QAbstractButton>
#include <QMouseEvent>
#include <QTimer>

#include <utility>

namespace {

constexpr int kHoldMs  = 450;
constexpr int kLeastMs = 1500;  // the mark is worth a look even when the finger leaves at once

}

HeldStep::HeldStep(QAbstractButton *button, bool forward, std::function<DocumentView *()> view)
    : QObject(button)
    , m_button(button)
    , m_forward(forward)
    , m_current(std::move(view))
    , m_rest(new QTimer(this))
    , m_least(new QTimer(this))
{
    m_rest->setSingleShot(true);
    m_rest->setInterval(kHoldMs);
    connect(m_rest, &QTimer::timeout, this, &HeldStep::take);
    m_least->setSingleShot(true);
    m_least->setInterval(kLeastMs);
    connect(m_least, &QTimer::timeout, this, [this]() { if (!m_held) unmark(); });
    button->installEventFilter(this);
}

void HeldStep::take()
{
    DocumentView *view = m_current();
    if (!view || !m_button->isDown()) return;
    // Let go here, so lifting the finger is no second click.
    m_button->setDown(false);
    m_held   = true;
    m_marked = view;
    m_least->start();
    view->showStep(m_forward);
}

void HeldStep::unmark()
{
    m_least->stop();
    if (DocumentView *view = std::exchange(m_marked, nullptr)) HeldShift::press(view, false);
}

bool HeldStep::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
        unmark();
        if (m_button->isEnabled() && Finger::is(static_cast<QMouseEvent *>(event))) m_rest->start();
        return false;
    case QEvent::MouseMove:
        return m_held;
    case QEvent::MouseButtonRelease:
        m_rest->stop();
        if (std::exchange(m_held, false) && !m_least->isActive()) unmark();
        return false;
    default:
        return false;
    }
}
