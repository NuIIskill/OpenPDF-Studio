#include "FileAccess.hpp"

#include "Documents.hpp"
#include "PrintFit.hpp"
#include "Words.hpp"
#include "app/PdfPwStore.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#ifdef Q_OS_ANDROID
#include <QJniArray>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMimeDatabase>
#endif

// Android hands out documents as content:// addresses, the program works on
// files it can stage, rename and reopen. So every document gets a working file
// of its own, and beside it the address that file is written back to.

namespace {

constexpr auto kSource = "source.uri";
#ifdef Q_OS_ANDROID
constexpr auto kHandover = "com/openpdfstudio/android/Handover";

jboolean fitForPrint(JNIEnv *, jclass, jstring from, jstring password, jstring to, jdouble width,
                     jdouble height, jdouble left, jdouble top, jdouble right, jdouble bottom)
{
    return PrintFit::write(QJniObject(from).toString(), QJniObject(password).toString(),
                           QJniObject(to).toString(), { width, height }, { left, top, right, bottom });
}
#endif

std::function<bool(const QString &)> g_inUse;

QString workingPath(const QString &uri)
{
    const QByteArray id = QCryptographicHash::hash(QUrl(uri).toString().toUtf8(), QCryptographicHash::Sha1)
                              .toHex().left(12);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                      + QStringLiteral("/documents/") + QString::fromLatin1(id);
    if (!QDir().mkpath(dir)) return {};
    QString name = Documents::name(uri);
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    if (name.isEmpty()) name = QStringLiteral("Dokument.pdf");
    return QDir(dir).filePath(name);
}

bool remember(const QString &path, const QString &uri)
{
    QFile file(QFileInfo(path).dir().filePath(QLatin1String(kSource)));
    return file.open(QIODevice::WriteOnly) && file.write(uri.toUtf8()) > 0;
}

QString unsentMark(const QString &path)
{
    return QFileInfo(path).dir().filePath(QStringLiteral("unsent"));
}

QString sourceOf(const QString &path)
{
    QFile file(QFileInfo(path).dir().filePath(QLatin1String(kSource)));
    return file.open(QIODevice::ReadOnly) ? Documents::exact(QString::fromUtf8(file.readAll())) : QString();
}

}

namespace FileAccess {

void setInUse(std::function<bool(const QString &)> inUse)
{
    g_inUse = std::move(inUse);
}

QString openFile(QWidget *parent, const QString &title, const QString &dir, const QString &filter)
{
    return bringInOrTell(parent, QFileDialog::getOpenFileName(parent, title, dir, filter));
}

QString bringInOrTell(QWidget *parent, const QString &uri)
{
    const QString path = bringIn(uri);
    if (path.isEmpty() && !uri.isEmpty())
        QMessageBox::warning(parent, {}, QCoreApplication::translate("PdfOrganizerDialog", "Could not open: ")
                                             + Documents::name(uri));
    return path;
}

QString saveFile(QWidget *parent, const QString &title, const QString &suggested,
                 const QString &filter)
{
#ifdef Q_OS_ANDROID
    const QString uri = Documents::exact(QFileDialog::getSaveFileName(
        parent, title, QFileInfo(suggested).fileName(), filter));
    if (!Documents::isContent(uri)) return uri;
    const QString path = workingPath(uri);
    return !path.isEmpty() && remember(path, uri) ? path : QString();
#else
    return QFileDialog::getSaveFileName(parent, title, suggested, filter);
#endif
}

QString bringIn(const QString &address)
{
    if (!Documents::isContent(address)) return address;
    const QString uri = Documents::exact(address);
    const QString path = workingPath(uri);
    if (path.isEmpty()) return {};
    if (g_inUse && g_inUse(path)) return path;
    Documents::keep(uri);
    const QString part = path + QStringLiteral(".part");
    if (!Documents::read(uri, part)) {
        QFile::remove(part);
        return {};
    }
    QFile::remove(path);
    QFile::remove(unsentMark(path));
    return QFile::rename(part, path) && remember(path, uri) ? path : QString();
}

QString refreshed(const QString &path)
{
    const QString uri = sourceOf(path);
    if (uri.isEmpty() || isUnsent(path)) return path;
    const QString again = bringIn(uri);
    return again.isEmpty() ? path : again;
}

bool writableOrTell(const QString &path)
{
#ifdef Q_OS_ANDROID
    const QString uri = sourceOf(path);
    if (uri.isEmpty() || Documents::isWritable(uri)) return true;
    Documents::say(Words::get(Words::ReadOnly));
    return false;
#else
    return QFileInfo(path).isWritable() || !QFile::exists(path);
#endif
}

bool publish(const QString &path)
{
    const QString uri = sourceOf(path);
    if (uri.isEmpty()) return true;
    QFile mark(unsentMark(path));
    if (Documents::write(path, uri)) {
        mark.remove();
        return true;
    }
    if (!mark.open(QIODevice::WriteOnly)) qWarning() << "FileAccess: cannot mark" << path;
    return false;
}

void dropEmpty(const QString &path)
{
    const QString uri = sourceOf(path);
    if (!uri.isEmpty()) Documents::removeEmpty(uri);
}

bool isUnsent(const QString &path)
{
    return QFile::exists(unsentMark(path));
}

QString emptyOutbox()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                      + QStringLiteral("/outbox");
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    return dir;
}

bool handOverOutbox(QWidget *parent)
{
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                   + QStringLiteral("/outbox"));
    const QFileInfoList files = dir.entryInfoList(QDir::Files, QDir::Name);
    if (files.isEmpty()) return false;
#ifdef Q_OS_ANDROID
    if (files.size() == 1) {
        const QFileInfo &file = files.first();
        const QString uri = Documents::exact(QFileDialog::getSaveFileName(
            parent, {}, file.fileName(), QStringLiteral("*.%1 (*.%1)").arg(file.suffix())));
        if (uri.isEmpty()) return false;
        if (Documents::write(file.filePath(), uri)) return true;
        QMessageBox::warning(
            parent, QCoreApplication::translate("MainWindow", "Save failed"),
            QCoreApplication::translate("MainWindow",
                "Could not write \"%1\".\n\nThe file may be write-protected or "
                "open in another program. The document is unchanged. Try saving "
                "it under a different name.").arg(file.fileName()));
        return false;
    }
    const QString type = QMimeDatabase().mimeTypeForFile(files.first()).name();
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniArray<QString> paths(files.size());
    for (qsizetype i = 0; i < files.size(); ++i) paths[i] = files.at(i).filePath();
    QJniObject::callStaticMethod<void>(
        kHandover, "share", "(Landroid/app/Activity;[Ljava/lang/String;Ljava/lang/String;)V",
        activity.object(), paths.object(), QJniObject::fromString(type).object<jstring>());
#else
    Q_UNUSED(parent)
#endif
    return true;
}

bool print(const QString &pdf, const QString &name, int pages)
{
    // Android takes a moment to show its dialog, a second tap would open a second one.
    static QElapsedTimer last;
    if (last.isValid() && last.elapsed() < 2000) return true;
    last.start();
    const QString copy = emptyOutbox() + QStringLiteral("/print.pdf");
    if (!QFile::copy(pdf, copy)) return false;
#ifdef Q_OS_ANDROID
    static const bool ready = QJniEnvironment().registerNativeMethods(kHandover, {
        { "fit", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;DDDDDD)Z",
          reinterpret_cast<void *>(fitForPrint) } });
    const QString password = PdfPwStore::get(pdf);
    const QSizeF page = PrintFit::firstPage(copy, password);
    if (!ready || page.isEmpty()) return false;
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(
        kHandover, "print",
        "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IDDLjava/lang/String;)V",
        activity.object(), QJniObject::fromString(copy).object<jstring>(),
        QJniObject::fromString(password).object<jstring>(),
        // Android throws at a print job without a name.
        QJniObject::fromString(name.isEmpty() ? QStringLiteral("PDF") : name).object<jstring>(),
        jint(pages), page.width(), page.height(),
        QJniObject::fromString(Words::get(Words::NoPrintService)).object<jstring>());
#else
    Q_UNUSED(name)
    Q_UNUSED(pages)
#endif
    return true;
}

}
