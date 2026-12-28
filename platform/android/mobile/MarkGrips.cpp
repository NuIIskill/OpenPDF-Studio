#include "MarkGrips.hpp"

#include "PageMark.hpp"
#include "Words.hpp"
#include "ui/DocumentView.hpp"
#include "ui/notes/NoteLayer.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/view/TextSelectionController.hpp"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>

#include <cmath>

namespace {

constexpr int kBody    = 22;
constexpr int kReach   = 28;   // around the middle of a grip
constexpr int kBarHigh = 44;
constexpr int kGap     = 10;
constexpr int kStillMs = 180;

/// A drop whose tip is at the letter.
class Grip : public QWidget
{
public:
    explicit Grip(QWidget *canvas) : QWidget(canvas)
    {
        // DocumentTouch takes it, so that it can be larger to the finger than to the eye.
        setAttribute(Qt::WA_TransparentForMouseEvents);
        resize(kBody, kBody);
        hide();
    }

    void hangAt(const QPointF &tip, bool leftwards)
    {
        m_leftwards = leftwards && tip.x() >= kBody;
        move(qRound(tip.x()) - (m_leftwards ? kBody : 0), qRound(tip.y()));
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(Theme::Primary);
        constexpr double half = kBody / 2.0;
        QPainterPath drop;
        drop.setFillRule(Qt::WindingFill);
        drop.addEllipse(QRectF(0, 0, kBody, kBody));
        drop.addRect(QRectF(m_leftwards ? half : 0, 0, half, half));
        p.drawPath(drop);
    }

private:
    bool m_leftwards { false };
};

class Bar : public QFrame
{
public:
    explicit Bar(QWidget *parent) : QFrame(parent)
    {
        setObjectName(QStringLiteral("MarkBar"));
        setStyleSheet(QStringLiteral(
            "#MarkBar { background:%1; border:1px solid %2; border-radius:8px; }"
            "QToolButton { background:transparent; border:none; border-radius:6px; padding:0 12px;"
            " font-size:14px; color:%3; }"
            "QToolButton:pressed { background:%4; }")
            .arg(Theme::DarkMode ? "#2D2D2D" : "#FFFFFF", Theme::DarkMode ? "#4B4B4B" : "#D1D5DB",
                 Theme::DarkMode ? "#E5E7EB" : "#111827", Theme::DarkMode ? "#404040" : "#F3F4F6"));
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(4, 4, 4, 4);
        row->setSpacing(2);
    }

    QToolButton *add(const char *icon, const QString &text)
    {
        auto *button = new QToolButton(this);
        button->setFocusPolicy(Qt::NoFocus);
        button->setText(icon ? QLatin1Char(' ') + text : text);
        if (icon) {
            button->setIcon(Theme::makeIcon(QString::fromLatin1(icon)));
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        button->setFixedHeight(kBarHigh - 8);
        layout()->addWidget(button);
        return button;
    }

protected:
    // A tap beside a button is not one on the page.
    void mousePressEvent(QMouseEvent *event) override { event->accept(); }
};

}

MarkGrips::MarkGrips(DocumentView *view, PageMark *words)
    : QObject(view)
    , m_view(view)
    , m_words(words)
    , m_first(new Grip(view->canvasWidget()))
    , m_last(new Grip(view->canvasWidget()))
    , m_still(new QTimer(this))
{
    m_still->setSingleShot(true);
    m_still->setInterval(kStillMs);
    connect(m_still, &QTimer::timeout, this, &MarkGrips::showBar);
    connect(words->selection(), &TextSelectionController::shown, this, &MarkGrips::follow);
    connect(view, &DocumentView::viewModeChanged, this, &MarkGrips::follow);
    for (const QScrollBar *bar : { view->verticalScrollBar(), view->horizontalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, &MarkGrips::follow);
}

QRectF MarkGrips::rectAt(End end) const
{
    const auto parts = m_words->selection()->selectedParts();
    const auto &part = end == First ? parts.first() : parts.last();
    const QLabel *label = m_view->pageLabel(part.page);
    if (!label || part.rects.isEmpty()) return {};
    const QRectF rect = end == First ? part.rects.first() : part.rects.last();
    const double scale = m_view->screenScale();
    return { rect.topLeft() * scale + QPointF(label->pos()), rect.size() * scale };
}

void MarkGrips::follow()
{
    if (m_bar) m_bar->hide();
    if (!m_words->isShown()) {
        m_still->stop();
        m_first->hide();
        m_last->hide();
        return;
    }
    static_cast<Grip *>(m_first)->hangAt(rectAt(First).bottomLeft(), true);
    static_cast<Grip *>(m_last)->hangAt(rectAt(Last).bottomRight(), false);
    if (!m_busy) m_still->start();
}

void MarkGrips::setBusy(bool busy)
{
    if (m_busy == busy) return;
    m_busy = busy;
    if (!busy) return follow();
    m_still->stop();
    if (m_bar) m_bar->hide();
}

void MarkGrips::markAgain()
{
    m_words->again();
}

MarkGrips::End MarkGrips::at(const QPointF &place) const
{
    if (!m_first->isVisible()) return None;
    const QPointF onCanvas = m_view->canvasWidget()->mapFrom(m_view->viewport(), place);
    const auto far = [&onCanvas](const QWidget *grip) {
        const QPointF off = onCanvas - QRectF(grip->geometry()).center();
        return std::hypot(off.x(), off.y());
    };
    const double first = far(m_first), last = far(m_last);
    if (qMin(first, last) > kReach) return None;
    return first < last ? First : Last;
}

QPointF MarkGrips::letter(End end) const
{
    const QRectF rect = rectAt(end);
    return m_view->canvasWidget()->mapTo(m_view->viewport(),
        QPointF(end == First ? rect.left() + 1 : rect.right() - 1, rect.center().y()));
}

void MarkGrips::showBar()
{
    if (m_busy || !m_words->isShown()) return;
    const QWidget *viewport = m_view->viewport();
    const auto inView = [this, viewport](const QRectF &rect) {
        return QRectF(m_view->canvasWidget()->mapTo(viewport, rect.topLeft()), rect.size());
    };
    const QRectF first = inView(rectAt(First)), last = inView(rectAt(Last));
    if (last.bottom() < 0 || first.top() > viewport->height()) return;

    delete m_bar;
    auto *bar = new Bar(m_view->viewport());
    m_bar = bar;
    const QString tool = m_view->activeToolId();
    const auto addNote = [this, bar](const char *context, const char *text) {
        connect(bar->add("message-square", QCoreApplication::translate(context, text)), &QToolButton::clicked,
                this, &MarkGrips::noteRequested, Qt::QueuedConnection);
    };
    if (tool == QLatin1String("comment")) {
        const bool open = !m_view->noteLayer()->openId().isEmpty();
        addNote("NoteLayer", open ? "Link note" : "Add note");
    } else if (tool == QLatin1String("attach")) {
        connect(bar->add("link", QCoreApplication::translate("LinkAnnotationLayer", "Add Link...")),
                &QToolButton::clicked, m_view, &DocumentView::linkSelection, Qt::QueuedConnection);
    } else {
        connect(bar->add("copy", QCoreApplication::translate("DocumentView", "Copy")),
                &QToolButton::clicked, this, [this]() {
            m_view->copySelectedText();
            m_words->selection()->clear();
        }, Qt::QueuedConnection);
        addNote("NoteLayer", "Note");
        connect(bar->add(nullptr, Words::get(Words::SelectAll)), &QToolButton::clicked,
                this, [this]() { m_words->markPage(); }, Qt::QueuedConnection);
    }
    // Long words leave the pictures out.
    if (bar->sizeHint().width() > viewport->width() - 8)
        for (QToolButton *button : bar->findChildren<QToolButton *>()) {
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setText(button->text().trimmed());
        }
    bar->adjustSize();

    // Above the text, below its grips, or over it when it fills the screen.
    double y = first.top() - kGap - bar->height();
    if (y < 4) y = last.bottom() + kBody + kGap;
    if (y + bar->height() > viewport->height() - 4) y = kGap;
    const double middle = first.top() == last.top() ? (first.left() + last.right()) / 2 : first.center().x();
    bar->move(qRound(qBound(4.0, middle - bar->width() / 2.0, qMax(4.0, viewport->width() - bar->width() - 4.0))),
              qRound(y));
    bar->show();
    bar->raise();
}
