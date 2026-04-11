"""
pdfx_export.py -- Scribus script plugin for exporting the current document as PDFX.

HOW TO RUN IN SCRIBUS
---------------------
Script > Execute Script > select this file.

The script exports the open Scribus document as a .pdfx container using the
following workflow:
  1. Export the full document to a temporary PDF via Scribus's built-in PDF exporter.
  2. Use pymupdf (fitz) to split the temporary PDF into per-page content streams.
  3. Build the PDFX directory structure, write HTML overlays and descriptors.
  4. Zip everything into the output .pdfx file.

TAGGING FRAMES AS MEDIA ANCHORS IN SCRIBUS
-------------------------------------------
To mark an image frame as a PDFX video or audio anchor:
  1. Select the frame on the canvas.
  2. Open Object > Advanced > Object Attributes.
  3. Click "Add" to create a new attribute.
  4. Set the Name field to "pdfx_media_id".
  5. Set the Value field to the path of the media file relative to the document
     (e.g., "media/video/intro.mp4").
  6. Click OK.

The export script reads this attribute and converts the frame into a
media_anchor layer in the .pdfxp descriptor, positioned to match the
frame's bounding box on the page.

WORKAROUND FOR PER-PAGE PDF EXPORT
------------------------------------
Scribus does not provide a stable single-page PDF export API from Python.
The workaround is:
  - Call scribus.exportPDF() once to export the entire document to a temp file.
  - Use pymupdf (fitz) to open that PDF and extract each page individually.
This preserves fonts, ICC profiles, and all vector content faithfully.
"""

# ---------------------------------------------------------------------------
# Scribus module import -- gracefully handle running outside Scribus
# ---------------------------------------------------------------------------

try:
    import scribus  # type: ignore[import-untyped]
    _IN_SCRIBUS = True
except ImportError:
    scribus = None  # type: ignore[assignment]
    _IN_SCRIBUS = False
    print(
        "Warning: the 'scribus' module is not available.\n"
        "This script must be run from within Scribus via Script > Execute Script.\n"
        "Importing this file outside Scribus is allowed for unit testing, but\n"
        "any function that calls the scribus API will raise RuntimeError."
    )

try:
    import fitz  # type: ignore[import-untyped]  # pymupdf
    _HAVE_FITZ = True
except ImportError:
    fitz = None  # type: ignore[assignment]
    _HAVE_FITZ = False

import json
import os
import shutil
from typing import Any
import sys
import tempfile
import uuid
import zipfile
from datetime import datetime, timezone
from pathlib import Path


# ---------------------------------------------------------------------------
# Constants
# ---------------------------------------------------------------------------

PDFX_MEDIA_PROPERTY = "pdfx_media_id"
"""
Object attribute name used to tag a Scribus frame as a PDFX media anchor.
Set this attribute via Object > Advanced > Object Attributes with the value
being the path to the media file (video or audio) relative to the document.
"""

PDFX_VERSION = "1.0"

DEFAULT_OVERLAYS = {
    "profiles": [
        {
            "id": "default",
            "name": "Default",
            "description": "Standard white background with no overlay",
            "page_background": "#FFFFFF",
            "overlay_opacity": 0,
            "text_color_override": None,
            "reflow_css_vars": {},
        },
        {
            "id": "scotopic-amber",
            "name": "Scotopic Amber",
            "description": (
                "Warm amber tint reduces visual stress for scotopic sensitivity "
                "and Irlen syndrome"
            ),
            "page_background": "#FFF8E1",
            "overlay_color": "#FFB300",
            "overlay_opacity": 0.15,
            "overlay_blend_mode": "multiply",
            "text_color_override": "#1A1A00",
            "reflow_css_vars": {
                "--pdfx-bg": "#FFF8E1",
                "--pdfx-text": "#1A1A00",
                "--pdfx-link": "#7B5800",
            },
        },
        {
            "id": "high-contrast-dark",
            "name": "High Contrast Dark",
            "description": (
                "Dark background with bright text for users who require high contrast"
            ),
            "page_background": "#000000",
            "overlay_color": "#000000",
            "overlay_opacity": 0.85,
            "overlay_blend_mode": "normal",
            "text_color_override": "#FFFF00",
            "reflow_css_vars": {
                "--pdfx-bg": "#000000",
                "--pdfx-text": "#FFFF00",
                "--pdfx-link": "#00FFFF",
                "--pdfx-border": "#FFFFFF",
            },
        },
    ],
    "active_profile": "default",
    "user_custom": None,
}


# ---------------------------------------------------------------------------
# Scribus API guard helpers
# ---------------------------------------------------------------------------

def _require_scribus() -> None:
    if not _IN_SCRIBUS:
        raise RuntimeError(
            "This function requires the Scribus Python API. "
            "Run this script from within Scribus."
        )


def _require_fitz() -> None:
    if not _HAVE_FITZ:
        raise RuntimeError(
            "pymupdf is not installed. "
            "Install it with: pip install pymupdf"
        )


# ---------------------------------------------------------------------------
# Document info helpers
# ---------------------------------------------------------------------------

def _get_doc_info() -> dict:
    """Retrieve basic document metadata from Scribus."""
    _require_scribus()
    return {
        "title": scribus.getDocName() or "Untitled",  # type: ignore[attr-defined]
        "page_count": scribus.pageCount(),  # type: ignore[attr-defined]
        "page_width": scribus.getPageSize()[0],  # type: ignore[attr-defined]
        "page_height": scribus.getPageSize()[1],  # type: ignore[attr-defined]
    }


def _collect_media_frames(page_number: int) -> list:
    """
    Scan a Scribus page for frames tagged with the PDFX_MEDIA_PROPERTY attribute.

    Returns a list of dicts with keys: frame_name, media_path, x, y, w, h.
    page_number is 1-based.
    """
    _require_scribus()
    scribus.gotoPage(page_number)  # type: ignore[attr-defined]
    media_frames = []

    all_objects = scribus.getAllObjects()  # type: ignore[attr-defined]
    for obj_name in all_objects:
        obj_type = scribus.getObjectType(obj_name)  # type: ignore[attr-defined]
        # Image frames can serve as media anchors
        if obj_type not in ("ImageFrame", "TextFrame"):
            continue

        attrs = scribus.getObjectAttributes(obj_name)  # type: ignore[attr-defined]
        media_path = None
        for attr in attrs:
            if attr.get("Name") == PDFX_MEDIA_PROPERTY:
                media_path = attr.get("Value", "").strip()
                break

        if not media_path:
            continue

        x, y = scribus.getPosition(obj_name)  # type: ignore[attr-defined]
        w, h = scribus.getSize(obj_name)  # type: ignore[attr-defined]
        media_frames.append(
            {
                "frame_name": obj_name,
                "media_path": media_path,
                "x": x,
                "y": y,
                "w": w,
                "h": h,
            }
        )

    return media_frames


# ---------------------------------------------------------------------------
# PDF export via Scribus built-in exporter
# ---------------------------------------------------------------------------

def _export_full_pdf(tmp_pdf_path: str) -> None:
    """
    Export the entire open Scribus document to a temporary PDF file.

    Scribus does not support single-page PDF export from Python scripts, so we
    export the full document first and then split it using pymupdf.
    """
    _require_scribus()

    pdf = scribus.PDFfile()  # type: ignore[attr-defined]
    pdf.file = tmp_pdf_path
    pdf.version = 14       # PDF 1.4 for broad compatibility
    pdf.compress = True
    pdf.compressmeth = 0   # Flate compression
    pdf.quality = 1        # High quality
    pdf.fontEmbedding = 0  # Embed all fonts
    pdf.save()


# ---------------------------------------------------------------------------
# HTML overlay builder (basic semantic conversion from fitz text dict)
# ---------------------------------------------------------------------------

def _average_font_size(blocks: list) -> float:
    sizes = []
    for block in blocks:
        if block.get("type") != 0:
            continue
        for line in block.get("lines", []):
            for span in line.get("spans", []):
                size = span.get("size", 0)
                if size > 0:
                    sizes.append(size)
    return sum(sizes) / len(sizes) if sizes else 12.0


def _blocks_to_html(blocks: list, page_index: int) -> str:
    avg_size = _average_font_size(blocks)
    lines_html = []

    for block_idx, block in enumerate(blocks):
        block_id = f"b{page_index:03d}_{block_idx:04d}"

        if block.get("type") == 1:
            lines_html.append(
                f'<figure data-pdfx-id="{block_id}" '
                f'data-pdfx-image="block-{block_idx}" aria-hidden="true"></figure>'
            )
            continue

        if block.get("type") != 0:
            continue

        block_text_parts = []
        dominant_size = 0.0
        dominant_font = ""
        for line in block.get("lines", []):
            for span in line.get("spans", []):
                text = span.get("text", "").strip()
                if text:
                    block_text_parts.append(text)
                span_size = span.get("size", 0)
                if span_size > dominant_size:
                    dominant_size = span_size
                    dominant_font = span.get("font", "")

        text_content = " ".join(block_text_parts).strip()
        if not text_content:
            continue

        font_attr = f' data-pdfx-original-font="{dominant_font}"' if dominant_font else ""

        if dominant_size >= avg_size * 2.0:
            tag = "h1"
        elif dominant_size >= avg_size * 1.7:
            tag = "h2"
        elif dominant_size >= avg_size * 1.4:
            tag = "h3"
        else:
            tag = "p"

        lines_html.append(
            f'<{tag} data-pdfx-id="{block_id}"{font_attr}>{text_content}</{tag}>'
        )

    return "\n".join(lines_html)


def _page_to_html(fitz_page: Any, page_index: int) -> str:
    text_dict = fitz_page.get_text("dict")
    blocks = text_dict.get("blocks", [])  # type: ignore[union-attr]
    body_html = _blocks_to_html(blocks, page_index)
    page_num = page_index + 1
    return (
        f"<!DOCTYPE html>\n"
        f'<html lang="en">\n'
        f"<head>\n"
        f'  <meta charset="UTF-8">\n'
        f'  <meta name="viewport" content="width=device-width, initial-scale=1.0">\n'
        f"  <title>Page {page_num}</title>\n"
        f"  <style>\n"
        f"    :root {{ background: var(--pdfx-bg, #fff); color: var(--pdfx-text, #000); }}\n"
        f"    body {{ margin: 0; padding: 1em; font-family: inherit; }}\n"
        f"    figure {{ display: block; min-height: 2em; background: #eee; margin: 0.5em 0; }}\n"
        f"  </style>\n"
        f"</head>\n"
        f'<body data-pdfx-page="{page_index}">\n'
        f"{body_html}\n"
        f"</body>\n"
        f"</html>\n"
    )


# ---------------------------------------------------------------------------
# PDFX container assembly
# ---------------------------------------------------------------------------

def _build_pdfx_container(
    tmpdir: str,
    fitz_doc: Any,
    doc_info: dict,
    media_frames_by_page: dict,
    doc_id: str,
    modified: str,
) -> None:
    """
    Populate the tmpdir directory tree with PDFX container contents.

    media_frames_by_page is keyed by 0-based page index, value is a list of
    media frame dicts from _collect_media_frames().
    """
    base = Path(tmpdir)

    for subdir in [
        "pages",
        "content/vectors",
        "content/html",
        "fonts",
        "media/audio",
        "media/video",
        "accessibility",
        "metadata",
    ]:
        (base / subdir).mkdir(parents=True, exist_ok=True)

    (base / "pdfx.magic").write_bytes(b"PDFX\x01")

    page_count = fitz_doc.page_count
    spine = []
    media_manifest = []
    media_id_map = {}  # media_path -> media_id
    page_html_list = []

    for page_index in range(page_count):
        fitz_page = fitz_doc.load_page(page_index)
        page_num = page_index + 1
        page_id = f"page-{page_num:03d}"

        # Per-page vector PDF stream
        vector_filename = f"page-{page_num:03d}.pdf-stream"
        vector_rel = f"content/vectors/{vector_filename}"
        vector_path = base / vector_rel
        single = fitz.open()  # type: ignore[union-attr]
        single.insert_pdf(fitz_doc, from_page=page_index, to_page=page_index)
        single.save(str(vector_path))
        single.close()

        # HTML overlay
        html_filename = f"page-{page_num:03d}.html"
        html_rel = f"content/html/{html_filename}"
        page_html = _page_to_html(fitz_page, page_index)
        (base / html_rel).write_text(page_html, encoding="utf-8")
        page_html_list.append(page_html)

        rect = fitz_page.rect
        media_box = [rect.x0, rect.y0, rect.x1, rect.y1]
        rotation = fitz_page.rotation

        # Build layers list starting with vector and HTML
        layers = [
            {"type": "vector_pdf", "src": vector_rel, "z": 0},
            {"type": "html_overlay", "src": html_rel, "z": 10},
        ]

        # Append media_anchor layers for tagged frames on this page
        for frame in media_frames_by_page.get(page_index, []):
            mp = frame["media_path"]
            if mp not in media_id_map:
                new_id = f"media-{len(media_id_map) + 1:03d}"
                media_id_map[mp] = new_id
                ext = Path(mp).suffix.lower()
                media_type = "video" if ext in (".mp4", ".mov", ".m4v", ".webm") else "audio"

                media_manifest.append(
                    {
                        "id": new_id,
                        "path": mp,
                        "type": media_type,
                        "codecs": [],
                        "referenced_by": [page_id],
                    }
                )
            else:
                # Add this page to the existing media entry's referenced_by
                for entry in media_manifest:
                    if entry["id"] == media_id_map[mp]:
                        if page_id not in entry["referenced_by"]:
                            entry["referenced_by"].append(page_id)
                        break

            x, y, w, h = frame["x"], frame["y"], frame["w"], frame["h"]
            layers.append(
                {
                    "type": "media_anchor",
                    "media_id": media_id_map[mp],
                    "rect": [x, y, x + w, y + h],
                    "z": 20,
                }
            )

        descriptor = {
            "page_id": page_id,
            "width_pt": rect.width,
            "height_pt": rect.height,
            "media_box": media_box,
            "rotation": rotation if rotation in (0, 90, 180, 270) else 0,
            "layers": layers,
            "semantic_tags": {
                "format": "pdfx-ua",
                "structure_tree": "inline",
            },
            "reflow_enabled": True,
        }

        descriptor_rel = f"pages/page-{page_num:03d}.pdfxp"
        (base / descriptor_rel).write_text(
            json.dumps(descriptor, indent=2, ensure_ascii=False),
            encoding="utf-8",
        )

        spine.append(
            {
                "id": page_id,
                "descriptor": descriptor_rel,
                "vector_content": vector_rel,
                "html_overlay": html_rel,
                "reflow_order": page_index,
                "reflow_enabled": True,
            }
        )

    # Unified reflow document
    reflow_sections = []
    for page_index, page_html in enumerate(page_html_list):
        body_start = page_html.find("<body")
        body_end = page_html.find("</body>")
        if body_start != -1 and body_end != -1:
            body_tag_end = page_html.index(">", body_start) + 1
            content = page_html[body_tag_end:body_end].strip()
        else:
            content = page_html
        reflow_sections.append(
            f'<section data-pdfx-page="{page_index}" class="pdfx-reflow-page">\n'
            f"{content}\n</section>"
        )

    reflow_html = (
        "<!DOCTYPE html>\n"
        '<html lang="en">\n'
        "<head><meta charset='UTF-8'><title>Reflow Document</title>\n"
        "<style>body{margin:0;padding:1em;max-width:80ch}"
        ".pdfx-reflow-page{border-top:1px solid #ccc;padding-top:1em}"
        ".pdfx-reflow-page:first-child{border-top:none}</style></head>\n"
        "<body>\n" + "\n\n".join(reflow_sections) + "\n</body>\n</html>\n"
    )
    reflow_rel = "content/html/reflow-document.html"
    (base / reflow_rel).write_text(reflow_html, encoding="utf-8")

    # manifest.json
    manifest = {
        "pdfx_version": PDFX_VERSION,
        "document_id": doc_id,
        "title": doc_info["title"],
        "language": "en",
        "modified": modified,
        "spine": spine,
        "reflow": {
            "enabled": True,
            "unified_document": reflow_rel,
            "default_font_stack": ["system-ui", "Georgia", "serif"],
        },
        "media_manifest": media_manifest,
        "accessibility": {
            "overlays_config": "accessibility/overlays.json",
            "tagged": True,
            "language": "en",
        },
        "encryption": None,
        "signatures": [],
    }
    (base / "manifest.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False), encoding="utf-8"
    )

    (base / "accessibility" / "overlays.json").write_text(
        json.dumps(DEFAULT_OVERLAYS, indent=2, ensure_ascii=False), encoding="utf-8"
    )


def _zip_container(tmpdir: str, output_path: Path) -> None:
    """
    Pack the container directory into a .pdfx ZIP archive.

    pdfx.magic is written first as a ZIP_STORED (uncompressed) entry.
    All other files are deflated.
    """
    base = Path(tmpdir)
    with zipfile.ZipFile(str(output_path), "w") as zf:
        magic_path = base / "pdfx.magic"
        zf.write(str(magic_path), arcname="pdfx.magic", compress_type=zipfile.ZIP_STORED)
        for file_path in sorted(base.rglob("*")):
            if file_path.is_dir() or file_path.name == "pdfx.magic":
                continue
            arcname = str(file_path.relative_to(base))
            zf.write(str(file_path), arcname=arcname, compress_type=zipfile.ZIP_DEFLATED)


# ---------------------------------------------------------------------------
# Public API
# ---------------------------------------------------------------------------

def export_current_document(output_path: str) -> None:
    """
    Export the currently open Scribus document to a PDFX container.

    This function can be called by Scribus or by external automation that
    manages the Scribus process. It does not display any GUI dialogs.

    Parameters
    ----------
    output_path : str
        Absolute or relative path for the output .pdfx file.
    """
    _require_scribus()
    _require_fitz()

    if not scribus.haveDoc():  # type: ignore[attr-defined]
        raise RuntimeError("No document is open in Scribus. Open a document first.")

    doc_info = _get_doc_info()
    page_count = doc_info["page_count"]
    doc_id = f"urn:uuid:{uuid.uuid4()}"
    modified = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    # Collect media frame annotations from every page (1-based in Scribus API)
    media_frames_by_page = {}
    for page_num in range(1, page_count + 1):
        frames = _collect_media_frames(page_num)
        if frames:
            media_frames_by_page[page_num - 1] = frames

    tmpdir = tempfile.mkdtemp(prefix="pdfx_scribus_")
    try:
        # Step 1: Export the full document to a temporary PDF
        tmp_pdf = os.path.join(tmpdir, "_full_document.pdf")
        _export_full_pdf(tmp_pdf)

        # Step 2: Open the exported PDF with fitz for per-page splitting
        fitz_doc = fitz.open(tmp_pdf)  # type: ignore[union-attr]

        # Step 3: Build the PDFX container directory structure
        container_dir = os.path.join(tmpdir, "container")
        os.makedirs(container_dir)
        _build_pdfx_container(
            tmpdir=container_dir,
            fitz_doc=fitz_doc,
            doc_info=doc_info,
            media_frames_by_page=media_frames_by_page,
            doc_id=doc_id,
            modified=modified,
        )
        fitz_doc.close()

        # Step 4: Zip the container
        _zip_container(container_dir, Path(output_path))

    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


# ---------------------------------------------------------------------------
# Scribus interactive entry point
# ---------------------------------------------------------------------------

def _run_interactive() -> None:
    """Main routine for interactive execution from inside Scribus."""
    _require_scribus()
    _require_fitz()

    if not scribus.haveDoc():  # type: ignore[attr-defined]
        scribus.messageBox(  # type: ignore
            "PDFX Export",
            "No document is open. Please open a Scribus document first.",
            scribus.ICON_WARNING,  # type: ignore
        )
        return

    output_path = scribus.fileDialog(  # type: ignore
        "Save as PDFX",
        "PDFX Files (*.pdfx);;All Files (*)",
        hasPreview=False,
    )
    if not output_path:
        return  # User cancelled

    if not output_path.lower().endswith(".pdfx"):
        output_path += ".pdfx"

    try:
        export_current_document(output_path)
        scribus.messageBox(  # type: ignore
            "PDFX Export",
            f"Export complete.\n\nSaved to:\n{output_path}",
            scribus.ICON_INFORMATION,  # type: ignore
        )
    except Exception as exc:  # noqa: BLE001
        scribus.messageBox(  # type: ignore
            "PDFX Export Error",
            f"Export failed:\n{exc}",
            scribus.ICON_CRITICAL,  # type: ignore
        )


if __name__ == "__main__":
    if _IN_SCRIBUS:
        _run_interactive()
    else:
        print(
            "This script is designed to run inside Scribus.\n"
            "Launch Scribus, then use Script > Execute Script to run it.\n"
            "\n"
            "For programmatic use from outside Scribus, import this module\n"
            "and call export_current_document(output_path) after ensuring\n"
            "the scribus module is available in your Python environment."
        )
        sys.exit(0)
