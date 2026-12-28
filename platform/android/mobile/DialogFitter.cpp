#include "DialogFitter.hpp"

#include "BarScroller.hpp"
#include "DialogLook.hpp"
#include "FingerScroll.hpp"
#include "PickList.hpp"
#include "Squeeze.hpp"
#include "ui/DocumentView.hpp"
#include "ui/widgets/PasswordDialog.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QInputMethod>
#include <QLayout>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QTextEdit>
#include <QTimer>
#include <QWindow>

namespace {

bool slidesByItself(const QAbstractScrollArea *area)
{
    return qobject_cast<const DocumentView *>(area) || qobject_cast<const QTextEdit *>(area)
        || dynamic_cast<const BarScroller *>(area);
}

/// One field to fill in and nothing else.
bool isQuestion(const QDialog *dialog)
{
    return qobject_cast<const QInputDialog *>(dialog) || qobject_cast<const PasswordDialog *>(dialog);
}

}

DialogFitter::DialogFitter(QObject *parent)
    : QObject(parent)
{
    // Android hands the focus back to the window behind a new dialog, which is
    // locked: keys typed would be lost and Back would leave the app.
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow *now) {
        const QWidget *dialog = QApplication::activeModalWidget();
        if (!now || !dialog || now == dialog->windowHandle()) return;
        QTimer::singleShot(50, this, []() {
            QWidget *open = QApplication::activeModalWidget();
            if (open && !QApplication::activePopupWidget()) open->activateWindow();
        });
    });
    // Turning the screen leaves an open dialog another shape, and so does the keyboard
    // before Android 15, which makes the screen smaller there.
    connect(qApp->primaryScreen(), &QScreen::availableGeometryChanged, this, [this]() {
        for (QWidget *window : QApplication::topLevelWidgets())
            if (auto *dialog = qobject_cast<QDialog *>(window); dialog && dialog->isVisible()) refit(dialog);
    });
}

bool DialogFitter::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ChildAdded) {
        if (auto *dialog = qobject_cast<QDialog *>(watched)) DialogLook::prepare(dialog);
    } else if (event->type() == QEvent::Polish) {
        if (auto *area = qobject_cast<QAbstractScrollArea *>(watched); area && !slidesByItself(area))
            FingerScroll::grab(area->viewport());
        if (auto *list = qobject_cast<QComboBox *>(watched)) PickList::fit(list);
    } else if (event->type() == QEvent::Show) {
        if (auto *dialog = qobject_cast<QDialog *>(watched)) {
            fit(dialog);
            DialogLook::dress(dialog);
        }
    } else if (event->type() == QEvent::Hide) {
        // With Android's picker closed Qt takes its window for inactive, and nothing gets the focus.
        if (auto *picker = qobject_cast<QFileDialog *>(watched); picker && picker->parentWidget())
            QTimer::singleShot(0, picker->parentWidget()->window(), [below = picker->parentWidget()->window()]() {
                QWidget *open = QApplication::activeModalWidget();
                if (!QApplication::activeWindow()) QApplication::setActiveWindow(open ? open : below);
            });
    }
    return QObject::eventFilter(watched, event);
}

void DialogFitter::fit(QDialog *dialog)
{
    const QRect screen = dialog->screen()->availableGeometry();
    const QSize room = screen.size();
    if (!dialog->layout()) return;
    if (qobject_cast<QMessageBox *>(dialog)) return;
    if (isQuestion(dialog)) return DialogLook::fitInput(dialog);

    const bool known = dialog->property("squeezed").toBool();
    const QSize need = dialog->minimumSizeHint().expandedTo(dialog->minimumSize());
    if (!known && need.width() <= room.width() && need.height() <= room.height()) {
        if (dialog->width() > room.width() || dialog->height() > room.height())
            dialog->resize(dialog->size().boundedTo(room));
        return;
    }
    if (dialog->property("room").toSize() != room) {
        dialog->setProperty("squeezed", true);
        dialog->setProperty("room", room);
        Squeeze::dialog(dialog, room);
    }
    dialog->setGeometry(screen);
}

void DialogFitter::refit(QDialog *dialog)
{
    const QPointer<QWidget> field = dialog->focusWidget();
    const bool typing = field && field->hasFocus() && field->testAttribute(Qt::WA_InputMethodEnabled);
    fit(dialog);
    // Content that slides from now on has lost the focus, and with it the keyboard.
    if (typing && field && !field->hasFocus()) {
        field->setFocus();
        QGuiApplication::inputMethod()->show();
    }
    if (dialog->property("squeezed").toBool() || isQuestion(dialog)) return;
    QRect place = dialog->rect();
    place.moveCenter(dialog->screen()->availableGeometry().center());
    dialog->move(place.topLeft());
}
