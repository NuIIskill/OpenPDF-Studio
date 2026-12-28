#pragma once

#include <QHash>
#include <QObject>

QT_BEGIN_NAMESPACE
class QBoxLayout;
class QHBoxLayout;
class QPushButton;
class QSpacerItem;
class QSplitter;
QT_END_NAMESPACE

class BarScroller;
class BookmarkSheet;
class DocumentView;
class IconButton;
class MainWindow;
class Shelf;
class StartPage;
class ToolSheets;

/// Arranges the desktop's bars and panels for the screen: as on the desktop
/// where there is room for it, stacked above and below the page on a phone.
class AdaptiveLayout : public QObject
{
    Q_OBJECT
public:
    explicit AdaptiveLayout(MainWindow *window);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void update();
    void arrange(bool compact);
    void arrangeTabs(bool compact);
    void arrangePages(bool up);
    void arrangeTools(bool compact);
    void arrangeModes(bool compact);
    void sizeButtons();
    void sizeModes();
    void sizeStatusBar();
    void sizeStart(StartPage *start);
    void sizePanel(QWidget *panel);
    void styleBars();
    void followKeyboard();
    void takeView(DocumentView *view);
    void fitPage(DocumentView *view);
    void setUpView(DocumentView *view);
    void slid(DocumentView *view, int by);
    QList<IconButton *> barButtons() const;

    MainWindow  *m_window  { nullptr };
    QBoxLayout  *m_root    { nullptr };
    QBoxLayout  *m_row     { nullptr };
    QSplitter   *m_splitter { nullptr };
    QWidget     *m_tabsRow { nullptr };
    QWidget     *m_tabs    { nullptr };
    QWidget     *m_logo    { nullptr };
    IconButton  *m_gear    { nullptr };
    IconButton  *m_search  { nullptr };  // the desktop has only a key for it
    IconButton  *m_present { nullptr };  // and for this
    IconButton  *m_info    { nullptr };
    QList<QPushButton *> m_badges;  // signed, encrypted
    Shelf       *m_shelf   { nullptr };
    BookmarkSheet *m_bookmarks { nullptr };
    ToolSheets  *m_sheets  { nullptr };
    QList<QPair<QWidget *, int>> m_pageParts;  // and their places in the desktop's bar
    BarScroller *m_tools   { nullptr };
    BarScroller *m_modes   { nullptr };
    QList<QWidget *> m_panels;
    QHash<QObject *, int> m_fitted;  // zoom each page was given, until the user changes it
    QList<QPair<QSpacerItem *, int>> m_gaps;
    int  m_tabsIndex { -1 };
    int  m_width     { 0 };
    int  m_way       { 0 };
    bool m_modesOff  { false };
    bool m_compact   { false };
    bool m_low       { false };  // a phone on its side
    bool m_arranged  { false };
    bool m_styling   { false };
};
