#pragma once

#include <fpdf_edit.h>
#include <fpdf_formfill.h>
#include <fpdf_progressive.h>
#include <fpdfview.h>

#include <QImage>
#include <QRect>
#include <QString>

#include <functional>
#include <vector>

/// PDFium loaded once more beside the app's own. Each copy has a state of its own, so
/// copies render at the same time, each in one thread.
class PdfiumCopy
{
public:
#define PDFIUM_CALLS(CALL) \
    CALL(FPDF_InitLibraryWithConfig) CALL(FPDF_DestroyLibrary) \
    CALL(FPDF_LoadDocument) CALL(FPDF_CloseDocument) CALL(FPDF_GetFormType) \
    CALL(FPDFDOC_InitFormFillEnvironment) CALL(FPDFDOC_ExitFormFillEnvironment) \
    CALL(FORM_OnBeforeClosePage) CALL(FPDF_FFLDraw) \
    CALL(FPDF_GetPageSizeByIndexF) CALL(FPDF_LoadPage) CALL(FPDF_ClosePage) \
    CALL(FPDFBitmap_Create) CALL(FPDFBitmap_FillRect) CALL(FPDFBitmap_Destroy) \
    CALL(FPDFBitmap_GetBuffer) CALL(FPDFBitmap_GetFormat) CALL(FPDFBitmap_GetStride) \
    CALL(FPDF_RenderPageBitmap_Start) CALL(FPDF_RenderPage_Continue) CALL(FPDF_RenderPage_Close) \
    CALL(FPDFPage_CountObjects) CALL(FPDFPage_GetObject) CALL(FPDFPageObj_GetType) \
    CALL(FPDFFormObj_CountObjects) CALL(FPDFFormObj_GetObject) CALL(FPDFImageObj_GetImagePixelSize)

    struct Calls {
#define CALL(name) decltype(&::name) name { nullptr };
        PDFIUM_CALLS(CALL)
#undef CALL
    };

    PdfiumCopy();
    ~PdfiumCopy();
    PdfiumCopy(const PdfiumCopy &)            = delete;
    PdfiumCopy &operator=(const PdfiumCopy &) = delete;

    bool open(const QString &path, const QString &password);
    void close();
    bool isOpen() const { return m_doc != nullptr; }

    /// The page as PdfiumBackend::renderPageInBackground() gives it without edits.
    QImage render(int page, qreal scale, const QRect &area, const std::function<bool()> &cancelled);
    void   dropPages();

private:
    struct Kept { int index; qreal scale; FPDF_PAGE page; };

    FPDF_PAGE pageAt(int index, qreal scale);
    void      closePage(FPDF_PAGE page);

    void             *m_library { nullptr };
    Calls             m_calls;
    FPDF_DOCUMENT     m_doc     { nullptr };
    FPDF_FORMFILLINFO m_info    {};
    FPDF_FORMHANDLE   m_form    { nullptr };
    std::vector<Kept> m_pages;
};
