#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

class DocumentView;
class PageHandle;

/// Says how far text recognition is while a scanned page is waited for, as a phone has
/// no waiting cursor, and when it is done. Goes away with the wait.
class ReadingNote : public QObject
{
    Q_OBJECT
public:
    ReadingNote(DocumentView *view, PageHandle *says, int page);
    ~ReadingNote() override;

Q_SIGNALS:
    void read();

private:
    void say();
    void leave();

    DocumentView        *m_view;
    QPointer<PageHandle> m_says;
    QTimer              *m_again;
    QString              m_tool;
    int                  m_percent { 0 };
    bool                 m_said    { false };
};
