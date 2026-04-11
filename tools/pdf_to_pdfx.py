#!/usr/bin/env python3
"""
pdf_to_pdfx.py -- Convert an existing PDF file into a PDFX container.

A PDFX container is a ZIP archive with a specific internal structure combining
PDF vector content, HTML overlays, media assets, and accessibility metadata.

Usage:
    python pdf_to_pdfx.py input.pdf output.pdfx [--title "My Document"] [--lang en-US]

Requirements:
    pip install pymupdf
"""

import argparse
import json
import shutil
import sys
import tempfile
import uuid
import zipfile
from datetime import datetime, timezone
from pathlib import Path

try:
    import fitz  # pymupdf
except ImportError:
    print(
        "Error: pymupdf is not installed.\n"
        "Install it with:  pip install pymupdf\n"
        "pymupdf provides the 'fitz' module used for PDF parsing and extraction.",
        file=sys.stderr,
    )
    sys.exit(1)


# ---------------------------------------------------------------------------
# Default accessibility overlay profiles written into every PDFX container
# ---------------------------------------------------------------------------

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
# HTML extraction helpers
# ---------------------------------------------------------------------------

def _average_font_size(blocks: list) -> float:
    """Compute the average font size across all text spans in a list of blocks."""
    sizes = []
    for block in blocks:
        if block.get("type") != 0:  # 0 = text block
            continue
        for line in block.get("lines", []):
            for span in line.get("spans", []):
                size = span.get("size", 0)
                if size > 0:
                    sizes.append(size)
    if not sizes:
        return 12.0
    return sum(sizes) / len(sizes)


def _blocks_to_html(blocks: list, page_index: int) -> str:
    """
    Convert fitz text dict blocks into semantic HTML.

    Heuristic heading detection: spans whose font size exceeds 1.4x the
    page average are treated as headings. Very large spans (2x average)
    become h1, moderately large (1.7x) become h2, and the rest become h3.
    All other text blocks become paragraphs.
    """
    avg_size = _average_font_size(blocks)
    lines_html = []

    for block_idx, block in enumerate(blocks):
        block_id = f"b{page_index:03d}_{block_idx:04d}"

        if block.get("type") == 1:
            # Image block -- emit an empty figure element as a placeholder
            lines_html.append(
                f'<figure data-pdfx-id="{block_id}" '
                f'data-pdfx-image="block-{block_idx}" aria-hidden="true"></figure>'
            )
            continue

        if block.get("type") != 0:
            continue

        # Collect all text and determine dominant font size for this block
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

        # Heading heuristic based on relative font size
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


def extract_page_html(page: "fitz.Page", page_index: int) -> str:
    """
    Extract structured text from a fitz Page and return a self-contained HTML string.

    The returned document is suitable for use as a PDFX html_overlay layer and
    also as a section within the unified reflow document.
    """
    text_dict = page.get_text("dict")
    blocks = text_dict.get("blocks", [])  # type: ignore[union-attr]
    body_html = _blocks_to_html(blocks, page_index)

    page_num = page_index + 1
    html = (
        f'<!DOCTYPE html>\n'
        f'<html lang="en">\n'
        f'<head>\n'
        f'  <meta charset="UTF-8">\n'
        f'  <meta name="viewport" content="width=device-width, initial-scale=1.0">\n'
        f'  <title>Page {page_num}</title>\n'
        f'  <style>\n'
        f'    :root {{\n'
        f'      background: var(--pdfx-bg, #fff);\n'
        f'      color: var(--pdfx-text, #000);\n'
        f'    }}\n'
        f'    body {{ margin: 0; padding: 1em; font-family: inherit; }}\n'
        f'    figure {{ display: block; min-height: 2em; background: #eee; margin: 0.5em 0; }}\n'
        f'  </style>\n'
        f'</head>\n'
        f'<body data-pdfx-page="{page_index}">\n'
        f'{body_html}\n'
        f'</body>\n'
        f'</html>\n'
    )
    return html


# ---------------------------------------------------------------------------
# Unified reflow document
# ---------------------------------------------------------------------------

def build_reflow_document(page_html_list: list) -> str:
    """
    Concatenate per-page HTML body content into a single scrollable reflow document.

    Each page section is wrapped in a <section> with a data-pdfx-page attribute
    so renderers can jump to specific pages and report reading position.
    """
    sections = []
    for page_index, page_html in enumerate(page_html_list):
        # Extract just the body content from the per-page HTML
        body_start = page_html.find("<body")
        body_end = page_html.find("</body>")
        if body_start != -1 and body_end != -1:
            body_tag_end = page_html.index(">", body_start) + 1
            body_content = page_html[body_tag_end:body_end].strip()
        else:
            body_content = page_html

        sections.append(
            f'<section data-pdfx-page="{page_index}" '
            f'class="pdfx-reflow-page">\n{body_content}\n</section>'
        )

    sections_html = "\n\n".join(sections)

    return (
        "<!DOCTYPE html>\n"
        '<html lang="en">\n'
        "<head>\n"
        '  <meta charset="UTF-8">\n'
        '  <meta name="viewport" content="width=device-width, initial-scale=1.0">\n'
        "  <title>PDFX Reflow Document</title>\n"
        "  <style>\n"
        "    :root {\n"
        "      background: var(--pdfx-bg, #fff);\n"
        "      color: var(--pdfx-text, #000);\n"
        "    }\n"
        "    body { margin: 0; padding: 1em; max-width: 80ch; font-family: inherit; }\n"
        "    .pdfx-reflow-page { border-top: 1px solid #ccc; padding-top: 1em; }\n"
        "    .pdfx-reflow-page:first-child { border-top: none; }\n"
        "    figure { display: block; min-height: 2em; background: #eee; margin: 0.5em 0; }\n"
        "  </style>\n"
        "</head>\n"
        "<body>\n"
        f"{sections_html}\n"
        "</body>\n"
        "</html>\n"
    )


# ---------------------------------------------------------------------------
# PDFX container builder
# ---------------------------------------------------------------------------

def convert_pdf_to_pdfx(
    input_pdf: str,
    output_pdfx: str,
    title: str = "",
    lang: str = "en",
) -> None:
    """
    Convert a PDF file at input_pdf to a PDFX container written to output_pdfx.

    Raises FileNotFoundError if input_pdf does not exist.
    Raises RuntimeError on structural failures during conversion.
    """
    input_path = Path(input_pdf).resolve()
    if not input_path.exists():
        raise FileNotFoundError(f"Input PDF not found: {input_path}")

    output_path = Path(output_pdfx).resolve()

    print(f"Opening PDF: {input_path}")
    doc = fitz.open(str(input_path))
    page_count = doc.page_count
    print(f"  {page_count} page(s) found")

    if not title:
        meta = doc.metadata or {}
        title = meta.get("title") or input_path.stem  # type: ignore[union-attr]

    doc_id = f"urn:uuid:{uuid.uuid4()}"
    modified = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    tmpdir = tempfile.mkdtemp(prefix="pdfx_convert_")
    try:
        _build_container(doc, tmpdir, page_count, title, lang, doc_id, modified)
        _zip_container(tmpdir, output_path)
    finally:
        doc.close()
        shutil.rmtree(tmpdir, ignore_errors=True)

    print(f"Written: {output_path}")


def _build_container(
    doc: "fitz.Document",
    tmpdir: str,
    page_count: int,
    title: str,
    lang: str,
    doc_id: str,
    modified: str,
) -> None:
    """Populate a temporary directory with the full PDFX container structure."""
    base = Path(tmpdir)

    # Create the directory tree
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

    # Magic bytes file -- stored uncompressed as the first ZIP entry
    (base / "pdfx.magic").write_bytes(b"PDFX\x01")

    spine = []
    page_html_list = []

    for page_index in range(page_count):
        page = doc.load_page(page_index)
        page_num = page_index + 1
        page_id = f"page-{page_num:03d}"

        # --- Vector content: single-page PDF stream ---
        vector_filename = f"page-{page_num:03d}.pdf-stream"
        vector_rel = f"content/vectors/{vector_filename}"
        vector_path = base / vector_rel

        # Export this page as a single-page PDF
        single_page_doc = fitz.open()
        single_page_doc.insert_pdf(doc, from_page=page_index, to_page=page_index)
        single_page_doc.save(str(vector_path))
        single_page_doc.close()

        # --- HTML overlay ---
        html_filename = f"page-{page_num:03d}.html"
        html_rel = f"content/html/{html_filename}"
        html_path = base / html_rel
        page_html = extract_page_html(page, page_index)
        html_path.write_text(page_html, encoding="utf-8")
        page_html_list.append(page_html)

        # --- Page geometry ---
        rect = page.rect
        media_box = [rect.x0, rect.y0, rect.x1, rect.y1]
        width_pt = rect.width
        height_pt = rect.height
        rotation = page.rotation

        # --- .pdfxp page descriptor ---
        descriptor = {
            "page_id": page_id,
            "width_pt": width_pt,
            "height_pt": height_pt,
            "media_box": media_box,
            "rotation": rotation if rotation in (0, 90, 180, 270) else 0,
            "layers": [
                {
                    "type": "vector_pdf",
                    "src": vector_rel,
                    "z": 0,
                },
                {
                    "type": "html_overlay",
                    "src": html_rel,
                    "z": 10,
                },
            ],
            "semantic_tags": {
                "format": "pdfx-ua",
                "structure_tree": "inline",
            },
            "reflow_enabled": True,
        }

        descriptor_filename = f"page-{page_num:03d}.pdfxp"
        descriptor_rel = f"pages/{descriptor_filename}"
        descriptor_path = base / descriptor_rel
        descriptor_path.write_text(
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

        print(f"  Processed page {page_num}/{page_count}")

    # --- Unified reflow document ---
    reflow_html = build_reflow_document(page_html_list)
    reflow_rel = "content/html/reflow-document.html"
    (base / reflow_rel).write_text(reflow_html, encoding="utf-8")

    # --- manifest.json ---
    manifest = {
        "pdfx_version": "1.0",
        "document_id": doc_id,
        "title": title,
        "language": lang,
        "modified": modified,
        "spine": spine,
        "reflow": {
            "enabled": True,
            "unified_document": reflow_rel,
            "default_font_stack": ["system-ui", "Georgia", "serif"],
        },
        "media_manifest": [],
        "accessibility": {
            "overlays_config": "accessibility/overlays.json",
            "tagged": True,
            "language": lang,
        },
        "encryption": None,
        "signatures": [],
    }
    (base / "manifest.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False),
        encoding="utf-8",
    )

    # --- Default overlays.json ---
    (base / "accessibility" / "overlays.json").write_text(
        json.dumps(DEFAULT_OVERLAYS, indent=2, ensure_ascii=False),
        encoding="utf-8",
    )


def _zip_container(tmpdir: str, output_path: Path) -> None:
    """
    Zip the container directory into a .pdfx archive.

    pdfx.magic MUST be the first entry and MUST be stored uncompressed
    (ZIP_STORED) so that readers can detect the format without decompressing
    any data. All other files are deflated.
    """
    base = Path(tmpdir)

    with zipfile.ZipFile(str(output_path), "w") as zf:
        # pdfx.magic first, stored (not compressed)
        magic_path = base / "pdfx.magic"
        zf.write(str(magic_path), arcname="pdfx.magic", compress_type=zipfile.ZIP_STORED)

        # All remaining files, deflated
        for file_path in sorted(base.rglob("*")):
            if file_path.is_dir():
                continue
            if file_path.name == "pdfx.magic":
                continue
            arcname = str(file_path.relative_to(base))
            zf.write(str(file_path), arcname=arcname, compress_type=zipfile.ZIP_DEFLATED)


# ---------------------------------------------------------------------------
# CLI entry point
# ---------------------------------------------------------------------------

def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="pdf_to_pdfx",
        description=(
            "Convert a PDF file into a PDFX container (.pdfx). "
            "A PDFX container is a ZIP archive that combines the original "
            "PDF vector content with semantic HTML overlays, accessibility "
            "profiles, and optional media anchors."
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  python pdf_to_pdfx.py report.pdf report.pdfx\n"
            "  python pdf_to_pdfx.py report.pdf report.pdfx --title 'Annual Report' --lang en-US\n"
        ),
    )
    parser.add_argument("input_pdf", help="Path to the source PDF file")
    parser.add_argument("output_pdfx", help="Path for the output .pdfx container")
    parser.add_argument(
        "--title",
        default="",
        metavar="TITLE",
        help="Document title (defaults to PDF metadata title or filename stem)",
    )
    parser.add_argument(
        "--lang",
        default="en",
        metavar="LANG",
        help="Primary language in BCP-47 format, e.g. en-US (default: en)",
    )
    return parser


def main() -> None:
    parser = build_arg_parser()
    args = parser.parse_args()

    try:
        convert_pdf_to_pdfx(
            input_pdf=args.input_pdf,
            output_pdfx=args.output_pdfx,
            title=args.title,
            lang=args.lang,
        )
    except FileNotFoundError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        sys.exit(1)
    except Exception as exc:  # noqa: BLE001
        print(f"Conversion failed: {exc}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
