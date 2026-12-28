#include "FontList.hpp"

#include "OwnFonts.hpp"
#include "PickList.hpp"

#include <QAbstractItemView>
#include <QFontDatabase>
#include <QLocale>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStringListModel>

#include <algorithm>

namespace {

/// What the fonts for the scripts of the user's languages have in their names.
QStringList userScripts()
{
    QStringList names;
    for (const QString &language : QLocale::system().uiLanguages()) {
        const QLocale::Script script = QLocale(language).script();
        switch (script) {
        case QLocale::JapaneseScript:       names << QStringLiteral(" CJK JP"); break;
        case QLocale::KoreanScript:         names << QStringLiteral(" CJK KR"); break;
        case QLocale::SimplifiedHanScript:  names << QStringLiteral(" CJK SC"); break;
        case QLocale::TraditionalHanScript: names << QStringLiteral(" CJK TC") << QStringLiteral(" CJK HK"); break;
        default:                            names << u' ' + QLocale::scriptToString(script);
        }
    }
    return names;
}

/// "Noto Sans Elbasan", but not "Noto Sans Mono" or "Noto Serif Condensed Light".
bool isForOneScript(const QString &family)
{
    static const QRegularExpression general(QStringLiteral(
        "^Noto (Sans|Serif)( (Mono|Display|Thin|Medium|Black|(Extra|Semi)?(Condensed|Light|Bold)))*( \\[.*)?$"));
    return family.startsWith(QLatin1String("Noto ")) && !general.match(family).hasMatch();
}

}

FontList::FontList(QWidget *parent)
    : QFontComboBox(parent)
{
    // Polished while Qt still builds it, which then puts its own rows in again.
    PickList::fit(this);
}

void FontList::showPopup()
{
    const QString shown = currentText();
    const QStringList own = OwnFonts::families();
    const QStringList scripts = userScripts();
    const auto wanted = [&](const QString &family) {
        if (family == shown || !isForOneScript(family)) return true;
        return std::any_of(scripts.cbegin(), scripts.cend(),
                           [&](const QString &script) { return family.contains(script); });
    };
    QStringList families = own;
    for (const QString &family : QFontDatabase::families())
        if (!QFontDatabase::isPrivateFamily(family) && !own.contains(family) && wanted(family)) families << family;

    // Qt fills the list anew with every font it is given, so it is arranged as it opens.
    if (auto *rows = qobject_cast<QStringListModel *>(model())) {
        const QSignalBlocker quiet(this);
        rows->setStringList(families);
        setCurrentIndex(int(families.indexOf(shown)));
        setEditText(shown);
    }
    QFontComboBox::showPopup();
    if (!own.isEmpty()) view()->scrollToTop();
}
