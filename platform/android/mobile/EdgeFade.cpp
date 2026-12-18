#include "EdgeFade.hpp"

#include "BarScroller.hpp"
#include "ui/theme/Theme.hpp"

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QScrollBar>

namespace {

constexpr int kLength = 32;

}

EdgeFade::EdgeFade(BarScroller *bar)
    : QWidget(bar)
    , m_bar(bar)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    bar->installEventFilter(this);
    for (QScrollBar *slide : { bar->horizontalScrollBar(), bar->verticalScrollBar() }) {
        connect(slide, &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));
        connect(slide, &QScrollBar::rangeChanged, this, qOverload<>(&QWidget::update));
    }
}

bool EdgeFade::eventFilter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
        setGeometry(m_bar->rect());
        raise();
    }
    return false;
}

void EdgeFade::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QColor full = Theme::DarkMode ? QColor(0x35, 0x35, 0x35) : QColor(Qt::white);
    QColor none = full;
    none.setAlpha(0);
    const auto fade = [&](const QRect &area, const QPoint &from, const QPoint &to) {
        QLinearGradient shade(from, to);
        shade.setColorAt(0, full);
        shade.setColorAt(1, none);
        p.fillRect(area, shade);
    };
    // The line along the bar stays.
    const QRect r = rect().adjusted(0, 1, 0, -1);
    const QScrollBar *across = m_bar->horizontalScrollBar(), *down = m_bar->verticalScrollBar();
    if (across->value() > across->minimum())
        fade({ r.left(), r.top(), kLength, r.height() }, r.topLeft(), { r.left() + kLength, r.top() });
    if (across->value() < across->maximum())
        fade({ r.right() - kLength + 1, r.top(), kLength, r.height() }, r.topRight(), { r.right() - kLength, r.top() });
    if (down->value() > down->minimum())
        fade({ r.left(), r.top(), r.width(), kLength }, r.topLeft(), { r.left(), r.top() + kLength });
    if (down->value() < down->maximum())
        fade({ r.left(), r.bottom() - kLength + 1, r.width(), kLength }, r.bottomLeft(), { r.left(), r.bottom() - kLength });
}
