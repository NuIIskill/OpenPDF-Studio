#pragma once

#include <QMarginsF>
#include <QSizeF>
#include <QString>

/// Lays the pages of a finished PDF on the paper chosen in Android's print dialog,
/// as the desktop's Fit does: as large as they go, in the middle, turned if that is larger.
namespace PrintFit {

/// The first page as it is shown, in points.
QSizeF firstPage(const QString &pdf, const QString &password);

/// Leaves out the password and draws what lies on the pages into them, since
/// Android's print preview knows neither. Runs in any thread.
bool write(const QString &pdf, const QString &password, const QString &out,
           const QSizeF &paper, const QMarginsF &margins);

}
