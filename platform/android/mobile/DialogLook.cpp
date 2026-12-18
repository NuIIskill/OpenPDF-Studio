#include "DialogLook.hpp"

#include "Mobile.hpp"
#include "ui/MainWindow.hpp"
#include "ui/theme/Theme.hpp"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QStyle>

namespace {

constexpr qreal kRadius  = 14;
constexpr int kBoxWidth  = 340;
constexpr int kBoxAside  = 24;
constexpr int kBoxMargin = 20;
constexpr int kButton    = 40;
constexpr int kIconGap   = 32;
const QColor kShade(0, 0, 0, 90);

class Shade : public QWidget
{
public:
    explicit Shade(QWidget *over) : QWidget(over)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(over->rect());
        over->installEventFilter(this);
        show();
        raise();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize) setGeometry(static_cast<QWidget *>(watched)->rect());
        return false;
    }
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), kShade); }
};

}

DialogLook::DialogLook(QDialog *dialog)
    : QWidget(dialog)
{
    setObjectName(QStringLiteral("DialogLook"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    dialog->installEventFilter(this);
    setGeometry(dialog->rect());
    show();
    raise();
}

DialogLook::~DialogLook()
{
    darken(false);
}

void DialogLook::prepare(QDialog *dialog)
{
    if (dialog->testAttribute(Qt::WA_WState_Created) || dialog->testAttribute(Qt::WA_TranslucentBackground))
        return;
    dialog->setAttribute(Qt::WA_TranslucentBackground);
    // Only the corners let something through, the rest keeps its own background.
    dialog->setAttribute(Qt::WA_NoSystemBackground, false);
}

void DialogLook::dress(QDialog *dialog)
{
    if (auto *box = qobject_cast<QMessageBox *>(dialog)) styleMessage(box);
    auto *look = static_cast<DialogLook *>(
        dialog->findChild<QWidget *>(QStringLiteral("DialogLook"), Qt::FindDirectChildrenOnly));
    if (!look) look = new DialogLook(dialog);
    look->darken(!look->fillsScreen());
}

void DialogLook::quiet(QAbstractButton *button)
{
    if (button->objectName() == QLatin1String("SettingsCancelBtn")) return;
    button->setObjectName(QStringLiteral("SettingsCancelBtn"));
    button->style()->unpolish(button);
    button->style()->polish(button);
}

// Only the answer a message suggests is blue.
void DialogLook::styleMessage(QMessageBox *box)
{
    if (box->property("styled").toBool()) return;
    box->setProperty("styled", true);
    box->layout()->setContentsMargins(kBoxMargin, kBoxMargin, kBoxMargin, kBoxMargin - 4);
    for (QAbstractButton *button : box->buttons()) {
        button->setMinimumHeight(kButton);
        const QMessageBox::ButtonRole role = box->buttonRole(button);
        const bool aside = role == QMessageBox::RejectRole || role == QMessageBox::NoRole
                        || role == QMessageBox::DestructiveRole;
        if (box->buttons().size() == 1) continue;
        if (box->defaultButton() ? button == box->defaultButton() : !aside) continue;
        quiet(button);
    }
}

// A short question with one field: as wide as a message, in the half the keyboard leaves free.
void DialogLook::fitInput(QDialog *dialog)
{
    dialog->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    dialog->layout()->setContentsMargins(kBoxMargin, kBoxMargin, kBoxMargin, kBoxMargin - 4);
    for (QLabel *label : dialog->findChildren<QLabel *>()) {
        label->setWordWrap(true);
        label->setMinimumWidth(0);
    }
    for (QLineEdit *field : dialog->findChildren<QLineEdit *>()) field->setMinimumHeight(kButton);
    if (const auto *answers = dialog->findChild<QDialogButtonBox *>())
        for (QAbstractButton *button : answers->buttons()) {
            button->setMinimumHeight(kButton);
            if (answers->buttonRole(button) == QDialogButtonBox::RejectRole) quiet(button);
        }
    const QRect screen = dialog->screen()->availableGeometry();
    const int width = qMin(kBoxWidth, screen.width() - 2 * kBoxAside);
    QLayout *layout = dialog->layout();
    layout->invalidate();
    const int height = layout->hasHeightForWidth() ? layout->totalHeightForWidth(width)
                                                   : layout->totalSizeHint().height();
    dialog->setFixedSize(width, height);
    dialog->move(screen.left() + (screen.width() - width) / 2, screen.top() + qMax(0, screen.height() - height) / 4);
}

// It takes most of a phone's width. Qt gives it half, and cuts a first line longer than that.
void DialogLook::sizeMessage(QMessageBox *box)
{
    int words = 0;
    for (const char *name : { "qt_msgbox_label", "qt_msgbox_informativelabel" })
        if (auto *text = box->findChild<QLabel *>(QLatin1String(name)); text && !text->isHidden()) {
            text->setWordWrap(false);
            words = qMax(words, text->sizeHint().width());
            text->setWordWrap(true);
            QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Preferred);
            policy.setHeightForWidth(true);
            text->setSizePolicy(policy);
        }
    const QSize icon = box->iconPixmap().deviceIndependentSize().toSize();
    const int room = qMin(kBoxWidth, box->screen()->availableSize().width() - 2 * kBoxAside);
    QLayout *layout = box->layout();
    layout->invalidate();
    const int width = qMax(layout->totalMinimumSize().width(),
                           qMin(room, words + 2 * kBoxMargin + (icon.isEmpty() ? 0 : icon.width() + kIconGap)));
    const QSize size(width, layout->hasHeightForWidth() ? layout->totalHeightForWidth(width)
                                                        : layout->totalSizeHint().height());
    if (box->size() == size) return;
    box->setFixedSize(size);
    QRect place(QPoint(), size);
    place.moveCenter(box->screen()->availableGeometry().center());
    box->move(place.topLeft());
}

bool DialogLook::fillsScreen() const
{
    return window()->size() == screen()->availableSize();
}

void DialogLook::darken(bool on)
{
    if (on == !m_shade.isNull()) return;
    if (!on) {
        delete m_shade;
        Mobile::paintSurroundings();
        return;
    }
    QWidget *behind = parentWidget()->parentWidget() ? parentWidget()->parentWidget()->window() : nullptr;
    for (QWidget *window : QApplication::topLevelWidgets())
        if (!behind && qobject_cast<MainWindow *>(window)) behind = window;
    if (!behind) return;
    m_shade = new Shade(behind);
    Mobile::paintSurroundings(kShade);
}

bool DialogLook::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Resize:
        if (auto *box = qobject_cast<QMessageBox *>(parentWidget())) sizeMessage(box);
        setGeometry(parentWidget()->rect());
        if (parentWidget()->isVisible()) darken(!fillsScreen());
        break;
    case QEvent::ChildAdded: raise(); break;
    case QEvent::Hide:       darken(false); break;
    default: break;
    }
    return false;
}

void DialogLook::paintEvent(QPaintEvent *)
{
    if (fillsScreen()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath inside, corners;
    inside.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    corners.addRect(rect().adjusted(-2, -2, 2, 2));  // also the pixels a point covers in part
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.fillPath(corners.subtracted(inside), Qt::black);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setPen(Theme::DarkMode ? QColor(0x55, 0x55, 0x55) : QColor(0xE5, 0xE7, 0xEB));
    p.drawPath(inside);
}
