#include "ui/view/FindController.hpp"

#include "engine/document/DocumentSource.hpp"
#include "ui/theme/Theme.hpp"
#include "ui/view/PageCanvas.hpp"
#include "ui/widgets/IconButton.hpp"

#include <QAction>
#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

void FindController::buildBar(QWidget *viewport)
{
    m_panel = new QWidget(viewport);
    m_panel->setObjectName(QStringLiteral("DocumentFindOverlay"));
    m_panel->setAttribute(Qt::WA_StyledBackground, true);

    auto *outer = new QVBoxLayout(m_panel);
    outer->setContentsMargins(8, 8, 8, 8);

    m_bar = new QFrame(m_panel);
    m_bar->setObjectName(QStringLiteral("DocumentFindBar"));
    m_bar->setFixedHeight(48);
    auto *row = new QHBoxLayout(m_bar);
    row->setContentsMargins(12, 6, 7, 6);
    row->setSpacing(3);

    m_edit = new QLineEdit(m_bar);
    m_edit->setObjectName(QStringLiteral("DocumentFindInput"));
    m_edit->setFixedHeight(34);
#ifdef OPENPDF_MOBILE
    // The keyboard would hold each word back, and nothing be found while it is typed.
    m_edit->setInputMethodHints(Qt::ImhNoPredictiveText);
#endif
    m_searchAction = m_edit->addAction(
        Theme::makeIcon(QStringLiteral("search"), Theme::IconMuted),
        QLineEdit::LeadingPosition);
    m_edit->installEventFilter(this);
    row->addWidget(m_edit, 1);

    m_counter = new QLabel(m_bar);
    m_counter->setObjectName(QStringLiteral("DocumentFindCounter"));
    m_counter->setAlignment(Qt::AlignCenter);
    m_counter->setMinimumWidth(42);
    row->addWidget(m_counter);

    const auto makeButton = [this, row](const QString &icon) {
        auto *button = new IconButton(m_bar);
        button->setObjectName(QStringLiteral("DocumentFindButton"));
        button->setIconName(icon, Theme::IconNormal);
        button->setFixedSize(32, 32);
        button->setIconSize(QSize(18, 18));
        button->setFocusPolicy(Qt::NoFocus);
        row->addWidget(button);
        return button;
    };
    m_previous = makeButton(QStringLiteral("chevron-up"));
    m_next     = makeButton(QStringLiteral("chevron-down"));
    m_close    = makeButton(QStringLiteral("x"));

    auto *shadow = new QGraphicsDropShadowEffect(m_bar);
    shadow->setBlurRadius(22);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 45));
    m_bar->setGraphicsEffect(shadow);
    m_bar->installEventFilter(this);
    outer->addWidget(m_bar);

    m_progress = new QProgressBar(m_bar);
    m_progress->setObjectName(QStringLiteral("DocumentFindProgress"));
    m_progress->setTextVisible(false);
    m_progress->hide();
}

void FindController::connectWorker()
{
    if (DocumentWorker *worker = m_source ? m_source->worker() : nullptr) {
        connect(worker, &DocumentWorker::textFound, this,
                [this](int search, int page, const QList<PdfBackend::TextMatch> &matches) {
            for (const PdfBackend::TextMatch &match : matches) addMatches(search, page, match.rects);
        });
        // Scanned pages report once OCR has read them, out of order, and how far
        // OCR got while it reads; the bar counts each page in hundredths.
        connect(worker, &DocumentWorker::pageSearched, this, [this](int search, int page) {
            if (search == m_search) m_progress->setValue(m_progress->value() + 100 - m_reading.take(page));
        });
        connect(worker, &DocumentWorker::scanProgress, this, [this](int page, int percent) {
            if (!m_searching || percent <= m_reading.value(page)) return;
            m_progress->setValue(m_progress->value() + percent - m_reading.value(page));
            m_reading.insert(page, percent);
        });
        connect(worker, &DocumentWorker::searchDone, this, [this](int search) {
            if (search != m_search) return;
            m_searching = false;
            m_progressDelay->stop();
            m_progress->hide();
            updateCounter();
        });
    }
}

FindController::FindController(PageCanvas *canvas, QWidget *viewport,
                               DocumentSource *source, QObject *parent)
    : QObject(parent)
    , m_canvas(canvas)
    , m_viewport(viewport)
    , m_source(source)
{
    buildBar(viewport);

    // Only a search that takes a while shows how far it has got.
    m_progressDelay = new QTimer(this);
    m_progressDelay->setSingleShot(true);
    m_progressDelay->setInterval(300);
    connect(m_progressDelay, &QTimer::timeout, this, [this]() {
        if (!m_searching) return;
        placeProgress();
        m_progress->show();
    });

    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(180);

    // Matches arrive page by page; the highlights follow a little behind.
    m_overlayTimer = new QTimer(this);
    m_overlayTimer->setSingleShot(true);
    m_overlayTimer->setInterval(60);
    connect(m_overlayTimer, &QTimer::timeout, this, &FindController::updateOverlays);
#ifdef OPENPDF_MOBILE
    canvas->canvasWidget()->installEventFilter(this);
#endif

    connectWorker();

    connect(m_edit, &QLineEdit::textChanged, this, &FindController::scheduleSearch);
    connect(m_timer, &QTimer::timeout, this, &FindController::performSearch);
    connect(m_previous, &QPushButton::clicked,
            this, [this]() { activateRelative(-1); });
    connect(m_next, &QPushButton::clicked,
            this, [this]() { activateRelative(1); });
    connect(m_close, &QPushButton::clicked, this, &FindController::close);

    retranslateUi();
    updateCounter();
    m_panel->hide();
}

void FindController::open()
{
    positionPanel();
    m_panel->show();
    m_panel->raise();
    m_edit->setFocus(Qt::ShortcutFocusReason);
    m_edit->selectAll();
    if (!m_edit->text().isEmpty() && m_matches.isEmpty())
        performSearch();
}

void FindController::close()
{
    m_timer->stop();
    startSearch({});
    m_panel->hide();
    m_matches.clear();
    m_active = -1;
    updateCounter();
    updateOverlays();
    m_viewport->setFocus(Qt::ShortcutFocusReason);
}

void FindController::documentChanged()
{
    m_timer->stop();
    startSearch({});
    m_matches.clear();
    m_active = -1;
    updateCounter();
    updateOverlays();
    if (m_panel->isVisible() && !m_edit->text().isEmpty())
        m_timer->start();
}

void FindController::scheduleSearch()
{
    m_timer->stop();
    startSearch({});
    m_matches.clear();
    m_active = -1;
    updateCounter();
    updateOverlays();
    if (!m_edit->text().trimmed().isEmpty()) m_timer->start();
}

void FindController::performSearch()
{
    m_timer->stop();
    m_matches.clear();
    m_active = -1;

    // The worker searches page by page; the first match is shown as soon as
    // it is found, the counter grows with the rest.
    startSearch(m_edit->text().trimmed());
    updateCounter();
    updateOverlays();
}

void FindController::startSearch(const QString &needle)
{
    ++m_search;
    m_searching = false;
    m_progressDelay->stop();
    m_progress->hide();
    if (DocumentWorker *worker = m_source ? m_source->worker() : nullptr) {
        m_searching = !needle.isEmpty() && m_source->pageCount() > 0;
        worker->findText(m_searching ? m_search : 0, m_searching ? needle : QString());
    }
    if (!m_searching) return;
    m_reading.clear();
    m_progress->setRange(0, m_source->pageCount() * 100);
    m_progress->setValue(0);
    m_progressDelay->start();
}

void FindController::addMatches(int search, int page, const QList<QRectF> &rects)
{
    if (search != m_search) return;
    const auto at = std::upper_bound(m_matches.cbegin(), m_matches.cend(), page,
                                     [](int p, const Match &m) { return p < m.page; });
    const qsizetype index = at - m_matches.cbegin();
    m_matches.insert(index, { page, rects });
    if (m_active < 0) {
        activate(int(index));
        return;
    }
    if (index <= m_active) ++m_active;
    updateCounter();
    if (!m_overlayTimer->isActive()) m_overlayTimer->start();
}

void FindController::activateRelative(int delta)
{
    if (m_timer->isActive()) {
        performSearch();
        return;
    }
    if (m_matches.isEmpty()) return;
    activate((m_active + delta + m_matches.size()) % m_matches.size());
}

void FindController::activate(int index)
{
    if (index < 0 || index >= m_matches.size()) return;
    m_active = index;
    updateCounter();
    updateOverlays();

    QRectF bounds;
    for (const QRectF &rect : m_matches[index].rects)
        bounds = bounds.isNull() ? rect : bounds.united(rect);
    Q_EMIT matchActivated(m_matches[index].page, bounds);
}

void FindController::updateCounter()
{
    const int current = m_active >= 0 ? m_active + 1 : 0;
    m_counter->setText(QStringLiteral("%1/%2").arg(current).arg(m_matches.size()));
}

void FindController::updateOverlays()
{
    constexpr int kMaxOverlays = 800;
    int used = 0;
    const qreal scale = m_canvas->screenScale();

    const auto placeMatch = [this, scale, &used](int index) {
        if (index < 0 || index >= m_matches.size()) return;
        const Match &match = m_matches[index];
        const QLabel *label = m_canvas->pageLabel(match.page);
        if (!label) return;
#ifdef OPENPDF_MOBILE
        if (index != m_active && !isNear(match.page)) return;
#endif

        for (const QRectF &rect : match.rects) {
            if (used >= kMaxOverlays) break;
            QWidget *overlay = nullptr;
            if (used < m_overlays.size()) {
                overlay = m_overlays[used];
            } else {
                overlay = new QWidget(m_canvas->canvasWidget());
                overlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);
                m_overlays.append(overlay);
            }
            const QRectF canvasRect(rect.topLeft() * scale + QPointF(label->pos()),
                                    rect.size() * scale);
            overlay->setGeometry(canvasRect.toAlignedRect().adjusted(-1, 0, 1, 0));
            overlay->setStyleSheet(index == m_active
                ? QStringLiteral("background-color: rgba(245, 158, 11, 190);")
                : QStringLiteral("background-color: rgba(250, 204, 21, 135);"));
            overlay->raise();
            overlay->show();
            ++used;
        }
    };

    placeMatch(m_active);
    for (int i = 0; i < m_matches.size() && used < kMaxOverlays; ++i)
        if (i != m_active) placeMatch(i);

    for (int i = used; i < m_overlays.size(); ++i)
        m_overlays[i]->hide();
}

#ifdef OPENPDF_MOBILE
// Placing every match of a long document again, with each page that gets drawn, stutters on a phone.
bool FindController::isNear(int page) const
{
    const QRect seen(-m_canvas->canvasWidget()->pos(), m_viewport->size());
    return m_canvas->pageLabel(page)->geometry().intersects(seen.adjusted(0, -seen.height(), 0, seen.height()));
}
#endif

void FindController::positionPanel()
{
    constexpr int kPreferredWidth = 470;
    const int width = qMax(280, qMin(kPreferredWidth, m_viewport->width() - 32));
    m_panel->setGeometry(qMax(0, (m_viewport->width() - width) / 2), 10, width, 64);
}

void FindController::placeProgress()
{
    constexpr int kInset = 8;
    constexpr int kHeight = 3;
    m_progress->setGeometry(kInset, m_bar->height() - kHeight - 2,
                            m_bar->width() - 2 * kInset, kHeight);
}

void FindController::relayout()
{
    positionPanel();
    updateOverlays();
    if (m_panel->isVisible()) m_panel->raise();
}

void FindController::retranslateUi()
{
    m_edit->setPlaceholderText(tr("Find in document"));
    m_previous->setToolTip(tr("Previous match (Shift+Enter)"));
    m_next->setToolTip(tr("Next match (Enter)"));
    m_close->setToolTip(tr("Close (Esc)"));
}

void FindController::refreshTheme()
{
    m_searchAction->setIcon(
        Theme::makeIcon(QStringLiteral("search"), Theme::IconMuted));
    m_previous->setIconName(QStringLiteral("chevron-up"), Theme::IconNormal);
    m_next->setIconName(QStringLiteral("chevron-down"), Theme::IconNormal);
    m_close->setIconName(QStringLiteral("x"), Theme::IconNormal);
}

bool FindController::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_bar && event->type() == QEvent::Resize)
        placeProgress();
#ifdef OPENPDF_MOBILE
    if (event->type() == QEvent::Move && watched == m_canvas->canvasWidget()
        && !m_matches.isEmpty() && !m_overlayTimer->isActive())
        m_overlayTimer->start();
#endif
    if (watched == m_edit && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            close();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            activateRelative(key->modifiers().testFlag(Qt::ShiftModifier) ? -1 : 1);
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}
