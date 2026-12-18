#pragma once

#include <QElapsedTimer>
#include <QWidget>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

class DocumentView;

/// Shows beside a moving page where it is, and takes the finger to other pages.
/// Also says the zoom while it changes and what a resting finger is about to do.
class PageHandle : public QWidget
{
    Q_OBJECT
public:
    explicit PageHandle(DocumentView *view);

    void showPlace();
    void showZoom(int percent);
    void showHint(const QString &text);

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    enum class Says { Place, Zoom, Hint };

    void appear(Says what);
    void place();
    void fade();
    void dragTo(int globalY);
    bool longEnough() const;
    QFont bubbleFont() const;

    DocumentView *m_view;
    QTimer       *m_fade;
    QElapsedTimer m_still;
    QString m_words;
    Says   m_says   { Says::Place };
    bool   m_held   { false };
    int    m_grab   { 0 };
    int    m_page   { -1 };
    double m_alpha  { 0.0 };
};
