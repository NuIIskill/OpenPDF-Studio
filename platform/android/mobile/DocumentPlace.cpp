#include "DocumentPlace.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

namespace {

/// The folder of a file in the storage the user sees, without the way there.
QString folderIn(QString file)
{
    for (const auto root : { QLatin1String("/storage/emulated/0/"), QLatin1String("/sdcard/") })
        if (file.startsWith(root)) file.remove(0, root.size());
    const qsizetype end = file.lastIndexOf(u'/');
    return end > 0 ? file.left(end) : QString();
}

QString placeOf(const QString &uri)
{
    // The names come encoded in one piece, as in ".../document/primary%3ADocuments%2FBill.pdf".
    const QString id = QUrl::fromPercentEncoding(uri.section(u'/', -1).toUtf8());
    if (uri.startsWith(QLatin1String("content://com.android.externalstorage.documents/")))
        return folderIn(id.section(u':', 1));
    if (uri.startsWith(QLatin1String("content://com.android.providers.downloads.documents/")))
        return id.startsWith(QLatin1String("raw:")) ? folderIn(id.mid(4)) : QStringLiteral("Download");
    return {};
}

}

QString DocumentPlace::of(const QString &path)
{
    // FileAccess notes the address of a document beside its working file.
    QFile source(QFileInfo(path).dir().filePath(QStringLiteral("source.uri")));
    if (source.open(QIODevice::ReadOnly)) return placeOf(QString::fromUtf8(source.readAll()));
    const QString own = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return path.startsWith(own) ? QString() : folderIn(path);
}
