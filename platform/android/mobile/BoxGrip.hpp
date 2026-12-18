#pragma once

#include <QWidget>

class TextBoxFrame;

/// The round grip above an open text box that moves it. Its edges are too thin for a finger,
/// and a finger that slides over the text itself scrolls.
class BoxGrip : public QWidget
{
    Q_OBJECT
public:
    explicit BoxGrip(QWidget *canvas);

    /// Follows this box from now on, or the frame drawn for it when its text lies turned.
    void follow(TextBoxFrame *box);
    TextBoxFrame *box() const { return m_box; }
    QWidget *shownFrame() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void place();

    TextBoxFrame *m_box { nullptr };
};
