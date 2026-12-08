/* The shared glyph atlas. See velum_atlas.h for the two-callback contract.
 *
 * The shelf packer is deliberately dumb: one row at a time, left to right, one pixel of gutter
 * between glyphs and one pixel around the atlas edge, so a bilinear sample at a quad's edge can
 * never reach a neighbour's ink. 2048 x 2048 holds a few thousand glyphs at UI sizes, which is far
 * more than a menu of this kind ever asks for.
 */
#include "velum_atlas.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "velum_internal.h"

/* ---------------------------------------------------------------------------------------------
 * Cache
 * ------------------------------------------------------------------------------------------- */

static uint32_t glyph_lookup(velum_glyph_t *g, uint32_t cp, float size, uint8_t style) {
    uint32_t h = (cp * 2654435761u) ^ ((uint32_t)(size * 4.0f) * 40503u) ^
                 (uint32_t)style * 92345u;
    for (uint32_t i = 0; i < VELUM_GLYPH_SLOTS; ++i) {
        uint32_t k = (h + i) % VELUM_GLYPH_SLOTS;
        if (!g[k].used) return k;
        if (g[k].cp == cp && g[k].style == style && fabsf(g[k].size - size) < 0.02f) return k;
    }
    return VELUM_GLYPH_SLOTS;
}

static int atlas_alloc(velum_atlas_t *a, int32_t w, int32_t h, float *u0, float *v0) {
    if (w <= 0 || h <= 0) return 0;
    if (a->shelf_x + (uint32_t)w + 1u > VELUM_ATLAS_W) {
        a->shelf_x = 1;
        a->shelf_y += a->shelf_h + 1;
        a->shelf_h = 0;
    }
    if (a->shelf_y + (uint32_t)h + 1u > VELUM_ATLAS_H) return 0;
    *u0 = (float)a->shelf_x / VELUM_ATLAS_W;
    *v0 = (float)a->shelf_y / VELUM_ATLAS_H;
    a->shelf_x += (uint32_t)w + 1;
    if ((uint32_t)h > a->shelf_h) a->shelf_h = (uint32_t)h;
    return 1;
}

static int glyph_build(velum_atlas_t *a, velum_glyph_t *g, uint32_t cp, float size,
                       uint8_t style) {
    velum_glyph_bmp_t bmp;
    if (!velum_font_rasterize(a->font, cp, size, (int32_t)style, &bmp)) return 0;

    g->cp = cp;
    g->size = size;
    g->style = style;
    g->advance = bmp.advance;

    if (!bmp.pixels || bmp.w <= 2 || bmp.h <= 2) {
        /* A space, or a codepoint with no ink at this size: valid, but there is nothing to
         * upload, so the glyph is cached with empty uv and never drawn. */
        g->u0 = g->v0 = g->u1 = g->v1 = 0.0f;
        g->ox = g->oy = 0.0f;
        g->w = g->h = 0.0f;
        g->used = 1;
        free(bmp.pixels);
        return 1;
    }

    float u0 = 0.0f, v0 = 0.0f;
    /* The shelf cursor is the only allocated state a failed upload could leak, so it is saved
     * here and restored below. Vulkan reports failure when its staging ring is full; the glyph
     * then simply gets another chance next frame. */
    uint32_t sx = a->shelf_x, sy = a->shelf_y, sh = a->shelf_h;
    if (!atlas_alloc(a, bmp.w, bmp.h, &u0, &v0)) {
        /* The atlas itself is exhausted, not the frame: mark it so the warm pass can start over
         * instead of asking for the same glyph forever. */
        a->full = 1;
        free(bmp.pixels);
        return 0;
    }

    int accepted = 1;
    if (a->upload) {
        accepted = a->upload(a->upload_user, (uint32_t)(u0 * VELUM_ATLAS_W),
                             (uint32_t)(v0 * VELUM_ATLAS_H), (uint32_t)bmp.w, (uint32_t)bmp.h,
                             bmp.pixels);
    }
    if (!accepted) {
        a->shelf_x = sx;
        a->shelf_y = sy;
        a->shelf_h = sh;
        free(bmp.pixels);
        return 0;   /* the frame cannot take this row: retry next frame */
    }

    g->ox = bmp.ox;
    g->oy = bmp.oy;
    g->w = (float)bmp.w;
    g->h = (float)bmp.h;
    g->u0 = u0;
    g->v0 = v0;
    g->u1 = u0 + (float)bmp.w / VELUM_ATLAS_W;
    g->v1 = v0 + (float)bmp.h / VELUM_ATLAS_H;
    g->used = 1;
    free(bmp.pixels);
    return 1;
}

/* The advance for one codepoint, building the glyph on first use. A codepoint no face in the
 * chain carries is drawn at a fixed fraction of the size, so text stays legible and the layout
 * stays deterministic instead of collapsing to nothing. */
static const velum_glyph_t *glyph_get(velum_atlas_t *a, uint32_t cp, float size, uint8_t style,
                                      float *advance) {
    uint32_t k = glyph_lookup(a->glyphs, cp, size, style);
    if (k >= VELUM_GLYPH_SLOTS) {
        /* The cache has no free slot: a reset is the only way back, and the warm pass needs to
         * know that as well. */
        a->full = 1;
        *advance = size * 0.55f;
        return NULL;
    }
    if (!a->glyphs[k].used && !glyph_build(a, &a->glyphs[k], cp, size, style)) {
        *advance = size * 0.55f;
        return NULL;
    }
    *advance = a->glyphs[k].advance;
    return &a->glyphs[k];
}

/* ---------------------------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------------------------- */

int velum_atlas_init(velum_atlas_t *a, const char *locale, const char *font_path,
                     velum_atlas_upload_fn upload, void *upload_user) {
    if (!a) return 0;
    memset(a, 0, sizeof *a);
    a->glyphs = (velum_glyph_t *)calloc(VELUM_GLYPH_SLOTS, sizeof(velum_glyph_t));
    if (!a->glyphs) return 0;
    a->shelf_x = 1;
    a->shelf_y = 1;
    a->shelf_h = 0;
    a->upload = upload;
    a->upload_user = upload_user;
    /* A build with no rasterizer is a supported state: the atlas still measures, through
     * velum_atlas_measure's estimator fallback, and simply draws no text. */
    a->font = velum_font_create(locale, font_path);
    return 1;
}

void velum_atlas_destroy(velum_atlas_t *a) {
    if (!a) return;
    velum_font_destroy(a->font);
    free(a->glyphs);
    memset(a, 0, sizeof *a);
}

void velum_atlas_reset(velum_atlas_t *a) {
    if (!a || !a->glyphs) return;
    /* The shelf cursor and the glyph table are the only allocation state. The texture is left
     * alone: stale rows simply stop being referenced, exactly as a locale change leaves them. */
    memset(a->glyphs, 0, (size_t)VELUM_GLYPH_SLOTS * sizeof *a->glyphs);
    a->shelf_x = 1;
    a->shelf_y = 1;
    a->shelf_h = 0;
    a->full = 0;
}

void velum_atlas_set_locale(velum_atlas_t *a, const char *locale, const char *font_path) {
    if (!a || !a->glyphs) return;
    /* Faces first: if the new one cannot be opened the atlas keeps measuring through the
     * estimator rather than through a destroyed pointer. */
    velum_font_destroy(a->font);
    a->font = velum_font_create(locale, font_path);
    /* Every cached glyph belongs to the old face's rendering of its codepoint, and the cache key
     * carries no locale, so the table has to start over. */
    velum_atlas_reset(a);
}

/* ---------------------------------------------------------------------------------------------
 * Measurement and text emission
 * ------------------------------------------------------------------------------------------- */

uint8_t velum_text_style_key(const velum_context_t *ctx, int32_t tier) {
    if (!ctx) return 0;
    if (ctx->theme.font_style == VELUM_FONT_SERIF) return (tier == 0) ? 2 : 1;
    if (ctx->theme.font_style == VELUM_FONT_MONO) return (tier == 0) ? 4 : 3;
    return 0;
}

float velum_atlas_measure(velum_atlas_t *a, const velum_context_t *ctx, const char *s,
                          int32_t tier, float size_px) {
    if (!s || !*s) return 0.0f;
    if (!a || !a->glyphs || !a->font) return velum_text_estimate(s, size_px);
    uint8_t style = velum_text_style_key(ctx, tier);

    float w = 0.0f;
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        uint32_t cp = velum_utf8_next(&p);
        float adv = 0.0f;
        if (!glyph_get(a, cp, size_px, style, &adv)) adv = size_px * 0.55f;
        w += adv;
    }
    return w;
}

static void warm_pass(velum_atlas_t *a, const velum_context_t *ctx,
                      const velum_cmd_t *cmds, int32_t cmd_n) {
    for (int32_t i = 0; i < cmd_n; ++i) {
        const velum_cmd_t *k = &cmds[i];
        if (k->kind != VELUM_CMD_TEXT || !k->text) continue;
        float size = k->size > 0.0f ? k->size : 16.0f;
        uint8_t style = velum_text_style_key(ctx, k->tier);
        for (const unsigned char *p = (const unsigned char *)k->text; *p; ) {
            uint32_t cp = velum_utf8_next(&p);
            float adv = 0.0f;
            (void)glyph_get(a, cp, size, style, &adv);
        }
        /* The ellipsis emit_text may append to a truncated label. */
        float adv = 0.0f;
        (void)glyph_get(a, 0x2026u, size, style, &adv);
    }
}

int velum_atlas_warm_cmds(velum_atlas_t *a, const velum_context_t *ctx,
                          const velum_cmd_t *cmds, int32_t cmd_n) {
    if (!a || !a->glyphs || !a->font || !cmds) return 0;
    warm_pass(a, ctx, cmds, cmd_n);

    /* A crowded atlas is not a permanent failure: the glyphs this frame still misses are exactly
     * the ones it just asked for, so one reset plus one more pass recovers all of them. The
     * caller repaints because the texture now holds new rows. */
    if (!a->full) return 0;
    velum_atlas_reset(a);
    warm_pass(a, ctx, cmds, cmd_n);
    return 1;
}

/* Draws the run [s, end) and returns the pen position after it. `sc` is the command's affine
 * glyph scale: only the quads and the advances take it, never the measure, so a scaling label
 * never re-runs the ellipsis or churns the glyph atlas while it animates. */
static float emit_run(velum_atlas_t *a, const char *s, const char *end, float pen, float base_y,
                      float size, velum_color_t col, float sc, uint8_t style,
                      velum_quad_fn push_quad, void *quad_user) {
    const unsigned char *p = (const unsigned char *)s;
    const unsigned char *stop = (const unsigned char *)end;
    while (*p && p < stop) {
        uint32_t cp = velum_utf8_next(&p);
        float adv = 0.0f;
        const velum_glyph_t *g = glyph_get(a, cp, size, style, &adv);
        if (g && g->u1 > g->u0)
            push_quad(quad_user, pen + g->ox * sc, base_y - (g->oy + g->h) * sc,
                      pen + (g->ox + g->w) * sc, base_y - g->oy * sc,
                      g->u0, g->v0, g->u1, g->v1, col);
        pen += adv * sc;
    }
    return pen;
}

void velum_atlas_emit_text(velum_atlas_t *a, const velum_context_t *ctx, const velum_cmd_t *k,
                           velum_quad_fn push_quad, void *quad_user) {
    if (!a || !a->font || !k || !k->text || !push_quad) return;
    float size = k->size > 0.0f ? k->size : 16.0f;
    const char *text = k->text;
    const char *end = text + strlen(text);
    const char *ell = "\u2026";
    uint8_t style = velum_text_style_key(ctx, k->tier);
    float ell_w = 0.0f;
    float w = velum_atlas_measure(a, ctx, text, k->tier, size);

    /* A label wider than its column is cut at a codepoint boundary and closed with an ellipsis,
     * so a long German or Russian string never bleeds into the widget column beside it. */
    if (k->max_w > 0.0f && w > k->max_w) {
        ell_w = velum_atlas_measure(a, ctx, ell, k->tier, size);
        float budget = k->max_w - ell_w;
        if (budget < 0.0f) budget = 0.0f;
        const unsigned char *p = (const unsigned char *)text;
        const unsigned char *cut = p;
        float acc = 0.0f;
        while (*p) {
            uint32_t cp = velum_utf8_next(&p);
            float adv = 0.0f;
            (void)glyph_get(a, cp, size, style, &adv);
            if (acc + adv > budget) break;
            acc += adv;
            cut = p;
        }
        end = (const char *)cut;
        w = acc + ell_w;
    }

    float x = k->x;
    float off_x = 0.0f;
    if (k->align == 1) off_x = (k->max_w - w) * 0.5f;
    else if (k->align == 2) off_x = k->max_w - w;

    velum_color_t col = velum_premul_linear(k->fill);
    float sc = k->scale > 0.0f ? k->scale : 1.0f;
    /* k->max_w and the measured width stay unscaled, so the alignment offset has to take the
     * scale too: a shrinking label must stay centred (or right-aligned) in its own column. */
    x += off_x * sc;
    /* k->y is the line's top in layout units; the baseline follows the glyph scale so a
     * shrinking label shrinks about its own origin and its optical centre stays put. */
    float base_y = k->y + size * 0.86f * sc;
    float pen = emit_run(a, text, end, x, base_y, size, col, sc, style, push_quad, quad_user);
    if (ell_w > 0.0f)
        (void)emit_run(a, ell, ell + strlen(ell), pen, base_y, size, col, sc, style,
                       push_quad, quad_user);
}

/* ---------------------------------------------------------------------------------------------
 * Shared helpers
 * ------------------------------------------------------------------------------------------- */

uint32_t velum_utf8_next(const unsigned char **pp) {
    const unsigned char *p = *pp;
    uint32_t cp;
    if (p[0] < 0x80u) { cp = p[0]; *pp = p + 1; }
    else if ((p[0] & 0xE0u) == 0xC0u) {
        cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu); *pp = p + 2;
    } else if ((p[0] & 0xF0u) == 0xE0u) {
        cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) |
             (uint32_t)(p[2] & 0x3Fu); *pp = p + 3;
    } else {
        cp = ((uint32_t)(p[0] & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) |
             ((uint32_t)(p[2] & 0x3Fu) << 6) | (uint32_t)(p[3] & 0x3Fu); *pp = p + 4;
    }
    return cp;
}

velum_color_t velum_premul_linear(velum_color_t straight) {
    velum_color_t l = velum_color_linear(&straight);
    l.r *= l.a;
    l.g *= l.a;
    l.b *= l.a;
    return l;
}