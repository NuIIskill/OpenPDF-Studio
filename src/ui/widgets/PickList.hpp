#pragma once

#include <QAbstractItemDelegate>
#include <QPointF>

QT_BEGIN_NAMESPACE
class QComboBox;
class QMouseEvent;
QT_END_NAMESPACE

/// Opens a list to pick from fit for a finger: at a tap, with rows high enough to hit, and sliding.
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

    bool tap(const QMouseEvent *event);
    bool slide(QObject *viewport, const QMouseEvent *event);
    void open();
    void close();

    QComboBox             *m_list;
    QAbstractItemDelegate *m_rows  { nullptr };  // of the list as a mouse gets it
    int                    m_shown { 0 };
    int                    m_mode  { 0 };
    QPointF                m_from;
    bool                   m_down   { false };
    bool                   m_slides { false };
};
