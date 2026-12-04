#include "ui/widgets/Divider.hpp"

#include <QFrame>

namespace Divider {

QFrame *line(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFixedHeight(1);
    return frame;
}

}
