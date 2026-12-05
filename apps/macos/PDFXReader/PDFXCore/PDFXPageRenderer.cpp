#include "PDFXPageRenderer.h"

// MuPDF C API
#include <mupdf/fitz.h>

#include <cstring>
#include <stdexcept>
#include <string>

namespace pdfx {

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

PDFXPageRenderer::PDFXPageRenderer(const std::string& pdfStreamPath, int pageIndex) {
    m_pageIndex = pageIndex;
    // Create a MuPDF context with the default allocator and no store limit.
    m_ctx = fz_new_context(nullptr, nullptr, FZ_STORE_UNLIMITED);
    if (!m_ctx) {
        throw std::runtime_error("fz_new_context failed - out of memory");
    }

    // Register all built-in document handlers (PDF, XPS, EPUB, ...).
    fz_try(m_ctx) {
        fz_register_document_handlers(m_ctx);
    }
    fz_catch(m_ctx) {
        fz_drop_context(m_ctx);
        m_ctx = nullptr;
        throw std::runtime_error(
            std::string("fz_register_document_handlers failed: ")
            + fz_caught_message(m_ctx));
    }

    // Open the PDF document.
    fz_try(m_ctx) {
        m_doc = fz_open_document(m_ctx, pdfStreamPath.c_str());
    }
    fz_catch(m_ctx) {
        fz_drop_context(m_ctx);
        m_ctx = nullptr;
        throw std::runtime_error(
            std::string("fz_open_document failed for '")
            + pdfStreamPath + "': "
            + fz_caught_message(m_ctx));
    }

    // Verify the document has at least one page.
    int count = 0;
    fz_try(m_ctx) {
        count = fz_count_pages(m_ctx, m_doc);
    }
    fz_catch(m_ctx) {
        fz_drop_document(m_ctx, m_doc);
        fz_drop_context(m_ctx);
        m_doc = nullptr;
        m_ctx = nullptr;
        throw std::runtime_error(
            std::string("fz_count_pages failed: ")
            + fz_caught_message(m_ctx));
    }

    if (count < 1) {
        fz_drop_document(m_ctx, m_doc);
        fz_drop_context(m_ctx);
        m_doc = nullptr;
        m_ctx = nullptr;
        throw std::runtime_error(
            "PDF document contains no pages: " + pdfStreamPath);
    }

    if (m_pageIndex < 0 || m_pageIndex >= count) {
        fz_drop_document(m_ctx, m_doc);
        fz_drop_context(m_ctx);
        m_doc = nullptr;
        m_ctx = nullptr;
        throw std::runtime_error(
            "pageIndex " + std::to_string(m_pageIndex)
            + " out of range [0, " + std::to_string(count) + "): "
            + pdfStreamPath);
    }

    // Read the target page bounds to cache the page dimensions.
    fz_page* page = nullptr;
    fz_try(m_ctx) {
        page = fz_load_page(m_ctx, m_doc, m_pageIndex);
    }
    fz_catch(m_ctx) {
        fz_drop_document(m_ctx, m_doc);
        fz_drop_context(m_ctx);
        m_doc = nullptr;
        m_ctx = nullptr;
        throw std::runtime_error(
            std::string("fz_load_page(0) failed: ")
            + fz_caught_message(m_ctx));
    }

    fz_rect bounds = fz_empty_rect;
    fz_try(m_ctx) {
        bounds = fz_bound_page(m_ctx, page);
    }
    fz_catch(m_ctx) {
        // Non-fatal - leave dimensions at zero.
    }
    fz_drop_page(m_ctx, page);

    m_widthPt  = static_cast<double>(bounds.x1 - bounds.x0);
    m_heightPt = static_cast<double>(bounds.y1 - bounds.y0);
}

// ---------------------------------------------------------------------------
// Destructor
// ---------------------------------------------------------------------------

PDFXPageRenderer::~PDFXPageRenderer() {
    if (m_doc && m_ctx) {
        fz_drop_document(m_ctx, m_doc);
        m_doc = nullptr;
    }
    if (m_ctx) {
        fz_drop_context(m_ctx);
        m_ctx = nullptr;
    }
}

// ---------------------------------------------------------------------------
// render()
// ---------------------------------------------------------------------------

PDFXPageRenderer::RenderResult
PDFXPageRenderer::render(int targetWidth, int targetHeight) const {
    if (targetWidth <= 0 || targetHeight <= 0) {
        throw std::runtime_error("render(): targetWidth and targetHeight must be > 0");
    }

    // Compute a uniform scale that fits the page inside the target rect.
    double scaleX = static_cast<double>(targetWidth)  / m_widthPt;
    double scaleY = static_cast<double>(targetHeight) / m_heightPt;
    double scale  = (scaleX < scaleY) ? scaleX : scaleY;

    int renderW = static_cast<int>(m_widthPt  * scale + 0.5);
    int renderH = static_cast<int>(m_heightPt * scale + 0.5);

    // Clamp to target dimensions to avoid off-by-one overflows.
    if (renderW > targetWidth)  renderW = targetWidth;
    if (renderH > targetHeight) renderH = targetHeight;

    fz_matrix ctm = fz_scale(static_cast<float>(scale), static_cast<float>(scale));

    fz_colorspace* cs = fz_device_rgb(m_ctx);

    fz_page*   page  = nullptr;
    fz_pixmap* pix   = nullptr;

    fz_try(m_ctx) {
        page = fz_load_page(m_ctx, m_doc, m_pageIndex);
    }
    fz_catch(m_ctx) {
        throw std::runtime_error(
            std::string("render() fz_load_page failed: ")
            + fz_caught_message(m_ctx));
    }

    fz_try(m_ctx) {
        // Create an RGBA pixmap at the computed dimensions.
        fz_rect pageRect = fz_transform_rect(fz_bound_page(m_ctx, page), ctm);
        fz_irect bbox    = fz_round_rect(pageRect);

        // Use alpha channel so we can detect transparent areas.
        pix = fz_new_pixmap_with_bbox(m_ctx, cs, bbox, nullptr, 1);
        fz_clear_pixmap_with_value(m_ctx, pix, 0xFF); // white background

        fz_device* dev = fz_new_draw_device(m_ctx, ctm, pix);
        fz_try(m_ctx) {
            fz_run_page(m_ctx, page, dev, ctm, nullptr);
        }
        fz_always(m_ctx) {
            fz_close_device(m_ctx, dev);
            fz_drop_device(m_ctx, dev);
        }
        fz_catch(m_ctx) {
            fz_drop_pixmap(m_ctx, pix);
            fz_drop_page(m_ctx, page);
            throw std::runtime_error(
                std::string("render() fz_run_page failed: ")
                + fz_caught_message(m_ctx));
        }
    }
    fz_catch(m_ctx) {
        if (pix)  fz_drop_pixmap(m_ctx, pix);
        if (page) fz_drop_page(m_ctx, page);
        throw std::runtime_error(
            std::string("render() pixmap creation failed: ")
            + fz_caught_message(m_ctx));
    }

    // Copy pixmap samples into a flat RGBA vector.
    // MuPDF RGBA pixmap: n=4, samples = { R, G, B, A } per pixel, row-major.
    const int pixW   = fz_pixmap_width(m_ctx, pix);
    const int pixH   = fz_pixmap_height(m_ctx, pix);
    const int stride = fz_pixmap_stride(m_ctx, pix);
    const unsigned char* samples = fz_pixmap_samples(m_ctx, pix);

    // Allocate the output buffer (targetWidth * targetHeight * 4 RGBA bytes)
    // filled with white so letterbox/pillarbox areas are opaque white.
    const int outStride = targetWidth * 4;
    RenderResult result;
    result.width  = targetWidth;
    result.height = targetHeight;
    result.rgba.assign(static_cast<size_t>(targetWidth) * static_cast<size_t>(targetHeight) * 4, 0xFF);

    // Centre the rendered content inside the output buffer.
    int offsetX = (targetWidth  - pixW) / 2;
    int offsetY = (targetHeight - pixH) / 2;
    if (offsetX < 0) offsetX = 0;
    if (offsetY < 0) offsetY = 0;

    for (int row = 0; row < pixH && (row + offsetY) < targetHeight; ++row) {
        const unsigned char* src = samples + row * stride;
        uint8_t*             dst = result.rgba.data()
                                   + static_cast<size_t>(row + offsetY) * outStride
                                   + static_cast<size_t>(offsetX) * 4;
        const int copyW = (pixW + offsetX <= targetWidth) ? pixW : (targetWidth - offsetX);
        std::memcpy(dst, src, static_cast<size_t>(copyW) * 4);
    }

    fz_drop_pixmap(m_ctx, pix);
    fz_drop_page(m_ctx, page);

    return result;
}

// ---------------------------------------------------------------------------
// Geometry accessors
// ---------------------------------------------------------------------------

double PDFXPageRenderer::pageWidthPt() const  { return m_widthPt; }
double PDFXPageRenderer::pageHeightPt() const { return m_heightPt; }

} // namespace pdfx
