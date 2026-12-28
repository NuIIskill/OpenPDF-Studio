#include "ui/PresentationWindow.hpp"

#include <QApplication>
#include <QPainter>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QLabel>
#include <QTimer>

#include "engine/document/PdfBackend.hpp"
#ifdef OPENPDF_MOBILE
#include "Mobile.hpp"
#endif
#include "ui/DocumentView.hpp"
#include "ui/export/ExportCopy.hpp"
#include "ui/view/PageOverlay.hpp"
#include "ui/view/PageView.hpp"

PresentationWindow::PresentationWindow(DocumentView *view)
    : QWidget(nullptr, Qt::Window)
{
    buildUi();
    // What is not in the file yet is shown as saving would write it.
    if (view->hasEditsBesideSignatures()) m_copy = std::make_unique<ExportCopy>(view);
    const bool copied = m_copy && !m_copy->path().isEmpty();
    begin(copied ? m_copy->path() : view->contentFile(), view->currentPage(), view);
}

PresentationWindow::PresentationWindow(const QString &filePath, int startPage)
    : QWidget(nullptr, Qt::Window)
{
    buildUi();
    begin(filePath, startPage, nullptr);
}

PresentationWindow::~PresentationWindow()
{
    // The layers play from the document and must let go of it first.
    qDeleteAll(m_overlays);
    showPointer(true);
}

void PresentationWindow::buildUi()
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Presentation"));
    setStyleSheet(QStringLiteral("PresentationWindow { background: black; }"));
    setFocusPolicy(Qt::StrongFocus);

    m_page = new PageView(this);
    m_page->setAttribute(Qt::WA_TransparentForMouseEvents);

    m_pageNum = new QLabel(this);
    m_pageNum->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_pageNum->setAlignment(Qt::AlignCenter);
    m_pageNum->setStyleSheet(QStringLiteral(
        "color: white; background: rgba(0,0,0,160);"
        " border-radius: 6px; padding: 4px 12px; font-size: 14px;"));
    m_pageNum->hide();

    m_fadeTimer = new QTimer(this);
    m_fadeTimer->setSingleShot(true);
    m_fadeTimer->setInterval(2000);
    connect(m_fadeTimer, &QTimer::timeout, m_pageNum, &QLabel::hide);

    m_pointerTimer = new QTimer(this);
    m_pointerTimer->setSingleShot(true);
    m_pointerTimer->setInterval(2000);
    connect(m_pointerTimer, &QTimer::timeout, this, [this] { showPointer(false); });
}

void PresentationWindow::begin(const QString &filePath, int startPage, const DocumentView *view)
{
    m_backend = PdfBackend::create();
    if (m_backend && m_backend->open(filePath, nullptr))
        m_pageCount = m_backend->pageCount();

    m_currentPage = qBound(0, startPage, qMax(0, m_pageCount - 1));
#ifdef OPENPDF_MOBILE
    Mobile::keepAwake(true);
    connect(this, &QObject::destroyed, qApp, []() { Mobile::keepAwake(false); });
#endif

    m_overlays = PageOverlays::createAll(this, this);
    for (PageOverlay *overlay : std::as_const(m_overlays)) {
        const PageOverlay *inView = nullptr;
        for (const PageOverlay *candidate : view ? view->overlays() : QList<PageOverlay *>())
            if (candidate->stateKey() == overlay->stateKey()) inView = candidate;
        overlay->setDocument(filePath);
        overlay->present(inView);
    }

    qApp->installEventFilter(this);
    showPointer(false);
    showFullScreen();
}

QWidget *PresentationWindow::canvasWidget() const
{
    return const_cast<PresentationWindow *>(this);
}

QLabel *PresentationWindow::pageLabel(int page) const
{
    return page == m_currentPage ? m_page : nullptr;
}

std::pair<int, QLabel *> PresentationWindow::pageAtCanvasPos(const QPoint &canvasPos) const
{
    if (m_pageCount > 0 && m_page->geometry().contains(canvasPos)) return { m_currentPage, m_page };
    return { -1, nullptr };
}

// The pointer comes back wherever it is moved, for its hiding covers every window.
bool PresentationWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseMove) showPointer(true);
    return QWidget::eventFilter(watched, event);
}

void PresentationWindow::showPointer(bool shown)
{
    if (shown) m_pointerTimer->start();
    if (shown == m_pointerShown) return;
    m_pointerShown = shown;
    if (shown) QApplication::restoreOverrideCursor();
    else       QApplication::setOverrideCursor(Qt::BlankCursor);
}

void PresentationWindow::renderCurrentPage()
{
    if (!m_backend || m_pageCount == 0) return;

    const QSizeF pagePts = m_backend->pageSizePts(m_currentPage);
    if (pagePts.isEmpty()) return;
    const QSize  winSz   = size().isEmpty() ? QSize(1920, 1080) : size();

    const qreal  scale   = qMin(winSz.width()  / pagePts.width(),
                                winSz.height() / pagePts.height());

#ifdef OPENPDF_MOBILE
    // A phone packs two to four pixels into a point.
    const qreal pixels = devicePixelRatioF();
    QImage page = m_backend->renderPage(m_currentPage, scale * pixels);
    page.setDevicePixelRatio(pixels);
#else
    const QImage page = m_backend->renderPage(m_currentPage, scale);
#endif
    m_scale = scale;
    m_page->setPicture(QPixmap::fromImage(page));
#ifdef OPENPDF_MOBILE
    const QSize shown = page.deviceIndependentSize().toSize();
    m_page->setGeometry(QRect(QPoint((width() - shown.width()) / 2, (height() - shown.height()) / 2), shown));
#else
    m_page->setGeometry(QRect(QPoint((width() - page.width()) / 2, (height() - page.height()) / 2),
                              page.size()));
#endif
    for (PageOverlay *overlay : std::as_const(m_overlays))
        overlay->relayout();

    if (m_pageCount > 0) {
        m_pageNum->setText(QStringLiteral("%1 / %2")
                           .arg(m_currentPage + 1).arg(m_pageCount));
        m_pageNum->adjustSize();
        m_pageNum->move((width()  - m_pageNum->width())  / 2,
                        height() - m_pageNum->height() - 24);
        m_pageNum->show();
        m_pageNum->raise();
        m_fadeTimer->start();
    }
}

void PresentationWindow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
}

void PresentationWindow::keyPressEvent(QKeyEvent *e)
{
    switch (e->key()) {
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_PageDown:
        if (m_currentPage < m_pageCount - 1) { ++m_currentPage; renderCurrentPage(); }
        break;
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_Backspace:
    case Qt::Key_PageUp:
        if (m_currentPage > 0) { --m_currentPage; renderCurrentPage(); }
        break;
    case Qt::Key_Home:
        if (m_currentPage != 0) { m_currentPage = 0; renderCurrentPage(); }
        break;
    case Qt::Key_End:
        if (m_currentPage != m_pageCount - 1) { m_currentPage = m_pageCount - 1; renderCurrentPage(); }
        break;
    case Qt::Key_Escape:
    case Qt::Key_F5:
        close();
        break;
    default:
        QWidget::keyPressEvent(e);
    }
}

#ifdef OPENPDF_MOBILE
void PresentationWindow::mousePressEvent(QMouseEvent *e)
{
    m_touched = e->position().toPoint();
}

void PresentationWindow::mouseReleaseEvent(QMouseEvent *e)
{
    const QPoint moved = e->position().toPoint() - m_touched;
    if (qAbs(moved.x()) > 40 && qAbs(moved.x()) > qAbs(moved.y())) turn(moved.x() < 0 ? 1 : -1);
    else if (moved.manhattanLength() < 20) turn(m_touched.x() * 3 < width() ? -1 : 1);
}

void PresentationWindow::turn(int by)
{
    const int page = qBound(0, m_currentPage + by, qMax(0, m_pageCount - 1));
    if (page == m_currentPage) return;
    m_currentPage = page;
    renderCurrentPage();
}
#else
void PresentationWindow::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) {
        if (m_currentPage < m_pageCount - 1) { ++m_currentPage; renderCurrentPage(); }
    } else if (e->button() == Qt::RightButton) {
        if (m_currentPage > 0) { --m_currentPage; renderCurrentPage(); }
    }
}
#endif

void PresentationWindow::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    renderCurrentPage();
}
