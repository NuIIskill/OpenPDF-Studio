#pragma once

#include <QObject>
#include <QPersistentModelIndex>

QT_BEGIN_NAMESPACE
class QAbstractItemView;
class QWidget;
QT_END_NAMESPACE

/// Sorts a list under the finger: the row goes along and the others give way.
/// Stands in for Qt's own drag, which fails on Android.
class RowDrag : public QObject
{
public:
    /// Takes a list over that Qt would sort itself.
    static void adopt(QAbstractItemView *view);
    /// The list the widget belongs to if it can be sorted.
    static QAbstractItemView *listAt(const QWidget *widget);

    RowDrag(QAbstractItemView *view, const QPoint &global);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QAbstractItemView    *m_view;
    QPersistentModelIndex m_row;
};
