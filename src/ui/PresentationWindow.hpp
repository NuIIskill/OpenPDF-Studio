#pragma once

#include "ui/view/PageCanvas.hpp"

#include <QList>
#include <QWidget>

#include <memory>
class DocumentView;
class ExportCopy;
class PageOverlay;
class PageView;
class PdfBackend;

QT_BEGIN_NAMESPACE
class QLabel;
class QTimer;
QT_END_NAMESPACE

/// Shows a document page by page over the whole screen.
class PresentationWindow : public QWidget, public PageCanvas
{
    Q_OBJECT

public:
    explicit PresentationWindow(DocumentView *view);
    explicit PresentationWindow(const QString &filePath, int startPage = 0);
    ~PresentationWindow() override;

    QWidget *canvasWidget()   const override;
    QLabel  *pageLabel(int page) const override;
    int      pageCount()      const override { return m_pageCount; }
    int      pageLabelCount() const override { return m_pageCount; }
    qreal    screenScale()    const override { return m_scale; }
    std::pair<int, QLabel *> pageAtCanvasPos(const QPoint &canvasPos) const override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
#ifdef OPENPDF_MOBILE
    void mouseReleaseEvent(QMouseEvent *e) override;
#endif
    void resizeEvent(QResizeEvent *e) override;

private:
    void buildUi();
    void begin(const QString &filePath, int startPage, const DocumentView *view);
    void renderCurrentPage();
    void showPointer(bool shown);

#ifdef OPENPDF_MOBILE
    void turn(int by);

    QPoint  m_touched;
#endif
    int     m_currentPage { 0 };
    int     m_pageCount   { 0 };
    qreal   m_scale       { 1.0 };

    PageView *m_page    { nullptr };
    QLabel *m_pageNum  { nullptr };
    QTimer *m_fadeTimer{ nullptr };
    QTimer *m_pointerTimer { nullptr };
    bool    m_pointerShown { true };

    QList<PageOverlay *>        m_overlays;
    std::unique_ptr<ExportCopy> m_copy;
    std::unique_ptr<PdfBackend> m_backend;
};
