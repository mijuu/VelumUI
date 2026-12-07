/* Glyph rasterization, shared by both backends.
 *
 * The core measures every string through the backend's `measure`, and the glyph atlas draws it as
 * one quad per codepoint. That means the library owes itself two things: an advance width per
 * codepoint, and an R8 coverage bitmap per (codepoint, pixel size) pair. This module is the only
 * place that answers both; the backends differ in where the bytes land, not in how they are made.
 *
 * Three builds share one interface, selected by a single define:
 *
 *   VELUM_FONT_CORETEXT   macOS / iOS. Pure C CoreText + CoreGraphics (no Objective-C). This is
 *                         what libvelum.dylib links, for the Metal backend and for MoltenVK.
 *   VELUM_FONT_FREETYPE   Android, Linux and Windows. FreeType over a prioritized chain of
 *                         system faces
 *                         with locale-aware CJK selection. This is the shipping Android path.
 *   neither               No rasterizer. The library still lays out with its deterministic width
 *                         estimator, which is what the headless logic tests run on.
 *
 * The atlas that consumes these bytes is src/velum_atlas.c; this module only produces them.
 */
#ifndef VELUM_FONT_H
#define VELUM_FONT_H

#include <stdint.h>

/* One rasterized glyph. `pixels` is w*h bytes of R8 coverage, top row first, with a one-pixel
 * transparent border on every side so a bilinear sample can never bleed from the neighbour in
 * the atlas. Ownership passes to the caller, which frees it with free(). */
typedef struct velum_glyph_bmp_t {
    uint8_t *pixels;
    int32_t  w, h;
    /* Bearing in the same convention both backends use: `ox` is the left edge relative to the
     * pen, `oy` is the bottom edge relative to the baseline measured upward, so the quad spans
     * y = [baseline - (oy + h), baseline - oy]. */
    float    ox, oy;
    float    advance;   /* pen advance in pixels */
} velum_glyph_bmp_t;

typedef struct velum_font_t velum_font_t;

/* `locale` is a BCP 47 hint ("zh-Hans", "ja", ...) used only to order the CJK faces. NULL means
 * the platform default. `font_path` is an optional file the host names as the primary face; NULL
 * means the platform chain only. A path that does not open is not fatal -- the chain is still
 * there. Returns NULL when no rasterizer is compiled in or nothing could be opened; the caller
 * then falls back to velum_text_estimate for measurement. */
velum_font_t *velum_font_create(const char *locale, const char *font_path);
void          velum_font_destroy(velum_font_t *f);

/* Rasterizes one codepoint at `size_px`. `style_key` selects the family the theme asked for:
 *   0  platform sans          (the historical single-font path)
 *   1  platform serif         (VELUM_FONT_SERIF, regular weight)
 *   2  platform serif, bold   (VELUM_FONT_SERIF, title tier)
 *   3  platform mono          (VELUM_FONT_MONO, regular weight)
 *   4  platform mono, bold    (VELUM_FONT_MONO, title tier)
 * It is part of the cache key, so the same codepoint can live in the atlas twice at different
 * weights. Returns 1 on success, 0 when no face in the chain has the codepoint (or the build has
 * no rasterizer). On success `out` is filled and out->pixels is non-NULL for any glyph with ink;
 * a space returns 1 with pixels == NULL, w == h == 0 and a valid advance, which is exactly what
 * the atlas wants. */
int velum_font_rasterize(velum_font_t *f, uint32_t cp, float size_px, int32_t style_key,
                         velum_glyph_bmp_t *out);

/* 1 when this build has a real rasterizer. The atlas uses it to decide whether allocating glyph
 * slots is worth anything. */
int velum_font_available(void);

#endif /* VELUM_FONT_H */