#include "FileAccess.hpp"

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
constexpr auto kHandover  = "com/openpdfstudio/android/Handover";
constexpr auto kDocuments = "com/openpdfstudio/android/Documents";

jboolean fitForPrint(JNIEnv *, jclass, jstring from, jstring password, jstring to, jdouble width,
                     jdouble height, jdouble left, jdouble top, jdouble right, jdouble bottom)
{
    return PrintFit::write(QJniObject(from).toString(), QJniObject(password).toString(),
                           QJniObject(to).toString(), { width, height }, { left, top, right, bottom });
}
#endif

std::function<bool(const QString &)> g_inUse;

bool isContent(const QString &path)
{
    return path.startsWith(QLatin1String("content:"));
}

QString workingPath(const QString &uri)
{
    const QByteArray id = QCryptographicHash::hash(uri.toUtf8(), QCryptographicHash::Sha1)
                              .toHex().left(12);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                      + QStringLiteral("/documents/") + QString::fromLatin1(id);
    if (!QDir().mkpath(dir)) return {};
    QString name = QFileInfo(uri).fileName();
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    if (name.isEmpty()) name = QStringLiteral("Dokument.pdf");
    return QDir(dir).filePath(name);
}

bool copyStream(const QString &from, const QString &to)
{
    QFile in(from);
    QFile out(to);
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning() << "FileAccess: cannot copy" << in.errorString() << out.errorString();
        return false;
    }
    // Some places keep the end of a longer document, though told to empty it. That breaks a PDF.
    out.resize(0);
    // Not until atEnd(): Android may still name the size the document used to have.
    for (QByteArray part = in.read(1 << 18); !part.isEmpty(); part = in.read(1 << 18))
        if (out.write(part) != part.size()) return false;
    return in.error() == QFileDevice::NoError && out.flush();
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
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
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
                                             + QFileInfo(uri).fileName());
    return path;
}

QString saveFile(QWidget *parent, const QString &title, const QString &suggested,
                 const QString &filter)
{
#ifdef Q_OS_ANDROID
    const QString uri = QFileDialog::getSaveFileName(parent, title,
                                                     QFileInfo(suggested).fileName(), filter);
    if (!isContent(uri)) return uri;
    const QString path = workingPath(uri);
    return !path.isEmpty() && remember(path, uri) ? path : QString();
#else
    return QFileDialog::getSaveFileName(parent, title, suggested, filter);
#endif
}

QString bringIn(const QString &uri)
{
    if (!isContent(uri)) return uri;
    const QString path = workingPath(uri);
    if (path.isEmpty()) return {};
    if (g_inUse && g_inUse(path)) return path;
#ifdef Q_OS_ANDROID
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kDocuments, "keep", "(Landroid/content/Context;Ljava/lang/String;)V",
                                       context.object(), QJniObject::fromString(uri).object<jstring>());
#endif
    const QString part = path + QStringLiteral(".part");
    if (!copyStream(uri, part)) {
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
    if (uri.isEmpty() || QFile::exists(unsentMark(path))) return path;
    const QString again = bringIn(uri);
    return again.isEmpty() ? path : again;
}

void say([[maybe_unused]] const QString &text)
{
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kDocuments, "say", "(Landroid/app/Activity;Ljava/lang/String;)V",
                                       activity.object(), QJniObject::fromString(text).object<jstring>());
#endif
}

bool writableOrTell(const QString &path)
{
#ifdef Q_OS_ANDROID
    const QString uri = sourceOf(path);
    if (uri.isEmpty()) return true;
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (QJniObject::callStaticMethod<jboolean>(
            kDocuments, "writable", "(Landroid/content/Context;Ljava/lang/String;)Z",
            context.object(), QJniObject::fromString(uri).object<jstring>()))
        return true;
    say(Words::get(Words::ReadOnly));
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
    if (copyStream(path, uri)) {
        mark.remove();
        return true;
    }
    if (!mark.open(QIODevice::WriteOnly)) qWarning() << "FileAccess: cannot mark" << path;
    return false;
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
        const QString uri = QFileDialog::getSaveFileName(
            parent, {}, file.fileName(), QStringLiteral("*.%1 (*.%1)").arg(file.suffix()));
        return !uri.isEmpty() && copyStream(file.filePath(), uri);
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
