#pragma once

#include <QPointer>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QLabel;
class QToolButton;
QT_END_NAMESPACE

class RedactionPanel;

/// The redaction tool on a phone: what a finger does, and what goes with the area picked.
class RedactStrip : public QWidget
{
    Q_OBJECT
public:
    RedactStrip(RedactionPanel *list, QWidget *parent);

    void refreshTheme();
    bool leaves() const { return isVisible() && m_picked >= 0; }  // Back unpicks first

Q_SIGNALS:
    void listRequested();

private:
    void take(const QList<int> &pages, int selected);

    RedactionPanel *m_list;
    QLabel         *m_says   { nullptr };
    QToolButton    *m_all    { nullptr };
    QToolButton    *m_remove { nullptr };
    QList<int>      m_pages;
    int             m_picked { -1 };
};
