#pragma once

#include <QList>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QVariantAnimation;
QT_END_NAMESPACE

/// The bars below the page on a phone. They slip out of the screen while reading on.
class Shelf : public QWidget
{
    Q_OBJECT
public:
    explicit Shelf(QWidget *parent);

    void put(const QList<QWidget *> &bars);
    void setOpen(bool open);
    bool isOpen() const { return m_open; }

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    int full() const;

    QList<QWidget *>   m_bars;
    QVariantAnimation *m_slip { nullptr };
    bool m_open { true };
};
