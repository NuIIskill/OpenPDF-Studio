#pragma once

#include <QMainWindow>
#include <QHash>
#include <QKeySequence>
#include <QMap>

class QHBoxLayout;
class TopToolbar;
class LeftSidebar;
class BookmarkPanel;
class FormFieldPanel;
class NotesPanel;
class DocumentView;
class RightSidebar;
class TextPropertiesPanel;
class FormatBar;
class DrawBar;
class StatusBar;
class SaveIndicator;
class AppSettings;
class SettingsPanel;
class SessionRecovery;
class UpdateChecker;

QT_BEGIN_NAMESPACE
class QShortcut;
class QStackedWidget;
class QSplitter;
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(AppSettings *settings, MainWindow *origin = nullptr);
    ~MainWindow() override;

    [[nodiscard]] TopToolbar   *topToolbar()   const { return m_topToolbar;   }
    [[nodiscard]] LeftSidebar  *leftSidebar()  const { return m_leftSidebar;  }
    [[nodiscard]] RightSidebar *rightSidebar() const { return m_rightSidebar; }
#ifdef OPENPDF_MOBILE
    void saveAs() { onSaveAs(); }
    void startPresentation() { onStartPresentation(); }
    int  tabOf(const QString &path) const;
#endif
    [[nodiscard]] StatusBar    *statusBar()    const { return m_statusBar;    }

    enum class OpenMode { NewTab, Replace, Append };
    void openPath(const QString &path, OpenMode mode = OpenMode::NewTab);

    void restoreSession();

    void openAddOns();

public Q_SLOTS:
    void applyTheme(const QString &mode);
    void applyLanguage(const QString &lang);

protected:
    void changeEvent(QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void retranslateUi();
    void buildUi();
    void loadNotePalette();
    void addToolPanels(QWidget *central, QHBoxLayout *row);
    void connectSignals();
    void connectBars();
    void connectPanels();
    void connectEditBars();
    void setupShortcuts();

    DocumentView *addDocView();
    DocumentView *currentDocView() const;
    void attachView(DocumentView *dv, int index);
    void connectDocument(DocumentView *dv);
    void connectEditor(DocumentView *dv);
    DocumentView *detachView(int index);
    void adoptView(DocumentView *dv, int index);
    void sendTab(int index, MainWindow *target, int targetIndex);
    void pullOutTab(int index, const QPoint &windowPos);

    void onNewTab();
    void onTabActivated(int index);
    void onTabCloseRequested(int index);
    void onOpenFile(OpenMode mode = OpenMode::NewTab);
    void onSave();
    void onSaveAs();
    void onPrint();
    void onUndo();
    void onRedo();
    void stepHistory(bool forward, bool shown);
    void stepShown(bool forward);
    void onZoomIn();
    void onZoomOut();
    void onModeSelected(const QString &mode);

    void openHistoryDialog();

    void onToolSelected(const QString &tool);
    void onStartPresentation();

    void openImported(const QString &path, OpenMode mode);
    void applyOpeningMode();
    bool appendPages(const QString &pdf, const QString &shownName);
    QString askSavePath(DocumentView *dv);
    bool saveDocument(DocumentView *dv, const QString &path);
#ifdef OPENPDF_MOBILE
    bool saveElsewhere(DocumentView *dv, const QString &path);
#endif
    bool confirmAndSave(DocumentView *dv);
    void setEditMode(bool on);
    void openTextPanel();
    void closeTextPanel();
    void refreshBookmarkPanel();
    void refreshDocumentInfo();
    void refreshUndoRedo();
    void loadShortcuts();
    void loadZoomSettings();
    void loadHintAnimations();

    SettingsPanel *openSettings();
    void refreshTheme();

    void showLicenseNotices();

    void checkForUpdates();

    void offerDefaultPdfApp();

    void setRightSidebarCollapsed(bool collapsed);
    void applyPanelLayout();
    void savePanelLayout();

    /// Stores panels registered by tool ID.
    struct ToolPanelSlot { QWidget *widget { nullptr }; int width { 0 }; };
    QHash<QString, ToolPanelSlot> m_toolPanels;

    AppSettings          *m_appSettings  { nullptr };
    SessionRecovery      *m_recovery     { nullptr };
    UpdateChecker        *m_updateChecker{ nullptr };
    TopToolbar           *m_topToolbar   { nullptr };
    FormatBar            *m_formatBar    { nullptr };
    DrawBar              *m_drawBar      { nullptr };
    LeftSidebar          *m_leftSidebar  { nullptr };
    BookmarkPanel        *m_bookmarkPanel{ nullptr };
    NotesPanel           *m_notesPanel   { nullptr };
    FormFieldPanel       *m_formPanel    { nullptr };
    TextPropertiesPanel  *m_textPanel    { nullptr };
    RightSidebar         *m_rightSidebar { nullptr };
    StatusBar            *m_statusBar    { nullptr };
    SaveIndicator        *m_saveIndicator{ nullptr };
    QSplitter            *m_splitter     { nullptr };

    QStackedWidget        *m_docStack  { nullptr };
    QList<DocumentView *>  m_docViews;

    struct Shortcut { QShortcut *shortcut { nullptr }; QKeySequence defaultKey; };
    QMap<QString, Shortcut> m_shortcuts;
    static QList<MainWindow *> s_windows;
    bool        m_first                  { true };
    int         m_zoom                   { 100 };
    QString     m_activeTool             { QStringLiteral("select") };
    bool        m_editMode               { false };
    bool        m_textPanelOpen          { false };
    bool        m_rightSidebarCollapsed  { false };
};
