#pragma once

#include <QString>

/// Where the user finds a document, in place of the app's working file.
namespace DocumentPlace {

/// The folder, as in "Documents/Bills". Empty when Android does not tell.
QString of(const QString &path);

}
