#include "DefaultApp.hpp"

#include "Documents.hpp"
#include "FileAccess.hpp"
#include "Words.hpp"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#endif

namespace {

#ifdef Q_OS_ANDROID

constexpr auto kClass = "com/openpdfstudio/android/DefaultApp";

// Make Default takes several trips to Android's window or its settings, each ending back here.
enum class Away { No, Asking, Settings };
Away g_away = Away::No;
int g_trips = 0;
// Android opened our own PDF here, just once.
bool g_opened = false;

QJniObject activity()
{
    return QNativeInterface::QAndroidApplication::context();
}

QString call(const char *method, const QString &app = {})
{
    if (app.isEmpty())
        return QJniObject::callStaticObjectMethod(kClass, method, "(Landroid/content/Context;)Ljava/lang/String;",
                                                  activity().object()).toString();
    return QJniObject::callStaticObjectMethod(kClass, method, "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
                                              activity().object(), QJniObject::fromString(app).object<jstring>()).toString();
}

QString package()
{
    return call("current");
}

QString ourPackage()
{
    return activity().callObjectMethod<jstring>("getPackageName").toString();
}

// The settings when open, but not the question box that asked: it is closing.
QWidget *window()
{
    if (QWidget *open = QApplication::activeModalWidget(); open && open->isVisible()) return open;
    for (QWidget *each : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow *>(each) && each->isVisible()) return each;
    return nullptr;
}

QMessageBox *box(const QString &text)
{
    auto *box = new QMessageBox(QMessageBox::Information,
                                QCoreApplication::translate("MainWindow", "Default PDF Application"), text,
                                QMessageBox::NoButton, window());
    box->setAttribute(Qt::WA_DeleteOnClose);
    return box;
}

void stop()
{
    g_away = Away::No;
    g_trips = 0;
}

void cannot()
{
    stop();
    Documents::say(QCoreApplication::translate("MainWindow", "OpenPDF Studio could not be made the default "
                                                              "application for PDF files."));
}

// Android asks which app opens a PDF of ours; another app than this one shows the way back.
void show()
{
    const QString pdf = FileAccess::emptyOutbox() + QStringLiteral("/OpenPDF Studio.pdf");
    QPdfWriter writer(pdf);
    QPainter page(&writer);
    page.setFont(QFont(QGuiApplication::font().family(), 14));
    page.drawText(page.viewport(), Qt::TextWordWrap, Words::get(Words::DefaultBack));
    page.end();
    g_opened = false;
    g_away = Away::Asking;
    if (!QJniObject::callStaticMethod<jboolean>(kClass, "ask", "(Landroid/app/Activity;Ljava/lang/String;)Z",
                                                activity().object(), QJniObject::fromString(pdf).object<jstring>()))
        cannot();
}

// Only the settings of the default app let go of all its choices, also of the one Android
// keeps at the top of its window.
void letGo(const QString &other)
{
    QMessageBox *ask = box(Words::get(Words::DefaultKept).arg(call("label", other)));
    ask->setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    QObject::connect(ask, &QMessageBox::rejected, ask, stop);
    QObject::connect(ask, &QMessageBox::accepted, ask, [other]() {
        if (QJniObject::callStaticMethod<jboolean>(kClass, "showDefaults", "(Landroid/app/Activity;Ljava/lang/String;)Z",
                                                   activity().object(), QJniObject::fromString(other).object<jstring>()))
            g_away = Away::Settings;
        else
            cannot();
    });
    ask->open();
}

// Below the app at the top of Android's window any other opens just once, and which one is
// there cannot be known beforehand. Chosen with "Always", that app can be let go of.
void explain()
{
    QMessageBox *ask = box(Words::get(Words::DefaultTop));
    ask->setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    QObject::connect(ask, &QMessageBox::rejected, ask, stop);
    QObject::connect(ask, &QMessageBox::accepted, ask, show);
    ask->open();
}

void failed()
{
    const QString details = call("details");
    QMessageBox *tell = box(Words::get(Words::DefaultFailed));
    auto *copy = tell->addButton(QCoreApplication::translate("DocumentView", "Copy"), QMessageBox::ActionRole);
    tell->addButton(QCoreApplication::translate("InfoCenter", "Close"), QMessageBox::RejectRole);
    QObject::connect(copy, &QPushButton::clicked, copy, [details]() { QGuiApplication::clipboard()->setText(details); });
    tell->open();
}

void next(bool once)
{
    if (++g_trips > 6) {
        stop();
        failed();
        return;
    }
    const QString other = package();
    if (other == ourPackage()) {
        stop();
        Documents::say(Words::get(Words::DefaultOurs));
    } else if (!other.isEmpty()) {
        letGo(other);
    } else if (once) {
        explain();
    } else {
        Documents::say(Words::get(Words::DefaultHow));
        show();
    }
}

// Back from Android: an app was chosen, its window was closed, or the settings were left.
void back()
{
    if (g_away == Away::No || QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    const Away was = std::exchange(g_away, Away::No);
    const bool opened = std::exchange(g_opened, false);
    const QString now = package();
    if (now == ourPackage()) {
        stop();
        Documents::say(Words::get(Words::DefaultOurs));
    } else if (was == Away::Settings || opened || !now.isEmpty()) {
        next(opened);
    } else {
        stop();
    }
}

void watch()
{
    static bool watching = false;
    if (std::exchange(watching, true)) return;
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, qGuiApp, [](Qt::ApplicationState now) {
        // The PDF Android hands back arrives just after.
        if (now == Qt::ApplicationActive) QTimer::singleShot(500, qGuiApp, back);
    });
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
    stop();
    watch();
    next(false);
    return true;
#else
    return false;
#endif
}

bool tookBack([[maybe_unused]] const QUrl &url)
{
#ifdef Q_OS_ANDROID
    if (url.host() != ourPackage() + QStringLiteral(".qtprovider")) return false;
    g_opened = true;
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
    QObject::connect(button, &QPushButton::clicked, button, []() {
        if (!choose())
            Documents::say(QCoreApplication::translate("MainWindow", "OpenPDF Studio could not be made the default "
                                                                      "application for PDF files."));
    });

    const auto refresh = [text, button]() {
        text->setText(how());
        button->setVisible(state() != State::Ours);
    };
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, button, refresh);
    refresh();
}

}
