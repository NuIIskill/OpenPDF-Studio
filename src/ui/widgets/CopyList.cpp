#include "ui/widgets/CopyList.hpp"

#include "ui/theme/Theme.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace {

constexpr int kShadow = 4;
constexpr int kPad    = 6;
constexpr int kGap    = 6;
constexpr int kRowH   = 36;
constexpr int kThumb  = 24;
constexpr int kIcon   = 16;

constexpr int kBadgeH    = 22;
constexpr int kBadgeIcon = 14;

QColor cardColor()   { return Theme::DarkMode ? QColor(0x40, 0x40, 0x40) : QColor(0xFF, 0xFF, 0xFF); }
QColor borderColor() { return Theme::DarkMode ? QColor(0x55, 0x55, 0x55) : QColor(0xD1, 0xD5, 0xDB); }
QColor textColor()   { return Theme::DarkMode ? QColor(0xD8, 0xD8, 0xD8) : QColor(0x1F, 0x29, 0x37); }

struct BlendName {
    const char *pdf;
    const char *shown;
};

constexpr BlendName kBlendNames[] = {
    { "Normal",     QT_TRANSLATE_NOOP("CopyList", "Normal") },
    { "Multiply",   QT_TRANSLATE_NOOP("CopyList", "Multiply") },
    { "Screen",     QT_TRANSLATE_NOOP("CopyList", "Screen") },
    { "Overlay",    QT_TRANSLATE_NOOP("CopyList", "Overlay") },
    { "Darken",     QT_TRANSLATE_NOOP("CopyList", "Darken") },
    { "Lighten",    QT_TRANSLATE_NOOP("CopyList", "Lighten") },
    { "ColorDodge", QT_TRANSLATE_NOOP("CopyList", "Color Dodge") },
    { "ColorBurn",  QT_TRANSLATE_NOOP("CopyList", "Color Burn") },
    { "HardLight",  QT_TRANSLATE_NOOP("CopyList", "Hard Light") },
    { "SoftLight",  QT_TRANSLATE_NOOP("CopyList", "Soft Light") },
    { "Difference", QT_TRANSLATE_NOOP("CopyList", "Difference") },
    { "Exclusion",  QT_TRANSLATE_NOOP("CopyList", "Exclusion") },
    { "Hue",        QT_TRANSLATE_NOOP("CopyList", "Hue") },
    { "Saturation", QT_TRANSLATE_NOOP("CopyList", "Saturation") },
    { "Color",      QT_TRANSLATE_NOOP("CopyList", "Color") },
    { "Luminosity", QT_TRANSLATE_NOOP("CopyList", "Luminosity") },
};

}

CopyBadge::CopyBadge(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("CopyBadge"));
    setFocusPolicy(Qt::NoFocus);
    hide();
}

void CopyBadge::showAt(const QRect &picture, int copies)
{
    if (copies != m_copies) {
        m_copies = copies;
        setToolTip(tr("%1 copies on one spot. Hold Shift to take them apart").arg(copies));
        update();
    }
    const int w = 6 + kBadgeIcon + 5 + fontMetrics().horizontalAdvance(QString::number(copies)) + 8;
    // Over the picture's corner, or in it where the view begins.
    const QRect seen = parentWidget()->visibleRegion().boundingRect();
    QRect at(picture.left(), picture.top() - 4 - kBadgeH, w, kBadgeH);
    if (seen.isValid() && at.top() < seen.top()) at.moveTopLeft(picture.topLeft() + QPoint(4, 4));
    setGeometry(at);
    raise();
    show();
}

void CopyBadge::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(borderColor(), 1.0));
    p.setBrush(cardColor());
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    const QColor accent = Theme::DarkMode ? QColor(0x60, 0xA5, 0xFA) : Theme::Primary;
    p.drawPixmap(6, (kBadgeH - kBadgeIcon) / 2,
                 Theme::renderSvg(QStringLiteral("layers"), accent, kBadgeIcon, devicePixelRatioF()));
    p.setPen(textColor());
    p.drawText(rect().adjusted(6 + kBadgeIcon + 5, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
               QString::number(m_copies));
}

CopyList::CopyList(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("CopyList"));
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);
    setToolTip(tr("Drag a copy out to move it on its own"));
    hide();
}

// The copies by their blend mode, the top one first; by their place where that tells none apart.
QStringList CopyList::namesOf(const QList<QByteArray> &blends)
{
    const bool alike = std::all_of(blends.cbegin(), blends.cend(), [&](const QByteArray &b) { return b == blends.first(); });
    QStringList names;
    for (const QByteArray &blend : blends) {
        QString name = QString::fromLatin1(blend);
        for (const BlendName &known : kBlendNames)
            if (blend == known.pdf) name = tr(known.shown);
        names.append(alike || name.isEmpty() ? tr("Layer %1").arg(blends.size() - names.size()) : name);
    }
    return names;
}

void CopyList::showUnder(const QRect &picture, const QList<Row> &rows)
{
    m_rows = rows;
    m_hot  = -1;
    const qreal dpr = devicePixelRatioF();
    for (Row &row : m_rows) {
        if (row.thumb.isNull()) continue;
        row.thumb = row.thumb.scaled(QSize(kThumb - 2, kThumb - 2) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        row.thumb.setDevicePixelRatio(dpr);
    }
    moveUnder(picture);
}

void CopyList::moveUnder(const QRect &picture)
{
    const QFontMetrics fm(font());
    int text = 0;
    for (const Row &row : std::as_const(m_rows)) text = qMax(text, fm.horizontalAdvance(row.name));
    const int w = qMax(180, 2 * (kShadow + kPad) + 8 + kThumb + 10 + text + 16 + kIcon + 8);
    const int h = 2 * (kShadow + kPad) + int(m_rows.size()) * kRowH;
    // Under the picture, or over it where the view ends below.
    const QRect seen = parentWidget()->visibleRegion().boundingRect();
    QRect at(picture.left() - kShadow, picture.bottom() + 1 + kGap - kShadow, w, h);
    if (seen.isValid() && at.bottom() > seen.bottom() && picture.top() - kGap - h + kShadow >= seen.top())
        at.moveBottom(picture.top() - 1 - kGap + kShadow);
    if (seen.isValid())
        at.moveLeft(qBound(seen.left(), at.left(), qMax(seen.left(), seen.right() + 1 - w)));
    setGeometry(at);
    raise();
    show();
    update();
}

QRect CopyList::reach() const
{
    return geometry().adjusted(0, -kGap, 0, kGap);
}

QRect CopyList::rowRect(int row) const
{
    return QRect(kShadow + kPad, kShadow + kPad + row * kRowH, width() - 2 * (kShadow + kPad), kRowH);
}

int CopyList::rowAt(const QPoint &pos) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (rowRect(i).contains(pos)) return i;
    return -1;
}

void CopyList::paintEvent(QPaintEvent *)
{
    const bool   dark   = Theme::DarkMode;
    const QColor card   = cardColor();
    const QColor border = borderColor();
    const QColor hot    = dark ? QColor(0x4C, 0x4C, 0x4C) : QColor(0xF3, 0xF4, 0xF6);
    const QColor well   = dark ? QColor(0x35, 0x35, 0x35) : QColor(0xF9, 0xFA, 0xFB);
    const QColor text   = textColor();

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(rect()).adjusted(kShadow + 0.5, kShadow + 0.5, -kShadow - 0.5, -kShadow - 0.5);
    for (int i = 1; i <= 3; ++i) {
        QPainterPath shadow;
        shadow.addRoundedRect(box.adjusted(-i, -i + 2, i, i + 2), 8 + i, 8 + i);
        shadow.addRoundedRect(box, 8, 8);
        p.fillPath(shadow, QColor(0, 0, 0, dark ? 28 : 10));
    }
    p.setPen(QPen(border, 1.0));
    p.setBrush(card);
    p.drawRoundedRect(box, 8, 8);

    const qreal dpr = devicePixelRatioF();
    const QPixmap icon    = Theme::renderSvg(QStringLiteral("arrow-up-right"), Theme::IconMuted, kIcon, dpr);
    const QPixmap iconHot = Theme::renderSvg(QStringLiteral("arrow-up-right"), Theme::Primary, kIcon, dpr);
    for (int i = 0; i < m_rows.size(); ++i) {
        const QRect row = rowRect(i);
        if (i == m_hot) {
            p.setPen(Qt::NoPen);
            p.setBrush(hot);
            p.drawRoundedRect(row, 4, 4);
        }
        const QRectF thumb(row.left() + 8, row.center().y() - kThumb / 2.0 + 0.5, kThumb, kThumb);
        QPainterPath round;
        round.addRoundedRect(thumb, 4, 4);
        p.fillPath(round, well);
        if (const QImage &image = m_rows[i].thumb; !image.isNull()) {
            QRectF fit(QPointF(), image.deviceIndependentSize());
            fit.moveCenter(thumb.center());
            p.save();
            p.setClipPath(round);
            p.drawImage(fit, image);
            p.restore();
        }
        p.setPen(QPen(border, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(round);

        const QRect iconAt(row.right() - 8 - kIcon, row.center().y() - kIcon / 2 + 1, kIcon, kIcon);
        p.drawPixmap(iconAt, i == m_hot ? iconHot : icon);
        const QRect label(int(thumb.right()) + 10, row.top(), iconAt.left() - 16 - int(thumb.right()) - 10, row.height());
        p.setPen(text);
        p.drawText(label, Qt::AlignVCenter | Qt::AlignLeft,
                   fontMetrics().elidedText(m_rows[i].name, Qt::ElideRight, label.width()));
    }
}

void CopyList::mouseMoveEvent(QMouseEvent *event)
{
    const int hit = rowAt(event->position().toPoint());
    if (hit != m_hot) { m_hot = hit; update(); }
    event->accept();
}

void CopyList::mousePressEvent(QMouseEvent *event)
{
    const int hit = rowAt(event->position().toPoint());
    event->accept();
    if (event->button() == Qt::LeftButton && hit >= 0) Q_EMIT pulled(hit, event->globalPosition().toPoint());
}

void CopyList::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    if (m_hot >= 0) { m_hot = -1; update(); }
}
