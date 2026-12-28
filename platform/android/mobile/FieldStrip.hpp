#pragma once

#include <QWidget>

QT_BEGIN_NAMESPACE
class QLabel;
class QPushButton;
class QToolButton;
QT_END_NAMESPACE

class FormFieldPanel;

/// The form design tool on a phone: the kinds to place, or what goes with the field picked.
class FieldStrip : public QWidget
{
    Q_OBJECT
public:
    FieldStrip(FormFieldPanel *panel, QWidget *parent);

    void refreshTheme();
    bool leaves() const;  // something Back gives up first

Q_SIGNALS:
    void detailsRequested();
    void doneRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void take();

    FormFieldPanel       *m_panel;
    QWidget              *m_kinds;
    QList<QPushButton *>  m_kind;
    QLabel               *m_hint   { nullptr };
    QWidget              *m_field;
    QLabel               *m_icon   { nullptr };
    QLabel               *m_name   { nullptr };
    QToolButton          *m_detail { nullptr };
    QToolButton          *m_remove { nullptr };
    QToolButton          *m_done   { nullptr };
};
