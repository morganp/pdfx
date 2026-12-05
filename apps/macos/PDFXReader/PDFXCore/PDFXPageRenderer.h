#ifndef PDFX_PAGE_RENDERER_H
#define PDFX_PAGE_RENDERER_H

#include <string>
#include <vector>
#include <cstdint>
#include <stdexcept>

// Forward-declare MuPDF types so consumers of this header do not need to pull
// in the full MuPDF headers.
typedef struct fz_context  fz_context;
typedef struct fz_document fz_document;

namespace pdfx {

/// PDFXPageRenderer rasterises a single-page PDF using MuPDF's C API.
///
/// Each instance owns its own fz_context and fz_document.  Instances are not
/// thread-safe; create one renderer per thread or protect access with a mutex.
class PDFXPageRenderer {
public:
    // -------------------------------------------------------------------------
    // Public data types
    // -------------------------------------------------------------------------

    /// The output of a rasterise operation: raw RGBA pixels and the pixel
    /// dimensions of the rendered image.
    struct RenderResult {
        std::vector<uint8_t> rgba;   // interleaved R G B A bytes, row-major
        int                  width;  // pixel width
        int                  height; // pixel height
    };

    // -------------------------------------------------------------------------
    // Lifecycle
    // -------------------------------------------------------------------------

    /// Opens the PDF at pdfStreamPath with MuPDF.
    /// pageIndex selects which page to render (0-based); defaults to 0.
    /// Throws std::runtime_error if MuPDF cannot open the file, if the
    /// document contains no pages, or if pageIndex is out of range.
    explicit PDFXPageRenderer(const std::string& pdfStreamPath, int pageIndex = 0);

    /// Releases the MuPDF document and context.
    ~PDFXPageRenderer();

    // Non-copyable (fz_context is not cheaply sharable).
    PDFXPageRenderer(const PDFXPageRenderer&)            = delete;
    PDFXPageRenderer& operator=(const PDFXPageRenderer&) = delete;

    // Movable.
    PDFXPageRenderer(PDFXPageRenderer&&)            = default;
    PDFXPageRenderer& operator=(PDFXPageRenderer&&) = default;

    // -------------------------------------------------------------------------
    // Rendering
    // -------------------------------------------------------------------------

    /// Rasterises the page to RGBA pixels at the requested pixel dimensions.
    ///
    /// The page content is scaled uniformly to fit inside (targetWidth,
    /// targetHeight) while preserving the PDF aspect ratio; the result buffer
    /// will always be exactly targetWidth * targetHeight * 4 bytes with
    /// letterbox/pillarbox padding filled with white.
    ///
    /// Throws std::runtime_error on any MuPDF error.
    RenderResult render(int targetWidth, int targetHeight) const;

    // -------------------------------------------------------------------------
    // Page geometry
    // -------------------------------------------------------------------------

    /// Width of the PDF page in PDF points (1 pt = 1/72 inch).
    double pageWidthPt() const;

    /// Height of the PDF page in PDF points.
    double pageHeightPt() const;

private:
    fz_context*  m_ctx      = nullptr;
    fz_document* m_doc      = nullptr;
    int          m_pageIndex = 0;
    double       m_widthPt  = 0.0;
    double       m_heightPt = 0.0;
};

} // namespace pdfx

#endif // PDFX_PAGE_RENDERER_H
