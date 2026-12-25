#pragma once

#include <QObject>
#include <QByteArray>
#include <QDateTime>
#include <QKeySequence>
#include <QString>
#include <QStringList>

class AppSettings : public QObject
{
    Q_OBJECT

public:
    explicit AppSettings(QObject *parent = nullptr);

    [[nodiscard]] QByteArray windowGeometry() const;
    void setWindowGeometry(const QByteArray &geometry);

    [[nodiscard]] QByteArray windowState() const;
    void setWindowState(const QByteArray &state);

    [[nodiscard]] QByteArray organizerGeometry() const;
    void setOrganizerGeometry(const QByteArray &geometry);

    [[nodiscard]] QStringList exportOpenGroups() const;
    void setExportOpenGroups(const QStringList &groups);

    [[nodiscard]] bool exportCompressImages() const;
    void setExportCompressImages(bool compress);

    [[nodiscard]] QStringList noteColors() const;
    void setNoteColors(const QStringList &colors);
    [[nodiscard]] bool noteColorHintSeen() const;
    void setNoteColorHintSeen(bool seen);
    [[nodiscard]] bool noteDraftNudgeSeen() const;
    void setNoteDraftNudgeSeen(bool seen);
    [[nodiscard]] bool formKindHintSeen() const;
    void setFormKindHintSeen(bool seen);
    [[nodiscard]] QStringList notePalette() const;
    void setNotePalette(const QStringList &colors);

    [[nodiscard]] QString lastOpenedFile() const;
    void setLastOpenedFile(const QString &path);

    struct RecentFile { QString path; QDateTime opened; };
    [[nodiscard]] QList<RecentFile> recentFiles() const;
    void addRecentFile(const QString &path);
    void removeRecentFile(const QString &path);
    void clearRecentFiles();

    [[nodiscard]] int  zoomLevel() const;
    void setZoomLevel(int percent);

    [[nodiscard]] QString theme() const;
    void setTheme(const QString &name);

    [[nodiscard]] QString language() const;
    void setLanguage(const QString &lang);

    [[nodiscard]] static QString systemDefaultLanguage();
    static void installLanguage(const QString &lang);

    [[nodiscard]] QKeySequence shortcut(const QString &actionKey,
                                        const QKeySequence &defaultSeq) const;
    void setShortcut(const QString &actionKey, const QKeySequence &seq);

    [[nodiscard]] int     zoomStep()      const;
    void setZoomStep(int step);

    [[nodiscard]] bool    ctrlWheelZoom() const;
    void setCtrlWheelZoom(bool enabled);

    [[nodiscard]] bool    zoomToPointer() const;
    void setZoomToPointer(bool enabled);

    [[nodiscard]] QString wheelAction()   const;
    void setWheelAction(const QString &action);

    [[nodiscard]] QStringList toolOrder() const;
    void setToolOrder(const QStringList &ids);

    [[nodiscard]] QStringList hiddenTools() const;
    void setHiddenTools(const QStringList &ids);

    void resetToolLayout();

    [[nodiscard]] bool preservePanelLayout() const;
    void setPreservePanelLayout(bool enabled);

    [[nodiscard]] QString hintAnimations() const;
    void setHintAnimations(const QString &mode);

    [[nodiscard]] bool rightPanelCollapsed() const;
    void setRightPanelCollapsed(bool collapsed);

    [[nodiscard]] QByteArray splitterState() const;
    void setSplitterState(const QByteArray &state);

    [[nodiscard]] int bookmarkPanelWidth() const;
    void setBookmarkPanelWidth(int width);

    [[nodiscard]] QString mediaPlayback() const;
    void setMediaPlayback(const QString &mode);

    [[nodiscard]] QString customPlayerCommand() const;
    void setCustomPlayerCommand(const QString &command);

    [[nodiscard]] bool openInReadMode() const;
    void setOpenInReadMode(bool enabled);

    [[nodiscard]] QString externalLinks() const;
    void setExternalLinks(const QString &policy);

    [[nodiscard]] bool respectPermissions() const;
    void setRespectPermissions(bool enabled);

    [[nodiscard]] bool trustOwnCertificates() const;
    void setTrustOwnCertificates(bool enabled);

    [[nodiscard]] QString lastCertificate() const;
    void setLastCertificate(const QString &id);

    static QString defaultTimestampServer();
    [[nodiscard]] QString timestampServer() const;
    void setTimestampServer(const QString &url);

    [[nodiscard]] bool noticeHidden(const QString &key) const;
    void setNoticeHidden(const QString &key, bool hidden);

    [[nodiscard]] bool autoUpdateCheck() const;
    void setAutoUpdateCheck(bool enabled);

    [[nodiscard]] QString updateInterval() const;
    void setUpdateInterval(const QString &interval);

    [[nodiscard]] QDateTime lastUpdateCheck() const;
    void setLastUpdateCheck(const QDateTime &when);

    [[nodiscard]] bool debugLogging() const;
    void setDebugLogging(bool enabled);

    [[nodiscard]] QString logLevel() const;
    void setLogLevel(const QString &level);

    void sync();

Q_SIGNALS:
    void recentFilesChanged();

private:
    static constexpr auto kWindowGeometry = "window/geometry";
    static constexpr auto kWindowState    = "window/state";
    static constexpr auto kLastOpenedFile = "document/lastOpenedFile";
    static constexpr auto kRecentFiles    = "document/recentFiles";
    static constexpr auto kRecentOpened   = "document/recentOpened";
    static constexpr int  kRecentLimit    = 8;
    static constexpr auto kZoomLevel      = "view/zoomLevel";
    static constexpr auto kTheme          = "appearance/theme";
    static constexpr auto kLanguage       = "appearance/language";
    static constexpr auto kToolOrder      = "toolbar/order";
    static constexpr auto kToolHidden     = "toolbar/hidden";
};
