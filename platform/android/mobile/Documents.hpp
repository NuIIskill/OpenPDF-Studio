#pragma once

#include <QString>

/// Documents of other apps, reached through Android itself (Documents.java). Qt rewrites
/// their addresses, and one with a space or an umlaut then counts as another document.
namespace Documents {

bool    isContent(const QString &address);
/// The address as Android writes it, also from one the file dialog gave decoded.
QString exact(const QString &address);
QString name(const QString &address);

/// Keeps the access past a restart where it was offered.
void keep(const QString &address);
bool read(const QString &address, const QString &path);
/// Leaves no empty file behind at a chosen place when nothing can be written there.
bool write(const QString &path, const QString &address);
bool isWritable(const QString &address);
void removeEmpty(const QString &address);

/// A short word at the bottom of the screen, as Android apps give it.
void say(const QString &text);

}
