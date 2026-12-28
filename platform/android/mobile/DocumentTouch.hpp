#pragma once

#include "MarkGrips.hpp"
#include "PageMark.hpp"
#include "Words.hpp"

#include <QElapsedTimer>
#include <QEvent>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>

#include <functional>
#include <memory>
#include <optional>

QT_BEGIN_NAMESPACE
class QTimer;
class QTouchEvent;
class QVariantAnimation;
class QWidget;
QT_END_NAMESPACE

class DocumentView;
class ImageAnnotation;
class InlineEditor;
class PageHandle;
class PinchView;
class ReadingNote;
class TextTouch;

/// Fingers on the page: sliding, zooming with two or a double tap, tapping and holding.
class DocumentTouch : public QObject
{
    Q_OBJECT
public:
    explicit DocumentTouch(DocumentView *view);
    ~DocumentTouch() override;

Q_SIGNALS:
    /// How far the page went under the finger or gliding on, down the document is positive.
    void slid(int by);
    void tapped();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class State { Idle, Waiting, Sliding, Pinching, Mouse, Marking, Done };

    void begin(const QPointF &at);
    void slideTo(const QPointF &at);
    void startPinch(const QPointF &a, const QPointF &b);
    void pinchTo(const QPointF &a, const QPointF &b);
    void endPinch();
    void finishZoom();
    void end(const QPointF &at);
    void hold();
    void endHold();
    void rest(const QPointF &at);
    void tap(const QPointF &at, bool waited = false);
    bool waitsForText(const QPointF &at, const std::function<void(const QPointF &)> &then);
    bool markWord(const QPointF &at);
    void zoomTo(int percent, int ms);
    bool reads(const QPointF &at) const;

    void startMouse(const QPointF &at, QWidget *target = nullptr);
    void startDrag(const QPointF &at, QWidget *grabbed);
    void drawFrame(const QRectF &frame);
    void type();
    bool placing() const;
    void endLift();
    void sendMouse(QEvent::Type type, const QPointF &at);
    void sendMenu(const QPointF &at);
    void markOn();
    void pullPage();
    bool takesFinger(const QPointF &at) const;
    QPointF aimed(const QPointF &at) const;

    void mark(const QPointF &at);
    QPointF speed() const;
    void glide();
    void scrollBy(const QPointF &by);
    QWidget *typedInto() const;
    void showCaret();
    void moveHandle();

    DocumentView     *m_view  { nullptr };
    State             m_state { State::Idle };
    QPointF           m_start;
    QPointF           m_aim;  // what the finger means there
    QPointF           m_last;
    QPointF           m_rest;
    QPointF           m_speed;
    QElapsedTimer     m_clock;
    QList<QPair<qint64, QPointF>> m_trail;
    qint64            m_lastMs { 0 };
    QTimer           *m_holdTimer  { nullptr };
    QTimer           *m_glideTimer { nullptr };
    QVariantAnimation *m_zooming   { nullptr };
    PageHandle       *m_handle     { nullptr };
    PinchView        *m_pinch      { nullptr };
    TextTouch        *m_text       { nullptr };
    PageMark          m_words;
    MarkGrips        *m_grips      { nullptr };
    MarkGrips::End    m_end        { MarkGrips::None };  // the grip the finger has
    QPointF           m_toLetter;                        // from the finger to the letter that stands for
    QTimer           *m_pullTimer  { nullptr };
    QElapsedTimer     m_tapClock;
    QPointF           m_tapAt;
    QPointer<QWidget> m_target;
    std::unique_ptr<ReadingNote> m_reading;  // a tap that waits for a scan to be read
    QPointer<InlineEditor> m_editor;  // the open text box while a finger is down
    bool              m_held    { false };
    bool              m_quiet   { false };
    bool              m_marks   { false };  // the resting finger marked text in the open box
    bool              m_marksPage { false };  // or text of the page
    bool              m_carries { false };  // a signature goes under the finger to its place
    QPointer<ImageAnnotation> m_lifted;     // a placed picture moved without the picture tool
    std::optional<Words::Key> m_shift;  // what Shift does for a finger that rested first
    double            m_pinchLength { 1.0 };
    double            m_pinchZoom   { 100.0 };
    int               m_pinchFit    { 100 };
};
