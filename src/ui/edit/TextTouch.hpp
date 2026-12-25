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
    TextTouch(DocumentView *view, TextBoxFrame *box);

    struct Hold
    {
        QWidget *target { nullptr };
        QPointF  at;
    };

    TextBoxFrame *box() const;
    bool toolActive() const;

    bool onBox(const QPointF &at) const;
    Hold grabbed(const QPointF &at) const;
    Hold tapped(const QPointF &at) const;

    bool mark(const QPointF &at);
    void markTo(const QPointF &at);
    void selectWord(const QPointF &at);

    QRectF newBox(const QPointF &at) const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    int  positionAt(const QPointF &at) const;
    void select(int anchor, int position);

    DocumentView *m_view;
    TextBoxFrame *m_box;
    BoxGrip      *m_grip;
    int           m_from { 0 };
    int           m_to   { 0 };
};
