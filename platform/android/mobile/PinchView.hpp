#pragma once

#include <QList>
#include <QPixmap>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

class DocumentView;

/// Stands in for the pages while two fingers zoom: pictures of them, stretched.
/// The document itself is laid out anew only once, when the fingers are done, and
/// shows itself when its pages are sharp.
class PinchView : public QWidget
{
    Q_OBJECT
public:
    explicit PinchView(DocumentView *view);

    /// All points are in the viewport.
    void   start(const QPointF &at);
    void   stretch(double percent, const QPointF &at);
    void   finish(int percent);
    void   drop();
    bool   active() const { return m_active; }
    double percent() const { return m_percent; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Sheet
    {
        QRectF  rect;           // in the viewport when the fingers came down
        double  above { 0.0 };  // the heights of all pages before
        QPixmap picture;
    };

    QRectF place(int sheet, double factor) const;
    QSizeF canvasSize(double factor) const;
    void   putUnderFingers(double factor);

    DocumentView *m_view;
    QTimer       *m_longest;
    QList<Sheet>  m_sheets;
    QPixmap       m_shot;   // of the viewport, with all that lies on the pages
    QMargins      m_margins;
    double        m_gap     { 0.0 };
    double        m_widest  { 0.0 };
    double        m_before  { 100.0 };
    double        m_percent { 100.0 };
    int           m_anchor  { 0 };
    QPointF       m_held;   // the point of that page the fingers took hold of
    QPointF       m_at;
    bool          m_active  { false };
    bool          m_placed  { false };  // the document below lies where the pictures are
};
