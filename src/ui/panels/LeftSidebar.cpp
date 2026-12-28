#include "ui/panels/LeftSidebar.hpp"

#include "app/AppSettings.hpp"
#include "ui/panels/ToolCustomizePopup.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/widgets/IconButton.hpp"

#include <QVBoxLayout>

namespace {

QVector<ToolDef> &catalog()
{
    static QVector<ToolDef> tools = {
        { QStringLiteral("select"),   QStringLiteral("mouse-pointer-2"), QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Select"))     },
        { QStringLiteral("pan"),      QStringLiteral("hand"),            QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Pan"))        },
        { QStringLiteral("text"),     QStringLiteral("type"),            QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Text")),       true },
        { QStringLiteral("comment"),  QStringLiteral("message-square"),  QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Notes")),      true },
        { QStringLiteral("draw"),     QStringLiteral("pencil"),          QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Draw")),       true },
        { QStringLiteral("redact"),   QStringLiteral("redact"),          QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Redact")),     true },
        { QStringLiteral("image"),    QStringLiteral("image"),           QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Image")),      true },
        { QStringLiteral("bookmark"), QStringLiteral("bookmark"),        QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Bookmark"))   },
        { QStringLiteral("attach"),   QStringLiteral("link"),            QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Link")),       true },
        { QStringLiteral("form"),     QStringLiteral("form-input"),      QStringLiteral(QT_TRANSLATE_NOOP("LeftSidebar", "Form fields")), true },
    };
    return tools;
}

}

const QVector<ToolDef> &LeftSidebar::toolCatalog()
{
    return catalog();
}

void LeftSidebar::registerTool(const ToolDef &tool)
{
    if (tool.id.isEmpty()) return;
    for (const ToolDef &t : catalog())
        if (t.id == tool.id) return;
    catalog().insert(qMin(7, static_cast<int>(catalog().size())), tool);
}

LeftSidebar::LeftSidebar(AppSettings *settings, QWidget *parent)
    : QWidget(parent)
    , m_settings(settings)
{
    setObjectName(QStringLiteral("LeftSidebar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedWidth(60);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    if (m_settings && m_settings->preservePanelLayout()) {
        m_order  = m_settings->toolOrder();
        m_hidden = m_settings->hiddenTools();
    }
    buildLayout();
    applyToolLayout();
}

void LeftSidebar::buildLayout()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 12, 8, 12);
    layout->setSpacing(2);

    m_toolLayout = new QVBoxLayout;
    m_toolLayout->setContentsMargins(0, 0, 0, 0);
    m_toolLayout->setSpacing(2);
    layout->addLayout(m_toolLayout);

    for (const ToolDef &t : toolCatalog()) {
        auto *btn = new IconButton(this);
        btn->setIconName(t.icon, Theme::IconMuted);
        btn->setToolTip(tr(t.tip.toUtf8().constData()));
        btn->setToggle(true);
        btn->setCheckable(true);
        const QString id = t.id;
        connect(btn, &QPushButton::clicked, this, [this, id, btn]() {
            for (auto *b : std::as_const(m_toolButtons)) b->setChecked(b == btn);
            Q_EMIT toolSelected(id);
        });
        m_toolButtons.insert(t.id, btn);
    }

    layout->addStretch(1);

    m_customizeBtn = new IconButton(this);
    m_customizeBtn->setIconName(QStringLiteral("plus"), Theme::IconMuted);
    m_customizeBtn->setToolTip(tr("Customize Tools"));
    connect(m_customizeBtn, &QPushButton::clicked, this, &LeftSidebar::openCustomizePopup);
    layout->addWidget(m_customizeBtn);

    m_settingsBtn = new IconButton(this);
    m_settingsBtn->setIconName(QStringLiteral("settings"), Theme::IconMuted);
    m_settingsBtn->setToolTip(tr("Settings"));
    connect(m_settingsBtn, &QPushButton::clicked, this, &LeftSidebar::settingsRequested);
    layout->addWidget(m_settingsBtn);
}

QStringList LeftSidebar::effectiveOrder() const
{
    QStringList order;
    for (const QString &id : m_order)
        if (m_toolButtons.contains(id) && !order.contains(id))
            order << id;

    for (const ToolDef &t : toolCatalog())
        if (!order.contains(t.id))
            order << t.id;

    return order;
}

void LeftSidebar::applyToolLayout()
{
    const QStringList order = effectiveOrder();

    while (QLayoutItem *item = m_toolLayout->takeAt(0))
        delete item;

    m_visibleIds.clear();
    for (const QString &id : order) {
        IconButton *btn = m_toolButtons.value(id, nullptr);
        if (!btn)
            continue;
        const bool visible = !m_hidden.contains(id);
        btn->setVisible(visible);
        if (visible) {
            m_toolLayout->addWidget(btn);
            m_visibleIds << id;
        }
    }

    bool anyChecked = false;
    for (const QString &id : std::as_const(m_visibleIds))
        anyChecked = anyChecked || m_toolButtons.value(id)->isChecked();

    if (!anyChecked && !m_visibleIds.isEmpty()) {
        const QString fallback = m_visibleIds.contains(QStringLiteral("select"))
                               ? QStringLiteral("select") : m_visibleIds.first();
        setActiveTool(fallback);
        QMetaObject::invokeMethod(this, [this, fallback]() {
            Q_EMIT toolSelected(fallback);
        }, Qt::QueuedConnection);
    }
}

void LeftSidebar::openCustomizePopup()
{
    if (m_popup) {
        m_popup->close();
        return;
    }

    auto *popup = new ToolCustomizePopup(effectiveOrder(), m_hidden, window());
    m_popup = popup;

    connect(popup, &ToolCustomizePopup::configChanged, this,
            [this](const QStringList &order, const QStringList &hiddenIds) {
        m_order  = order;
        m_hidden = hiddenIds;
        saveToolLayout();
        applyToolLayout();
    });
    connect(popup, &ToolCustomizePopup::resetRequested, this, [this]() {
        m_order.clear();
        m_hidden.clear();
        if (m_settings && m_settings->preservePanelLayout())
            m_settings->resetToolLayout();
        applyToolLayout();
    });

    popup->popupAt(m_customizeBtn);
}

void LeftSidebar::saveToolLayout()
{
    if (!m_settings || !m_settings->preservePanelLayout())
        return;
    m_settings->setToolOrder(m_order);
    m_settings->setHiddenTools(m_hidden);
}

void LeftSidebar::refreshTheme()
{
    for (auto *btn : std::as_const(m_toolButtons))
        btn->setIconName(btn->iconName(), Theme::IconMuted);
    if (m_customizeBtn)
        m_customizeBtn->setIconName(m_customizeBtn->iconName(), Theme::IconMuted);
    if (m_settingsBtn)
        m_settingsBtn->setIconName(m_settingsBtn->iconName(), Theme::IconMuted);
}

void LeftSidebar::retranslateUi()
{
    for (const ToolDef &t : toolCatalog())
        if (IconButton *btn = m_toolButtons.value(t.id, nullptr))
            btn->setToolTip(tr(t.tip.toUtf8().constData()));
    if (m_customizeBtn)
        m_customizeBtn->setToolTip(tr("Customize Tools"));
    if (m_settingsBtn)
        m_settingsBtn->setToolTip(tr("Settings"));
}

void LeftSidebar::setActiveTool(const QString &tool)
{
    for (auto it = m_toolButtons.cbegin(); it != m_toolButtons.cend(); ++it)
        it.value()->setChecked(it.key() == tool);
}

void LeftSidebar::setEditMode(bool)
{

}
