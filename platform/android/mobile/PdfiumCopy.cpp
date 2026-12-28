#include "PdfiumCopy.hpp"

#include "PdfiumCopyPart.hpp"

#include <QDebug>

#include <algorithm>

#include <dlfcn.h>
#ifdef Q_OS_ANDROID
#  include <android/dlext.h>
#else
#  include <QFile>
#  include <QTemporaryDir>
#endif

namespace {

constexpr size_t kKeptPages = 2;

void *loadAgain()
{
    // Looked up by name: in a program, unlike a library, its address is that of a stub.
    Dl_info own {};
    if (!dladdr(dlsym(RTLD_DEFAULT, "FPDF_InitLibraryWithConfig"), &own) || !own.dli_fname) return nullptr;
#ifdef Q_OS_ANDROID
    // The code is shared with the app's own, only the 100 KB it writes to are new.
    android_dlextinfo again {};
    again.flags = ANDROID_DLEXT_FORCE_LOAD;
    return android_dlopen_ext(own.dli_fname, RTLD_NOW | RTLD_LOCAL, &again);
#else
    const QTemporaryDir dir;
    const QString copy = dir.filePath(QStringLiteral("pdfium.so"));
    if (!QFile::copy(QString::fromLocal8Bit(own.dli_fname), copy)) return nullptr;
    return dlopen(copy.toLocal8Bit().constData(), RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND);
#endif
}

struct Pause : IFSDK_PAUSE {
    const std::function<bool()> *cancelled { nullptr };
};

FPDF_BOOL needToPause(IFSDK_PAUSE *self)
{
    return (*static_cast<Pause *>(self)->cancelled)();
}

}

PdfiumCopy::PdfiumCopy()
    : m_library(loadAgain())
{
    bool complete = m_library;
#define CALL(name) \
    if (complete) m_calls.name = reinterpret_cast<decltype(m_calls.name)>(dlsym(m_library, #name)); \
    complete = complete && m_calls.name;
    PDFIUM_CALLS(CALL)
#undef CALL
    // Without a state of its own it must not be called beside the app's.
    if (complete && m_calls.FPDF_LoadPage != &::FPDF_LoadPage) {
        FPDF_LIBRARY_CONFIG config {};
        config.version = 2;
        m_calls.FPDF_InitLibraryWithConfig(&config);
        return;
    }
    qWarning() << "PdfiumCopy: not loaded" << dlerror();
    if (m_library) dlclose(m_library);
    m_library = nullptr;
}

PdfiumCopy::~PdfiumCopy()
{
    if (!m_library) return;
    close();
    m_calls.FPDF_DestroyLibrary();
    dlclose(m_library);
}

bool PdfiumCopy::open(const QString &path, const QString &password)
{
    close();
    if (!m_library) return false;
    const QByteArray word = password.toUtf8();
    m_doc = m_calls.FPDF_LoadDocument(path.toUtf8().constData(), word.isEmpty() ? nullptr : word.constData());
    if (!m_doc) return false;
    m_info = {};
    m_info.version = 1;
    if (m_calls.FPDF_GetFormType(m_doc) != FORMTYPE_NONE)
        m_form = m_calls.FPDFDOC_InitFormFillEnvironment(m_doc, &m_info);
    return true;
}

void PdfiumCopy::close()
{
    if (!m_doc) return;
    dropPages();
    if (m_form) m_calls.FPDFDOC_ExitFormFillEnvironment(m_form);
    m_form = nullptr;
    m_calls.FPDF_CloseDocument(m_doc);
    m_doc = nullptr;
}

void PdfiumCopy::dropPages()
{
    for (const Kept &kept : m_pages) closePage(kept.page);
    m_pages.clear();
}

void PdfiumCopy::closePage(FPDF_PAGE page)
{
    if (m_form) m_calls.FORM_OnBeforeClosePage(page, m_form);
    m_calls.FPDF_ClosePage(page);
}

FPDF_PAGE PdfiumCopy::pageAt(int index, qreal scale)
{
    // Kept per scale: a page keeps its images as finely as a render read them.
    const auto it = std::find_if(m_pages.begin(), m_pages.end(), [&](const Kept &kept) {
        return kept.index == index && qFuzzyCompare(kept.scale, scale);
    });
    if (it != m_pages.end()) {
        std::rotate(m_pages.begin(), it, it + 1);
        return m_pages.front().page;
    }
    while (m_pages.size() >= kKeptPages) {
        closePage(m_pages.back().page);
        m_pages.pop_back();
    }
    FPDF_PAGE page = m_calls.FPDF_LoadPage(m_doc, index);
    if (page) m_pages.insert(m_pages.begin(), { index, scale, page });
    return page;
}

QImage PdfiumCopy::render(int page, qreal scale, const QRect &area, const std::function<bool()> &cancelled)
{
    FS_SIZEF points {};
    if (!m_doc || !m_calls.FPDF_GetPageSizeByIndexF(m_doc, page, &points)) return {};
    const QSize px(qRound(qreal(points.width) * scale), qRound(qreal(points.height) * scale));
    const QRect sheet(QPoint(), px);
    const QRect target = area.isEmpty() ? sheet : area.intersected(sheet);
    if (target.isEmpty()) return {};
    FPDF_PAGE pg = pageAt(page, scale);
    if (!pg) return {};

    const PdfiumCopyPart::Frame frame = PdfiumCopyPart::frameFor(m_calls, pg, target, px);
    FPDF_BITMAP bitmap = m_calls.FPDFBitmap_Create(frame.area.width(), frame.area.height(), 0);
    if (!bitmap) return {};
    m_calls.FPDFBitmap_FillRect(bitmap, 0, 0, frame.area.width(), frame.area.height(), 0xFFFFFFFF);

    Pause pause;
    pause.version        = 1;
    pause.NeedToPauseNow = &needToPause;
    pause.user           = nullptr;
    pause.cancelled      = &cancelled;
    int status = m_calls.FPDF_RenderPageBitmap_Start(bitmap, pg, -frame.area.x(), -frame.area.y(),
                                                     px.width(), px.height(), 0, FPDF_ANNOT, &pause);
    while (status == FPDF_RENDER_TOBECONTINUED && !cancelled())
        status = m_calls.FPDF_RenderPage_Continue(pg, &pause);
    m_calls.FPDF_RenderPage_Close(pg);

    QImage image;
    if (status == FPDF_RENDER_DONE) {
        if (m_form)
            m_calls.FPDF_FFLDraw(m_form, bitmap, pg, -frame.area.x(), -frame.area.y(),
                                 px.width(), px.height(), 0, FPDF_ANNOT);
        image = PdfiumCopyPart::cut(m_calls, bitmap, frame, target.size());
    }
    m_calls.FPDFBitmap_Destroy(bitmap);
    return image;
}
