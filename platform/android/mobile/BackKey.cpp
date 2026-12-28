#include "BackKey.hpp"

#include "ToolSheets.hpp"
#include "ui/DocumentView.hpp"
#include "ui/MainWindow.hpp"
#include "ui/bars/FormatBar.hpp"
#include "ui/bookmarks/BookmarkPanel.hpp"
#include "ui/panels/TextPropertiesPanel.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#endif

#include <utility>

BackKey::BackKey(MainWindow *window)
    : QObject(window)
    , m_window(window)
{
    qApp->installEventFilter(this);
}

bool BackKey::eventFilter(QObject *watched, QEvent *event)
{
    const bool press = event->type() == QEvent::KeyPress;
    if ((!press && event->type() != QEvent::KeyRelease) || !watched->isWindowType()
            || static_cast<QKeyEvent *>(event)->key() != Qt::Key_Back)
        return QObject::eventFilter(watched, event);

    if (press) {
        m_leaves = !leaveInnermost();
    } else if (std::exchange(m_leaves, false)) {
        // Not on the press: without a window the release would find nobody, and Qt ends the app then.
#ifdef Q_OS_ANDROID
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
            QJniObject(QNativeInterface::QAndroidApplication::context())
                .callMethod<jboolean>("moveTaskToBack", true);
        });
#endif
    }
    event->accept();
    return true;
}

bool BackKey::leaveInnermost()
{
    const auto escape = [](QWidget *target) {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(target, &key);
        return true;
    };
    if (QWidget *popup = QApplication::activePopupWidget()) {
        popup->close();
        return true;
    }
    if (QWidget *dialog = QApplication::activeModalWidget()) return escape(dialog);
    // A presentation has a window of its own over the app.
    for (QWidget *front : QApplication::topLevelWidgets())
        if (front != m_window && front->isVisible() && front->windowType() == Qt::Window) return escape(front);

    if (auto *bookmarks = m_window->findChild<BookmarkPanel *>(); bookmarks && bookmarks->isVisible()) {
        Q_EMIT bookmarks->closeRequested();
        return true;
    }
    if (m_window->findChild<ToolSheets *>()->leave()) return true;
    if (const QWidget *text = m_window->findChild<TextPropertiesPanel *>(); text && text->isVisible()) {
        auto *bar = m_window->findChild<FormatBar *>();
        bar->setAdvancedChecked(false);
        Q_EMIT bar->advancedToggled(false);
        return true;
    }
    DocumentView *view = nullptr;
    for (DocumentView *each : m_window->findChildren<DocumentView *>())
        if (each->isVisible()) view = each;
    if (!view) return false;
    const QWidget *find = view->findChild<QWidget *>(QStringLiteral("DocumentFindBar"));
    if (find && find->isVisible()) return escape(find->findChild<QLineEdit *>());
    // Losing the focus takes over what was typed. The editor lets one loss pass
    // when its box has just been moved, so it may need a second.
    if (QPointer<QWidget> typing = m_window->focusWidget();
        typing && typing != view && view->isAncestorOf(typing)) {
        view->setFocus();
        if (typing && typing->isVisible()) {
            typing->setFocus();
            view->setFocus();
        }
        return true;
    }
    if (!view->selectedText().isEmpty()) return escape(view);
    const QString tool = view->activeToolId();
    return !tool.isEmpty() && tool != QLatin1String("select") && escape(view);
}
