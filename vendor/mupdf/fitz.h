// STUB HEADER -- replace with the real MuPDF fitz.h from the MuPDF source tree.
//
// Obtain MuPDF from:
//   https://mupdf.com/downloads/
//   or: brew install mupdf-tools (macOS, provides headers in $(brew --prefix)/include)
//
// This stub provides just enough declarations for IDE type-checking.
// It will NOT link a working binary -- you must link against libmupdf.a.

#ifndef MUPDF_FITZ_H
#define MUPDF_FITZ_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Core types
// ---------------------------------------------------------------------------

typedef struct fz_context fz_context;
typedef struct fz_document fz_document;
typedef struct fz_page fz_page;
typedef struct fz_pixmap fz_pixmap;
typedef struct fz_colorspace fz_colorspace;
typedef struct fz_device fz_device;
typedef struct fz_stream fz_stream;
typedef struct fz_alloc_context fz_alloc_context;
typedef struct fz_locks_context fz_locks_context;

typedef struct { float x0, y0, x1, y1; } fz_rect;
typedef struct { int x0, y0, x1, y1; } fz_irect;
typedef struct { float a, b, c, d, e, f; } fz_matrix;
typedef struct { int x, y; } fz_point2i;

typedef unsigned char fz_byte;

#define FZ_STORE_UNLIMITED 0

// ---------------------------------------------------------------------------
// Error handling macros
// ---------------------------------------------------------------------------
// Simplified stubs -- real MuPDF uses setjmp/longjmp internally.

#define fz_try(ctx)      if (1)
#define fz_catch(ctx)    else if (0)
#define fz_always(ctx)

const char* fz_caught_message(fz_context* ctx);
int         fz_caught(fz_context* ctx);

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------

fz_context* fz_new_context(
    const fz_alloc_context* alloc,
    const fz_locks_context* locks,
    size_t max_store);

void fz_drop_context(fz_context* ctx);
void fz_register_document_handlers(fz_context* ctx);

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------

fz_document* fz_open_document(fz_context* ctx, const char* filename);
void         fz_drop_document(fz_context* ctx, fz_document* doc);
int          fz_count_pages(fz_context* ctx, fz_document* doc);

// ---------------------------------------------------------------------------
// Page
// ---------------------------------------------------------------------------

fz_page* fz_load_page(fz_context* ctx, fz_document* doc, int number);
void     fz_drop_page(fz_context* ctx, fz_page* page);
fz_rect  fz_bound_page(fz_context* ctx, fz_page* page);

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

fz_colorspace* fz_device_rgb(fz_context* ctx);
fz_colorspace* fz_device_rgba(fz_context* ctx);

fz_pixmap* fz_new_pixmap(
    fz_context* ctx,
    fz_colorspace* cs,
    int w, int h,
    int alpha);

fz_pixmap* fz_new_pixmap_with_bbox(
    fz_context* ctx,
    fz_colorspace* cs,
    fz_irect bbox,
    int alpha);

void     fz_drop_pixmap(fz_context* ctx, fz_pixmap* pixmap);
int      fz_pixmap_width(fz_context* ctx, fz_pixmap* pixmap);
int      fz_pixmap_height(fz_context* ctx, fz_pixmap* pixmap);
int      fz_pixmap_stride(fz_context* ctx, fz_pixmap* pixmap);
unsigned char* fz_pixmap_samples(fz_context* ctx, fz_pixmap* pixmap);
void     fz_clear_pixmap_with_value(fz_context* ctx, fz_pixmap* pixmap, int value);

fz_device* fz_new_draw_device(fz_context* ctx, fz_matrix transform, fz_pixmap* dest);
void       fz_drop_device(fz_context* ctx, fz_device* dev);
void       fz_run_page(fz_context* ctx, fz_page* page, fz_device* dev, fz_matrix transform, void* cookie);
void       fz_close_device(fz_context* ctx, fz_device* dev);

// ---------------------------------------------------------------------------
// Matrix helpers
// ---------------------------------------------------------------------------

fz_matrix fz_scale(float sx, float sy);
extern fz_matrix fz_identity;
extern const fz_rect fz_empty_rect;
extern const fz_rect fz_infinite_rect;
fz_irect  fz_round_rect(fz_rect rect);
fz_rect   fz_transform_rect(fz_rect rect, fz_matrix m);

#ifdef __cplusplus
} // extern "C"
#endif

#endif // MUPDF_FITZ_H
