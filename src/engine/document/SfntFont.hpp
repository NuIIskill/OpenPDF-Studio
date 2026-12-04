#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

class QRawFont;

/// Assembles sfnt font programs from their tables and gives them another name.
namespace SfntFont {

using Tables = QList<QPair<QByteArray, QByteArray>>;

QByteArray assembleSfnt(Tables tables, bool cff);
QByteArray buildSfnt(const QRawFont &raw);
QString postScriptName(const QString &family, const QString &style);
QByteArray nameTable(const QString &family, const QString &style, const QString &postScript);
QByteArray renamedSfnt(const QByteArray &font, const QString &family, const QString &style,
                       const QString &postScript);

}
