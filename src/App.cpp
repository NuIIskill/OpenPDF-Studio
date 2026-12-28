#include "App.hpp"

#include "app/AppSettings.hpp"
#include "app/SessionStore.hpp"
#include "ui/MainWindow.hpp"
#include "ui/DocumentView.hpp"
#include "ui/bars/TopToolbar.hpp"
#include "ui/bars/StatusBar.hpp"
#ifndef OPENPDF_MOBILE
#include "ui/widgets/FingerScroll.hpp"
#endif

#include <QApplication>
#include <QDebug>
#include <QStyleHints>

App::App(QObject *parent)
    : QObject(parent)
    , m_settings(std::make_unique<AppSettings>())
{}

App::~App()
{
    saveSettings();
}

void App::startup()
{

    SessionStore::pruneSnapshots();

#ifndef OPENPDF_MOBILE
    FingerScroll::start();
#endif
    m_mainWindow = std::make_unique<MainWindow>(m_settings.get());
    loadSettings();
    m_mainWindow->show();

    m_mainWindow->applyTheme(m_settings->theme());
#ifdef OPENPDF_MOBILE
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this]() { m_mainWindow->applyTheme(m_settings->theme()); });
#endif
}

void App::shutdown()
{
    saveSettings();
}

MainWindow *App::mainWindow() const
{
    return m_mainWindow.get();
}

AppSettings *App::settings() const
{
    return m_settings.get();
}

void App::loadSettings()
{
#ifdef OPENPDF_MOBILE
    return;
#endif
    if (!m_mainWindow || !m_settings->preservePanelLayout())
        return;

    const QByteArray geo = m_settings->windowGeometry();
    if (!geo.isEmpty())
        m_mainWindow->restoreGeometry(geo);

    const QByteArray state = m_settings->windowState();
    if (!state.isEmpty())
        m_mainWindow->restoreState(state);

    qDebug() << "App: settings loaded";
}

void App::saveSettings()
{
    if (!m_mainWindow || !m_settings->preservePanelLayout())
        return;

    m_settings->setWindowGeometry(m_mainWindow->saveGeometry());
    m_settings->setWindowState(m_mainWindow->saveState());
    m_settings->sync();

    qDebug() << "App: settings saved";
}
