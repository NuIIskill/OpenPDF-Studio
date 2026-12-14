#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>

#include <functional>

QT_BEGIN_NAMESPACE
class QScrollArea;
class QTimer;
class QVariantAnimation;
QT_END_NAMESPACE

class PageCanvas;
class StepMarkFrame;

/// Marks on the page what an undo or redo step changed, for as long as Shift is held.
class StepMark : public QObject
{
    Q_OBJECT

public:
    StepMark(PageCanvas *canvas, QScrollArea *area, std::function<bool(int page)> rendering);

    void watch(int page, int other = -1);
    void stop();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void look();
    void show(const QList<QRect> &canvasRects, bool wholePage);
    void bringIntoView(const QRect &canvasRect);
    QImage picture() const;
    QList<QRect> pageRects() const;
    QList<QRect> changedParts(const QImage &now) const;

    PageCanvas  *m_canvas { nullptr };
    QScrollArea *m_area   { nullptr };
    std::function<bool(int page)> m_rendering;

    QTimer            *m_timer  { nullptr };
    QVariantAnimation *m_scroll { nullptr };
    QList<StepMarkFrame *> m_frames;
    int     m_page  { -1 };
    int     m_other { -1 };
    QRect   m_pageRect;
    qreal   m_reduced { 1.0 };
    QImage  m_before;
    QImage  m_last;
    int     m_same  { 0 };
    int     m_looks { 0 };
    bool    m_watching { false };
};
