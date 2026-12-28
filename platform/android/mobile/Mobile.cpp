#include "Mobile.hpp"

#include "AdaptiveLayout.hpp"
#include "BackKey.hpp"
#include "ButtonWords.hpp"
#include "DefaultApp.hpp"
#include "DialogFitter.hpp"
#include "KeyboardLift.hpp"
#include "Feel.hpp"
#include "FileAccess.hpp"
#include "OwnFonts.hpp"
#include "Look.hpp"
#include "app/AppConfig.hpp"
#include "ui/MainWindow.hpp"
#include "ui/settings/SettingsPanel.hpp"
#include "ui/theme/Theme.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFontDatabase>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWindow>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#  include <QtGui/private/qhighdpiscaling_p.h>
#  include <qpa/qplatformwindow.h>
#  include <qpa/qwindowsysteminterface.h>
#endif

namespace {

#ifdef Q_OS_ANDROID
constexpr auto kSurroundings = "com/openpdfstudio/android/Surroundings";
#endif

/// Takes documents other apps hand over ("Open with").
class Incoming : public QObject
{
    Q_OBJECT
public:
    explicit Incoming(MainWindow *window) : QObject(window), m_window(window)
    {
        FileAccess::setInUse([this](const QString &path) { return m_window->tabOf(path) >= 0; });
        QDesktopServices::setUrlHandler(QStringLiteral("content"), this, "open");
        QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "open");
    }

public Q_SLOTS:
    void open(const QUrl &url)
    {
        // Android calls from its own thread once the app is running.
        if (QThread::currentThread() != thread()) {
            QMetaObject::invokeMethod(this, [this, url]() { open(url); }, Qt::QueuedConnection);
            return;
        }
        if (DefaultApp::tookBack(url)) return;
        const QString path = FileAccess::bringInOrTell(
            m_window, url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded));
        if (path.isEmpty()) return;
        // Left open when the app was left, the settings would hide what is opened now.
        if (auto *settings = qobject_cast<SettingsPanel *>(QApplication::activeModalWidget())) settings->reject();
        m_window->openPath(path);
    }

private:
    MainWindow *m_window;
};

/// Draws everything again once Android shows the window: what changed while the
/// app was in the background never reached the screen.
class Refresh : public QObject
{
public:
    explicit Refresh(MainWindow *window) : QObject(window), m_window(window)
    {
        m_window->installEventFilter(this);
        follow();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == m_window && event->type() == QEvent::Show) follow();
        if (watched == m_window->windowHandle() && event->type() == QEvent::Expose
                && m_window->windowHandle()->isExposed()) {
            for (const int wait : { 0, 400 })
                QTimer::singleShot(wait, this, [this]() {
                    for (QWidget *each : QApplication::topLevelWidgets())
                        if (each->isVisible()) redraw(each);
                });
        }
        return false;
    }

private:
    void follow()
    {
        if (QWindow *handle = m_window->windowHandle()) handle->installEventFilter(this);
    }
    static void redraw(QWidget *widget)
    {
        widget->update();
        for (QObject *child : widget->children())
            if (auto *each = qobject_cast<QWidget *>(child); each && each->isVisible()) redraw(each);
    }

    MainWindow *m_window;
};

}

namespace Mobile {

void prepare()
{
#ifdef Q_OS_ANDROID
    // Qt scales by the screen's density but lays text out at 72 dpi. The density as
    // a plain factor, with 96 dpi, gives points the size they have on the desktop.
    // Any factor but 1 switches scaling on, setUp() puts in the right one.
    qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    qputenv("QT_FONT_DPI", "96");
    qputenv("QT_SCALE_FACTOR", "2");
    // Qt names it too, but not for the arm64 app on an emulator for PCs.
    if (qEnvironmentVariableIsEmpty("TMPDIR"))
        qputenv("TMPDIR", QStandardPaths::writableLocation(QStandardPaths::CacheLocation).toUtf8());
    // Two tiny shaders gain nothing from it, and with the driver of the Android 16
    // emulator the stored files grow by 80 MB at every start, all read into memory.
    QCoreApplication::setAttribute(Qt::AA_DisableShaderDiskCache);
#endif
    // Words typed arrive letter by letter: the page editor draws its own text
    // and has no place for one the keyboard is still composing.
    qputenv("QT_ANDROID_ENABLE_WORKAROUND_TO_DISABLE_PREDICTIVE_TEXT", "1");
    // On its side a phone would cover the page with a text field of its own.
    qputenv("QT_ANDROID_NO_FULLSCREEN_KEYBOARD", "1");
}

void setUp()
{
#ifdef Q_OS_ANDROID
    QHighDpiScaling::setGlobalFactor(Look::instance()->scale());
#endif
    qApp->installEventFilter(new Feel(qApp));
    QDirIterator fonts(QStringLiteral(":/fonts"), { QStringLiteral("*.ttf") });
    while (fonts.hasNext()) QFontDatabase::addApplicationFont(fonts.next());
    OwnFonts::load();
    // Word files name fonts Android does not have, these have the same widths.
    for (const char *name : { "Times New Roman", "Times" })
        QFont::insertSubstitution(QLatin1String(name), QStringLiteral("Liberation Serif"));
    for (const char *name : { "Arial", "Helvetica" })
        QFont::insertSubstitution(QLatin1String(name), QStringLiteral("Liberation Sans"));
    for (const char *name : { "Courier New", "Courier" })
        QFont::insertSubstitution(QLatin1String(name), QStringLiteral("Liberation Mono"));
    qApp->installEventFilter(new DialogFitter(qApp));
    new KeyboardLift(qApp);
    qApp->installTranslator(new ButtonWords(qApp));
}

void keepAwake([[maybe_unused]] bool on)
{
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kSurroundings, "keepAwake", "(Landroid/app/Activity;Z)V",
                                       activity.object<jobject>(), jboolean(on));
#endif
}

void paintSurroundings([[maybe_unused]] const QColor &shade)
{
#ifdef Q_OS_ANDROID
    const int bar = (Theme::DarkMode ? 0x35 : 0xFF) * (255 - shade.alpha()) / 255;
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kSurroundings, "paint", "(Landroid/app/Activity;IZ)V",
                                       activity.object<jobject>(),
                                       jint(qRgb(bar, bar, bar)),
                                       jboolean(Theme::DarkMode));
#endif
}

namespace {

#ifdef Q_OS_ANDROID
void keepWholePoints(double scale)
{
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kSurroundings, "keepWholePoints",
                                       "(Landroid/app/Activity;D)V", activity.object<jobject>(),
                                       jdouble(scale));
}

// The screen stays as it is, only the size of a point on it changes.
void rescale(MainWindow *window)
{
    const double scale = Look::instance()->scale();
    QHighDpiScaling::setGlobalFactor(scale);
    for (QWindow *each : QGuiApplication::allWindows()) {
        if (!each->handle()) continue;
        QWindowSystemInterface::handleWindowDevicePixelRatioChanged(each);
        QWindowSystemInterface::handleGeometryChange(each, each->handle()->geometry());
    }
    QWindowSystemInterface::flushWindowSystemEvents();
    keepWholePoints(scale);
    // Pictures and icons are drawn for the old size.
    window->applyTheme(AppConfig::store().value(QStringLiteral("appearance/theme"),
                                                QStringLiteral("system")).toString());
}
#endif

}

void attach(MainWindow *window)
{
#ifdef Q_OS_ANDROID
    QObject::connect(Look::instance(), &Look::changed, window, [window]() { rescale(window); });
    keepWholePoints(Look::instance()->scale());
#endif
    new AdaptiveLayout(window);
    new Incoming(window);
    new BackKey(window);
    new Refresh(window);
}

}

#include "Mobile.moc"
