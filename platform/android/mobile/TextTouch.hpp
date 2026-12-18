#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>

QT_BEGIN_NAMESPACE
class QWidget;
QT_END_NAMESPACE

class BoxGrip;
class DocumentView;
class InlineEditor;
class TextBoxFrame;

/// The text tool for fingers: where they type, mark, move and size. Places are in the viewport.
class TextTouch : public QObject
{
    Q_OBJECT
public:
    explicit TextTouch(DocumentView *view);

    TextBoxFrame *box() const;
    bool toolActive() const;

    /// The finger is on the open box or the room around it that belongs to it.
    bool onBox(const QPointF &at) const;
    /// What a finger that slides off from here moves or sizes, or nothing.
    QWidget *grabbed(const QPointF &at) const;
    /// What a tap goes to: the text of the open box, or the page when other text is there.
    QWidget *tapped(const QPointF &at) const;

    /// Marks the word under a resting finger, or on to it what was marked already.
    bool mark(const QPointF &at);
    void markTo(const QPointF &at);
    void selectWord(const QPointF &at);

    /// The frame a tap on an empty place makes for new text.
    QRectF newBox(const QPointF &at) const;

    /// Keeps the keyboard open while one box closes and the next may open.
    void holdKeyboard();
    void letKeyboard();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void takeBox();
    int  positionAt(const QPointF &at) const;
    void select(int anchor, int position);

    DocumentView *m_view;
    BoxGrip      *m_grip;
    int           m_from { 0 };
    int           m_to   { 0 };
};
