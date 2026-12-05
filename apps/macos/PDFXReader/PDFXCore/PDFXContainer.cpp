#include "PDFXContainer.h"

#include <mupdf/fitz.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstring>
#include <cassert>

namespace pdfx {

namespace fs = std::filesystem;
using json   = nlohmann::json;

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

// Content stored inside the "pdfx.magic" ZIP entry.
static constexpr uint8_t kMagic[]   = { 'P', 'D', 'F', 'X', 0x01 };
static constexpr size_t  kMagicSize = sizeof(kMagic);

// ZIP local file header signature - the first four bytes of any .zip file.
static constexpr uint8_t kZipMagic[]  = { 0x50, 0x4B, 0x03, 0x04 };
static constexpr size_t  kZipMagicSz  = sizeof(kZipMagic);

/// Verifies that the file begins with a standard ZIP local-file-header
/// signature (PK\x03\x04).  This is a quick sanity check before we hand
/// the path to the full MuPDF ZIP reader.
static bool checkZipMagic(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    uint8_t buf[kZipMagicSz] = {};
    f.read(reinterpret_cast<char*>(buf), static_cast<std::streamsize>(kZipMagicSz));
    return f.gcount() == static_cast<std::streamsize>(kZipMagicSz)
        && std::memcmp(buf, kZipMagic, kZipMagicSz) == 0;
}

/// Converts a CSS-style hex colour string ("#RRGGBB" or "#RGB") to r/g/b bytes.
/// Throws std::runtime_error if the format is unrecognised.
static void parseHexColor(const std::string& hex, uint8_t& r, uint8_t& g, uint8_t& b) {
    if (hex.empty() || hex[0] != '#') {
        throw std::runtime_error("Overlay colour is not a hex string: " + hex);
    }
    const std::string digits = hex.substr(1);
    if (digits.size() == 6) {
        unsigned long val = std::stoul(digits, nullptr, 16);
        r = static_cast<uint8_t>((val >> 16) & 0xFF);
        g = static_cast<uint8_t>((val >>  8) & 0xFF);
        b = static_cast<uint8_t>( val        & 0xFF);
    } else if (digits.size() == 3) {
        unsigned long val = std::stoul(digits, nullptr, 16);
        uint8_t rn = static_cast<uint8_t>((val >> 8) & 0xF);
        uint8_t gn = static_cast<uint8_t>((val >> 4) & 0xF);
        uint8_t bn = static_cast<uint8_t>( val        & 0xF);
        r = static_cast<uint8_t>(rn | (rn << 4));
        g = static_cast<uint8_t>(gn | (gn << 4));
        b = static_cast<uint8_t>(bn | (bn << 4));
    } else {
        throw std::runtime_error("Unrecognised hex colour format: " + hex);
    }
}

/// Returns a unique temporary directory path for a given archive path.
static fs::path makeTempDir(const std::string& sourcePath) {
    fs::path tmp = fs::temp_directory_path();
    std::string stem = fs::path(sourcePath).stem().string();
    std::size_t h    = std::hash<std::string>{}(sourcePath);
    std::ostringstream oss;
    oss << "pdfx_" << stem << "_" << std::hex << h;
    return tmp / oss.str();
}

/// Returns true if the ZIP entry name is safe to extract (no path traversal).
static bool isSafeEntryName(const std::string& name) {
    if (name.empty()) return false;
    // Reject absolute paths and any component that is ".."
    if (name[0] == '/') return false;
    std::istringstream ss(name);
    std::string component;
    while (std::getline(ss, component, '/')) {
        if (component == "..") return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// ZIP extraction using MuPDF's fz_archive API
// ---------------------------------------------------------------------------

/// Extracts all entries from the ZIP at zipPath into destDir.
/// Also verifies that the "pdfx.magic" entry contains the expected magic bytes.
/// Throws std::runtime_error on failure.
static void extractZip(const std::string& zipPath, const fs::path& destDir) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) {
        throw std::runtime_error("fz_new_context failed");
    }

    fz_archive* arch = nullptr;

    // Open the ZIP archive.
    fz_try(ctx) {
        arch = fz_open_zip_archive(ctx, zipPath.c_str());
    }
    fz_catch(ctx) {
        fz_drop_context(ctx);
        throw std::runtime_error(
            std::string("Cannot open ZIP archive: ") + fz_caught_message(ctx));
    }

    // Verify "pdfx.magic" entry content.
    {
        fz_buffer* magicBuf = fz_try_read_archive_entry(ctx, arch, "pdfx.magic");
        if (!magicBuf) {
            fz_drop_archive(ctx, arch);
            fz_drop_context(ctx);
            throw std::runtime_error(
                "Not a PDFX archive: missing 'pdfx.magic' entry in " + zipPath);
        }
        bool ok = (magicBuf->len >= kMagicSize
                   && std::memcmp(magicBuf->data, kMagic, kMagicSize) == 0);
        fz_drop_buffer(ctx, magicBuf);
        if (!ok) {
            fz_drop_archive(ctx, arch);
            fz_drop_context(ctx);
            throw std::runtime_error(
                "Invalid PDFX magic bytes in 'pdfx.magic' entry: " + zipPath);
        }
    }

    // Enumerate and extract all entries.
    int count = fz_count_archive_entries(ctx, arch);
    for (int i = 0; i < count; ++i) {
        const char* rawName = fz_list_archive_entry(ctx, arch, i);
        if (!rawName) continue;

        std::string name(rawName);

        // Skip directory-only entries.
        if (!name.empty() && name.back() == '/') continue;

        // Reject unsafe paths.
        if (!isSafeEntryName(name)) continue;

        fs::path destPath = destDir / name;

        // Create parent directories.
        std::error_code ec;
        fs::create_directories(destPath.parent_path(), ec);
        if (ec) continue; // skip if we can't create the directory

        // Read the entry bytes.
        fz_buffer* buf = nullptr;
        fz_try(ctx) {
            buf = fz_read_archive_entry(ctx, arch, rawName);
        }
        fz_catch(ctx) {
            // Skip unreadable entries - not fatal for the whole extraction.
            continue;
        }

        // Write bytes to disk.
        {
            std::ofstream out(destPath, std::ios::binary);
            if (out && buf->len > 0) {
                out.write(reinterpret_cast<const char*>(buf->data),
                          static_cast<std::streamsize>(buf->len));
            }
        }
        fz_drop_buffer(ctx, buf);
    }

    fz_drop_archive(ctx, arch);
    fz_drop_context(ctx);
}

// ---------------------------------------------------------------------------
// PDFXContainer::open
// ---------------------------------------------------------------------------

std::unique_ptr<PDFXContainer> PDFXContainer::open(const std::string& path) {
    // 1. Verify the file exists and is a regular file.
    if (!fs::exists(path)) {
        throw std::runtime_error("File not found: " + path);
    }
    if (!fs::is_regular_file(path)) {
        throw std::runtime_error("Path is not a regular file: " + path);
    }

    // 2. Quick ZIP magic-byte check (PK\x03\x04).
    if (!checkZipMagic(path)) {
        throw std::runtime_error(
            "File does not have a ZIP signature (expected PK\\x03\\x04): " + path);
    }

    // 3. Determine the extraction root.
    fs::path extractRoot = makeTempDir(path);

    // 4. Extract the ZIP into extractRoot (skips if already extracted).
    //    extractZip also verifies the embedded pdfx.magic entry.
    if (!fs::exists(extractRoot / "manifest.json")) {
        extractZip(path, extractRoot);
    }

    // 5. Parse manifest.json.
    fs::path manifestPath = extractRoot / "manifest.json";
    if (!fs::exists(manifestPath)) {
        throw std::runtime_error(
            "manifest.json not found after extraction of: " + path);
    }

    auto container             = std::unique_ptr<PDFXContainer>(new PDFXContainer());
    container->m_extractedRoot = extractRoot.string();

    {
        std::ifstream mf(manifestPath);
        if (!mf) {
            throw std::runtime_error("Cannot open manifest.json");
        }
        json manifest;
        try {
            mf >> manifest;
        } catch (const json::exception& e) {
            throw std::runtime_error(
                std::string("manifest.json parse error: ") + e.what());
        }

        // 6. Load spine entries.
        const auto& spine = manifest.at("spine");
        for (const auto& entry : spine) {
            const std::string pageId        = entry.at("id").get<std::string>();
            const std::string descriptorRel = entry.at("descriptor").get<std::string>();

            fs::path descriptorPath = extractRoot / descriptorRel;
            if (!fs::exists(descriptorPath)) {
                throw std::runtime_error(
                    "Page descriptor not found: " + descriptorPath.string());
            }

            std::ifstream df(descriptorPath);
            if (!df) {
                throw std::runtime_error(
                    "Cannot open page descriptor: " + descriptorPath.string());
            }
            json desc;
            try {
                df >> desc;
            } catch (const json::exception& e) {
                throw std::runtime_error(
                    std::string("Page descriptor parse error (")
                    + descriptorPath.string() + "): " + e.what());
            }

            PageInfo info;
            info.pageId            = pageId;
            info.widthPt           = desc.at("widthPt").get<double>();
            info.heightPt          = desc.at("heightPt").get<double>();
            const std::string vRel = desc.at("vectorContent").get<std::string>();
            info.vectorContentPath = (extractRoot / vRel).string();

            container->m_spine.push_back(std::move(info));
        }
    }

    // 7. Load accessibility/overlays.json (optional).
    fs::path overlaysPath = extractRoot / "accessibility" / "overlays.json";
    if (fs::exists(overlaysPath)) {
        std::ifstream of(overlaysPath);
        if (!of) {
            throw std::runtime_error("Cannot open overlays.json");
        }
        json overlaysJson;
        try {
            of >> overlaysJson;
        } catch (const json::exception& e) {
            throw std::runtime_error(
                std::string("overlays.json parse error: ") + e.what());
        }

        for (const auto& entry : overlaysJson.at("profiles")) {
            OverlayProfile p;
            p.id        = entry.at("id").get<std::string>();
            p.name      = entry.at("name").get<std::string>();
            p.opacity   = entry.value("opacity", 1.0f);
            p.blendMode = entry.value("blendMode", std::string("multiply"));

            const std::string hex = entry.at("color").get<std::string>();
            parseHexColor(hex, p.r, p.g, p.b);

            container->m_overlayProfiles.push_back(std::move(p));
        }
    }

    return container;
}

// ---------------------------------------------------------------------------
// PDFXContainer::openPDF
// ---------------------------------------------------------------------------

std::unique_ptr<PDFXContainer> PDFXContainer::openPDF(const std::string& path) {
    if (!fs::exists(path)) {
        throw std::runtime_error("File not found: " + path);
    }
    if (!fs::is_regular_file(path)) {
        throw std::runtime_error("Path is not a regular file: " + path);
    }

    // Use MuPDF to open the PDF and enumerate pages.
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) {
        throw std::runtime_error("fz_new_context failed");
    }

    fz_document* doc = nullptr;

    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = fz_open_document(ctx, path.c_str());
    }
    fz_catch(ctx) {
        fz_drop_context(ctx);
        throw std::runtime_error(
            std::string("Cannot open PDF: ") + fz_caught_message(ctx));
    }

    int count = 0;
    fz_try(ctx) {
        count = fz_count_pages(ctx, doc);
    }
    fz_catch(ctx) {
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
        throw std::runtime_error(
            std::string("fz_count_pages failed: ") + fz_caught_message(ctx));
    }

    if (count < 1) {
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
        throw std::runtime_error("PDF contains no pages: " + path);
    }

    auto container             = std::unique_ptr<PDFXContainer>(new PDFXContainer());
    container->m_extractedRoot = path; // not a directory - used for identification only

    for (int i = 0; i < count; ++i) {
        fz_rect bounds = fz_empty_rect;
        fz_page* page  = nullptr;

        fz_try(ctx) {
            page   = fz_load_page(ctx, doc, i);
            bounds = fz_bound_page(ctx, page);
        }
        fz_catch(ctx) {
            // Use zero dimensions on error; the renderer will handle it.
        }
        if (page) fz_drop_page(ctx, page);

        PageInfo info;
        info.pageId           = "page-" + std::to_string(i + 1);
        info.vectorContentPath = path;
        info.pageIndex        = i;
        info.widthPt          = static_cast<double>(bounds.x1 - bounds.x0);
        info.heightPt         = static_cast<double>(bounds.y1 - bounds.y0);

        container->m_spine.push_back(std::move(info));
    }

    fz_drop_document(ctx, doc);
    fz_drop_context(ctx);

    return container;
}

// ---------------------------------------------------------------------------
// Accessors
// ---------------------------------------------------------------------------

int PDFXContainer::pageCount() const {
    return static_cast<int>(m_spine.size());
}

PDFXContainer::PageInfo PDFXContainer::pageInfo(int pageIndex) const {
    if (pageIndex < 0 || pageIndex >= static_cast<int>(m_spine.size())) {
        throw std::out_of_range(
            "pageIndex " + std::to_string(pageIndex)
            + " out of range [0, " + std::to_string(m_spine.size()) + ")");
    }
    return m_spine[static_cast<size_t>(pageIndex)];
}

std::vector<PDFXContainer::OverlayProfile> PDFXContainer::overlayProfiles() const {
    return m_overlayProfiles;
}

// ---------------------------------------------------------------------------
// Destructor
// ---------------------------------------------------------------------------

PDFXContainer::~PDFXContainer() {
    // Does not clean up m_extractedRoot - the temp directory may be reused
    // across multiple opens of the same file within a process lifetime.
}

} // namespace pdfx
