#ifndef PDFX_CONTAINER_H
#define PDFX_CONTAINER_H

#include <string>
#include <vector>
#include <memory>
#include <stdexcept>
#include <cstdint>

namespace pdfx {

/// PDFXContainer opens and parses a .pdfx file (a ZIP container with a specific
/// magic-byte header). It extracts the archive to a temporary directory, parses
/// manifest.json, loads per-page .pdfxp descriptors from the spine, and optionally
/// loads accessibility/overlays.json for colour overlay profiles.
class PDFXContainer {
public:
    // -------------------------------------------------------------------------
    // Public data types
    // -------------------------------------------------------------------------

    /// Information about a single page derived from its .pdfxp descriptor.
    struct PageInfo {
        double      widthPt;            // page width in PDF points
        double      heightPt;           // page height in PDF points
        std::string vectorContentPath;  // absolute path to the PDF (stream or full PDF)
        std::string pageId;             // unique page identifier from the manifest
        int         pageIndex = 0;      // 0-based page index within vectorContentPath
    };

    /// A named colour overlay profile loaded from accessibility/overlays.json.
    struct OverlayProfile {
        std::string id;
        std::string name;
        uint8_t     r;          // red component 0-255
        uint8_t     g;          // green component 0-255
        uint8_t     b;          // blue component 0-255
        float       opacity;    // 0.0 - 1.0
        std::string blendMode;  // "multiply" | "screen" | "normal"
    };

    // -------------------------------------------------------------------------
    // Factory
    // -------------------------------------------------------------------------

    /// Opens a .pdfx archive at the given filesystem path.
    /// Validates magic bytes, extracts the ZIP to a temp directory, parses the
    /// manifest, loads all page descriptors and overlay profiles.
    ///
    /// Throws std::runtime_error on any failure (file not found, bad magic,
    /// corrupt archive, malformed JSON, missing required manifest fields).
    static std::unique_ptr<PDFXContainer> open(const std::string& path);

    /// Opens a plain PDF file as a read-only PDFXContainer.
    /// Each PDF page is mapped to a PageInfo with vectorContentPath = path
    /// and pageIndex = the 0-based page number.  No overlay profiles are loaded.
    ///
    /// Throws std::runtime_error on any failure (file not found, MuPDF error).
    static std::unique_ptr<PDFXContainer> openPDF(const std::string& path);

    // -------------------------------------------------------------------------
    // Accessors
    // -------------------------------------------------------------------------

    /// Returns the number of pages in the document spine.
    int pageCount() const;

    /// Returns page metadata for the given zero-based page index.
    /// Throws std::out_of_range if pageIndex is out of bounds.
    PageInfo pageInfo(int pageIndex) const;

    /// Returns all overlay profiles parsed from accessibility/overlays.json.
    /// Returns an empty vector if the file was not present in the archive.
    std::vector<OverlayProfile> overlayProfiles() const;

    // -------------------------------------------------------------------------
    // Lifecycle
    // -------------------------------------------------------------------------

    ~PDFXContainer();

    // Non-copyable; move is allowed.
    PDFXContainer(const PDFXContainer&)            = delete;
    PDFXContainer& operator=(const PDFXContainer&) = delete;
    PDFXContainer(PDFXContainer&&)                 = default;
    PDFXContainer& operator=(PDFXContainer&&)      = default;

private:
    // Private constructor - use open() factory.
    PDFXContainer() = default;

    // Root of the extracted archive in the system temp directory.
    std::string m_extractedRoot;

    // Parsed page spine - one entry per page, in reading order.
    std::vector<PageInfo> m_spine;

    // Parsed overlay profiles (may be empty).
    std::vector<OverlayProfile> m_overlayProfiles;
};

} // namespace pdfx

#endif // PDFX_CONTAINER_H
