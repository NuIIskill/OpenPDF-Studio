#include "KeyboardLift.hpp"

#include <QApplication>
#include <QDialog>
#include <QInputMethod>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>

namespace {

constexpr int kBelow     = 16;
constexpr int kSettledMs = 80;

}

KeyboardLift::KeyboardLift(QObject *parent)
    : QObject(parent)
{
    const QInputMethod *input = QGuiApplication::inputMethod();
    // Once the keyboard is there and the dialog laid out.
    m_settled = new QTimer(this);
    m_settled->setSingleShot(true);
    m_settled->setInterval(kSettledMs);
    connect(m_settled, &QTimer::timeout, this, &KeyboardLift::follow);
    const auto wait = qOverload<>(&QTimer::start);
    connect(input, &QInputMethod::visibleChanged, m_settled, wait);
    connect(input, &QInputMethod::keyboardRectangleChanged, m_settled, wait);
    connect(qApp, &QApplication::focusChanged, m_settled, wait);
    connect(qApp->primaryScreen(), &QScreen::availableGeometryChanged, m_settled, wait);
}

void KeyboardLift::follow()
{
    const QInputMethod *input = QGuiApplication::inputMethod();
    QWidget *field = QApplication::focusWidget();
    auto *dialog = field ? qobject_cast<QDialog *>(field->window()) : nullptr;
    const bool typing = dialog && input->isVisible() && field->testAttribute(Qt::WA_InputMethodEnabled);
    // Turning the screen has placed it anew.
    if (m_dialog && m_dialog->y() != m_top) m_lift = 0;
    if (dialog != m_dialog || !typing) {
        lift(0);
        m_lift   = 0;
        m_dialog = typing ? dialog : nullptr;
        if (typing) m_top = dialog->y();
    }
    if (!typing) return;

    // Android gives the keyboard's place in pixels.
    const int keys = qRound(input->keyboardRectangle().top() / dialog->devicePixelRatio());
    const QRect caret = field->inputMethodQuery(Qt::ImCursorRectangle).toRect();
    const int bottom = qMin(caret.bottom() + kBelow, field->height());
    for (QWidget *up = field->parentWidget(); up && up != dialog; up = up->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(up)) area->ensureWidgetVisible(field, 0, kBelow);
    const int place = dialog->y() + m_lift + field->mapTo(dialog, QPoint(0, bottom)).y() + kBelow;
    lift(keys > 0 ? qMax(0, place - keys) : 0);
}

void KeyboardLift::lift(int by)
{
    if (!m_dialog || by == m_lift) return;
    // Qt would take what reaches over the top for covered and push the content back.
    m_dialog->setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
    for (QWidget *child : m_dialog->findChildren<QWidget *>())
        child->setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
    m_top += m_lift - by;
    m_dialog->move(m_dialog->x(), m_top);
    m_lift = by;
}
