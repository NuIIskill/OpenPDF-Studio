#pragma once

#include <QObject>
#include <QPointer>

#include <functional>

QT_BEGIN_NAMESPACE
class QAbstractButton;
class QTimer;
QT_END_NAMESPACE

class DocumentView;

/// Undo or redo under a resting finger takes the step and marks it on the page, as a click with Shift does.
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
