#include "OwnFonts.hpp"

#include "FileAccess.hpp"
#include "Words.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRawFont>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace {

const QStringList kKinds { QStringLiteral("*.ttf"), QStringLiteral("*.otf") };

QHash<QString, int> g_ids;  // by file

QDir folder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/fonts"));
}

bool use(const QString &file)
{
    const int id = QFontDatabase::addApplicationFont(file);
    if (id < 0) return false;
    g_ids.insert(file, id);
    return true;
}

QString nameOf(const QString &file)
{
    const QRawFont font(file, 12);
    if (!font.isValid()) return QFileInfo(file).completeBaseName();
    const QString style = font.styleName();
    return style.isEmpty() || style == QLatin1String("Regular") ? font.familyName()
                                                                 : font.familyName() + u' ' + style;
}

QPushButton *button(const QString &text, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(QStringLiteral("SettingsActionBtn"));
    button->setFixedHeight(28);
    return button;
}

void list(QVBoxLayout *rows, QWidget *card)
{
    while (QLayoutItem *item = rows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const QFileInfo &info : folder().entryInfoList(kKinds, QDir::Files, QDir::Name)) {
        const QString file = info.filePath();
        auto *row = new QWidget(card);
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(12);
        auto *name = new QLabel(nameOf(file), row);
        name->setObjectName(QStringLiteral("SettingsRowLabel"));
        name->setWordWrap(true);
        line->addWidget(name, 1);
        QPushButton *remove = button(QCoreApplication::translate("DownloadControl", "Remove"), row);
        line->addWidget(remove);
        // Queued: the row with the button goes away.
        QObject::connect(remove, &QPushButton::clicked, card, [rows, card, file]() {
            if (const auto id = g_ids.constFind(file); id != g_ids.cend()) QFontDatabase::removeApplicationFont(*id);
            g_ids.remove(file);
            QFile::remove(file);
            list(rows, card);
        }, Qt::QueuedConnection);
        rows->addWidget(row);
    }
}

void add(QWidget *card)
{
    // Without a filter: Android and Qt name the kinds of fonts differently, none could be chosen.
    const QString picked = FileAccess::openFile(card->window(), Words::get(Words::FontAdd), {}, {});
    if (picked.isEmpty()) return;
    const QFileInfo info(picked);
    // The name may lack its ending, what is in the file decides.
    const bool otf = QRawFont(picked, 12).fontTable("glyf").isEmpty();
    const QString file = folder().filePath(info.completeBaseName() + (otf ? QStringLiteral(".otf") : QStringLiteral(".ttf")));
    if (QFile::exists(file)) return;
    folder().mkpath(QStringLiteral("."));
    if (QRawFont(picked, 12).isValid() && QFile::copy(picked, file) && use(file)) return;
    QFile::remove(file);
    QMessageBox::warning(card->window(), {}, Words::get(Words::FontBad).arg(info.fileName()));
}

}

namespace OwnFonts {

void load()
{
    for (const QFileInfo &file : folder().entryInfoList(kKinds, QDir::Files, QDir::Name)) use(file.filePath());
}

QStringList families()
{
    QStringList all;
    for (const int id : std::as_const(g_ids)) all << QFontDatabase::applicationFontFamilies(id);
    all.removeDuplicates();
    all.sort(Qt::CaseInsensitive);
    return all;
}

void fill(QVBoxLayout *layout)
{
    QWidget *card = layout->parentWidget();
    auto *how = new QLabel(Words::get(Words::FontsHow), card);
    how->setObjectName(QStringLiteral("SettingsRowDesc"));
    how->setWordWrap(true);
    layout->addWidget(how);
    auto *rows = new QVBoxLayout;
    rows->setSpacing(8);
    layout->addLayout(rows);
    list(rows, card);
    QPushButton *more = button(Words::get(Words::FontAdd), card);
    layout->addWidget(more, 0, Qt::AlignLeft);
    QObject::connect(more, &QPushButton::clicked, card, [rows, card]() {
        add(card);
        list(rows, card);
    });
}

}
