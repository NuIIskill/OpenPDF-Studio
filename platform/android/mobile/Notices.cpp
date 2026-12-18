#include "Notices.hpp"

#include "BuildCommit.hpp"
#include "FingerScroll.hpp"
#include "Words.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace {

QString read(const QString &name)
{
    QFile file(QStringLiteral(":/licenses/") + name);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// Paragraphs flow, the line breaks of the files are made for 80 columns.
QString flow(const QString &text)
{
    QString out;
    for (const QString &paragraph : text.split(QRegularExpression(QStringLiteral("\\n\\s*\\n")))) {
        QStringList lines = paragraph.split(u'\n');
        for (QString &line : lines) line = line.trimmed();
        out += QStringLiteral("<p>") + lines.join(u' ').toHtmlEscaped() + QStringLiteral("</p>");
    }
    return out;
}

QString html()
{
    const QString commit = QLatin1String(BUILD_COMMIT);
    QString intro = read(QStringLiteral("ANDROID.txt"))
                        .arg(QCoreApplication::applicationVersion(), commit.isEmpty() ? QStringLiteral("android") : commit)
                        .toHtmlEscaped();
    intro.replace(QRegularExpression(QStringLiteral("(https://\\S+)")), QStringLiteral("<a href=\"\\1\">\\1</a>"));
    QString out = QStringLiteral("<p style=\"white-space: pre-wrap\">") + intro + QStringLiteral("</p>");
    for (const char *name : { "GPL-3.0.txt", "LGPL-3.0.txt", "PDFIUM.txt", "TESSERACT.txt",
                              "LICENSE-Liberation.txt", "LICENSE-Noto.txt" }) {
        out += QStringLiteral("<h3>%1</h3>").arg(QLatin1String(name)) + flow(read(QLatin1String(name)));
    }
    return out;
}

void show(QWidget *window)
{
    QDialog dialog(window);
    dialog.setWindowTitle(Words::get(Words::Licenses));
    auto *box = new QVBoxLayout(&dialog);
    auto *text = new QTextBrowser(&dialog);
    text->setOpenExternalLinks(true);
    text->setTextInteractionFlags(Qt::LinksAccessibleByMouse);  // a finger scrolls instead of selecting
    FingerScroll::grab(text->viewport());  // text boxes are left out, as editors scroll by themselves
    text->setHtml(html());
    box->addWidget(text, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    buttons->addButton(QCoreApplication::translate("InfoCenter", "Close"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    box->addWidget(buttons);
    dialog.resize(window->size());
    dialog.exec();
}

}

void Notices::addRow(QVBoxLayout *box)
{
    auto *button = new QPushButton(Words::get(Words::Licenses), box->parentWidget());
    button->setObjectName(QStringLiteral("SettingsActionBtn"));
    button->setFixedHeight(36);
    box->addWidget(button, 0, Qt::AlignHCenter);
    QObject::connect(button, &QPushButton::clicked, button, [button]() { show(button->window()); });
}
