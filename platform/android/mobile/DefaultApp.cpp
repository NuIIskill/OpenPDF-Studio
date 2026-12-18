#include "DefaultApp.hpp"

#include "FileAccess.hpp"
#include "Words.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLabel>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#  include <utility>
#endif

namespace {

#ifdef Q_OS_ANDROID

constexpr auto kClass = "com/openpdfstudio/android/DefaultApp";

bool g_again = false;

QString package()
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticObjectMethod(kClass, "current", "(Landroid/content/Context;)Ljava/lang/String;",
                                              context.object()).toString();
}

QString ourPackage()
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return context.callObjectMethod<jstring>("getPackageName").toString();
}

bool ask()
{
    const QString pdf = FileAccess::emptyOutbox() + QStringLiteral("/OpenPDF Studio.pdf");
    QPdfWriter writer(pdf);
    QPainter page(&writer);
    page.setFont(QFont(QGuiApplication::font().family(), 14));
    // Only read when another app opens it.
    page.drawText(page.viewport(), Qt::TextWordWrap, Words::get(Words::DefaultHow));
    page.end();
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticMethod<jboolean>(
        kClass, "ask", "(Landroid/app/Activity;Ljava/lang/String;)Z", activity.object(),
        QJniObject::fromString(pdf).object<jstring>());
}

#endif

}

namespace DefaultApp {

State state()
{
#ifdef Q_OS_ANDROID
    return package() == ourPackage() ? State::Ours : State::Other;
#else
    return State::Unknown;
#endif
}

QString how()
{
    return Words::get(state() == State::Ours ? Words::DefaultOurs : Words::DefaultHow);
}

bool choose()
{
#ifdef Q_OS_ANDROID
    g_again = true;
    return ask();
#else
    return false;
#endif
}

bool tookBack([[maybe_unused]] const QUrl &url)
{
#ifdef Q_OS_ANDROID
    if (url.host() != ourPackage() + QStringLiteral(".qtprovider")) return false;
    if (state() == State::Ours) FileAccess::say(Words::get(Words::DefaultOurs));
    // Where Android puts the app used last first, another one can only be taken once.
    // Asked again it has this one first, with "Always" beside it.
    else if (std::exchange(g_again, false)) ask();
    return true;
#else
    return false;
#endif
}

void addRow(QVBoxLayout *card)
{
    auto *text = new QLabel(card->parentWidget());
    text->setObjectName(QStringLiteral("SettingsRowDesc"));
    text->setWordWrap(true);
    card->addWidget(text);
    auto *button = new QPushButton(QCoreApplication::translate("MainWindow", "Make Default"), card->parentWidget());
    button->setObjectName(QStringLiteral("SettingsActionBtn"));
    button->setFixedHeight(36);
    card->addSpacing(10);
    card->addWidget(button, 0, Qt::AlignLeft);
    QObject::connect(button, &QPushButton::clicked, button, []() { choose(); });

    const auto refresh = [text, button]() {
        text->setText(how());
        button->setVisible(state() != State::Ours);
    };
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, button, refresh);
    refresh();
}

}
