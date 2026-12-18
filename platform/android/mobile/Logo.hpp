#pragma once

#include "ui/theme/Theme.hpp"

#include <QLabel>
#include <QPainter>

// The new logo as a picture, in place of the letter O of the desktop.
class Logo : public QLabel
{
public:
    explicit Logo(QWidget *parent) : QLabel(parent)
    {
        // The style has a blue square for the letter, it would show at the corners.
        setStyleSheet(QStringLiteral("background: transparent"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        // The size of a point can change while the app runs.
        if (m_picture.isNull() || m_picture.devicePixelRatio() != devicePixelRatioF())
            m_picture = Theme::renderSvg(QStringLiteral("logo"), Qt::white, width(),
                                         devicePixelRatioF());
        QPainter(this).drawPixmap(0, 0, m_picture);
    }

private:
    QPixmap m_picture;
};
