#pragma once

#include <QString>

#include <functional>

QT_BEGIN_NAMESPACE
class QWidget;
QT_END_NAMESPACE

/// File dialogs whose result is always a plain path, also for Android documents.
namespace FileAccess {

QString openFile(QWidget *parent, const QString &title, const QString &dir, const QString &filter);
QString saveFile(QWidget *parent, const QString &title, const QString &suggested,
                 const QString &filter);

/// Says which working files are open. Those stay as they are when their document is opened again.
void setInUse(std::function<bool(const QString &)> inUse);
/// Copies a content:// document into a working file and gives its path.
QString bringIn(const QString &uri);
/// The same, with a message when it cannot be read.
QString bringInOrTell(QWidget *parent, const QString &uri);
/// The working file with what its document holds now, unless the last save never reached it.
QString refreshed(const QString &path);
/// Whether a save can go back to the document, with a word when it was only given to read.
bool    writableOrTell(const QString &path);
/// Writes a saved working file back to the document it came from.
bool    publish(const QString &path);
/// Takes away the empty file Android made at a chosen place that was never written to.
void    dropEmpty(const QString &path);
/// Whether the last save never reached the document.
bool    isUnsent(const QString &path);

/// A folder of its own for files on their way out, emptied first.
QString emptyOutbox();
/// Asks where the file in the outbox goes; several are offered to other apps.
bool    handOverOutbox(QWidget *parent);
bool    print(const QString &pdf, const QString &name, int pages);

}
