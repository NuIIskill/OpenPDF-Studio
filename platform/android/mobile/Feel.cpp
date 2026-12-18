#include "Feel.hpp"

#include "app/AppConfig.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCursor>
#include <QGuiApplication>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#endif

namespace {

const QString kKey = QStringLiteral("mobile/vibration");
bool g_on = true;

}

Feel::Feel(QObject *parent)
    : QObject(parent)
{
    g_on = AppConfig::store().value(kKey, true).toBool();
}

bool Feel::isOn() { return g_on; }

void Feel::setOn(bool on)
{
    g_on = on;
    AppConfig::store().setValue(kKey, on);
}

void Feel::pulse(Pulse kind)
{
    if (!g_on) return;
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>("com/openpdfstudio/android/Touch", "pulse",
                                       "(Landroid/app/Activity;I)V",
                                       activity.object<jobject>(), jint(kind));
#else
    Q_UNUSED(kind);
#endif
}

bool Feel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Show) {
        if (const auto *box = qobject_cast<QMessageBox *>(watched);
            box && (box->icon() == QMessageBox::Warning || box->icon() == QMessageBox::Critical))
            pulse(Fail);
        return false;
    }
    if (event->type() != QEvent::MouseButtonRelease || !watched->isWidgetType()) return false;
    auto *widget = static_cast<QWidget *>(watched);
    if (setsOff(widget, static_cast<QMouseEvent *>(event))) pulse(Press);
    QTimer::singleShot(0, widget, [widget]() { coolDown(widget); });
    return false;
}

bool Feel::setsOff(QWidget *widget, const QMouseEvent *event)
{
    const QPoint at = event->position().toPoint();
    if (!widget->isEnabled() || !widget->rect().contains(at)) return false;
    if (const auto *button = qobject_cast<QAbstractButton *>(widget)) return button->isDown();
    if (const auto *menu = qobject_cast<QMenu *>(widget)) {
        const QAction *action = menu->actionAt(at);
        return action && action->isEnabled() && !action->isSeparator();
    }
    if (const auto *view = qobject_cast<QAbstractItemView *>(widget->parentWidget()))
        return view->viewport() == widget && view->indexAt(at).isValid();
    if (qobject_cast<QComboBox *>(widget)) return true;
    // Cards and tabs that are no buttons but show a mouse that they can be clicked.
    return widget->testAttribute(Qt::WA_SetCursor) && widget->cursor().shape() == Qt::PointingHandCursor;
}

void Feel::coolDown(QWidget *widget)
{
    for (QWidget *w = widget; w; w = w->isWindow() ? nullptr : w->parentWidget()) {
        if (!w->testAttribute(Qt::WA_UnderMouse)) continue;
        w->setAttribute(Qt::WA_UnderMouse, false);
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(w, &leave);
        w->update();
    }
}
