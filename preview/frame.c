/* Procedural game frames for the preview hosts.
 *
 * Four scenes, one shared generator. Every pixel comes from math; nothing is loaded from disk.
 * Designed as high-contrast, art-directed backdrops for frosted-glass UI panels:
 *   - Linear-space lighting with ACES filmic tone mapping and LUT-based sRGB encoding
 *   - Analytic anti-aliasing on horizons, architecture, and planetary limbs
 *   - Strict C11, no dependencies beyond libm, zero heap allocations
 */
#include "frame.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Fast math, noise, and filmic output helpers
 * ------------------------------------------------------------------------------------------- */

static float fclamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static float fmix(float a, float b, float t) { return a + (b - a) * t; }
static float fractf(float x) { return x - floorf(x); }
static float fpow2(float x) { return x * x; }

static float fsmooth(float e0, float e1, float x) {
    float t = fclamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static uint32_t hash32(uint32_t x) {
    x ^= x >> 13;
    x *= 0x85ebca6bu;
    x ^= x >> 16;
    return x;
}

static float hash01(int x, int y) {
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u;
    h = hash32(h);
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

static float hash1d(int x) {
    uint32_t h = hash32((uint32_t)x * 0x27d4eb2du ^ 0x165667b1u);
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

static float vnoise1(float x) {
    int xi = (int)floorf(x);
    float xf = x - (float)xi;
    float s = xf * xf * (3.0f - 2.0f * xf);
    return fmix(hash1d(xi), hash1d(xi + 1), s);
}

static float ridge1d(float x, int octaves) {
    float sum = 0.0f, amp = 0.5f, weight = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        float n = 1.0f - fabsf(vnoise1(x) * 2.0f - 1.0f);
        n = n * n * weight;
        weight = fclamp01(n * 1.65f);
        sum += n * amp;
        x = x * 2.07f + 3.17f;
        amp *= 0.5f;
    }
    return sum;
}

static float vnoise(float x, float y) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float xf = x - (float)xi, yf = y - (float)yi;
    float a = hash01(xi, yi), b = hash01(xi + 1, yi);
    float c = hash01(xi, yi + 1), d = hash01(xi + 1, yi + 1);
    float sx = xf * xf * (3.0f - 2.0f * xf);
    float sy = yf * yf * (3.0f - 2.0f * yf);
    return fmix(fmix(a, b, sx), fmix(c, d, sx), sy);
}

static float vfbm(float x, float y, int octaves) {
    float sum = 0.0f, amp = 0.5f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * vnoise(x, y);
        x = x * 2.03f + 1.7f;
        y = y * 2.01f - 1.3f;
        amp *= 0.5f;
    }
    return sum;
}

static float ridge_fbm(float x, float y, int octaves) {
    float sum = 0.0f, amp = 0.5f, weight = 1.0f;
    for (int i = 0; i < octaves; ++i) {
        float n = 1.0f - fabsf(vnoise(x, y) * 2.0f - 1.0f);
        n = n * n * weight;
        weight = fclamp01(n * 1.7f);
        sum += n * amp;
        x = x * 2.07f + 3.1f;
        y = y * 2.03f + 1.9f;
        amp *= 0.5f;
    }
    return sum;
}

static uint32_t rng_next(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static float rng_f(uint32_t *s) {
    return (float)(rng_next(s) >> 8) * (1.0f / 16777216.0f);
}

/* 1024-entry LUT for ACES filmic tone map + linear->sRGB (avoids 3x powf per pixel). */
static uint8_t s_tonemap_lut[1025];
static int s_lut_ready = 0;

static void ensure_tonemap_lut(void) {
    if (s_lut_ready) return;
    /* Map linear [0..8] via x/(1+x) compression into LUT index, or direct ACES on [0..6]. */
    for (int i = 0; i <= 1024; ++i) {
        /* Non-uniform input mapping: t in [0..1] -> x = 6.0 * t^2 for extra shadow precision */
        float t = (float)i * (1.0f / 1024.0f);
        float x = 6.0f * t * t;
        float aces = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
        aces = fclamp01(aces);
        float srgb = (aces <= 0.0031308f)
                   ? (12.92f * aces)
                   : (1.055f * powf(aces, 1.0f / 2.4f) - 0.055f);
        int v = (int)(fclamp01(srgb) * 255.0f + 0.5f);
        s_tonemap_lut[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    s_lut_ready = 1;
}

static inline float lut_encode(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 6.0f) return 255.0f;
    float idx = sqrtf(x * (1.0f / 6.0f)) * 1024.0f;
    int i0 = (int)idx;
    if (i0 >= 1024) return (float)s_tonemap_lut[1024];
    float frac = idx - (float)i0;
    return fmix((float)s_tonemap_lut[i0], (float)s_tonemap_lut[i0 + 1], frac);
}

/* Linear RGB -> subtle vignette -> ACES + sRGB LUT -> 1-LSB dither -> RGBA8. */
static void store_px_film(uint8_t *px, int w, int x, int y, float u, float v,
                          float r, float g, float b) {
    float vx = (u - 0.5f) * 1.12f;
    float vy = (v - 0.5f);
    float vig = 1.0f - 0.28f * (vx * vx + vy * vy);

    float sr = lut_encode(r * vig);
    float sg = lut_encode(g * vig);
    float sb = lut_encode(b * vig);

    float d = (hash01(x * 3 + 11, y * 5 + 7) - 0.5f) * 1.5f;
    sr += d; sg += d; sb += d;

    uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    p[0] = (uint8_t)(sr < 0.0f ? 0.0f : sr > 255.0f ? 255.0f : sr);
    p[1] = (uint8_t)(sg < 0.0f ? 0.0f : sg > 255.0f ? 255.0f : sg);
    p[2] = (uint8_t)(sb < 0.0f ? 0.0f : sb > 255.0f ? 255.0f : sb);
    p[3] = 255;
}

/* Soft screen-blended bloom for stars, embers, and window halos (no harsh clipping). */
static void add_glow(uint8_t *px, int w, int h, float cx, float cy, float rad,
                     float r, float g, float b, float intensity) {
    if (rad <= 0.0f) return;
    float span = rad * 2.4f;
    int x0 = (int)(cx - span), x1 = (int)(cx + span) + 1;
    int y0 = (int)(cy - span), y1 = (int)(cy + span) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    float inv = 1.0f / (rad * rad);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            float dx = (float)x - cx, dy = (float)y - cy;
            float a = expf(-(dx * dx + dy * dy) * inv) * intensity;
            if (a < 0.002f) continue;
            uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            float pr = (float)p[0] * (1.0f / 255.0f);
            float pg = (float)p[1] * (1.0f / 255.0f);
            float pb = (float)p[2] * (1.0f / 255.0f);
            pr += (1.0f - pr) * fclamp01(r * a);
            pg += (1.0f - pg) * fclamp01(g * a);
            pb += (1.0f - pb) * fclamp01(b * a);
            p[0] = (uint8_t)(pr * 255.0f);
            p[1] = (uint8_t)(pg * 255.0f);
            p[2] = (uint8_t)(pb * 255.0f);
        }
    }
}

/* Analytic AA coverage for boxes and pitched Gothic roofs. */
static float cov_box(float u, float v, float x0, float y0, float x1, float y1, float aa) {
    float dx = fmaxf(x0 - u, u - x1);
    float dy = fmaxf(y0 - v, v - y1);
    return 1.0f - fsmooth(-aa, aa, fmaxf(dx, dy));
}

static float cov_roof(float u, float v, float cx, float peak_v, float base_v,
                      float half_w, float aa) {
    float t = (v - peak_v) / (base_v - peak_v);
    float hw = half_w * fclamp01(t);
    float dv = fmaxf(peak_v - v, v - base_v);
    float du = fabsf(u - cx) - hw;
    return 1.0f - fsmooth(-aa, aa, fmaxf(du, dv));
}

/* ---------------------------------------------------------------------------------------------
 * Castle: Moonlit Gothic citadel over alpine lake with mirror reflection
 * ------------------------------------------------------------------------------------------- */

static void castle_eval_above(float u, float v, float aspect, float aa, int is_refl,
                              float *out_r, float *out_g, float *out_b) {
    const float hz = 0.675f;
    const float moon_u = 0.34f, moon_v = 0.22f; /* Upper-left moon lights castle's left facets */

    float mx = (u - moon_u) * aspect;
    float my = v - moon_v;
    float md2 = mx * mx + my * my;
    float md = sqrtf(md2);

    /* Deep twilight indigo -> lavender-blue horizon */
    float t = fclamp01(v / hz);
    float t2 = t * t;
    float r = fmix(0.010f, 0.088f, t2);
    float g = fmix(0.018f, 0.092f, t * 0.55f + t2 * 0.45f);
    float b = fmix(0.052f, 0.195f, t);

    /* Dual-layer moon halo + crisp lunar disc with maria shading */
    float halo = expf(-md * 4.8f) * 0.28f + expf(-md2 * 38.0f) * 0.36f;
    r += 0.36f * halo;
    g += 0.48f * halo;
    b += 0.78f * halo;

    float moon_r = 0.048f;
    float disc = 1.0f - fsmooth(moon_r - aa * 1.8f, moon_r + aa * 1.8f, md);
    if (disc > 0.001f) {
        float maria = vfbm(mx * 24.0f + 3.2f, my * 24.0f + 1.9f, is_refl ? 2 : 3);
        float shade = 0.78f + 0.30f * fsmooth(0.36f, 0.72f, maria);
        r = fmix(r, 1.85f * shade, disc);
        g = fmix(g, 1.92f * shade, disc);
        b = fmix(b, 2.15f * shade, disc);
    }

    /* High cloud ribbons, silver-rimmed near the moon */
    if (v > 0.12f && v < 0.56f) {
        float cn = vfbm(u * 2.6f + 0.8f, v * 7.2f + 0.3f, is_refl ? 2 : 4);
        float band = expf(-fpow2((v - 0.27f) / 0.10f))
                   + 0.65f * expf(-fpow2((v - 0.43f) / 0.075f));
        float cover = fsmooth(0.45f, 0.75f, cn) * band * 0.54f;
        if (cover > 0.002f) {
            float silver = expf(-md * 4.0f);
            r = fmix(r, fmix(0.040f, 0.44f, silver), cover);
            g = fmix(g, fmix(0.052f, 0.50f, silver), cover);
            b = fmix(b, fmix(0.115f, 0.70f, silver), cover);
        }
    }

    /* Far alpine ridge (atmospheric perspective) */
    float m1 = hz - 0.105f - 0.080f * ridge1d(u * 2.3f + 0.6f, 4);
    float m1_cov = fsmooth(m1 - aa, m1 + aa, v);
    if (m1_cov > 0.001f) {
        float fog = fsmooth(m1, hz, v);
        r = fmix(r, fmix(0.028f, 0.090f, fog * 0.78f), m1_cov);
        g = fmix(g, fmix(0.038f, 0.102f, fog * 0.78f), m1_cov);
        b = fmix(b, fmix(0.084f, 0.175f, fog * 0.78f), m1_cov);
    }

    /* Mid mountain ridge */
    float m2 = hz - 0.052f - 0.058f * ridge1d(u * 3.5f + 4.4f, 4);
    float m2_cov = fsmooth(m2 - aa, m2 + aa, v);
    if (m2_cov > 0.001f) {
        float fog = fsmooth(m2, hz, v);
        r = fmix(r, fmix(0.014f, 0.048f, fog * 0.65f), m2_cov);
        g = fmix(g, fmix(0.020f, 0.056f, fog * 0.65f), m2_cov);
        b = fmix(b, fmix(0.044f, 0.102f, fog * 0.65f), m2_cov);
    }

    /* Rocky promontory supporting the citadel on the right */
    float prom = hz - 0.010f
               - 0.052f * expf(-fpow2((u - 0.79f) / 0.145f))
               - 0.016f * ridge1d(u * 7.5f + 1.2f, 3) * fsmooth(0.55f, 0.72f, u);
    float prom_cov = fsmooth(prom - aa, prom + aa, v);
    if (prom_cov > 0.001f) {
        float rim = expf(-fabsf(v - prom) * 190.0f) * fsmooth(0.58f, 0.78f, u);
        r = fmix(r, 0.008f + 0.065f * rim, prom_cov);
        g = fmix(g, 0.010f + 0.088f * rim, prom_cov);
        b = fmix(b, 0.020f + 0.148f * rim, prom_cov);
    }

    /* Arched stone viaduct descending left from the keep into the valley mist */
    if (u > 0.56f && u < 0.715f && v > hz - 0.085f) {
        float bt = (0.715f - u) / 0.155f;
        float deck = (hz - 0.060f) + 0.052f * bt;
        float deck_cov = cov_box(u, v, 0.56f, deck - 0.004f, 0.715f, deck + 0.005f, aa);
        float arch_phase = fractf(bt * 4.0f);
        float pier = cov_box(arch_phase, v, 0.0f, deck, 0.18f, hz + 0.01f, aa * 6.0f);
        float arch_d = fpow2((arch_phase - 0.58f) / 0.36f) + fpow2((v - (deck + 0.022f)) / 0.020f);
        float spandrel = (v > deck && v < deck + 0.022f && arch_d > 1.0f) ? 1.0f : 0.0f;
        float bridge = fmaxf(deck_cov, fmaxf(pier, spandrel));
        if (bridge > 0.001f) {
            float top_rim = expf(-fabsf(v - (deck - 0.004f)) * 280.0f);
            r = fmix(r, 0.009f + 0.055f * top_rim, bridge);
            g = fmix(g, 0.012f + 0.075f * top_rim, bridge);
            b = fmix(b, 0.024f + 0.125f * top_rim, bridge);
        }
    }

    /* Gothic Citadel silhouette (concentrated at u = 0.69..0.90) */
    if (u > 0.675f && u < 0.925f && v > 0.13f) {
        float base = hz - 0.048f;
        float c_wall  = cov_box(u, v, 0.692f, base - 0.072f, 0.896f, base + 0.040f, aa);
        float c_keep  = cov_box(u, v, 0.746f, base - 0.230f, 0.840f, base + 0.030f, aa);
        float c_ltow  = cov_box(u, v, 0.698f, base - 0.172f, 0.732f, base + 0.035f, aa);
        float c_rtow  = cov_box(u, v, 0.856f, base - 0.200f, 0.890f, base + 0.035f, aa);
        float c_spire = cov_box(u, v, 0.779f, base - 0.322f, 0.807f, base - 0.225f, aa);
        float c_r1    = cov_roof(u, v, 0.793f, base - 0.432f, base - 0.318f, 0.021f, aa);
        float c_r2    = cov_roof(u, v, 0.715f, base - 0.262f, base - 0.168f, 0.021f, aa);
        float c_r3    = cov_roof(u, v, 0.873f, base - 0.292f, base - 0.196f, 0.021f, aa);
        float c_subr  = cov_roof(u, v, 0.758f, base - 0.285f, base - 0.226f, 0.015f, aa);
        float c_pole  = cov_box(u, v, 0.7922f, base - 0.468f, 0.7938f, base - 0.430f, aa);

        /* Battlement merlons along curtain wall */
        float c_merl = 0.0f;
        if (v > base - 0.082f && v < base - 0.068f && u > 0.692f && u < 0.896f) {
            float mf = fractf((u - 0.692f) / 0.013f);
            c_merl = cov_box(mf, v, 0.15f, base - 0.080f, 0.65f, base - 0.070f, aa * 4.0f);
        }

        float castle = fmaxf(fmaxf(c_wall, c_keep), fmaxf(c_ltow, c_rtow));
        castle = fmaxf(castle, fmaxf(c_spire, fmaxf(c_merl, c_pole)));
        castle = fmaxf(castle, fmaxf(fmaxf(c_r1, c_r2), fmaxf(c_r3, c_subr)));

        if (castle > 0.001f) {
            /* Left-facing moonlight rim (consistent with moon at u = 0.34) */
            float rim = 0.0f;
            rim = fmaxf(rim, c_keep  * expf(-fabsf(u - 0.746f) * 360.0f));
            rim = fmaxf(rim, c_ltow  * expf(-fabsf(u - 0.698f) * 360.0f));
            rim = fmaxf(rim, c_rtow  * expf(-fabsf(u - 0.856f) * 360.0f));
            rim = fmaxf(rim, c_spire * expf(-fabsf(u - 0.779f) * 360.0f));
            rim = fmaxf(rim, c_wall  * expf(-fabsf(u - 0.692f) * 360.0f));

            float cr = 0.009f + 0.095f * rim;
            float cg = 0.012f + 0.130f * rim;
            float cb = 0.025f + 0.220f * rim;

            /* Subtle slate tint on roofs */
            float roofs = fmaxf(fmaxf(c_r1, c_r2), fmaxf(c_r3, c_subr));
            cr = fmix(cr, cr + 0.006f, roofs);
            cg = fmix(cg, cg + 0.010f, roofs);
            cb = fmix(cb, cb + 0.022f, roofs);

            /* Warm amber lancet windows */
            float win = 0.0f;
            if (c_keep > 0.75f && v > base - 0.200f && v < base - 0.085f) {
                float wu = (u - 0.752f) / 0.017f;
                float wv = (v - (base - 0.200f)) / 0.032f;
                if (hash01((int)floorf(wu) + 19, (int)floorf(wv) + 7) > 0.58f) {
                    win = fmaxf(win, cov_box(fractf(wu), fractf(wv), 0.34f, 0.22f, 0.66f, 0.78f, 0.10f));
                }
            }
            if ((c_ltow > 0.75f || c_rtow > 0.75f) && v > base - 0.155f && v < base - 0.080f) {
                float wu = (u - 0.700f) / 0.016f;
                float wv = (v - (base - 0.155f)) / 0.030f;
                if (hash01((int)floorf(wu) + 43, (int)floorf(wv) + 11) > 0.64f) {
                    win = fmaxf(win, cov_box(fractf(wu), fractf(wv), 0.35f, 0.24f, 0.65f, 0.76f, 0.10f));
                }
            }
            /* Warm arched gatehouse portal */
            float gate_d = fpow2((u - 0.793f) / 0.011f) + fpow2((v - (base - 0.018f)) / 0.014f);
            if (gate_d < 1.0f || (fabsf(u - 0.793f) < 0.011f && v > base - 0.018f && v < base + 0.008f)) {
                float gglow = fsmooth(base - 0.032f, base + 0.008f, v);
                cr = 0.02f + 1.10f * gglow;
                cg = 0.01f + 0.45f * gglow;
                cb = 0.01f + 0.12f * gglow;
            } else if (win > 0.001f) {
                cr = fmix(cr, 2.40f, win);
                cg = fmix(cg, 1.28f, win);
                cb = fmix(cb, 0.36f, win);
            }

            r = fmix(r, cr, castle);
            g = fmix(g, cg, castle);
            b = fmix(b, cb, castle);
        }
    }

    /* Valley mist hugging the shoreline */
    float mist_n = is_refl ? 0.5f : vfbm(u * 4.2f, v * 12.0f, 3);
    float mist = expf(-fpow2((v - hz) / 0.042f)) * (0.24f + 0.32f * mist_n);
    r = fmix(r, 0.11f, mist);
    g = fmix(g, 0.14f, mist);
    b = fmix(b, 0.24f, mist);

    *out_r = r; *out_g = g; *out_b = b;
}

static void scene_castle(uint8_t *px, int w, int h) {
    ensure_tonemap_lut();
    const float hz = 0.675f;
    const float aspect = (float)w / (float)(h > 1 ? h : 1);
    const float aa = 1.25f / (float)(h > 1 ? h : 1);

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);
            float r, g, b;

            if (v <= hz) {
                castle_eval_above(u, v, aspect, aa, 0, &r, &g, &b);
            } else {
                /* Perspective-rippled alpine lake reflection */
                float d = (v - hz) / (1.0f - hz);
                float rip = (vnoise(u * 26.0f, 2.0f / (d + 0.07f)) - 0.5f) * (0.006f + 0.020f * d);
                float rv = fclamp01(hz - (v - hz) * 1.18f);
                castle_eval_above(fclamp01(u + rip), rv, aspect, aa * 2.0f, 1, &r, &g, &b);

                float fresnel = fmix(0.42f, 0.78f, sqrtf(d));
                r = fmix(0.007f, r * 0.65f, fresnel);
                g = fmix(0.013f, g * 0.70f, fresnel);
                b = fmix(0.030f, b * 0.82f, fresnel);

                /* Moonlit water glints */
                float glint_x = expf(-fpow2((u - 0.34f) / (0.040f + 0.14f * d)));
                float wave = fsmooth(0.66f, 0.92f, vnoise(u * 46.0f, d * 52.0f));
                float glint = glint_x * wave * (0.40f + 0.60f * d);
                r += 0.55f * glint;
                g += 0.70f * glint;
                b += 1.00f * glint;

                /* Subtle warm reflection shimmer under the castle */
                float c_glint = expf(-fpow2((u - 0.79f) / (0.055f + 0.05f * d)))
                              * fsmooth(0.60f, 0.90f, vnoise(u * 38.0f + 5.0f, d * 42.0f))
                              * (1.0f - d * 0.55f);
                r += 0.42f * c_glint;
                g += 0.20f * c_glint;
                b += 0.06f * c_glint;
            }

            /* Framing dark pines on far right and far left shore */
            for (int pk = 0; pk < 5; ++pk) {
                static const float pine_u[5] = { 0.032f, 0.068f, 0.928f, 0.958f, 0.985f };
                static const float pine_b[5] = { 0.84f,  0.79f,  0.76f,  0.82f,  0.87f  };
                static const float pine_h[5] = { 0.17f,  0.12f,  0.11f,  0.16f,  0.20f  };
                float top = pine_b[pk] - pine_h[pk];
                if (v > top && v < pine_b[pk]) {
                    float ph = (v - top) / pine_h[pk];
                    float half_w = ph * 0.030f * (0.72f + 0.28f * sinf(ph * 26.0f));
                    float pcov = 1.0f - fsmooth(half_w - aa, half_w + aa, fabsf(u - pine_u[pk]));
                    if (pcov > 0.001f) {
                        r = fmix(r, 0.005f, pcov);
                        g = fmix(g, 0.007f, pcov);
                        b = fmix(b, 0.015f, pcov);
                    }
                }
            }

            store_px_film(px, w, x, y, u, v, r, g, b);
        }
    }

    /* Crisp stars + warm castle window bloom */
    uint32_t s = 0xC4571E01u ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 85; ++i) {
        float su = rng_f(&s);
        float sv = rng_f(&s) * 0.46f;
        float dx = (su - 0.34f) * aspect, dy = sv - 0.22f;
        if (dx * dx + dy * dy < 0.012f) continue;
        if (su > 0.68f && su < 0.91f && sv > 0.16f) continue;
        float lum = 0.20f + 0.65f * fpow2(rng_f(&s));
        add_glow(px, w, h, su * (float)w, sv * (float)h, 0.85f + 1.15f * rng_f(&s),
                 0.78f, 0.88f, 1.0f, lum);
    }
    add_glow(px, w, h, 0.793f * (float)w, 0.50f * (float)h, 0.040f * (float)h,
             1.0f, 0.56f, 0.18f, 0.26f);
    add_glow(px, w, h, 0.793f * (float)w, 0.62f * (float)h, 0.032f * (float)h,
             1.0f, 0.48f, 0.14f, 0.24f);
}

/* ---------------------------------------------------------------------------------------------
 * Desert: Golden-hour sculpted dunes, sharp shadow terminators, and ancient mesa
 * ------------------------------------------------------------------------------------------- */

static void scene_desert(uint8_t *px, int w, int h) {
    ensure_tonemap_lut();
    const float aspect = (float)w / (float)(h > 1 ? h : 1);
    const float aa = 1.25f / (float)(h > 1 ? h : 1);
    const float sun_u = 0.74f, sun_v = 0.43f;

    static const float base_v[5] = { 0.525f, 0.595f, 0.680f, 0.780f, 0.895f };
    static const float freq[5]   = { 2.7f,   3.5f,   2.8f,   2.2f,   1.85f  };
    static const float phase[5]  = { 0.6f,   2.4f,   4.1f,   1.0f,   3.2f   };
    static const float amp[5]    = { 0.030f, 0.042f, 0.056f, 0.070f, 0.082f };

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            /* Cobalt-teal zenith -> rose-mauve -> warm apricot-gold horizon */
            float st = fclamp01(v / 0.58f);
            float r, g, b;
            if (st < 0.54f) {
                float k = fsmooth(0.0f, 1.0f, st / 0.54f);
                r = fmix(0.042f, 0.44f, k);
                g = fmix(0.082f, 0.22f, k);
                b = fmix(0.205f, 0.26f, k);
            } else {
                float k = fsmooth(0.0f, 1.0f, (st - 0.54f) / 0.46f);
                r = fmix(0.44f, 1.22f, k);
                g = fmix(0.22f, 0.56f, k);
                b = fmix(0.26f, 0.24f, k);
            }

            /* Low sun + wide horizontal Mie scatter */
            float sx = (u - sun_u) * aspect;
            float sy = v - sun_v;
            float sd = sqrtf(sx * sx + sy * sy);
            float scatter = expf(-sd * 2.2f) * 0.58f
                          + expf(-fpow2(sy * 7.0f) - fpow2(sx * 1.3f)) * 0.34f;
            r += 1.30f * scatter;
            g += 0.64f * scatter;
            b += 0.22f * scatter;

            float sun_disc = 1.0f - fsmooth(0.052f - aa * 2.0f, 0.052f + aa * 2.0f, sd);
            r = fmix(r, 3.60f, sun_disc);
            g = fmix(g, 2.55f, sun_disc);
            b = fmix(b, 1.30f, sun_disc);

            /* High wispy cirrus clouds lit rose-gold from below */
            if (v < 0.46f) {
                float cn = vfbm(u * 3.2f + 1.1f, v * 11.0f + 0.5f, 3);
                float cb = expf(-fpow2((v - 0.23f) / 0.09f)) * fsmooth(0.50f, 0.78f, cn) * 0.42f;
                if (cb > 0.002f) {
                    float clit = expf(-sd * 2.5f);
                    r = fmix(r, fmix(0.52f, 1.45f, clit), cb);
                    g = fmix(g, fmix(0.26f, 0.78f, clit), cb);
                    b = fmix(b, fmix(0.32f, 0.42f, clit), cb);
                }
            }

            /* Distant layered sandstone mesa on the left */
            if (u > 0.08f && u < 0.34f && v > 0.36f && v < 0.58f) {
                float mtop = 0.405f + 0.008f * sinf(u * 32.0f) + 0.006f * ridge1d(u * 14.0f, 2);
                float ml = 0.145f - fmaxf(0.0f, v - mtop) * 0.24f;
                float mr = 0.275f + fmaxf(0.0f, v - mtop) * 0.24f;
                float cov_t = fsmooth(mtop - aa, mtop + aa, v);
                float cov_x = fsmooth(ml - aa, ml + aa, u) * (1.0f - fsmooth(mr - aa, mr + aa, u));
                float mcov = cov_t * cov_x;
                if (mcov > 0.001f) {
                    float strata = 0.88f + 0.12f * sinf(v * 150.0f + u * 8.0f);
                    float rim = expf(-fabsf(u - mr) * 260.0f);
                    r = fmix(r, (0.36f * strata) + 0.65f * rim, mcov);
                    g = fmix(g, (0.18f * strata) + 0.34f * rim, mcov);
                    b = fmix(b, (0.24f * strata) + 0.16f * rim, mcov);
                }
            }

            /* 5 layers of sculpted dunes: sun on right -> slope > 0 faces sun */
            for (int i = 0; i < 5; ++i) {
                float p = u * freq[i] + phase[i];
                float curve = sinf(p) + 0.34f * sinf(p * 1.9f + 0.7f);
                float slope = (cosf(p) + 0.34f * 1.9f * cosf(p * 1.9f + 0.7f)) * freq[i];
                float ridge_y = base_v[i] - amp[i] * curve;

                /* Slender weathered obelisk perched on mid-ground dune (layer 2) */
                if (i == 2 && u > 0.80f && u < 0.88f) {
                    float ob_x = 0.842f;
                    float op = ob_x * freq[2] + phase[2];
                    float ob_base = base_v[2] - amp[2] * (sinf(op) + 0.34f * sinf(op * 1.9f + 0.7f));
                    float ob_b = cov_box(u, v, ob_x - 0.0085f, ob_base - 0.125f,
                                         ob_x + 0.0085f, ob_base + 0.020f, aa);
                    float ob_t = cov_roof(u, v, ob_x, ob_base - 0.148f, ob_base - 0.124f, 0.0085f, aa);
                    float ob = fmaxf(ob_b, ob_t);
                    if (ob > 0.001f) {
                        float orim = expf(-fabsf(u - (ob_x - 0.0085f)) * 420.0f);
                        r = fmix(r, 0.16f + 0.90f * orim, ob);
                        g = fmix(g, 0.08f + 0.45f * orim, ob);
                        b = fmix(b, 0.13f + 0.16f * orim, ob);
                    }
                }

                float cov = fsmooth(ridge_y - aa, ridge_y + aa, v);
                if (cov > 0.001f) {
                    float depth = (float)i * 0.25f; /* 0 = far, 1 = near */
                    /* Sharp shadow terminator: sun is on the right (u = 0.74) */
                    float lit = fsmooth(-0.28f, 0.28f, slope);

                    float ripple = 1.0f;
                    if (i >= 3) {
                        ripple = 0.955f + 0.045f * sinf(u * 130.0f + v * 190.0f
                                                        + vnoise(u * 9.0f, v * 9.0f) * 4.5f);
                    }

                    /* Sunlit apricot-gold vs cool plum-indigo shadow */
                    float lr = fmix(0.95f, 0.62f, depth) * ripple;
                    float lg = fmix(0.48f, 0.25f, depth) * ripple;
                    float lb = fmix(0.24f, 0.10f, depth) * ripple;

                    float sr = fmix(0.42f, 0.11f, depth);
                    float sg = fmix(0.23f, 0.055f, depth);
                    float sb = fmix(0.30f, 0.125f, depth);

                    float dr = fmix(sr, lr, lit);
                    float dg = fmix(sg, lg, lit);
                    float db = fmix(sb, lb, lit);

                    /* Fine golden crest rim-light */
                    float crest = expf(-fabsf(v - ridge_y) * 250.0f) * (0.30f + 0.70f * lit);
                    dr += 0.60f * crest;
                    dg += 0.30f * crest;
                    db += 0.09f * crest;

                    /* Warm desert haze near distant crests */
                    float haze = (1.0f - depth) * 0.40f * fsmooth(ridge_y + 0.11f, ridge_y, v);
                    dr = fmix(dr, 1.00f, haze);
                    dg = fmix(dg, 0.50f, haze);
                    db = fmix(db, 0.25f, haze);

                    r = fmix(r, dr, cov);
                    g = fmix(g, dg, cov);
                    b = fmix(b, db, cov);
                }
            }

            store_px_film(px, w, x, y, u, v, r, g, b);
        }
    }

    /* Subtle drifting dust motes catching sunlight */
    uint32_t s = 0xDE5E8701u ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 36; ++i) {
        float du = (0.35f + 0.60f * rng_f(&s)) * (float)w;
        float dv = (0.38f + 0.52f * rng_f(&s)) * (float)h;
        add_glow(px, w, h, du, dv, 1.0f + 1.6f * rng_f(&s), 1.0f, 0.78f, 0.45f,
                 0.16f + 0.22f * rng_f(&s));
    }
}

/* ---------------------------------------------------------------------------------------------
 * Volcano: Obsidian caldera, molten fissures, and cool ash-twilight contrast
 * ------------------------------------------------------------------------------------------- */

static void scene_volcano(uint8_t *px, int w, int h) {
    ensure_tonemap_lut();
    const float aspect = (float)w / (float)(h > 1 ? h : 1);
    const float aa = 1.25f / (float)(h > 1 ? h : 1);
    const float peak_u = 0.67f, peak_v = 0.34f;
    const float moon_u = 0.20f, moon_v = 0.20f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            /* Cool ash-indigo sky so the warm magma has rich contrast */
            float st = fclamp01(v / 0.70f);
            float st2 = st * st;
            float r = fmix(0.016f, 0.135f, st2);
            float g = fmix(0.018f, 0.048f, st2);
            float b = fmix(0.036f, 0.056f, st);

            /* Pale cold moon in upper-left for color-temperature balance */
            float mx = (u - moon_u) * aspect;
            float my = v - moon_v;
            float md = sqrtf(mx * mx + my * my);
            float mhalo = expf(-md * 6.0f) * 0.18f;
            r += 0.18f * mhalo;
            g += 0.26f * mhalo;
            b += 0.42f * mhalo;
            float mdisc = 1.0f - fsmooth(0.028f - aa * 1.5f, 0.028f + aa * 1.5f, md);
            r = fmix(r, 0.95f, mdisc);
            g = fmix(g, 1.12f, mdisc);
            b = fmix(b, 1.38f, mdisc);

            /* Volcanic ash plume illuminated from underneath by the caldera */
            float cdx = (u - peak_u) * aspect;
            float cdy = v - peak_v;
            float caldera_glow = expf(-(cdx * cdx * 3.6f + cdy * cdy * 6.8f));
            float smoke = vfbm(u * 3.4f - v * 0.55f, v * 4.4f + 1.2f, 4);
            float plume_cx = peak_u - fmaxf(0.0f, peak_v - v) * 0.24f;
            float plume_w  = 0.12f + fmaxf(0.0f, peak_v - v) * 0.78f;
            float plume = expf(-fpow2((u - plume_cx) / plume_w))
                        * fsmooth(peak_v + 0.06f, peak_v - 0.10f, v);
            float sm_cov = fsmooth(0.36f, 0.76f, smoke) * plume * 0.72f;

            r += 1.05f * caldera_glow * (0.45f + 0.55f * smoke);
            g += 0.28f * caldera_glow * (0.45f + 0.55f * smoke);
            b += 0.06f * caldera_glow;
            r = fmix(r, 0.036f + 0.52f * caldera_glow, sm_cov);
            g = fmix(g, 0.028f + 0.13f * caldera_glow, sm_cov);
            b = fmix(b, 0.042f + 0.03f * caldera_glow, sm_cov);

            /* Distant jagged caldera ridge */
            float far_m = 0.62f - 0.095f * ridge1d(u * 2.8f + 1.3f, 4);
            float far_cov = fsmooth(far_m - aa, far_m + aa, v);
            if (far_cov > 0.001f) {
                r = fmix(r, 0.025f + 0.09f * caldera_glow, far_cov);
                g = fmix(g, 0.018f + 0.02f * caldera_glow, far_cov);
                b = fmix(b, 0.030f, far_cov);
            }

            /* Concave stratovolcano body with sunken caldera rim (not a rigid triangle) */
            float dx = fabsf(u - peak_u);
            float flank = 0.36f * (1.0f - expf(-dx * 3.4f)) + 0.16f * dx;
            float crater = 0.040f * expf(-fpow2(dx / 0.052f));
            float cone = peak_v + flank + crater - 0.038f * ridge1d(u * 5.8f + 2.1f, 4);
            float cone_cov = fsmooth(cone - aa, cone + aa, v);
            if (cone_cov > 0.001f) {
                float rock = ridge_fbm(u * 10.0f, v * 10.0f, 3);
                float vr = 0.014f + 0.018f * rock;
                float vg = 0.012f + 0.014f * rock;
                float vb = 0.019f + 0.020f * rock;

                /* Razor-sharp molten rim-light near caldera crest */
                float rim = expf(-fabsf(v - cone) * 190.0f) * expf(-dx * 4.2f);
                vr += 1.65f * rim;
                vg += 0.46f * rim;
                vb += 0.08f * rim;

                /* Two winding lava streams descending the flanks */
                float lava_mask = fsmooth(peak_v + 0.015f, peak_v + 0.060f, v);
                if (lava_mask > 0.001f) {
                    float w1 = (vnoise(u * 13.0f, v * 13.0f) - 0.5f) * 0.024f;
                    float f1_c = peak_u + 0.048f * sinf((v - peak_v) * 11.0f)
                               + (v - peak_v) * 0.24f + w1;
                    float f2_c = peak_u - 0.032f - (v - peak_v) * 0.28f
                               + 0.025f * sinf((v - peak_v) * 14.0f + 1.6f) + w1;

                    float d1 = fabsf(u - f1_c);
                    float d2 = fabsf(u - f2_c);
                    float lw = 0.0055f + 0.013f * fsmooth(peak_v, 0.92f, v);

                    float core = (expf(-fpow2(d1 / (lw * 0.45f)))
                                + 0.65f * expf(-fpow2(d2 / (lw * 0.38f)))) * lava_mask;
                    float glow = (expf(-fpow2(d1 / (lw * 2.2f)))
                                + 0.55f * expf(-fpow2(d2 / (lw * 1.9f)))) * lava_mask;

                    vr += 1.30f * glow + 3.00f * core;
                    vg += 0.28f * glow + 1.55f * core;
                    vb += 0.04f * glow + 0.48f * core;
                }

                r = fmix(r, vr, cone_cov);
                g = fmix(g, vg, cone_cov);
                b = fmix(b, vb, cone_cov);
            }

            /* Foreground fractured basalt field with glowing magma veins */
            float fg = 0.78f - 0.055f * ridge1d(u * 4.4f + 7.2f, 4)
                     - 0.045f * fsmooth(0.32f, 0.0f, u);
            float fg_cov = fsmooth(fg - aa, fg + aa, v);
            if (fg_cov > 0.001f) {
                float d = fclamp01((v - fg) / (1.0f - fg + 0.001f));
                float rock = vfbm(u * 9.0f + 1.2f, v * 11.0f, 3);
                float fr = 0.010f + 0.016f * rock;
                float fg_c = 0.009f + 0.014f * rock;
                float fb = 0.015f + 0.018f * rock;

                /* Glowing lava cracks in obsidian crust */
                float crack_n = ridge_fbm(u * 4.8f + 0.5f, v * 7.2f + 1.1f, 3);
                float heat = powf(fclamp01((crack_n - 0.56f) * 2.8f), 2.4f) * (0.45f + 0.55f * d);
                fr += 2.60f * heat;
                fg_c += 0.85f * heat * heat + 0.25f * heat;
                fb += 0.18f * heat * heat;

                /* Rim light along the basalt ledge facing the volcano */
                float rim = expf(-fabsf(v - fg) * 210.0f) * fsmooth(0.22f, 0.78f, u);
                fr += 0.65f * rim;
                fg_c += 0.18f * rim;
                fb += 0.03f * rim;

                r = fmix(r, fr, fg_cov);
                g = fmix(g, fg_c, fg_cov);
                b = fmix(b, fb, fg_cov);
            }

            store_px_film(px, w, x, y, u, v, r, g, b);
        }
    }

    /* Rising glowing embers */
    uint32_t s = 0x701CA001u ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 54; ++i) {
        float ex = (0.28f + 0.64f * rng_f(&s)) * (float)w;
        float ey = (0.10f + 0.78f * rng_f(&s)) * (float)h;
        float rad = 0.9f + 2.2f * fpow2(rng_f(&s));
        add_glow(px, w, h, ex, ey, rad, 1.0f, 0.45f + 0.25f * rng_f(&s), 0.10f,
                 0.45f + 0.50f * rng_f(&s));
    }
}

/* ---------------------------------------------------------------------------------------------
 * Orbit: Hard sci-fi planetary limb, Rayleigh scattering arc, orbital sunrise & night cities
 * ------------------------------------------------------------------------------------------- */

static void scene_orbit(uint8_t *px, int w, int h) {
    ensure_tonemap_lut();
    const float aspect = (float)w / (float)(h > 1 ? h : 1);
    const float aa = 1.25f / (float)(h > 1 ? h : 1);

    /* Sweeping planetary curvature across lower-right */
    const float pc_u = 0.78f, pc_v = 1.66f;
    const float pr = 1.22f;
    /* Sun tucked just behind upper-left limb for dramatic orbital sunrise */
    const float sun_u = 0.30f, sun_v = 0.55f;

    /* Normalized 3D sun direction for sphere shading */
    const float lx = -0.78f, ly = -0.45f, lz = 0.43f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            /* Deep space + subtle diagonal Milky Way dust band */
            float r = 0.004f, g = 0.006f, b = 0.015f;
            float diag = (u * 0.74f + v * 0.67f) - 0.58f;
            float neb_band = expf(-fpow2(diag / 0.22f));
            if (neb_band > 0.02f) {
                float neb = vfbm(u * 3.6f + 1.9f, v * 3.6f + 0.7f, 4);
                float dust = fsmooth(0.32f, 0.76f, neb) * neb_band;
                r += 0.022f * dust;
                g += 0.036f * dust;
                b += 0.078f * dust;
            }

            float dx = (u - pc_u) * aspect;
            float dy = v - pc_v;
            float dist = sqrtf(dx * dx + dy * dy);
            float alt = dist - pr;

            float sx = (u - sun_u) * aspect;
            float sy = v - sun_v;
            float sd = sqrtf(sx * sx + sy * sy);
            float sun_lit = expf(-sd * 2.1f);

            /* Outer Rayleigh scattering atmosphere + golden orbital sunrise flare */
            if (alt > -aa * 2.0f) {
                float a_in  = expf(-fmaxf(0.0f, alt) * 32.0f);
                float a_mid = expf(-fmaxf(0.0f, alt) * 11.0f);
                float a_out = expf(-fmaxf(0.0f, alt) * 4.2f);
                float str = 0.24f + 1.25f * sun_lit;
                r += (0.14f * a_in + 0.04f * a_mid + 0.015f * a_out) * str;
                g += (0.64f * a_in + 0.24f * a_mid + 0.055f * a_out) * str;
                b += (1.55f * a_in + 0.72f * a_mid + 0.160f * a_out) * str;

                /* Sun glare occluded by planet disc */
                float occ = fsmooth(-aa, aa * 3.5f, alt);
                float flare = expf(-sd * 4.5f) * 0.85f + expf(-sd * 16.0f) * 1.65f;
                /* Subtle horizontal anamorphic lens streak */
                float streak = expf(-fabsf(sy) * 42.0f) * expf(-fabsf(sx) * 2.6f) * 0.45f;
                r += (1.55f * flare + 0.90f * streak) * occ;
                g += (0.98f * flare + 0.80f * streak) * occ;
                b += (0.52f * flare + 0.95f * streak) * occ;
            }

            /* Planet surface with true 3D spherical normal and day/night terminator */
            float planet_cov = 1.0f - fsmooth(-aa, aa, alt);
            if (planet_cov > 0.001f) {
                float nx = dx / pr;
                float ny = dy / pr;
                float nz = sqrtf(fmaxf(0.0f, 1.0f - nx * nx - ny * ny));
                float ndl = nx * lx + ny * ly + nz * lz;
                float day = fsmooth(-0.14f, 0.24f, ndl);
                /* Warm amber scatter right along the terminator */
                float term = expf(-fpow2((ndl - 0.02f) / 0.11f));

                float limb = expf(alt * 28.0f);
                float cloud = vfbm(u * 7.2f + 1.4f, v * 10.5f + 0.5f, 4);
                float cl_cov = fsmooth(0.46f, 0.76f, cloud);

                /* Deep oceanic blue + swirling sunlit cloud decks */
                float pr_c = fmix(0.004f, fmix(0.025f, 0.52f, cl_cov), day);
                float pg_c = fmix(0.008f, fmix(0.110f, 0.62f, cl_cov), day);
                float pb_c = fmix(0.020f, fmix(0.320f, 0.78f, cl_cov), day);

                /* Terminator warm graze on cloud tops */
                pr_c += 0.24f * term * cl_cov;
                pg_c += 0.10f * term * cl_cov;
                pb_c += 0.04f * term * cl_cov;

                /* Inner atmospheric limb brightening */
                float limb_s = 0.22f + 0.85f * fmaxf(day, sun_lit * 0.75f);
                pr_c += 0.18f * limb * limb_s;
                pg_c += 0.66f * limb * limb_s;
                pb_c += 1.40f * limb * limb_s;

                /* Night-side city lights clustered on continents */
                float night = 1.0f - day;
                if (night > 0.25f && alt < -0.025f) {
                    float land = fsmooth(0.53f, 0.68f, vfbm(u * 8.5f + 5.2f, v * 8.5f + 2.1f, 3));
                    if (land > 0.05f) {
                        float c1 = fsmooth(0.74f, 0.92f, vnoise(u * 78.0f, v * 78.0f));
                        float c2 = fsmooth(0.68f, 0.90f, vnoise(u * 34.0f + 3.0f, v * 34.0f));
                        float city = c1 * (0.45f + 0.55f * c2) * land * night * (1.0f - cl_cov * 0.65f);
                        pr_c += 1.55f * city;
                        pg_c += 0.88f * city;
                        pb_c += 0.28f * city;
                    }
                }

                r = fmix(r, pr_c, planet_cov);
                g = fmix(g, pg_c, planet_cov);
                b = fmix(b, pb_c, planet_cov);
            }

            /* Distant orbital station silhouette in upper-left for sci-fi scale */
            if (u > 0.12f && u < 0.24f && v > 0.19f && v < 0.29f) {
                float s_truss = cov_box(u, v, 0.135f, 0.238f, 0.220f, 0.242f, aa);
                float s_hub   = cov_box(u, v, 0.171f, 0.230f, 0.184f, 0.250f, aa);
                float s_p1    = cov_box(u, v, 0.143f, 0.212f, 0.154f, 0.268f, aa);
                float s_p2    = cov_box(u, v, 0.201f, 0.212f, 0.212f, 0.268f, aa);
                float st = fmaxf(fmaxf(s_truss, s_hub), fmaxf(s_p1, s_p2));
                if (st > 0.001f) {
                    /* Subtle sunlit rim on station underside facing the planet/sun */
                    float srim = expf(-fabsf(v - 0.242f) * 400.0f);
                    r = fmix(r, 0.020f + 0.16f * srim, st);
                    g = fmix(g, 0.026f + 0.22f * srim, st);
                    b = fmix(b, 0.042f + 0.30f * srim, st);
                }
            }

            store_px_film(px, w, x, y, u, v, r, g, b);
        }
    }

    /* Multi-temperature starfield */
    uint32_t s = 0x08B17001u ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 160; ++i) {
        float su = rng_f(&s);
        float sv = rng_f(&s) * 0.85f;
        float dx = (su - pc_u) * aspect;
        float dy = sv - pc_v;
        if (sqrtf(dx * dx + dy * dy) < pr + 0.018f) continue;

        float temp = rng_f(&s);
        float sr = temp < 0.22f ? 1.00f : (temp < 0.72f ? 0.92f : 0.72f);
        float sg = temp < 0.22f ? 0.82f : (temp < 0.72f ? 0.94f : 0.86f);
        float sb = temp < 0.22f ? 0.58f : (temp < 0.72f ? 1.00f : 1.00f);
        float lum = 0.18f + 0.78f * fpow2(rng_f(&s));
        add_glow(px, w, h, su * (float)w, sv * (float)h, 0.75f + 1.25f * fpow2(rng_f(&s)),
                 sr, sg, sb, lum);
    }
    /* Crisp orbital sunrise core */
    add_glow(px, w, h, sun_u * (float)w, sun_v * (float)h, 0.030f * (float)h,
             1.0f, 0.88f, 0.62f, 0.72f);
}

/* ---------------------------------------------------------------------------------------------
 * Public entry points
 * ------------------------------------------------------------------------------------------- */

const char *velum_preview_scene_name(velum_preview_scene_t scene) {
    switch (scene) {
    case VELUM_PREVIEW_SCENE_CASTLE: return "castle";
    case VELUM_PREVIEW_SCENE_DESERT: return "desert";
    case VELUM_PREVIEW_SCENE_VOLCANO: return "volcano";
    case VELUM_PREVIEW_SCENE_ORBIT: return "orbit";
    default: return "unknown";
    }
}

int velum_preview_scene_from_name(const char *name) {
    if (!name) return -1;
    if (strcmp(name, "castle") == 0) return (int)VELUM_PREVIEW_SCENE_CASTLE;
    if (strcmp(name, "desert") == 0) return (int)VELUM_PREVIEW_SCENE_DESERT;
    if (strcmp(name, "volcano") == 0) return (int)VELUM_PREVIEW_SCENE_VOLCANO;
    if (strcmp(name, "orbit") == 0) return (int)VELUM_PREVIEW_SCENE_ORBIT;
    return -1;
}

void velum_preview_frame(uint8_t *px, int w, int h, velum_preview_scene_t scene) {
    if (!px || w <= 0 || h <= 0) return;
    switch (scene) {
    case VELUM_PREVIEW_SCENE_DESERT: scene_desert(px, w, h); break;
    case VELUM_PREVIEW_SCENE_VOLCANO: scene_volcano(px, w, h); break;
    case VELUM_PREVIEW_SCENE_ORBIT: scene_orbit(px, w, h); break;
    case VELUM_PREVIEW_SCENE_CASTLE:
    default: scene_castle(px, w, h); break;
    }
}
