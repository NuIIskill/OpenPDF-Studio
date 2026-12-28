#pragma once

#include "ui/theme/Theme.hpp"

#include <QLabel>
#include <QPainter>

// The logo of the desktop, sharp at any size of a point.
class Logo : public QLabel
{
public:
    explicit Logo(QWidget *parent) : QLabel(parent)
    {
        setStyleSheet(QStringLiteral("background: transparent"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        // The size of a point can change while the app runs.
        if (m_picture.isNull() || m_picture.devicePixelRatio() != devicePixelRatioF())
            m_picture = Theme::renderSvg(QStringLiteral("openpdf-studio"), Qt::white, width(),
                                         devicePixelRatioF());
        QPainter(this).drawPixmap(0, 0, m_picture);
    }

private:
    QPixmap m_picture;
};
