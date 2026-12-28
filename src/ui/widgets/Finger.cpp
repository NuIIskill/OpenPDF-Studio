#include "ui/widgets/Finger.hpp"

#include <QApplication>
#include <QInputMethod>
#include <QLineF>
#include <QPointerEvent>
#include <QPointingDevice>
#include <QScreen>
#include <QWidget>
#include <QtMath>

namespace {

constexpr int kNudge = 4;  // a pointer at rest is told of again when a window opens under it

}

Finger::Finger()
    : QObject(qApp)
{
    qApp->installEventFilter(this);
}

Finger *Finger::instance()
{
    static auto *self = new Finger;
    return self;
}

bool Finger::is(const QPointerEvent *event)
{
    const QPointingDevice *device = event->pointingDevice();
    return device && device->type() == QInputDevice::DeviceType::TouchScreen;
}

std::optional<QPoint> Finger::nearest(const QPoint &pos, const QList<QPoint> &grips, int reach)
{
    std::optional<QPoint> best;
    double least = reach;
    for (const QPoint &grip : grips) {
        const double far = QLineF(grip, pos).length();
        if (far > least) continue;
        least = far;
        best  = grip;
    }
    return best;
}

// How much of the widget the on-screen keyboard covers, counted from below.
int Finger::keyboardOver(const QWidget *widget)
{
    const QInputMethod *keyboard = QGuiApplication::inputMethod();
    if (!keyboard->isVisible()) return 0;
    const QRect screen = widget->screen()->geometry();
    const QRect place(widget->mapToGlobal(QPoint()), widget->size());
    QRectF keys = keyboard->keyboardRectangle();
    // It may be told in the pixels of the screen, of which there are more.
    const double pixels = widget->devicePixelRatio();
    if (keys.bottom() > screen.bottom() + 2)
        keys = QRectF(screen.topLeft() + (keys.topLeft() - screen.topLeft()) / pixels, keys.size() / pixels);
    if (!keys.intersects(place) || keys.bottom() < place.bottom()) return 0;
    return qMax(0, place.bottom() + 1 - qFloor(keys.top()));
}

bool Finger::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
        break;
    default:
        return false;
    }
    auto *pointer = static_cast<QPointerEvent *>(event);
    if (!event->spontaneous() || pointer->points().isEmpty()) return false;
    const bool finger = is(pointer);
    if (!finger && event->type() == QEvent::MouseMove) {
        const QPoint at = pointer->points().first().globalPosition().toPoint();
        const bool moved = m_pointer.x() >= 0 && (at - m_pointer).manhattanLength() > kNudge;
        if (moved || m_pointer.x() < 0) m_pointer = at;
        if (!moved) return false;
    }
    if (finger != m_lately) {
        m_lately = finger;
        Q_EMIT changed(finger);
    }
    return false;
}
