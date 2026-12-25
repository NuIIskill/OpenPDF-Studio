#pragma once

#include <QPixmap>
#include <QWidget>

#include <functional>

QT_BEGIN_NAMESPACE
class QHBoxLayout;
class QDropEvent;
class QLabel;
class QTimer;
QT_END_NAMESPACE

class DocTabBar;
class IconButton;

class DocumentView;
class TopToolbar : public QWidget
{
    Q_OBJECT

public:
    explicit TopToolbar(QWidget *parent = nullptr);

    void insertTab(int index, const QString &label = {});
    void removeTab(int index);
    void setTabLabel(int index, const QString &label);
    void setCurrentTab(int index);
    int  currentTab() const;
    int  tabCount() const;
    void setTabPreview(std::function<QPixmap(int)> source);
    bool takeTabDrag(QDropEvent *event, bool dropped);
    void clearTabDrag();

    void setFileName(const QString &name);
    void setZoom(int percent);
    void setViewMode(bool gridView);
    void setUndoRedoAvailable(bool canUndo, bool canRedo);
    void flashSaved();
    void actOnHold(const std::function<DocumentView *()> &view, std::function<void()> saveAs);
    void refreshTheme();
    void retranslateUi();

Q_SIGNALS:
    void tabActivated(int index);
    void tabCloseRequested(int index);
    void tabMoved(int from, int to);
    void tabSent(int index, QWidget *target, int targetIndex);
    void tabPulledOut(int index, const QPoint &windowPos);
    void newTabRequested();
    void openFileRequested();
    void zoomInRequested();
    void zoomOutRequested();
    void undoRequested();
    void redoRequested();
    void saveRequested();
    void printRequested();
    void viewModeChanged(bool gridView);

private:
    void     buildLayout();
    void     addFileButtons(QHBoxLayout *layout);
    void     addHistoryButtons(QHBoxLayout *layout);
    void     addZoomButtons(QHBoxLayout *layout);
    void     addViewButtons(QHBoxLayout *layout);
    QWidget *makeSeparator();

    DocTabBar *m_tabs { nullptr };

    QLabel     *m_zoomLabel     { nullptr };
    IconButton *m_zoomInBtn     { nullptr };
    IconButton *m_zoomOutBtn    { nullptr };
    IconButton *m_saveBtn       { nullptr };
    QTimer     *m_saveFlash     { nullptr };
    IconButton *m_printBtn      { nullptr };
    IconButton *m_undoBtn       { nullptr };
    IconButton *m_redoBtn       { nullptr };
    IconButton *m_viewSingleBtn { nullptr };
    IconButton *m_viewGridBtn   { nullptr };
};
