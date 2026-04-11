# Creating a PDFX Document

## Method 1: Convert an existing PDF (easiest)

```bash
cd /path/to/pdfx
pip install pymupdf
python3 tools/pdf_to_pdfx.py my-document.pdf
# produces my-document.pdfx
```

The tool extracts each page as a single-page PDF stream, detects headings by
font-size heuristics, and writes the ZIP container with the correct magic entry.

---

## Method 2: Build one by hand

A `.pdfx` file is a plain ZIP. The internal structure is:

```
pdfx.magic                        -- 5 bytes: 50 44 46 58 01 (PDFX\x01), stored uncompressed, MUST be first entry
manifest.json                     -- root manifest
pages/
  page-001.pdfxp                  -- per-page descriptor (JSON)
content/vectors/
  page-001.pdf-stream             -- single-page PDF byte stream (from pdftk, ghostscript, etc.)
content/html/
  page-001.html                   -- optional HTML overlay
media/video/
  intro.mp4                       -- optional media assets
accessibility/
  overlays.json                   -- optional color overlay profiles
```

### manifest.json

Minimum viable example:

```json
{
  "pdfx_version": "1.0",
  "document_id": "urn:uuid:550e8400-e29b-41d4-a716-446655440000",
  "title": "My Document",
  "modified": "2026-04-11T00:00:00Z",
  "spine": [
    {
      "id": "page-1",
      "descriptor": "pages/page-001.pdfxp",
      "vector_content": "content/vectors/page-001.pdf-stream"
    }
  ]
}
```

To declare media assets, add a `media_manifest` array:

```json
{
  "pdfx_version": "1.0",
  "document_id": "urn:uuid:550e8400-e29b-41d4-a716-446655440000",
  "title": "My Document",
  "modified": "2026-04-11T00:00:00Z",
  "spine": [
    {
      "id": "page-1",
      "descriptor": "pages/page-001.pdfxp",
      "vector_content": "content/vectors/page-001.pdf-stream"
    }
  ],
  "media_manifest": [
    {
      "id": "vid-intro",
      "path": "media/video/intro.mp4",
      "type": "video",
      "codecs": ["avc1.42E01E", "mp4a.40.2"],
      "referenced_by": ["page-1"]
    },
    {
      "id": "audio-narration",
      "path": "media/audio/narration.flac",
      "type": "audio",
      "codecs": ["flac"],
      "referenced_by": ["page-1"]
    }
  ],
  "accessibility": {
    "overlays_config": "accessibility/overlays.json",
    "tagged": true
  },
  "reflow": {
    "enabled": true,
    "unified_document": "content/html/reflow-document.html",
    "default_font_stack": ["Georgia", "serif"]
  }
}
```

### pages/page-001.pdfxp

Per-page descriptor controlling the compositor layer stack:

```json
{
  "page_id": "page-1",
  "width_pt": 595.28,
  "height_pt": 841.89,
  "media_box": [0, 0, 595.28, 841.89],
  "layers": [
    { "type": "vector_pdf",   "src": "content/vectors/page-001.pdf-stream", "z": 0 },
    { "type": "html_overlay", "src": "content/html/page-001.html",          "z": 10 },
    { "type": "media_anchor",
      "media_id": "vid-intro",
      "rect": [72, 400, 523, 700],
      "z": 20,
      "autoplay": false,
      "loop": false,
      "poster": "media/video/intro-poster.jpg" }
  ]
}
```

Layer types:

| `type` | Required fields | What it does |
|--------|----------------|--------------|
| `vector_pdf` | `src`, `z` | Renders the PDF content stream at full page fidelity |
| `html_overlay` | `src`, `z` | Composites a transparent HTML document above the PDF layer |
| `media_anchor` | `media_id`, `rect`, `z` | Positions a video or audio player over a rectangle in page points |

Layers are rendered in ascending `z` order; lower values render beneath higher values.

### accessibility/overlays.json

Defines named color overlay profiles for dyslexia, scotopic sensitivity, and
high-contrast needs:

```json
{
  "active_profile": null,
  "profiles": [
    {
      "id": "scotopic-amber",
      "name": "Scotopic Amber",
      "description": "Warm amber tint reduces visual stress for scotopic sensitivity and Irlen syndrome",
      "page_background": "#FFF8E1",
      "overlay_color": "#FFB300",
      "overlay_opacity": 0.15,
      "overlay_blend_mode": "multiply",
      "text_color_override": "#1A1A00",
      "reflow_css_vars": {
        "--pdfx-bg": "#FFF8E1",
        "--pdfx-text": "#1A1A00",
        "--pdfx-link": "#7B5800"
      }
    },
    {
      "id": "high-contrast-dark",
      "name": "High Contrast Dark",
      "description": "Dark background with bright text for users who require high contrast",
      "page_background": "#000000",
      "overlay_color": "#000000",
      "overlay_opacity": 0.85,
      "overlay_blend_mode": "normal",
      "text_color_override": "#FFFF00",
      "reflow_css_vars": {
        "--pdfx-bg": "#000000",
        "--pdfx-text": "#FFFF00",
        "--pdfx-link": "#00FFFF",
        "--pdfx-border": "#FFFFFF"
      }
    }
  ]
}
```

Overlay blend modes:

| `overlay_blend_mode` | Effect |
|----------------------|--------|
| `multiply` | Darkens the page; good for amber/pastel tints |
| `screen` | Lightens the page; good for dark-on-light inversion |
| `normal` | Flat color at `overlay_opacity`; used for high-contrast modes |
| `overlay` | Increases contrast while preserving midtones |

---

## Packaging the ZIP

The `pdfx.magic` entry must be stored uncompressed and must be the first entry
in the archive. All other entries can use deflate compression.

```bash
# Create with pdfx.magic first, stored (no compression)
zip -0 my-doc.pdfx pdfx.magic

# Add remaining files with normal compression
zip -r my-doc.pdfx manifest.json pages/ content/ media/ accessibility/
```

To verify the magic bytes are correct before distributing:

```bash
python3 -c "
import zipfile
with zipfile.ZipFile('my-doc.pdfx') as z:
    first = z.infolist()[0]
    print('First entry:', first.filename, '| compress_type:', first.compress_type)
    magic = z.read('pdfx.magic')
    print('Magic bytes:', magic.hex(), '| expected: 5044465801')
"
```

---

## How PDFX extends PDF

PDF is a sealed, page-at-a-time format. PDFX wraps each PDF page as a rendering
substrate and adds capabilities PDF has no syntax for:

| Capability | PDF | PDFX |
|---|---|---|
| Fixed-layout rendering | Yes | Yes (via MuPDF) |
| Embedded H.264/HEVC video | Limited, rarely supported | `media_anchor` layer with rect, poster, autoplay |
| Embedded FLAC audio | No | `media/audio/` referenced by `media_manifest` |
| Reflow / font override | No | `html_overlay` carries reflow text; `unified_document` for book-mode |
| Color overlay for dyslexia/Irlen | No | GPU multiply/screen pass driven by `overlays.json` |
| Per-page HTML interactivity | No | `html_overlay` - full CSS/JS composited above the PDF vector |
| Accessible structure tree | Tagged PDF (complex, rarely authored) | `semantic_tags` block per page pointing to HTML structure |
| Semantic layer ordering | No | `z` index on every layer |
| Encryption / signatures | Partial | `encryption` + `signatures` blocks in manifest |

The PDF byte streams are left completely untouched. PDFX adds everything as
separate files inside the ZIP, described by JSON. Any existing PDF can be
wrapped into a PDFX without modifying its internals.

---

## Spec reference

| File | What it governs |
|------|----------------|
| `spec/README.md` | Container layout, layer model, codec requirements |
| `spec/manifest.schema.json` | `manifest.json` - spine, media manifest, reflow, encryption |
| `spec/page-descriptor.schema.json` | `.pdfxp` files - page geometry, layer stack, semantic tags |
| `spec/overlays.schema.json` | `accessibility/overlays.json` - color profiles with blend modes |
