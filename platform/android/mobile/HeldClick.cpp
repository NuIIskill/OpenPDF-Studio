#include "HeldClick.hpp"

#include "Feel.hpp"

#include <QAbstractButton>
#include <QEvent>
#include <QTimer>

#include <utility>

HeldClick::HeldClick(QAbstractButton *button, std::function<void()> act)
    : QObject(button)
    , m_button(button)
    , m_rest(new QTimer(this))
{
    m_rest->setSingleShot(true);
    m_rest->setInterval(450);
    connect(m_rest, &QTimer::timeout, this, [this, act = std::move(act)]() {
        if (!m_button->isDown()) return;
        // Let go here, so lifting the finger is no click.
        m_button->setDown(false);
        Feel::pulse(Feel::Hold);
        act();
    });
    button->installEventFilter(this);
}

bool HeldClick::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && m_button->isEnabled()) m_rest->start();
    else if (event->type() == QEvent::MouseButtonRelease)                   m_rest->stop();
    return false;
}
