#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace Theme {

extern bool DarkMode;

extern QColor Primary;
extern QColor IconNormal;
extern QColor IconMuted;
extern QColor IconChecked;
extern QColor IconDisabled;
extern QColor Success;

QColor dangerColor();

QString loadStyleSheet();

void apply(const QString &mode);

QPixmap renderSvg(const QString &name, const QColor &color,
#ifdef OPENPDF_MOBILE
                  int size, qreal dpr = 0.0);  // 0: the screen's
#else
                  int size, qreal dpr = 1.0);
#endif

QPixmap blankPixmap(int width, int height);

QIcon makeIcon(const QString &name,
               const QColor &normal   = IconNormal,
               const QColor &checked  = IconChecked,
               const QColor &disabled = IconDisabled,
               int size = 20);

}
