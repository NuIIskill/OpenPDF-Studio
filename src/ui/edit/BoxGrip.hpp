#pragma once

#include <QWidget>

class TextBoxFrame;
class TurnedFrame;

/// The round grip above an open text box by which a finger moves it.
class BoxGrip : public QWidget
{
    Q_OBJECT
public:
    BoxGrip(QWidget *canvas, TextBoxFrame *box);

    TurnedFrame *turned() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void place();

    TextBoxFrame *m_box;
};
