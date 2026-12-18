#pragma once

#include "ui/edit/EditController.hpp"

#include <QObject>
#include <QPointF>

class CopyBadge;
class CopyList;
class PageCanvas;

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

/// Shows how many copies of a text lie on one spot and, while Shift is held, lists them to be taken apart.
class TextLayers : public QObject
{
    Q_OBJECT

public:
    TextLayers(EditController *edit, PageCanvas *canvas, QObject *parent);

    void pointAt(const QPoint &canvasPos);
    void setShift(bool held);
    void update();
    bool pointed() const { return m_stack.page >= 0; }

private:
    QPoint toCanvas(int page, const QPointF &pdfPt) const;
    QRect  canvasRect(const EditController::Stack &stack) const;
    void   list();
    void   pull(int row, const QPoint &globalPos);

    EditController *m_edit   { nullptr };
    PageCanvas     *m_canvas { nullptr };
    CopyBadge      *m_badge  { nullptr };
    CopyList       *m_list   { nullptr };
    QTimer         *m_rest   { nullptr };

    EditController::Stack m_stack;
    EditController::Stack m_listed;
    QPointF m_at;
    QPoint  m_pointer { -1, -1 };
    bool    m_shift { false };
};
