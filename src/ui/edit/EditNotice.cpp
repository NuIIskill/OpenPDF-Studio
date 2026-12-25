#include "ui/edit/EditNotice.hpp"

#include "app/AppSettings.hpp"
#include "ui/settings/AddOns.hpp"
#include "ui/theme/Theme.hpp"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>

namespace {

constexpr int HoldMs   = 12000;
constexpr int MarginPx = 16;
constexpr int TextWidthPx = 420;

}

EditNotice::EditNotice(QWidget *host)
    : QFrame(host)
{
    setObjectName(QStringLiteral("EditNotice"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(14, 10, 8, 10);
    row->setSpacing(10);

    m_icon = new QLabel(this);
    row->addWidget(m_icon, 0, Qt::AlignTop);

    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("EditNoticeText"));
    m_text->setWordWrap(true);
    m_text->setFixedWidth(TextWidthPx);
    row->addWidget(m_text, 1);

    m_action = new QPushButton(this);
    m_action->setObjectName(QStringLiteral("EditNoticeNever"));
    m_action->setCursor(Qt::PointingHandCursor);
    m_action->setFlat(true);
    row->addWidget(m_action, 0, Qt::AlignVCenter);
    connect(m_action, &QPushButton::clicked, this, [this]() {
        hide();
        AddOns::open(this);
    });

    m_never = new QPushButton(this);
    m_never->setObjectName(QStringLiteral("EditNoticeNever"));
    m_never->setCursor(Qt::PointingHandCursor);
    m_never->setFlat(true);
    row->addWidget(m_never, 0, Qt::AlignVCenter);
    connect(m_never, &QPushButton::clicked, this, [this]() {
        AppSettings().setNoticeHidden(keyOf(m_kind), true);
        hide();
    });

    m_close = new QToolButton(this);
    m_close->setObjectName(QStringLiteral("EditNoticeClose"));
    m_close->setText(QStringLiteral("×"));
    m_close->setCursor(Qt::PointingHandCursor);
    m_close->setAutoRaise(true);
    row->addWidget(m_close, 0, Qt::AlignTop);
    connect(m_close, &QToolButton::clicked, this, &QWidget::hide);
    retranslateUi();

    m_hold = new QTimer(this);
    m_hold->setSingleShot(true);
    m_hold->setInterval(HoldMs);
    connect(m_hold, &QTimer::timeout, this, &QWidget::hide);

    host->installEventFilter(this);
    hide();
}

void EditNotice::retranslateUi()
{
    m_action->setText(tr("Add-on Packages"));
    m_never->setText(tr("Don't show again"));
    m_close->setToolTip(tr("Close"));
}

QString EditNotice::keyOf(Kind kind)
{
    switch (kind) {
    case Kind::Scan: return QStringLiteral("scanEditing");
    case Kind::Font: return QStringLiteral("substituteFont");
    case Kind::Ocr:  return QStringLiteral("ocrMissing");
    }
    return {};
}

void EditNotice::offer(Kind kind)
{
    // Once per document and kind, never once turned off.
    if (m_shown.contains(int(kind)) || AppSettings().noticeHidden(keyOf(kind))) return;
    m_shown.insert(int(kind));
    m_kind = kind;
    switch (kind) {
    case Kind::Scan:
        m_text->setText(tr("This text was scanned. It is recognised automatically, which can "
                           "cause errors, and its font or font size can differ from the "
                           "original. Please check the result."));
        break;
    case Kind::Font:
        m_text->setText(tr("The font of this text cannot be used for editing. The text is set "
                           "in the closest font available, which can look a little different."));
        break;
    case Kind::Ocr:
        m_text->setText(tr("This page was scanned. Its text can only be recognised with a "
                           "language for text recognition, and none is installed."));
        break;
    }
    m_action->setVisible(kind == Kind::Ocr && AddOns::supported());
    m_icon->setPixmap(Theme::renderSvg(QStringLiteral("info"), Theme::Primary, 18,
                                       devicePixelRatioF()));
    adjustSize();
    reposition();
    show();
    raise();
    m_hold->start();
}

void EditNotice::reposition()
{
    QWidget *host = parentWidget();
    if (!host) return;
    move((host->width() - width()) / 2, host->height() - height() - MarginPx);
}

bool EditNotice::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible())
        reposition();
    return QFrame::eventFilter(watched, event);
}
