#pragma once

#include "ui/notes/Note.hpp"

#include <QPointer>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPushButton;
class QTextEdit;
class QToolButton;
QT_END_NAMESPACE

class DocumentView;
class NoteColorRow;
class NotesPanel;

/// The notes tool on a phone: says below the page what a finger does, and takes
/// the text of the note that is open there, so the page stays in sight.
class NoteSheet : public QWidget
{
    Q_OBJECT
public:
    NoteSheet(NotesPanel *list, QWidget *parent);

    void setView(DocumentView *view);
    void refreshTheme();
    bool leave();

Q_SIGNALS:
    void listRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void build();
    void take(const QList<NoteData> &notes);
    void open(const QString &id);
    void close();
    bool types() const;
    void fill(const NoteData &note);
    void takeOver();
    void finish(bool keep);
    void fit();
    void showMarker();
    const NoteData *find(const QString &id) const;

    NotesPanel             *m_list;
    QPointer<DocumentView>  m_view;
    QList<NoteData>         m_notes;
    NoteData                m_note;  // as it stands in the document
    QString                 m_id;

    QWidget      *m_strip  { nullptr };
    QLabel       *m_how    { nullptr };
    QToolButton  *m_all    { nullptr };
    QWidget      *m_card   { nullptr };
    QLineEdit    *m_title  { nullptr };
    QTextEdit    *m_text   { nullptr };
    NoteColorRow *m_colors { nullptr };
    QWidget      *m_foot   { nullptr };
    QLabel       *m_where  { nullptr };
    QToolButton  *m_unlink { nullptr };
    QToolButton  *m_pin    { nullptr };
    QToolButton  *m_remove { nullptr };
    QPushButton  *m_done   { nullptr };
};
