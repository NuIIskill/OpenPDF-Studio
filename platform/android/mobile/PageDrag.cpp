#include "PageDrag.hpp"

#include "Feel.hpp"
#include "ui/organizer/PageCard.hpp"
#include "ui/theme/Theme.hpp"

#include <QApplication>
#include <QCursor>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

namespace {

constexpr int kEdge     = 64;
constexpr int kEdgeMost = 14;
constexpr int kEdgeMs   = 16;
constexpr int kLine     = 4;

/// Like the mark between the tabs.
class Line : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::Primary);
        p.drawRoundedRect(rect(), kLine / 2.0, kLine / 2.0);
    }
};

}

PageDrag::PageDrag(PageCard *card, QScrollArea *area, Grid grid)
    : QObject(card)
    , m_area(area)
    , m_grid(std::move(grid))
    , m_from(card->index())
    , m_to(m_from)
    , m_finger(QCursor::pos())
    , m_ghost(new QLabel(area->window()))
    , m_line(new Line(area->widget()))
    , m_edge(new QTimer(this))
{
    const QPixmap look = card->grab();
    m_ghost->setPixmap(look.scaled(look.size() * 0.6, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_ghost->adjustSize();
    for (QWidget *each : { static_cast<QWidget *>(m_ghost), m_line })
        each->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_edge->setInterval(kEdgeMs);
    connect(m_edge, &QTimer::timeout, this, &PageDrag::runOn);
    m_edge->start();
    qApp->installEventFilter(this);
}

bool PageDrag::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::TouchCancel) finish(false);
    if (!watched->isWidgetType()) return false;
    if (event->type() == QEvent::MouseMove) {
        m_finger = static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
        follow();
        return true;
    }
    if (event->type() != QEvent::MouseButtonRelease) return false;
    finish(true);
    return true;
}

void PageDrag::follow()
{
    const QPoint half(m_ghost->width() / 2, m_ghost->height() / 2);
    m_ghost->move(m_ghost->parentWidget()->mapFromGlobal(m_finger) - half);
    m_ghost->show();
    m_ghost->raise();

    const int to = m_grid.indexAt(m_area->widget()->mapFromGlobal(m_finger));
    if (to == m_to) return;
    m_to = to;
    Feel::pulse(Feel::Step);
    m_line->setVisible(to != m_from);
    if (to == m_from) return;
    const QRect card = m_grid.cardAt(to);
    const int x = to < m_from ? card.left() - OrgConst::COL_GAP / 2 : card.right() + 1 + OrgConst::COL_GAP / 2;
    m_line->setGeometry(x - kLine / 2, card.top(), kLine, card.height());
    m_line->raise();
}

void PageDrag::runOn()
{
    const int y = m_area->viewport()->mapFromGlobal(m_finger).y(), height = m_area->viewport()->height();
    const int into = y < kEdge ? y - kEdge : y > height - kEdge ? y - (height - kEdge) : 0;
    if (!into) return;
    QScrollBar *bar = m_area->verticalScrollBar();
    const int before = bar->value();
    bar->setValue(before + qBound(-kEdgeMost, into * kEdgeMost / kEdge, kEdgeMost));
    if (bar->value() != before) follow();
}

void PageDrag::finish(bool drop)
{
    qApp->removeEventFilter(this);
    m_edge->stop();
    delete m_ghost;
    delete m_line;
    deleteLater();
    if (drop && m_to != m_from) {
        Feel::pulse(Feel::Press);
        m_grid.drop(m_to);
    }
}
