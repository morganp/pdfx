# PDFX Format Specification

## What is PDFX?

PDFX is a hybrid document format that combines the fixed-layout fidelity of PDF with the
semantic flexibility of HTML and the playback capability of modern media containers. A PDFX
document presents authors with a single distributable file that renders identically to its
PDF original while simultaneously providing accessible reflow text, interactive media anchors,
and pluggable color overlay profiles for visual accessibility needs.

---

## Container Format

A PDFX file is a standard ZIP archive with the `.pdfx` extension.

**Magic bytes:** The first entry in the ZIP archive MUST be a file named `pdfx.magic`
stored uncompressed (ZIP `STORED` method, not deflated). Its content is the 5-byte
sequence `50 44 46 58 01` (`PDFX` followed by version byte `0x01`). Readers can detect
PDFX files by checking for these bytes at offset 0 of the local file header for the
first entry, without needing to decompress anything.

**MIME type:** `application/vnd.pdfx`

**Internal directory layout:**

```
pdfx.magic                  -- format identifier (uncompressed, first entry)
manifest.json               -- root document manifest
pages/
  page-001.pdfxp            -- per-page descriptor (JSON)
  page-002.pdfxp
content/
  vectors/
    page-001.pdf-stream     -- single-page PDF content stream
  html/
    page-001.html           -- HTML overlay for page 1
    reflow-document.html    -- full unified reflow document
fonts/                      -- embedded font files (optional)
media/
  audio/                    -- audio assets
  video/                    -- video assets
accessibility/
  overlays.json             -- color overlay profiles
metadata/                   -- additional metadata files (optional)
```

---

## Schema Files

Three JSON Schema (draft-07) files define the format's data structures.

### 1. `manifest.schema.json`

Governs the root `manifest.json` file. Defines the document identity fields
(`pdfx_version`, `document_id`, `title`, `language`, `modified`), the ordered
`spine` array that lists every page in reading order, the `reflow` configuration
block, the `media_manifest` inventory, and the `accessibility` configuration
pointer.

### 2. `page-descriptor.schema.json`

Governs each `.pdfxp` per-page descriptor file. Defines the page geometry
(`width_pt`, `height_pt`, `media_box`, `rotation`), the ordered `layers` array
using a `oneOf` discriminator on the `type` field, and optional `semantic_tags`
for accessibility structure.

### 3. `overlays.schema.json`

Governs `accessibility/overlays.json`. Defines a collection of named `profiles`
for color overlay rendering (background color, tint color, opacity, blend mode,
text color override, and CSS custom property injection for reflow mode), plus
the `active_profile` pointer and an optional `user_custom` inline profile.

---

## Layer Model

Each page composes its visual output from an ordered stack of layers. Layers are
rendered in ascending `z` order (lower z renders beneath higher z).

1. **vector_pdf** -- The base PDF content stream rendered at full page fidelity.
   Carries all original vector graphics, raster images, and embedded fonts.
2. **html_overlay** -- A transparent HTML document composited above the vector layer.
   Used for accessible text, interactive annotations, and reflow source content.
3. **media_anchor** -- Positions a video or audio player over a rectangular region
   of the page. References a `media_manifest` entry by ID. Supports `poster`,
   `autoplay`, and `loop` properties.
4. (Reserved) **annotation** -- Future layer type for interactive PDF annotations
   translated to HTML/CSS equivalents.
5. (Reserved) **signature_badge** -- Future layer type for rendering digital
   signature status indicators.

---

## Codec Requirements

### Video

| Codec | Status | Notes |
|-------|--------|-------|
| H.264 (AVC) | Required | Baseline profile minimum; RFC 6381 string e.g. `avc1.42E01E` |
| H.265 (HEVC) | Optional | For high-efficiency delivery on supported renderers |
| VP9 | Optional | Open alternative codec |

### Audio

| Codec | Status | Notes |
|-------|--------|-------|
| AAC-LC | Required | For audio tracks paired with H.264 video; e.g. `mp4a.40.2` |
| MP3 | Required | Standalone audio assets |
| FLAC | Required | Lossless audio; recommended for archival documents |
| Opus | Optional | Low-latency streaming use cases |

Codec strings in `media_manifest` entries follow RFC 6381 format and SHOULD be
present whenever the codec is known at packaging time.

---

## Schema File Reference

- [manifest.schema.json](manifest.schema.json)
- [page-descriptor.schema.json](page-descriptor.schema.json)
- [overlays.schema.json](overlays.schema.json)
