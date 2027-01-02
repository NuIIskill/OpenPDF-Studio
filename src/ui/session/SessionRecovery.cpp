#include "ui/session/SessionRecovery.hpp"

#include "engine/historymanager/DocumentHistory.hpp"
#include "engine/historymanager/HistoryArchive.hpp"
#include "ui/DocumentView.hpp"

#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QStringList>
#include <QTimer>

#include <algorithm>

namespace {

constexpr int kTickMs     = 5000;
constexpr int kSettleMs   = 5000;
constexpr int kMinApartMs = 30000;
constexpr int kArchiveMs  = 500;

QString displayName(const SessionStore::OpenDocument &doc)
{
    if (!doc.target.isEmpty()) return QFileInfo(doc.target).fileName();
    return SessionRecovery::tr("Untitled");
}

}

SessionRecovery::SessionRecovery(QWidget *parent)
    : QObject(parent)
    , m_parent(parent)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(kTickMs);
    connect(m_timer, &QTimer::timeout, this, &SessionRecovery::tick);
    // The change log is small next to the document and is all a restore needs,
    // so it follows every change at once.
    m_archiveTimer = new QTimer(this);
    m_archiveTimer->setSingleShot(true);
    m_archiveTimer->setInterval(kArchiveMs);
    connect(m_archiveTimer, &QTimer::timeout, this, &SessionRecovery::writeArchives);
#ifdef OPENPDF_MOBILE
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        SessionStore::setAway(state != Qt::ApplicationActive);
        syncManifest();
    });
    // What was typed is taken over as the app is left, and no timer runs from then on.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this,
            [this] { if (m_active) writeArchives(); }, Qt::QueuedConnection);
#endif
}

SessionRecovery::~SessionRecovery()
{
    finish();
}

QList<SessionStore::OpenDocument> SessionRecovery::offerAbandonedDocuments()
{
    const QList<SessionStore::OpenDocument> abandoned =
        SessionStore::takeAbandonedDocuments();
#ifdef OPENPDF_MOBILE
    // Ended by Android in the background it goes on where the user left it. After a
    // crash it asks, so that a document that is to blame can be left out.
    if (abandoned.isEmpty() || !SessionStore::lastCrashed()) {
        SessionStore::forgetAbandonedDocuments();
        return abandoned;
    }
#else
    if (abandoned.isEmpty()) return {};
#endif

    QStringList names;
    for (const SessionStore::OpenDocument &doc : abandoned) {
        const QString name = displayName(doc);
        names.append(doc.dirty ? tr("%1 (unsaved changes)").arg(name) : name);
    }

    QMessageBox box(m_parent);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Restore Session"));
    box.setText(tr("OpenPDF Studio did not shut down properly last time."));
    box.setInformativeText(tr("Restore the documents that were open?"));
#ifdef OPENPDF_MOBILE
    box.setInformativeText(names.join(QLatin1Char('\n')) + QStringLiteral("\n\n")
                           + box.informativeText());
#else
    box.setDetailedText(names.join(QLatin1Char('\n')));
#endif
    QPushButton *restore = box.addButton(tr("Restore"), QMessageBox::AcceptRole);
    box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    box.setDefaultButton(restore);
    box.setEscapeButton(restore);
    box.exec();
#ifdef OPENPDF_MOBILE
    SessionStore::forgetAbandonedDocuments();
#endif

    if (box.clickedButton() != restore) {
        for (const SessionStore::OpenDocument &doc : abandoned) discard(doc);
        return {};
    }
    return abandoned;
}

void SessionRecovery::discard(const SessionStore::OpenDocument &doc)
{
    SessionStore::discard(doc.content);
    HistoryArchive::discard(doc.history);
}

void SessionRecovery::begin()
{
    if (m_active) return;
    if (!SessionStore::beginSession()) {
        qWarning() << "SessionRecovery: no session record, a crash cannot be recovered";
        return;
    }
    m_active = true;
    syncManifest();
    m_timer->start();
}

void SessionRecovery::watch(DocumentView *view)
{
    if (!view || m_views.contains(view)) return;
    m_views.append(view);

    connect(view->history(), &DocumentHistory::changed, this,
            [this, view] { noteChange(view); });
    connect(view, &DocumentView::fileOpened, this,
            [this, view] { dropCopy(view); });
#ifdef OPENPDF_MOBILE
    connect(view, &DocumentView::fileOpened, this, &SessionRecovery::syncManifest, Qt::QueuedConnection);
#endif
    connect(view, &QObject::destroyed, this, [this, view] {
        m_views.removeAll(view);
        dropCopy(view);
    });
}

void SessionRecovery::forget(DocumentView *view)
{
    if (!view) return;
    dropCopy(view);
    m_views.removeAll(view);
    syncManifest();
}

void SessionRecovery::finish()
{
    m_timer->stop();
    m_archiveTimer->stop();
    for (auto it = m_copies.cbegin(); it != m_copies.cend(); ++it) {
        SessionStore::discard(it.value().path);
        SessionStore::discard(it.value().writing);
        SessionStore::discardSnapshot(it.value().archive);
    }
    m_copies.clear();
    if (m_active) SessionStore::endSession();
    m_active = false;
}

void SessionRecovery::noteChange(DocumentView *view)
{
    Copy &copy = m_copies[view];
    copy.stale        = true;
    copy.archiveStale = true;
    copy.changedAt    = QDateTime::currentMSecsSinceEpoch();
    if (m_active) m_archiveTimer->start();
}

void SessionRecovery::writeArchives()
{
    for (DocumentView *view : std::as_const(m_views)) {
        const auto it = m_copies.find(view);
        if (it == m_copies.end() || !it->archiveStale) continue;
        if (view->pageCount() <= 0 || view->history()->count() <= 1) continue;
        if (writeArchive(view, *it)) it->archiveStale = false;
    }
    syncManifest();
}

void SessionRecovery::dropCopy(DocumentView *view)
{
    const auto it = m_copies.constFind(view);
    if (it == m_copies.cend()) return;
    SessionStore::discard(it.value().path);
    SessionStore::discard(it.value().writing);
    SessionStore::discardSnapshot(it.value().archive);
    m_copies.erase(it);
}

void SessionRecovery::tick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    for (DocumentView *view : std::as_const(m_views)) {
        const bool dirty    = view->hasUnsavedEdits();
        const bool timeline = view->history()->count() > 1;
        if (view->pageCount() <= 0 || (!dirty && !timeline)) {
            dropCopy(view);
            continue;
        }

        auto it = m_copies.find(view);
        if (it == m_copies.end())
            it = m_copies.insert(view, Copy { QString(), QString(), true, now, 0, QString(), true });
        if (!it->stale || !it->writing.isEmpty()) continue;
        if (now - it->changedAt < kSettleMs) continue;
        if (it->writtenAt != 0 && now - it->writtenAt < kMinApartMs) continue;

        Copy &copy = *it;
        copy.writtenAt = now;
        if (dirty) {
            writeContent(view, copy);
            continue;
        }
        SessionStore::discard(copy.path);
        copy.path.clear();
        writeRest(view, copy, copy.changedAt);
    }

    syncManifest();
}

void SessionRecovery::writeContent(DocumentView *view, Copy &copy)
{
    const bool fresh = copy.path.isEmpty();
    const QString path = fresh
        ? SessionStore::newWorkingFile(view->currentFile().isEmpty() ? view->contentFile()
                                                                     : view->currentFile())
        : copy.path;
    if (path.isEmpty()) return;

    // Writing a large document takes seconds, so it runs on the view's worker
    // and the rest of the copy follows when it is done.
    copy.writing = path;
    const qint64 changedAt = copy.changedAt;
    const QPointer<SessionRecovery> self(this);
    view->writeRecoveryCopyInBackground(path, [self, view, path, fresh, changedAt](bool ok) {
        if (self) self->contentWritten(view, path, fresh, changedAt, ok);
    });
}

void SessionRecovery::contentWritten(DocumentView *view, const QString &path, bool fresh,
                                     qint64 changedAt, bool ok)
{
    const auto it = m_copies.find(view);
    if (it == m_copies.end() || it->writing != path) {
        SessionStore::discard(path);
        return;
    }
    it->writing.clear();
    if (!ok) {
        qWarning() << "SessionRecovery: could not write" << path;
        if (fresh) SessionStore::discard(path);
        return;
    }
    it->path = path;
    writeRest(view, *it, changedAt);
    syncManifest();
}

void SessionRecovery::writeRest(DocumentView *view, Copy &copy, qint64 changedAt)
{
    if (view->history()->count() > 1) {
        if (!writeArchive(view, copy)) return;
        copy.archiveStale = false;
    } else {
        SessionStore::discardSnapshot(copy.archive);
        copy.archive.clear();
    }
    copy.stale = copy.changedAt != changedAt;
}

bool SessionRecovery::writeArchive(DocumentView *view, Copy &copy)
{
    const bool fresh = copy.archive.isEmpty();
    const QString path = fresh ? SessionStore::newArchiveFile(view->contentFile()) : copy.archive;
    if (path.isEmpty()) return false;

    if (!view->writeTimeline(path)) {
        qWarning() << "SessionRecovery: could not write" << path;
        if (fresh) SessionStore::discardSnapshot(path);
        return false;
    }
    copy.archive = path;
    return true;
}

void SessionRecovery::syncManifest()
{
    if (!m_active) return;

    QList<SessionStore::OpenDocument> documents;
    for (DocumentView *view : std::as_const(m_views)) {
        if (view->pageCount() <= 0) continue;

        SessionStore::OpenDocument doc;
        doc.target  = view->currentFile();
        doc.content = m_copies.value(view).path;
        doc.history = m_copies.value(view).archive;
        doc.page    = view->currentPage();
        doc.dirty   = view->hasUnsavedEdits();
#ifdef OPENPDF_MOBILE
        doc.front   = view->isVisibleTo(view->window());
        // Not looked at since it was restored, it still has to go there.
        if (const QVariant page = view->property("resumePage"); page.isValid()) doc.page = page.toInt();
#endif
        if (doc.target.isEmpty() && doc.content.isEmpty() && doc.history.isEmpty()) continue;
        documents.append(doc);
    }
    SessionStore::updateSession(documents);
}
