#include "Shelf.hpp"

#include <QVariantAnimation>

namespace {

constexpr int kSlipMs = 170;

}

Shelf::Shelf(QWidget *parent)
    : QWidget(parent)
    , m_slip(new QVariantAnimation(this))
{
    m_slip->setDuration(kSlipMs);
    m_slip->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_slip, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &height) { setFixedHeight(height.toInt()); });
}

void Shelf::put(const QList<QWidget *> &bars)
{
    m_bars = bars;
    for (QWidget *bar : bars) {
        bar->setParent(this);
        bar->show();
    }
    m_slip->stop();
    m_open = true;
    setFixedHeight(full());
    resizeEvent(nullptr);
}

void Shelf::setOpen(bool open)
{
    if (open == m_open) return;
    m_open = open;
    m_slip->stop();
    m_slip->setStartValue(height());
    m_slip->setEndValue(open ? full() : 0);
    m_slip->start();
}

int Shelf::full() const
{
    int height = 0;
    for (const QWidget *bar : m_bars) height += bar->minimumHeight();
    return height;
}

void Shelf::resizeEvent(QResizeEvent *)
{
    // The bars keep their height, the lower ones leave first.
    int y = 0;
    for (QWidget *bar : std::as_const(m_bars)) {
        bar->setGeometry(0, y, width(), bar->minimumHeight());
        y += bar->minimumHeight();
    }
}
