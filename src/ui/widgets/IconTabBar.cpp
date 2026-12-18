#include "ui/widgets/IconTabBar.hpp"
#include "ui/theme/Theme.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace {

constexpr int   kHeight    = 56;
constexpr int   kIconSize  = 24;
constexpr int   kGap       = 10;
constexpr int   kUnderline = 3;
constexpr qreal kRadius    = 10.0;

}

IconTabBar::IconTabBar(QWidget *parent)
    : QTabBar(parent)
{
    setExpanding(true);
    setDrawBase(false);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void IconTabBar::addIconTab(const QString &icon, const QString &text)
{
    setTabData(addTab(text), icon);
}

QSize IconTabBar::tabSizeHint(int index) const
{
    return { QTabBar::tabSizeHint(index).width(), kHeight };
}

void IconTabBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, kRadius), kRadius, kRadius);
    p.setClipPath(clip);

    const QColor accent = Theme::Primary;
    const QColor line   = palette().color(QPalette::Mid);
    QColor tint = accent;
    tint.setAlphaF(0.12);

#ifdef OPENPDF_MOBILE
    // Where a name does not fit beside its icon, all of them go below theirs.
    const auto fits = [this](int size, int beside) {
        QFont f = font();
        f.setPixelSize(size);
        f.setWeight(QFont::DemiBold);
        for (int i = 0; i < count(); ++i)
            if (QFontMetrics(f).horizontalAdvance(tabText(i)) + beside > tabRect(i).width() - 8) return false;
        return true;
    };
    const bool below = !fits(17, kIconSize + kGap);
    int small = 14;
    while (small > 10 && !fits(small, 0)) --small;
#endif

    for (int i = 0; i < count(); ++i) {
        const QRect r = tabRect(i);
        const bool selected = i == currentIndex();
        const bool enabled  = isTabEnabled(i);

        p.fillRect(r, palette().color(QPalette::Base));
        p.fillRect(r, selected ? tint
                               : palette().color(i == m_hovered && enabled ? QPalette::AlternateBase
                                                                           : QPalette::Window));
        if (selected)
            p.fillRect(QRect(r.left(), r.bottom() - kUnderline + 1, r.width(), kUnderline), accent);
        else
            p.fillRect(QRect(r.left(), r.bottom(), r.width(), 1), line);
        if (i > 0)
            p.fillRect(QRect(r.left(), r.top(), 1, r.height() - kUnderline), line);

        QFont f = font();
        f.setPixelSize(17);
        f.setWeight(selected ? QFont::DemiBold : QFont::Medium);
        p.setFont(f);
        const QColor fg = selected ? accent
                        : palette().color(enabled ? QPalette::Text : QPalette::PlaceholderText);
#ifdef OPENPDF_MOBILE
        if (below) {
            constexpr int icon = 20;
            p.drawPixmap(r.center().x() - icon / 2, r.top() + 7,
                         Theme::renderSvg(tabData(i).toString(),
                                          selected ? accent : enabled ? Theme::IconNormal : Theme::IconDisabled,
                                          icon, devicePixelRatioF()));
            f.setPixelSize(small);
            p.setFont(f);
            p.setPen(fg);
            p.drawText(r.adjusted(0, icon + 9, 0, -kUnderline - 2), Qt::AlignCenter, tabText(i));
            continue;
        }
#endif
        const int textW = QFontMetrics(f).horizontalAdvance(tabText(i));
        const int left  = r.center().x() - (kIconSize + kGap + textW) / 2;
        const int midY  = r.center().y() - kUnderline / 2;

        p.drawPixmap(left, midY - kIconSize / 2,
                     Theme::renderSvg(tabData(i).toString(),
                                      selected ? accent
                                               : enabled ? Theme::IconNormal : Theme::IconDisabled,
                                      kIconSize,
                                      devicePixelRatioF()));
        p.setPen(fg);
        p.drawText(QRect(left + kIconSize + kGap, r.top(), textW + 2, r.height() - kUnderline),
                   Qt::AlignLeft | Qt::AlignVCenter, tabText(i));
    }
}

void IconTabBar::mouseMoveEvent(QMouseEvent *event)
{
    const int hovered = tabAt(event->position().toPoint());
    if (hovered != m_hovered) {
        m_hovered = hovered;
        setCursor(hovered >= 0 && isTabEnabled(hovered) ? Qt::PointingHandCursor
                                                         : Qt::ArrowCursor);
        update();
    }
    QTabBar::mouseMoveEvent(event);
}

void IconTabBar::leaveEvent(QEvent *event)
{
    m_hovered = -1;
    update();
    QTabBar::leaveEvent(event);
}
