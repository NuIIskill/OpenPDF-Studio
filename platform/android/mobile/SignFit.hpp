#pragma once

#include <QSize>

QT_BEGIN_NAMESPACE
class QDialog;
QT_END_NAMESPACE

/// The desktop's signing dialog on a phone: the kinds of signature share one row,
/// what explains them steps back and the pad gets the room.
namespace SignFit {

void arrange(QDialog *dialog, const QSize &room);

}
