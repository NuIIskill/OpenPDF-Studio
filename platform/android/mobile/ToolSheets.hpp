#pragma once

#include <QMap>
#include <QObject>

QT_BEGIN_NAMESPACE
class QBoxLayout;
class QStackedWidget;
class QWidget;
QT_END_NAMESPACE

class DocumentView;
class FieldStrip;
class ListSheet;
class MainWindow;
class NoteSheet;
class RedactStrip;
class SignaturePlacement;

/// Follows the tool in hand on a phone: a strip below the page in place of the
/// desktop's panel, which becomes a list over the whole screen.
class ToolSheets : public QObject
{
    Q_OBJECT
public:
    ToolSheets(MainWindow *window, QBoxLayout *row, QStackedWidget *views);

    bool holds(const QWidget *panel) const { return m_panels.contains(panel); }
    void setOn(bool on, bool low);
    void setCovered(int bottom);
    void refreshTheme();
    void take(DocumentView *view);
    bool leave();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void follow();
    DocumentView *view() const;
    SignaturePlacement *placement() const;
    bool takeTyped(const QWidget *touched);
    void escape();
    bool takeNotes(DocumentView *view);
    void edit(DocumentView *view, const QString &id);
    void noteMarked(DocumentView *view);

    MainWindow       *m_window;
    QStackedWidget   *m_views;
    NoteSheet        *m_notes;
    RedactStrip      *m_redact;
    FieldStrip       *m_fields;
    QWidget          *m_hint;
    QWidget          *m_sign;    // a signature waits for its place
    QMap<QString, ListSheet *> m_lists;  // by tool
    QList<const QWidget *> m_panels;
    QList<const QObject *> m_crosses;
    bool m_on  { false };
    bool m_low { false };
};
