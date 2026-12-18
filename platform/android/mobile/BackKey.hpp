#pragma once

#include <QObject>

class MainWindow;

/// Android's Back leaves the innermost thing first: menu, dialog, text being
/// typed, tool. Only then the app goes to the background, with everything kept.
class BackKey : public QObject
{
    Q_OBJECT
public:
    explicit BackKey(MainWindow *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool leaveInnermost();

    MainWindow *m_window { nullptr };
    bool        m_leaves { false };  // the press had nothing left to leave
};
