#include "Documents.hpp"

#include <QFileInfo>
#include <QUrl>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace {

#ifdef Q_OS_ANDROID
constexpr auto kDocuments = "com/openpdfstudio/android/Documents";

QString text(const char *what, const QString &address)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticObjectMethod(
        kDocuments, what, "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
        context.object(), QJniObject::fromString(address).object<jstring>()).toString();
}

bool ask(const char *what, const QString &address)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticMethod<jboolean>(
        kDocuments, what, "(Landroid/content/Context;Ljava/lang/String;)Z",
        context.object(), QJniObject::fromString(address).object<jstring>());
}

bool copy(const char *what, const QString &from, const QString &to)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticMethod<jboolean>(
        kDocuments, what, "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
        context.object(), QJniObject::fromString(from).object<jstring>(),
        QJniObject::fromString(to).object<jstring>());
}
#else
// The computer has no such documents, only the tests run there.
QString text(const char *, const QString &) { return {}; }
bool ask(const char *, const QString &) { return false; }
bool copy(const char *, const QString &, const QString &) { return false; }
#endif

}

namespace Documents {

bool isContent(const QString &address)
{
    return address.startsWith(QLatin1String("content:"));
}

QString exact(const QString &address)
{
    return isContent(address) ? QUrl(address).toString(QUrl::FullyEncoded) : address;
}

QString name(const QString &address)
{
    if (!isContent(address)) return QFileInfo(address).fileName();
    const QString name = text("name", exact(address));
    // The ending decides what a file is taken for, apps that share one may leave it out.
    if (name.isEmpty() || !QFileInfo(name).suffix().isEmpty()) return name;
    const QString ending = text("ending", exact(address));
    return ending.isEmpty() ? name : name + u'.' + ending;
}

void keep(const QString &address)
{
    ask("keep", address);
}

bool read(const QString &address, const QString &path)
{
    return copy("read", address, path);
}

bool write(const QString &path, const QString &address)
{
    const bool fresh = ask("isEmpty", address);
    if (copy("write", path, address)) return true;
    if (fresh) ask("remove", address);
    return false;
}

bool isWritable(const QString &address)
{
    return ask("writable", address);
}

void removeEmpty(const QString &address)
{
    if (ask("isEmpty", address)) ask("remove", address);
}

void say([[maybe_unused]] const QString &text)
{
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(kDocuments, "say", "(Landroid/app/Activity;Ljava/lang/String;)V",
                                       activity.object(), QJniObject::fromString(text).object<jstring>());
#endif
}

}
