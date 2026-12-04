#pragma once

#include <QString>

#include <memory>

#include "engine/document/DocumentWorker.hpp"
#include "engine/document/PdfBackend.hpp"
#include "engine/edit/ContentModel.hpp"
#include "engine/render/PdfRenderer.hpp"

/// Owns the backend and derived services for the open document.
class DocumentSource
{
public:
    DocumentSource();
    ~DocumentSource();

    DocumentSource(const DocumentSource &)            = delete;
    DocumentSource &operator=(const DocumentSource &) = delete;

    using PasswordAsker = PdfBackend::PasswordAsker;

    QString contentPath() const { return m_contentPath; }
    void    setContentPath(const QString &path) { m_contentPath = path; }

    int  pageCount() const { return m_pageCount; }
    void setPageCount(int count) { m_pageCount = count; }

    bool open(const QString &path, const PasswordAsker &ask);

    void close();

    PdfBackend  *backend()  const { return m_backend.get(); }
    PdfRenderer *renderer() const { return m_renderer; }
    DocumentWorker *worker() const { return m_worker.get(); }

    ContentProvider *contentProvider() const { return m_contentProvider.get(); }
    void setContentProvider(std::unique_ptr<ContentProvider> provider)
    { m_contentProvider = std::move(provider); }
    void clearContentProvider() { m_contentProvider.reset(); }

    void resetContentProvider();

private:
    QString m_contentPath;
    int     m_pageCount { 0 };

    std::unique_ptr<ContentProvider> m_contentProvider;
    PdfRenderer                     *m_renderer { nullptr };
    std::unique_ptr<PdfBackend>      m_backend;
    std::unique_ptr<DocumentWorker>  m_worker;
};
