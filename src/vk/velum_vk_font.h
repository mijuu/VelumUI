/* Glyph rasterization for the Vulkan backend.
 *
 * The core measures every string through the backend's `measure`, and draws it as one quad per
 * codepoint. That means the backend owes the library two things: an advance width per codepoint,
 * and an R8 coverage bitmap per (codepoint, pixel size) pair. Metal answers both with CoreText;
 * Vulkan needs its own answer because it also has to run on a device with no CoreText at all.
 *
 * Three builds share one interface:
 *
 *   VELUM_FONT_CORETEXT   macOS / iOS. Pure C CoreText + CoreGraphics (no Objective-C), ported
 *                         line for line from src/metal/velum_metal.m's glyph_build, so a Vulkan
 *                         frame on macOS is textually identical to the Metal one.
 *   VELUM_FONT_FREETYPE   Android and Linux. FreeType over a prioritized chain of system faces
 *                         with locale-aware CJK selection. This is the shipping Android path.
 *   neither               No rasterizer. The library still lays out with its deterministic width
 *                         estimator, which is what the headless logic tests run on.
 *
 * The Vk backend owns the atlas; this module only produces bytes.
 */
#ifndef VELUM_VK_FONT_H
#define VELUM_VK_FONT_H

#include <stdint.h>

/* One rasterized glyph. `pixels` is w*h bytes of R8 coverage, top row first, with a one-pixel
 * transparent border on every side so a bilinear sample can never bleed from the neighbour in
 * the atlas. Ownership passes to the caller, which frees it with free(). */
typedef struct velum_glyph_bmp_t {
    uint8_t *pixels;
    int32_t  w, h;
    /* Bearing in the same convention velum_metal.m uses: `ox` is the left edge relative to the
     * pen, `oy` is the bottom edge relative to the baseline measured upward, so the quad spans
     * y = [baseline - (oy + h), baseline - oy]. */
    float    ox, oy;
    float    advance;   /* pen advance in pixels */
} velum_glyph_bmp_t;

typedef struct velum_vk_font_t velum_vk_font_t;

/* `locale` is a BCP 47 hint ("zh-Hans", "ja", ...) used only to order the CJK faces. NULL means
 * the platform default. `font_path` is an optional file the host names as the primary face; NULL
 * means the platform chain only. A path that does not open is not fatal -- the chain is still
 * there. Returns NULL when no rasterizer is compiled in or nothing could be opened; the caller
 * then falls back to velum_text_estimate for measurement. */
velum_vk_font_t *velum_vk_font_create(const char *locale, const char *font_path);
void             velum_vk_font_destroy(velum_vk_font_t *f);

/* Rasterizes one codepoint at `size_px`. `style_key` selects the family the theme asked for:
 *   0  platform sans          (the historical single-font path)
 *   1  platform serif         (VELUM_FONT_SERIF, regular weight)
 *   2  platform serif, bold   (VELUM_FONT_SERIF, title tier)
 * It is part of the cache key, so the same codepoint can live in the atlas twice at different
 * weights. Returns 1 on success, 0 when no face in the chain has the codepoint (or the build has
 * no rasterizer). On success `out` is filled and out->pixels is non-NULL for any glyph with ink;
 * a space returns 1 with pixels == NULL, w == h == 0 and a valid advance, which is exactly what
 * the atlas wants. */
int velum_vk_font_rasterize(velum_vk_font_t *f, uint32_t cp, float size_px, int32_t style_key,
                            velum_glyph_bmp_t *out);

/* 1 when this build has a real rasterizer. The backend uses it to decide whether to allocate the
 * atlas at all. */
int velum_vk_font_available(void);

#endif /* VELUM_VK_FONT_H */