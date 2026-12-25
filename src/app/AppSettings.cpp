#include "app/AppSettings.hpp"

#include "app/AppConfig.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>

static QSettings &settings()
{
    return AppConfig::store();
}

AppSettings::AppSettings(QObject *parent)
    : QObject(parent)
{}

QByteArray AppSettings::windowGeometry() const
{
    return settings().value(QLatin1String(kWindowGeometry)).toByteArray();
}

void AppSettings::setWindowGeometry(const QByteArray &geometry)
{
    settings().setValue(QLatin1String(kWindowGeometry), geometry);
}

QByteArray AppSettings::windowState() const
{
    return settings().value(QLatin1String(kWindowState)).toByteArray();
}

void AppSettings::setWindowState(const QByteArray &state)
{
    settings().setValue(QLatin1String(kWindowState), state);
}

QByteArray AppSettings::organizerGeometry() const
{
    return settings().value(QStringLiteral("window/organizerGeometry")).toByteArray();
}

void AppSettings::setOrganizerGeometry(const QByteArray &geometry)
{
    settings().setValue(QStringLiteral("window/organizerGeometry"), geometry);
}

QStringList AppSettings::exportOpenGroups() const
{
    return settings().value(QStringLiteral("export/openGroups"),
                            QStringList{ QStringLiteral("documents") }).toStringList();
}

void AppSettings::setExportOpenGroups(const QStringList &groups)
{
    settings().setValue(QStringLiteral("export/openGroups"), groups);
}

bool AppSettings::exportCompressImages() const
{
    return settings().value(QStringLiteral("export/compressImages"), true).toBool();
}

void AppSettings::setExportCompressImages(bool compress)
{
    settings().setValue(QStringLiteral("export/compressImages"), compress);
}

QStringList AppSettings::noteColors() const
{
    return settings().value(QStringLiteral("notes/colors")).toStringList();
}

void AppSettings::setNoteColors(const QStringList &colors)
{
    settings().setValue(QStringLiteral("notes/colors"), colors);
}

bool AppSettings::noteColorHintSeen() const
{
    return settings().value(QStringLiteral("notes/colorHintSeen"), false).toBool();
}

void AppSettings::setNoteColorHintSeen(bool seen)
{
    settings().setValue(QStringLiteral("notes/colorHintSeen"), seen);
}

bool AppSettings::noteDraftNudgeSeen() const
{
    return settings().value(QStringLiteral("notes/draftNudgeSeen"), false).toBool();
}

void AppSettings::setNoteDraftNudgeSeen(bool seen)
{
    settings().setValue(QStringLiteral("notes/draftNudgeSeen"), seen);
}

bool AppSettings::formKindHintSeen() const
{
    return settings().value(QStringLiteral("forms/kindHintSeen"), false).toBool();
}

void AppSettings::setFormKindHintSeen(bool seen)
{
    settings().setValue(QStringLiteral("forms/kindHintSeen"), seen);
}

QStringList AppSettings::notePalette() const
{
    return settings().value(QStringLiteral("notes/palette")).toStringList();
}

void AppSettings::setNotePalette(const QStringList &colors)
{
    settings().setValue(QStringLiteral("notes/palette"), colors);
}

QString AppSettings::lastOpenedFile() const
{
    return settings().value(QLatin1String(kLastOpenedFile)).toString();
}

void AppSettings::setLastOpenedFile(const QString &path)
{
    settings().setValue(QLatin1String(kLastOpenedFile), path);
}

QList<AppSettings::RecentFile> AppSettings::recentFiles() const
{
    const QStringList paths  = settings().value(QLatin1String(kRecentFiles)).toStringList();
    const QStringList opened = settings().value(QLatin1String(kRecentOpened)).toStringList();
    QList<RecentFile> files;
    for (qsizetype i = 0; i < paths.size(); ++i)
        files.append({ paths.at(i), QDateTime::fromString(opened.value(i), Qt::ISODate) });
    return files;
}

void AppSettings::addRecentFile(const QString &path)
{
    const QString file = QFileInfo(path).absoluteFilePath();
    QStringList paths { file };
    QStringList opened { QDateTime::currentDateTime().toString(Qt::ISODate) };
    for (const RecentFile &recent : recentFiles()) {
        if (recent.path == file || paths.size() >= kRecentLimit) continue;
        paths.append(recent.path);
        opened.append(recent.opened.toString(Qt::ISODate));
    }
    settings().setValue(QLatin1String(kRecentFiles), paths);
    settings().setValue(QLatin1String(kRecentOpened), opened);
    Q_EMIT recentFilesChanged();
}

void AppSettings::removeRecentFile(const QString &path)
{
    QStringList paths, opened;
    for (const RecentFile &recent : recentFiles()) {
        if (recent.path == path) continue;
        paths.append(recent.path);
        opened.append(recent.opened.toString(Qt::ISODate));
    }
    settings().setValue(QLatin1String(kRecentFiles), paths);
    settings().setValue(QLatin1String(kRecentOpened), opened);
    Q_EMIT recentFilesChanged();
}

void AppSettings::clearRecentFiles()
{
    settings().remove(QLatin1String(kRecentFiles));
    settings().remove(QLatin1String(kRecentOpened));
    Q_EMIT recentFilesChanged();
}

int AppSettings::zoomLevel() const
{
    return settings().value(QLatin1String(kZoomLevel), 100).toInt();
}

void AppSettings::setZoomLevel(int percent)
{
    settings().setValue(QLatin1String(kZoomLevel), percent);
}

QString AppSettings::theme() const
{
    return settings().value(QLatin1String(kTheme), QStringLiteral("system")).toString();
}

void AppSettings::setTheme(const QString &name)
{
    settings().setValue(QLatin1String(kTheme), name);
}

QString AppSettings::systemDefaultLanguage()
{
    const QString code = QLocale::system().name().section(QLatin1Char('_'), 0, 0);
    return QFile::exists(QStringLiteral(":/i18n/openpdf_%1.qm").arg(code))
        ? code : QStringLiteral("en");
}

void AppSettings::installLanguage(const QString &lang)
{
    static QTranslator translator;
    QCoreApplication::removeTranslator(&translator);
    if (lang == QLatin1String("en")) return;

    const QString path = QStringLiteral(":/i18n/openpdf_%1.qm").arg(lang);
    if (translator.load(path)) {
        QCoreApplication::installTranslator(&translator);
        qDebug() << "[i18n] translator loaded:" << path;
    } else {
        qWarning() << "[i18n] FAILED to load translator:" << path;
    }
}

QString AppSettings::language() const
{
    return settings().value(QLatin1String(kLanguage), systemDefaultLanguage()).toString();
}

void AppSettings::setLanguage(const QString &lang)
{
    settings().setValue(QLatin1String(kLanguage), lang);
}

QKeySequence AppSettings::shortcut(const QString &actionKey,
                                    const QKeySequence &defaultSeq) const
{
    const QString raw = settings().value(QStringLiteral("shortcuts/") + actionKey).toString();
    if (raw.isEmpty()) return defaultSeq;
    const QKeySequence seq = QKeySequence::fromString(raw, QKeySequence::PortableText);
    return seq.isEmpty() ? defaultSeq : seq;
}

void AppSettings::setShortcut(const QString &actionKey, const QKeySequence &seq)
{
    settings().setValue(QStringLiteral("shortcuts/") + actionKey,
                        seq.toString(QKeySequence::PortableText));
}

int AppSettings::zoomStep() const
{
    return settings().value(QStringLiteral("zoom/step"), 10).toInt();
}
void AppSettings::setZoomStep(int step)
{
    settings().setValue(QStringLiteral("zoom/step"), step);
}

bool AppSettings::ctrlWheelZoom() const
{
    return settings().value(QStringLiteral("zoom/ctrlWheel"), true).toBool();
}
void AppSettings::setCtrlWheelZoom(bool v)
{
    settings().setValue(QStringLiteral("zoom/ctrlWheel"), v);
}

bool AppSettings::zoomToPointer() const
{
    return settings().value(QStringLiteral("zoom/toPointer"), true).toBool();
}
void AppSettings::setZoomToPointer(bool v)
{
    settings().setValue(QStringLiteral("zoom/toPointer"), v);
}

QString AppSettings::wheelAction() const
{
    return settings().value(QStringLiteral("zoom/wheelAction"),
                            QStringLiteral("scroll")).toString();
}
void AppSettings::setWheelAction(const QString &a)
{
    settings().setValue(QStringLiteral("zoom/wheelAction"), a);
}

QStringList AppSettings::toolOrder() const
{
    return settings().value(QLatin1String(kToolOrder)).toStringList();
}

void AppSettings::setToolOrder(const QStringList &ids)
{
    settings().setValue(QLatin1String(kToolOrder), ids);
}

QStringList AppSettings::hiddenTools() const
{
    return settings().value(QLatin1String(kToolHidden)).toStringList();
}

void AppSettings::setHiddenTools(const QStringList &ids)
{
    settings().setValue(QLatin1String(kToolHidden), ids);
}

void AppSettings::resetToolLayout()
{
    settings().remove(QLatin1String(kToolOrder));
    settings().remove(QLatin1String(kToolHidden));
}

bool AppSettings::preservePanelLayout() const
{
    return settings().value(QStringLiteral("panels/preserveLayout"), true).toBool();
}
void AppSettings::setPreservePanelLayout(bool v)
{
    settings().setValue(QStringLiteral("panels/preserveLayout"), v);
}

QString AppSettings::hintAnimations() const
{
    return settings().value(QStringLiteral("interface/hintAnimations"), QStringLiteral("once")).toString();
}
void AppSettings::setHintAnimations(const QString &mode)
{
    settings().setValue(QStringLiteral("interface/hintAnimations"), mode);
}

bool AppSettings::rightPanelCollapsed() const
{
    return settings().value(QStringLiteral("panels/rightCollapsed"), false).toBool();
}
void AppSettings::setRightPanelCollapsed(bool v)
{
    settings().setValue(QStringLiteral("panels/rightCollapsed"), v);
}

QByteArray AppSettings::splitterState() const
{
    return settings().value(QStringLiteral("panels/splitterState")).toByteArray();
}
void AppSettings::setSplitterState(const QByteArray &state)
{
    settings().setValue(QStringLiteral("panels/splitterState"), state);
}

int AppSettings::bookmarkPanelWidth() const
{
    return settings().value(QStringLiteral("panels/bookmarkWidth"), 0).toInt();
}
void AppSettings::setBookmarkPanelWidth(int width)
{
    settings().setValue(QStringLiteral("panels/bookmarkWidth"), width);
}

bool AppSettings::autoUpdateCheck() const
{
    return settings().value(QStringLiteral("advanced/autoUpdateCheck"), true).toBool();
}
void AppSettings::setAutoUpdateCheck(bool v)
{
    settings().setValue(QStringLiteral("advanced/autoUpdateCheck"), v);
}

QString AppSettings::updateInterval() const
{
    return settings().value(QStringLiteral("advanced/updateInterval"),
                            QStringLiteral("daily")).toString();
}
void AppSettings::setUpdateInterval(const QString &interval)
{
    settings().setValue(QStringLiteral("advanced/updateInterval"), interval);
}

QDateTime AppSettings::lastUpdateCheck() const
{
    return QDateTime::fromString(
        settings().value(QStringLiteral("advanced/lastUpdateCheck")).toString(),
        Qt::ISODate);
}
void AppSettings::setLastUpdateCheck(const QDateTime &when)
{
    settings().setValue(QStringLiteral("advanced/lastUpdateCheck"),
                        when.toString(Qt::ISODate));
}

QString AppSettings::mediaPlayback() const
{
    return settings().value(QStringLiteral("media/playback"),
                            QStringLiteral("inapp")).toString();
}

void AppSettings::setMediaPlayback(const QString &mode)
{
    settings().setValue(QStringLiteral("media/playback"), mode);
}

QString AppSettings::customPlayerCommand() const
{
    return settings().value(QStringLiteral("media/customPlayer")).toString();
}

void AppSettings::setCustomPlayerCommand(const QString &command)
{
    settings().setValue(QStringLiteral("media/customPlayer"), command);
}

bool AppSettings::openInReadMode() const
{
    return settings().value(QStringLiteral("security/openInReadMode"), true).toBool();
}
void AppSettings::setOpenInReadMode(bool v)
{
    settings().setValue(QStringLiteral("security/openInReadMode"), v);
}

QString AppSettings::externalLinks() const
{
    return settings().value(QStringLiteral("security/externalLinks"),
                            QStringLiteral("ask")).toString();
}
void AppSettings::setExternalLinks(const QString &policy)
{
    settings().setValue(QStringLiteral("security/externalLinks"), policy);
}

bool AppSettings::respectPermissions() const
{
    return settings().value(QStringLiteral("security/respectPermissions"), true).toBool();
}
void AppSettings::setRespectPermissions(bool v)
{
    settings().setValue(QStringLiteral("security/respectPermissions"), v);
}

bool AppSettings::trustOwnCertificates() const
{
    return settings().value(QStringLiteral("security/trustOwnCertificates"), true).toBool();
}
void AppSettings::setTrustOwnCertificates(bool v)
{
    settings().setValue(QStringLiteral("security/trustOwnCertificates"), v);
}

QString AppSettings::lastCertificate() const
{
    return settings().value(QStringLiteral("sign/certificate")).toString();
}
void AppSettings::setLastCertificate(const QString &id)
{
    settings().setValue(QStringLiteral("sign/certificate"), id);
}

QString AppSettings::defaultTimestampServer()
{
    return QStringLiteral("http://timestamp.digicert.com");
}
QString AppSettings::timestampServer() const
{
    const QString url = settings().value(QStringLiteral("sign/timestampServer")).toString();
    return url.isEmpty() ? defaultTimestampServer() : url;
}
void AppSettings::setTimestampServer(const QString &url)
{
    settings().setValue(QStringLiteral("sign/timestampServer"), url);
}

bool AppSettings::debugLogging() const
{
    return settings().value(QStringLiteral("advanced/debugLogging"), false).toBool();
}
void AppSettings::setDebugLogging(bool v)
{
    settings().setValue(QStringLiteral("advanced/debugLogging"), v);
}

QString AppSettings::logLevel() const
{
    return settings().value(QStringLiteral("advanced/logLevel"),
                            QStringLiteral("info")).toString();
}
void AppSettings::setLogLevel(const QString &level)
{
    settings().setValue(QStringLiteral("advanced/logLevel"), level);
}

void AppSettings::sync()
{
    settings().sync();
}

bool AppSettings::noticeHidden(const QString &key) const
{
    return settings().value(QStringLiteral("notices/") + key, false).toBool();
}

void AppSettings::setNoticeHidden(const QString &key, bool hidden)
{
    settings().setValue(QStringLiteral("notices/") + key, hidden);
}
