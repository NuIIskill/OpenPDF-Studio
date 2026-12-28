#include "App.hpp"
#include "app/AppConfig.hpp"
#include "app/AppSettings.hpp"
#include "app/LogFile.hpp"
#include "cli/Cli.hpp"
#include "ui/MainWindow.hpp"
#include "ui/theme/Theme.hpp"

#include "engine/document/RenderPool.hpp"
#include "engine/document/RenderServer.hpp"

#ifdef OPENPDF_MOBILE
#  include "Mobile.hpp"
#endif

#include <QApplication>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QSettings>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <ole2.h>
#  include <string>

static void initFontconfigWindows()
{
    char buf[MAX_PATH];
    if (GetModuleFileNameA(nullptr, buf, MAX_PATH) == 0) return;
    std::string exePath(buf);
    const auto lastSep = exePath.find_last_of("\\/");
    const std::string exeDir = (lastSep != std::string::npos)
                                   ? exePath.substr(0, lastSep)
                                   : ".";

    const std::string fcConf = exeDir + "\\etc\\fonts\\fonts.conf";
    SetEnvironmentVariableA("FONTCONFIG_FILE", fcConf.c_str());

    const std::string fcPath = exeDir + "\\etc\\fonts";
    SetEnvironmentVariableA("FONTCONFIG_PATH", fcPath.c_str());

    SetEnvironmentVariableA("FONTCONFIG_USE_MMAP", "false");
}
#endif

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    initFontconfigWindows();
#endif

#ifdef DEFAULT_QPA_PLATFORM
    if (qgetenv("QT_QPA_PLATFORM").isEmpty())
        qputenv("QT_QPA_PLATFORM", "wayland;xcb");
#endif

    // A helper that renders pages for the application, see RenderPool.
    if (argc >= 3 && qstrcmp(argv[1], "--render-server") == 0) {
        QCoreApplication helper(argc, argv);
        return RenderServer::run(QString::fromLocal8Bit(argv[2]));
    }

#ifdef Q_OS_WIN
    // The window thread is an OLE apartment before any library can claim it
    // otherwise; Explorer drops need it and Qt does not check its own call.
    struct OleScope {
        HRESULT result = OleInitialize(nullptr);
        ~OleScope() { if (SUCCEEDED(result)) OleUninitialize(); }
    } ole;
#endif

#ifdef OPENPDF_MOBILE
    Mobile::prepare();
#endif

    QApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

#ifdef Q_OS_WIN
    // Qt itself makes clicks of what fingers do, those of Windows would come late and a second time.
    const bool fingers = qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM");
    if (fingers) qputenv("QT_QPA_PLATFORM", "windows:nomousefromtouch");
#endif

    QApplication qapp(argc, argv);
#ifdef Q_OS_WIN
    if (fingers) qunsetenv("QT_QPA_PLATFORM");  // not for the programs started from here
#endif
    qapp.setApplicationName(QStringLiteral("OpenPDF Studio"));
    qapp.setOrganizationName(QStringLiteral("OpenPDF"));
    qapp.setOrganizationDomain(QStringLiteral("openpdf.io"));
    qapp.setApplicationVersion(QStringLiteral(APP_VERSION));
    // The launcher's file name, by which Wayland desktops find the icon.
    qapp.setDesktopFileName(QStringLiteral("openpdf-studio"));

    {
        const AppSettings settings;
        LogFile::configure(settings.debugLogging(), settings.logLevel());
    }

#ifdef OPENPDF_MOBILE
    Mobile::setUp();
#endif

    QApplication::setStyle(QStringLiteral("Fusion"));
    {
        const QString savedTheme = AppConfig::store().value(
            QStringLiteral("appearance/theme"), QStringLiteral("system")).toString();
        Theme::apply(savedTheme);
    }

    {
        const QStringList candidates = { "Inter", "Noto Sans", "Segoe UI", "Helvetica Neue" };
        for (const QString &f : candidates) {
            if (QFontDatabase::families().contains(f)) {
                QFont font(f);
                font.setPointSize(10);
                font.setHintingPreference(QFont::PreferNoHinting);
                QApplication::setFont(font);
                break;
            }
        }
    }

    AppSettings::installLanguage(AppSettings().language());

    {
        QIcon appIcon;
        for (const int sz : { 16, 24, 32, 48, 64, 128, 256 })
            appIcon.addPixmap(Theme::renderSvg(QStringLiteral("openpdf-studio"),
                                               Qt::white, sz));
        qapp.setWindowIcon(appIcon);
    }

    if (const auto rc = Cli::run(qapp.arguments()))
        return *rc;

    const QStringList args = qapp.arguments();

#ifndef OPENPDF_MOBILE
    // The window renders with helper processes; command-line modes do not need them.
    RenderPool::setHelper(QCoreApplication::applicationFilePath());
#endif

    App app;
    app.startup();
#ifdef OPENPDF_MOBILE
    Mobile::attach(app.mainWindow());
#endif

    if (args.size() > 1 && QFileInfo::exists(args.at(1)))
        app.mainWindow()->openPath(args.at(1));

    app.mainWindow()->restoreSession();

    return qapp.exec();
}
