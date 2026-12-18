#include "LastExit.hpp"

#include "FileAccess.hpp"
#include "Words.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QSysInfo>
#include <QVBoxLayout>
#ifdef Q_OS_ANDROID
#  include <QJniEnvironment>
#  include <QJniObject>
#endif

namespace {

constexpr int kRows   = 16;  // what is shown, all of it is copied
constexpr int kColumn = 38;

#ifdef Q_OS_ANDROID
constexpr int kFrames = 16;

/// One message in the wire format of protocol buffers, which Android writes a native crash in.
class Message
{
public:
    explicit Message(const QByteArray &data) : m_data(data) {}

    bool next()
    {
        quint64 tag = 0;
        if (m_at >= m_data.size() || !number(&tag)) return false;
        field = int(tag >> 3);
        value = 0;
        bytes.clear();
        switch (tag & 7) {
        case 0: return number(&value);
        case 1: return skip(8);
        case 5: return skip(4);
        case 2: {
            quint64 size = 0;
            if (!number(&size) || size > quint64(m_data.size() - m_at)) return false;
            bytes = m_data.mid(m_at, qsizetype(size));
            return skip(qsizetype(size));
        }
        default: return false;
        }
    }

    int        field { 0 };
    quint64    value { 0 };
    QByteArray bytes;

private:
    bool number(quint64 *out)
    {
        *out = 0;
        for (int shift = 0; shift < 64 && m_at < m_data.size(); shift += 7) {
            const uchar byte = uchar(m_data.at(m_at++));
            *out |= quint64(byte & 0x7f) << shift;
            if (byte < 0x80) return true;
        }
        return false;
    }
    bool skip(qsizetype size) { m_at += size; return m_at <= m_data.size(); }

    QByteArray m_data;
    qsizetype  m_at { 0 };
};

QString frame(const QByteArray &data)
{
    quint64 pc = 0, offset = 0;
    QString file, name;
    for (Message m(data); m.next();) {
        if (m.field == 1) pc = m.value;
        else if (m.field == 4) name = QString::fromUtf8(m.bytes);
        else if (m.field == 5) offset = m.value;
        else if (m.field == 6) file = QString::fromUtf8(m.bytes).section(u'/', -1);
    }
    const QString place = file + QStringLiteral(" +") + QString::number(pc, 16);
    return name.isEmpty() ? place : place + u' ' + name.left(80) + u'+' + QString::number(offset);
}

/// The signal, what was said last and the stack of the thread that fell.
QString nativeCrash(const QByteArray &data)
{
    QString signal, words;
    quint64 fallen = 0;
    QHash<quint64, QByteArray> threads;
    for (Message m(data); m.next();) {
        if (m.field == 6) fallen = m.value;
        else if (m.field == 14) words = QString::fromUtf8(m.bytes).left(300);
        else if (m.field == 10) {
            for (Message s(m.bytes); s.next();) {
                if (s.field == 2 || s.field == 4) signal += QString::fromUtf8(s.bytes) + u' ';
                else if (s.field == 9) signal += QStringLiteral("0x") + QString::number(s.value, 16);
            }
        } else if (m.field == 16) {
            quint64 id = 0;
            QByteArray thread;
            for (Message t(m.bytes); t.next();) {
                if (t.field == 1) id = t.value;
                else if (t.field == 2) thread = t.bytes;
            }
            threads.insert(id, thread);
        }
    }
    QStringList out { signal };
    if (!words.isEmpty()) out << words;
    for (Message t(threads.value(fallen)); t.next();) {
        if (t.field == 2) out << QStringLiteral("Thread ") + QString::fromUtf8(t.bytes);
        else if (t.field == 4 && out.size() < kFrames + 3) out << frame(t.bytes);
    }
    return out.join(u'\n');
}
#endif

}

namespace LastExit {

QString report()
{
#ifdef Q_OS_ANDROID
    constexpr auto kClass = "com/openpdfstudio/android/LastExit";
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QString found = QJniObject::callStaticObjectMethod(
        kClass, "reason", "(Landroid/content/Context;)Ljava/lang/String;", context.object()).toString();
    if (found.isEmpty()) return {};

    QByteArray trace;
    const QJniObject bytes = QJniObject::callStaticObjectMethod(
        kClass, "trace", "(Landroid/content/Context;)[B", context.object());
    if (bytes.isValid()) {
        QJniEnvironment env;
        const auto array = bytes.object<jbyteArray>();
        trace.resize(env->GetArrayLength(array));
        env->GetByteArrayRegion(array, 0, jsize(trace.size()), reinterpret_cast<jbyte *>(trace.data()));
    }

    const int reason = found.section(u'|', 0, 0).toInt();
    const QHash<int, QString> names { { 2, "SIGNALED" }, { 3, "LOW_MEMORY" }, { 4, "JAVA" }, { 5, "NATIVE" },
                                      { 6, "NOT_RESPONDING" }, { 9, "RESOURCES" }, { 12, "DEPENDENCY" } };
    QStringList out;
    out << QDateTime::fromMSecsSinceEpoch(found.section(u'|', 1, 1).toLongLong()).toString(QStringLiteral("dd.MM.yyyy HH:mm:ss"))
               + u' ' + names.value(reason, QString::number(reason))
               + u' ' + QString::number(found.section(u'|', 2, 2).toLongLong() / 1024) + QStringLiteral(" MB");
    out << QCoreApplication::applicationVersion() + QStringLiteral(", ") + QSysInfo::prettyProductName()
               + QStringLiteral(", ") + QSysInfo::currentCpuArchitecture();
    if (const QString words = found.section(u'|', 3); !words.isEmpty() && words != QLatin1String("null")) out << words.left(300);
    if (reason == 5) {
        out << nativeCrash(trace);
    } else if (!trace.isEmpty()) {
        QString text = QString::fromUtf8(trace);
        if (const qsizetype main = text.indexOf(QLatin1String("\"main\" prio")); main > 0) text = text.mid(main);
        out << text.split(u'\n').mid(0, 30).join(u'\n');
    }
    return out.join(u'\n');
#else
    return {};
#endif
}

void addRow(QVBoxLayout *card)
{
    const QString text = report();
    if (text.isEmpty()) return;
    auto *button = new QPushButton(Words::get(Words::LastCrash), card->parentWidget());
    button->setObjectName(QStringLiteral("SettingsActionBtn"));
    button->setFixedHeight(36);
    card->addSpacing(10);
    card->addWidget(button, 0, Qt::AlignLeft);
    QObject::connect(button, &QPushButton::clicked, button, [button, text]() {
        QMessageBox box(button->window());
        box.setText(Words::get(Words::LastCrash));
        QStringList rows = text.split(u'\n', Qt::SkipEmptyParts).mid(0, kRows);
        for (QString &row : rows) {
            row = row.trimmed();
            if (row.size() > kColumn) row = row.left(kColumn) + u'…';
        }
        box.setInformativeText(rows.join(u'\n'));
        auto *copy = box.addButton(QCoreApplication::translate("DocumentView", "Copy"), QMessageBox::AcceptRole);
        box.addButton(QCoreApplication::translate("InfoCenter", "Close"), QMessageBox::RejectRole);
        box.setDefaultButton(copy);
        box.exec();
        if (box.clickedButton() == copy) QGuiApplication::clipboard()->setText(text);
    });
}

}
