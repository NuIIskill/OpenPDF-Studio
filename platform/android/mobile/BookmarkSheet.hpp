#pragma once

#include <QElapsedTimer>
#include <QObject>

QT_BEGIN_NAMESPACE
class QSplitter;
QT_END_NAMESPACE

class BookmarkPanel;

/// The bookmarks over the whole screen of a phone: a tap goes to the page and closes
/// them, holding picks one to rename, move or delete.
class BookmarkSheet : public QObject
{
    Q_OBJECT
public:
    BookmarkSheet(BookmarkPanel *panel, QSplitter *splitter, QWidget *central);

    void setOn(bool on);
    /// Leaves room for the keyboard.
    void setCovered(int bottom);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    BookmarkPanel *m_panel;
    QSplitter     *m_splitter;
    QWidget       *m_central;
    int            m_index;
    int            m_indent;
    int            m_covered { 0 };
    bool           m_on      { false };
    QElapsedTimer  m_pressed;
};
