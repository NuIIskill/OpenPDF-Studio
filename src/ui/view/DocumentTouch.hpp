#pragma once

#include "ui/view/MarkGrips.hpp"
#include "ui/view/PageMark.hpp"

#include <QElapsedTimer>
#include <QEvent>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>

#include <functional>

QT_BEGIN_NAMESPACE
class QPointingDevice;
class QTimer;
class QTouchEvent;
class QVariantAnimation;
class QWidget;
QT_END_NAMESPACE

class DocumentView;
class PinchView;
class TextBoxFrame;
class TextTouch;

/// Fingers on the page: sliding, zooming with two or a double tap, tapping, holding and marking.
class DocumentTouch : public QObject
{
    Q_OBJECT
public:
    DocumentTouch(DocumentView *view, TextBoxFrame *box);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class State { Idle, Waiting, Sliding, Pinching, Mouse, Marking, Done };

    struct Aim
    {
        QWidget *target { nullptr };
        QPointF  at;
    };

    void touch(QTouchEvent *event);
    void begin(const QPointF &at);
    void slideTo(const QPointF &at);
    void leaveWaiting();
    void end(const QPointF &at);
    void cancel();

    void startPinch(const QPointF &a, const QPointF &b);
    void pinchTo(const QPointF &a, const QPointF &b);
    void endPinch();
    void finishZoom();
    void zoomTo(int percent, int ms);

    void hold();
    void endHold();
    void rest(const QPointF &at);
    bool markWord(const QPointF &at);
    bool waitsForScan(const QPointF &at);
    void stopWaiting();
    void markOn();
    void pullPage();

    void tap(const QPointF &at);
    void click(const Aim &aim);
    void drawFrame(const QRectF &frame);
    void startMouse(const Aim &aim);
    void startDrag();
    void sendMouse(QEvent::Type type, const QPointF &at);
    void sendMenu(const QPointF &at);

    bool singlePages() const;
    bool reads(const QPointF &at) const;
    bool takesFinger(const QPointF &at) const;
    bool placing() const;
    Aim  gripAt(const QPointF &at) const;
    QPointF aimed(const QPointF &at) const;

    void mark(const QPointF &at);
    QPointF speed() const;
    void glide();
    void scrollBy(const QPointF &by);

    QWidget *typedInto() const;
    void type();
    void showCaret();
    void clearKeyboard();

    DocumentView      *m_view;
    PinchView         *m_pinch;
    TextTouch         *m_text;
    PageMark           m_words;
    MarkGrips         *m_grips;
    QTimer            *m_holdTimer;
    QTimer            *m_glideTimer;
    QTimer            *m_pullTimer;
    QVariantAnimation *m_zooming;
    QPointer<const QPointingDevice> m_finger;

    State         m_state { State::Idle };
    QPointF       m_start;
    QPointF       m_aim;       // what the finger means there
    QPointF       m_last;
    QPointF       m_rest;      // what is left of whole pixels to scroll
    QPointF       m_speed;
    QElapsedTimer m_clock;
    qint64        m_lastMs { 0 };
    QList<QPair<qint64, QPointF>> m_trail;
    QElapsedTimer m_tapClock;
    QPointF       m_tapAt;

    QPointer<QWidget> m_target;
    QPointF           m_offset;  // from the finger to what it holds
    MarkGrips::End    m_end { MarkGrips::None };
    QMetaObject::Connection m_scanRead;
    bool m_held      { false };
    bool m_shift     { false };  // a finger that rested first
    bool m_marks     { false };  // the resting finger marked text in the open box
    bool m_marksPage { false };  // or text of the page
    bool m_carries   { false };  // a signature goes under the finger to its place

    double m_pinchLength { 1.0 };
    double m_pinchZoom   { 100.0 };
    int    m_pinchFit    { 100 };
};
