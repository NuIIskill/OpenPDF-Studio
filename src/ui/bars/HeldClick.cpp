#include "ui/bars/HeldClick.hpp"

#include "ui/widgets/Finger.hpp"

#include <QAbstractButton>
#include <QMouseEvent>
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
        act();
    });
    button->installEventFilter(this);
}

bool HeldClick::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease) m_rest->stop();
    if (event->type() == QEvent::MouseButtonPress && m_button->isEnabled()
            && Finger::is(static_cast<QMouseEvent *>(event)))
        m_rest->start();
    return false;
}
