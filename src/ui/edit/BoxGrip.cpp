#include "ui/edit/BoxGrip.hpp"

#include "ui/edit/InlineEditor.hpp"
#include "ui/edit/TextBoxFrame.hpp"
#include "ui/edit/TurnedFrame.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/widgets/Finger.hpp"

#include <QEvent>
#include <QPainter>
#include <QTimer>

namespace {

constexpr int kTouch  = 44;
constexpr int kRound  = 30;

}

BoxGrip::BoxGrip(QWidget *canvas, TextBoxFrame *box)
    : QWidget(canvas)
    , m_box(box)
{
    setFocusPolicy(Qt::NoFocus);
    resize(kTouch, kTouch);
    hide();
    box->installEventFilter(this);
    connect(box->editor(), &QTextEdit::selectionChanged, this, &BoxGrip::place);
    connect(Finger::instance(), &Finger::changed, this, &BoxGrip::place);
}

TurnedFrame *BoxGrip::turned() const
{
    for (QObject *child : parentWidget()->children())
        if (auto *turned = dynamic_cast<TurnedFrame *>(child); turned && turned->isVisible()) return turned;
    return nullptr;
}

bool BoxGrip::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
        place();
        break;
    case QEvent::ZOrderChange:
        QTimer::singleShot(0, this, &QWidget::raise);
        break;
    default:
        break;
    }
    return false;
}

void BoxGrip::place()
{
    if (!Finger::lately() || !m_box->isVisible() || m_box->editor()->textCursor().hasSelection()) return hide();
    QRect frame = m_box->innerCanvasRect().toAlignedRect();
    if (const TurnedFrame *frameOnText = turned())
        frame = frameOnText->toCanvas().mapRect(QRectF(frame.translated(-m_box->pos()))).toAlignedRect();
    const int gap = (kTouch - kRound) / 2;
    const int above = frame.top() - 8 - kRound - gap;
    move(qBound(0, frame.center().x() - kTouch / 2, qMax(0, parentWidget()->width() - kTouch)),
         above >= 0 ? above : frame.bottom() + 28 - gap);
    if (isHidden()) { show(); raise(); }
}

void BoxGrip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF round((kTouch - kRound) / 2.0, (kTouch - kRound) / 2.0, kRound, kRound);
    p.setPen(Theme::DarkMode ? QColor(0x55, 0x55, 0x55) : QColor(0xD1, 0xD5, 0xDB));
    p.setBrush(m_box->dragging() ? Theme::Primary
               : Theme::DarkMode ? QColor(0x40, 0x40, 0x40) : QColor(Qt::white));
    p.drawEllipse(round);

    const QColor ink = m_box->dragging() || Theme::DarkMode ? QColor(Qt::white) : Theme::Primary;
    p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.translate(round.center());
    for (int way = 0; way < 4; ++way) {
        p.drawLine(QPointF(0, 0), QPointF(0, -8));
        p.drawPolyline(QPolygonF({ { -2.8, -5.2 }, { 0, -8 }, { 2.8, -5.2 } }));
        p.rotate(90);
    }
}
