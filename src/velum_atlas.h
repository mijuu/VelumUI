/* The glyph atlas: one shelf packer, one glyph cache, one text emitter, shared by both backends.
 *
 * The two backends differ in exactly two places, and this module takes both as callbacks:
 *
 *   upload(user, x, y, w, h, pixels)   where a new glyph row lands. Metal writes straight into
 *                                      its MTLTexture. Vulkan copies into the frame's staging
 *                                      buffer and records a vkCmdCopyBufferToImage outside any
 *                                      render pass, so it reports failure when the ring is full
 *                                      and the glyph is simply retried next frame.
 *   push_quad(user, ...)               how one glyph quad enters the frame. Metal converts display
 *                                      pixels to NDC in the callback; Vulkan stores display pixels
 *                                      and lets its vertex shader do it.
 *
 * Everything else -- the hash probe, the shelf cursor, the ellipsis truncation, the advance
 * fallback, the style key -- is the same code, so the two renderers cannot drift.
 */
#ifndef VELUM_ATLAS_MODULE_H
#define VELUM_ATLAS_MODULE_H

#include <stdint.h>

#include "velum_font.h"
#include "velum_internal.h"

#define VELUM_ATLAS_W     2048
#define VELUM_ATLAS_H     2048
#define VELUM_GLYPH_SLOTS 8192

/* One cached glyph. `style` is part of the cache key: a runtime theme swap between families must
 * not hand back a glyph built from the other family's face. */
typedef struct velum_glyph_t {
    uint32_t cp;
    float    size;
    float    u0, v0, u1, v1;
    float    ox, oy, w, h, advance;
    int32_t  used;
    uint8_t  style;      /* 0 sans, 1 serif regular, 2 serif bold */
} velum_glyph_t;

/* Returns 1 when the row was accepted, 0 when this frame cannot take it (Vulkan staging full).
 * A 0 leaves the shelf cursor as it was, so the same glyph is retried next frame. */
typedef int (*velum_atlas_upload_fn)(void *user, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                     const uint8_t *pixels);

typedef void (*velum_quad_fn)(void *user, float x0, float y0, float x1, float y1,
                              float u0, float v0, float u1, float v1, velum_color_t col);

typedef struct velum_atlas_t {
    velum_font_t        *font;      /* NULL in a build with no rasterizer */
    velum_glyph_t       *glyphs;
    uint32_t             shelf_x, shelf_y, shelf_h;
    int32_t              full;      /* a glyph could not be placed: the warm pass must reset */
    velum_atlas_upload_fn upload;
    void                *upload_user;
} velum_atlas_t;

/* Allocates the glyph table and opens the rasterizer. Returns 0 only when the table cannot be
 * allocated; a NULL font (no rasterizer compiled in) is a normal, working state in which every
 * measurement falls back to velum_text_estimate. */
int  velum_atlas_init(velum_atlas_t *a, const char *locale, const char *font_path,
                      velum_atlas_upload_fn upload, void *upload_user);

/* Reopen the rasterizer for a new locale/font_path and drop every cached glyph.
 *
 * A runtime locale change has to invalidate the cache, not just swap the face: a Han codepoint
 * already rasterized from the Simplified face carries the Simplified glyph, and the cache key is
 * (codepoint, size, style) with no room for the locale. Clearing is cheap because the glyphs are
 * re-rasterized on demand by the next frame's warm pass. The atlas texture is left alone: stale
 * rows simply stop being referenced. */
void velum_atlas_set_locale(velum_atlas_t *a, const char *locale, const char *font_path);
void velum_atlas_destroy(velum_atlas_t *a);

/* The face family one text tier draws in: 0 sans, 1 serif, 2 serif bold, 3 mono, 4 mono bold.
 * A title takes the bold face of its family so a heading reads as a heading. */
uint8_t velum_text_style_key(const velum_context_t *ctx, int32_t tier);

float velum_atlas_measure(velum_atlas_t *a, const velum_context_t *ctx, const char *s,
                          int32_t tier, float size_px);

/* Rasterizes every codepoint the frame's text commands can reach -- plus U+2026, which a
 * truncation may append -- so all new rows exist before any pass opens. A no-op with no font.
 *
 * Returns 1 when the atlas was exhausted and had to be reset and re-warmed: every existing row's
 * uv is stale from that point, so the caller must repaint (the backends set chrome_dirty). */
int velum_atlas_warm_cmds(velum_atlas_t *a, const velum_context_t *ctx,
                          const velum_cmd_t *cmds, int32_t cmd_n);

/* Drops every cached glyph and restarts the shelf cursor. The texture is left alone: stale rows
 * simply stop being referenced, and the next frame's warm pass fills in what it needs. */
void velum_atlas_reset(velum_atlas_t *a);

/* Emits one VELUM_CMD_TEXT as glyph quads through push_quad. */
void velum_atlas_emit_text(velum_atlas_t *a, const velum_context_t *ctx, const velum_cmd_t *k,
                           velum_quad_fn push_quad, void *quad_user);

/* Shared text helpers, so the two backends cannot diverge on UTF-8 or on premultiplication. */
uint32_t      velum_utf8_next(const unsigned char **pp);
velum_color_t velum_premul_linear(velum_color_t straight);

#endif /* VELUM_ATLAS_MODULE_H */