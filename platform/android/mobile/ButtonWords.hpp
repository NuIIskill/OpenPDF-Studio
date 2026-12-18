#pragma once

#include <QCoreApplication>
#include <QTranslator>

/// Yes, No and the like, which a desktop's own theme translates there. The words
/// come from the app's own translations.
class ButtonWords : public QTranslator
{
public:
    using QTranslator::QTranslator;

    bool isEmpty() const override { return false; }

    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (qstrcmp(context, "QPlatformTheme") != 0 && qstrcmp(context, "QAndroidPlatformTheme") != 0)
            return {};
        const QByteArray word = QByteArray(source).replace('&', "");
        for (const char *own : kOwnContexts) {
            const QString text = QCoreApplication::translate(own, word.constData());
            if (text != QLatin1String(word)) return text;
        }
        return {};
    }

private:
    static constexpr const char *kOwnContexts[] = { "InfoCenter", "SettingsPanel", "NotesPanel" };
};
