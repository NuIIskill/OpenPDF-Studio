#pragma once

#include <QObject>
#include <QPointer>

#include <functional>

QT_BEGIN_NAMESPACE
class QAbstractButton;
class QTimer;
QT_END_NAMESPACE

class DocumentView;

/// Holding undo or redo does what a click with Shift does on the desktop: the step
/// is taken and marked on the page for as long as the finger stays.
class HeldStep : public QObject
{
    Q_OBJECT
public:
    HeldStep(QAbstractButton *button, bool forward, std::function<DocumentView *()> view);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void take();
    void unmark();

    QAbstractButton *m_button;
    bool m_forward;
    std::function<DocumentView *()> m_current;
    QTimer *m_rest;
    QTimer *m_least;
    bool m_held { false };
    QPointer<DocumentView> m_marked;
};
