#pragma once

#include <QAbstractItemDelegate>
#include <QPointF>

QT_BEGIN_NAMESPACE
class QAbstractItemView;
class QComboBox;
QT_END_NAMESPACE

/// Makes a list to pick from fit for a finger: its rows are high enough to hit, and it
/// slides. Qt hands popups the mouse only, so the sliding every other list has passes them by.
class PickList : public QAbstractItemDelegate
{
    Q_OBJECT
public:
    static void fit(QComboBox *list);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit PickList(QComboBox *list);

    QAbstractItemDelegate *m_rows;
    QPointF                m_from;
    bool                   m_slides { false };
};
