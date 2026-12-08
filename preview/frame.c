/* Procedural game frames for the preview hosts.
 *
 * Four scenes, one shared generator. Every pixel comes from math; nothing is loaded from disk.
 * The point is not the scene itself but what it gives the menu: a range of luminance, hard
 * structural lines and fine detail, so the frosted-glass panel has something to blur and the
 * dark chrome has something to contrast against.
 *
 * Strict C11, no dependencies beyond libm.
 */
#include "frame.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * Small math helpers
 * ------------------------------------------------------------------------------------------- */

static float fclamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static float fmix(float a, float b, float t) { return a + (b - a) * t; }
static float fractf(float x) { return x - floorf(x); }

static float fsmooth(float e0, float e1, float x) {
    float t = fclamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

static float fpow2(float x) { return x * x; }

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
        x *= 2.03f;
        y *= 2.01f;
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

/* Base write with a one-level dither, so large gradients do not band in the PNG. */
static void store_px(uint8_t *px, int w, int x, int y, float r, float g, float b) {
    float d = (hash01(x * 3 + 11, y * 5 + 7) - 0.5f) * 2.0f;
    r += d; g += d; b += d;
    uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    p[0] = (uint8_t)(r < 0.0f ? 0.0f : r > 255.0f ? 255.0f : r);
    p[1] = (uint8_t)(g < 0.0f ? 0.0f : g > 255.0f ? 255.0f : g);
    p[2] = (uint8_t)(b < 0.0f ? 0.0f : b > 255.0f ? 255.0f : b);
    p[3] = 255;
}

static void add_glow(uint8_t *px, int w, int h, float cx, float cy, float rad,
                     float r, float g, float b, float intensity) {
    if (rad <= 0.0f) return;
    int x0 = (int)(cx - rad), x1 = (int)(cx + rad) + 1;
    int y0 = (int)(cy - rad), y1 = (int)(cy + rad) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    float inv = 1.0f / (rad * rad);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            float dx = (float)x - cx, dy = (float)y - cy;
            float a = expf(-(dx * dx + dy * dy) * inv) * intensity;
            uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            float nr = (float)p[0] + r * a;
            float ng = (float)p[1] + g * a;
            float nb = (float)p[2] + b * a;
            p[0] = (uint8_t)(nr > 255.0f ? 255.0f : nr);
            p[1] = (uint8_t)(ng > 255.0f ? 255.0f : ng);
            p[2] = (uint8_t)(nb > 255.0f ? 255.0f : nb);
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Castle: a moonlit keep above a foggy valley
 * ------------------------------------------------------------------------------------------- */

static int in_box(float u, float v, float x0, float y0, float x1, float y1) {
    return u >= x0 && u <= x1 && v >= y0 && v <= y1;
}

static int in_roof(float u, float v, float cx, float peak_v, float base_v, float half_w) {
    if (v < peak_v || v > base_v) return 0;
    float t = (v - peak_v) / (base_v - peak_v);
    return fabsf(u - cx) <= half_w * t;
}

static void scene_castle(uint8_t *px, int w, int h) {
    const float hz = 0.665f;
    const float moon_u = 0.80f, moon_v = 0.16f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);
            float mx = (u - moon_u) * 1.78f;
            float my = v - moon_v;
            float md2 = mx * mx + my * my;

            float t = fclamp01(v / hz);
            float r, g, b;
            if (t < 0.60f) {
                float k = fsmooth(0.0f, 1.0f, t / 0.60f);
                r = fmix(10.0f, 30.0f, k);
                g = fmix(18.0f, 44.0f, k);
                b = fmix(40.0f, 86.0f, k);
            } else {
                float k = powf((t - 0.60f) / 0.40f, 1.2f);
                r = fmix(30.0f, 72.0f, k);
                g = fmix(44.0f, 84.0f, k);
                b = fmix(86.0f, 132.0f, k);
            }

            /* Moon and its halo. */
            float halo = expf(-md2 * 26.0f);
            r += 60.0f * halo;
            g += 90.0f * halo;
            b += 140.0f * halo;
            float moon = expf(-md2 * 1500.0f);
            r += 150.0f * moon;
            g += 160.0f * moon;
            b += 170.0f * moon;

            /* Thin cloud bands, silver near the moon. */
            float cn = vfbm(u * 2.7f + 1.2f, v * 6.0f + 0.4f, 4);
            float band = expf(-fpow2((v - 0.28f) / 0.10f))
                       + 0.6f * expf(-fpow2((v - 0.42f) / 0.06f));
            float cover = fsmooth(0.50f, 0.70f, cn) * band * 0.55f;
            if (cover > 1.0f) cover = 1.0f;
            float lit = 0.35f + 0.65f * expf(-md2 * 10.0f);
            r = fmix(r, 28.0f + 120.0f * lit, cover);
            g = fmix(g, 34.0f + 130.0f * lit, cover);
            b = fmix(b, 58.0f + 160.0f * lit, cover);

            /* Far and near mountain layers. */
            float ridge = hz - 0.055f
                        - 0.030f * sinf(u * 4.0f + 1.0f)
                        - 0.020f * vfbm(u * 2.6f, 7.3f, 3);
            if (v > ridge && v < hz) {
                float haze = 1.0f - fsmooth(0.0f, 0.10f, hz - v);
                r = fmix(9.0f, 70.0f, haze * 0.5f);
                g = fmix(13.0f, 80.0f, haze * 0.5f);
                b = fmix(26.0f, 110.0f, haze * 0.5f);
            }
            float ridge2 = hz - 0.025f
                         - 0.020f * sinf(u * 6.0f + 2.4f)
                         - 0.012f * vfbm(u * 4.5f, 2.6f, 3);
            if (v > ridge2 && v < hz) {
                r = 6.0f;
                g = 9.0f;
                b = 18.0f;
            }

            /* Cliff below the keep. */
            float cliff_top = hz + 0.002f
                            - 0.010f * sinf(u * 16.0f + 0.6f)
                            - 0.006f * vfbm(u * 9.0f, 2.0f, 3);
            if (v > cliff_top && u > 0.50f) {
                float rock = vfbm(u * 11.0f, v * 9.0f, 4);
                r = 4.0f + 5.0f * rock;
                g = 5.0f + 6.0f * rock;
                b = 8.0f + 10.0f * rock;
                if (v < cliff_top + 0.006f) {
                    r += 18.0f;
                    g += 28.0f;
                    b += 42.0f;
                }
                float striation = sinf(u * 120.0f + v * 3.0f);
                if (striation > 0.85f) {
                    r += 3.0f; g += 4.0f; b += 6.0f;
                }
            } else if (v > hz) {
                float d = (v - hz) / (1.0f - hz);
                r = 3.0f + 6.0f * (1.0f - d);
                g = 4.0f + 8.0f * (1.0f - d);
                b = 8.0f + 14.0f * (1.0f - d);
            }

            /* Castle silhouette: wall, keep, towers, roofs and a gate. */
            int wall = in_box(u, v, 0.700f, 0.585f, 0.912f, 0.665f);
            int merlon = v > 0.575f && v < 0.585f
                      && in_box(u, v, 0.700f, 0.575f, 0.912f, 0.585f)
                      && fractf((u - 0.700f) / 0.012f) < 0.50f;
            int keep = in_box(u, v, 0.755f, 0.360f, 0.855f, 0.665f);
            int keep_m = v > 0.350f && v < 0.360f
                      && in_box(u, v, 0.755f, 0.350f, 0.855f, 0.360f)
                      && fractf((u - 0.755f) / 0.010f) < 0.50f;
            int ltower = in_box(u, v, 0.705f, 0.450f, 0.740f, 0.665f);
            int rtower = in_box(u, v, 0.872f, 0.400f, 0.907f, 0.665f);
            int spire = in_box(u, v, 0.792f, 0.245f, 0.818f, 0.360f);
            int roof1 = in_roof(u, v, 0.805f, 0.145f, 0.245f, 0.022f);
            int roof2 = in_roof(u, v, 0.7225f, 0.355f, 0.450f, 0.018f);
            int roof3 = in_roof(u, v, 0.8895f, 0.305f, 0.400f, 0.018f);
            int gate = (u > 0.797f && u < 0.823f && v > 0.618f && v < 0.665f)
                    || (fpow2((u - 0.810f) / 0.013f) + fpow2((v - 0.618f) / 0.011f) < 1.0f);
            int gh1 = in_box(u, v, 0.777f, 0.540f, 0.795f, 0.665f);
            int gh1r = in_roof(u, v, 0.786f, 0.475f, 0.540f, 0.011f);
            int gh2 = in_box(u, v, 0.825f, 0.540f, 0.843f, 0.665f);
            int gh2r = in_roof(u, v, 0.834f, 0.475f, 0.540f, 0.011f);
            int flagpole = fabsf(u - 0.805f) < 0.0012f && v > 0.105f && v < 0.145f;
            int pennant = u > 0.805f && u < 0.821f && v > 0.112f && v < 0.136f;
            int castle = wall || merlon || keep || keep_m || ltower || rtower
                       || spire || roof1 || roof2 || roof3
                       || gh1 || gh1r || gh2 || gh2r || flagpole || pennant;

            if (castle) {
                float grain = (hash01((int)(u * 900.0f), (int)(v * 900.0f)) - 0.5f) * 6.0f;
                r = 10.0f + grain;
                g = 11.0f + grain;
                b = 17.0f + grain;
                if (roof1 || roof2 || roof3 || gh1r || gh2r) {
                    r = 16.0f + grain;
                    g = 20.0f + grain;
                    b = 32.0f + grain;
                }
                int rim = 0;
                if (wall && fabsf(u - 0.700f) < 0.0025f) rim = 1;
                if (keep && fabsf(u - 0.755f) < 0.0025f) rim = 1;
                if (ltower && fabsf(u - 0.705f) < 0.0025f) rim = 1;
                if (rtower && fabsf(u - 0.872f) < 0.0025f) rim = 1;
                if (spire && fabsf(u - 0.792f) < 0.0025f) rim = 1;
                if (gh1 && fabsf(u - 0.777f) < 0.0025f) rim = 1;
                if (gh2 && fabsf(u - 0.825f) < 0.0025f) rim = 1;
                if (roof1 || roof2 || roof3 || gh1r || gh2r) {
                    float sw, cx;
                    if (roof1) {
                        sw = (v - 0.145f) / (0.245f - 0.145f) * 0.022f;
                        cx = 0.805f;
                    } else if (roof2) {
                        sw = (v - 0.355f) / (0.450f - 0.355f) * 0.018f;
                        cx = 0.7225f;
                    } else if (roof3) {
                        sw = (v - 0.305f) / (0.400f - 0.305f) * 0.018f;
                        cx = 0.8895f;
                    } else if (gh1r) {
                        sw = (v - 0.475f) / (0.540f - 0.475f) * 0.011f;
                        cx = 0.786f;
                    } else {
                        sw = (v - 0.475f) / (0.540f - 0.475f) * 0.011f;
                        cx = 0.834f;
                    }
                    if (fabsf(u - (cx - sw)) < 0.002f) rim = 1;
                }
                if (rim) {
                    r = 62.0f;
                    g = 88.0f;
                    b = 128.0f;
                }

                /* Lit windows, kept above the gate and the wall base. */
                int win = 0;
                if (keep && v > 0.400f && v < 0.548f) {
                    float wu = (u - 0.760f) / 0.014f;
                    float wv = (v - 0.400f) / 0.036f;
                    if (fractf(wu) > 0.36f && fractf(wu) < 0.64f
                        && fractf(wv) > 0.22f && fractf(wv) < 0.78f
                        && hash01((int)floorf(wu) + 31, (int)floorf(wv) + 17) > 0.60f)
                        win = 1;
                }
                if (ltower && v > 0.470f && v < 0.620f) {
                    float wu = (u - 0.708f) / 0.012f;
                    float wv = (v - 0.470f) / 0.032f;
                    if (fractf(wu) > 0.36f && fractf(wu) < 0.64f
                        && fractf(wv) > 0.22f && fractf(wv) < 0.78f
                        && hash01((int)floorf(wu) + 53, (int)floorf(wv) + 7) > 0.52f)
                        win = 1;
                }
                if (rtower && v > 0.420f && v < 0.620f) {
                    float wu = (u - 0.875f) / 0.012f;
                    float wv = (v - 0.420f) / 0.032f;
                    if (fractf(wu) > 0.36f && fractf(wu) < 0.64f
                        && fractf(wv) > 0.22f && fractf(wv) < 0.78f
                        && hash01((int)floorf(wu) + 71, (int)floorf(wv) + 29) > 0.52f)
                        win = 1;
                }
                if ((gh1 || gh2) && v > 0.560f && v < 0.600f
                    && ((u > 0.781f && u < 0.789f) || (u > 0.829f && u < 0.837f)))
                    win = 1;
                if (win) {
                    r = 255.0f;
                    g = 190.0f;
                    b = 110.0f;
                }
                if (gate) {
                    r = 3.0f;
                    g = 3.0f;
                    b = 5.0f;
                    if (v > 0.632f) {
                        float gd = fsmooth(0.665f, 0.632f, v);
                        r += 80.0f * gd;
                        g += 38.0f * gd;
                        b += 10.0f * gd;
                    }
                }
                if (((u > 0.763f && u < 0.771f) || (u > 0.839f && u < 0.847f))
                    && v > 0.365f && v < 0.412f) {
                    r = 128.0f;
                    g = 26.0f;
                    b = 34.0f;
                    if (v > 0.405f) {
                        r = 210.0f;
                        g = 170.0f;
                        b = 80.0f;
                    }
                }
                if (flagpole) {
                    r = 22.0f;
                    g = 24.0f;
                    b = 32.0f;
                }
                if (pennant) {
                    r = 150.0f;
                    g = 32.0f;
                    b = 40.0f;
                    if (v < 0.118f) {
                        r = 210.0f;
                        g = 170.0f;
                        b = 80.0f;
                    }
                }
            }

            /* Rock skirt: the wall sits in an outcrop instead of on a straight line. */
            float rock_top = 0.638f + 0.014f * sinf(u * 25.0f + 0.7f)
                           + 0.008f * vfbm(u * 16.0f, 4.0f, 3);
            if (u > 0.665f && u < 0.945f && v > rock_top && v < 0.715f && !gate) {
                float rk = vfbm(u * 18.0f, v * 12.0f, 4);
                r = 4.0f + 5.0f * rk;
                g = 5.0f + 6.0f * rk;
                b = 8.0f + 9.0f * rk;
                if (v < rock_top + 0.004f) {
                    r += 22.0f;
                    g += 32.0f;
                    b += 46.0f;
                }
                float rcrack = sinf(u * 160.0f + v * 20.0f);
                if (rcrack > 0.92f) {
                    r += 3.0f;
                    g += 4.0f;
                    b += 6.0f;
                }
            }

            /* The drawbridge leaves the gate and descends left across the chasm. */
            if (u > 0.700f && u < 0.810f) {
                float bt = (0.810f - u) / 0.110f;
                float deck = 0.665f + 0.077f * bt;
                if (fabsf(v - deck) < 0.004f) {
                    r = 6.0f;
                    g = 7.0f;
                    b = 10.0f;
                    if (v < deck - 0.002f) {
                        r += 18.0f;
                        g += 24.0f;
                        b += 30.0f;
                    }
                }
                if (fabsf(v - (deck - 0.014f)) < 0.0018f
                    || fabsf(v - (deck + 0.006f)) < 0.0018f) {
                    r = 5.0f;
                    g = 6.0f;
                    b = 9.0f;
                }
                if (bt > 0.10f && bt < 0.90f && fabsf(v - (deck - 0.007f)) < 0.008f
                    && fractf(bt * 7.0f) < 0.10f) {
                    r = 4.0f;
                    g = 5.0f;
                    b = 8.0f;
                }
                if (fabsf(u - 0.755f) < 0.004f && v > 0.703f && v < 0.745f) {
                    r = 5.0f;
                    g = 6.0f;
                    b = 9.0f;
                }
            }

            /* Foreground pines on the cliff, breaking the silhouette further. */
            for (int pk = 0; pk < 4; ++pk) {
                float fpk = (float)pk;
                float px = (pk == 3) ? 0.672f : 0.950f + 0.020f * fpk;
                float base = (pk == 3) ? 0.760f : 0.790f + 0.010f * (float)(pk % 2);
                float top = base - ((pk == 3) ? 0.085f : 0.095f + 0.020f * fpk);
                if (v > top && v < base) {
                    float half = (v - top) * 0.38f
                               * (0.75f + 0.25f * sinf((v - top) * 140.0f));
                    if (fabsf(u - px) < half) {
                        r = 4.0f;
                        g = 5.0f;
                        b = 8.0f;
                    }
                }
            }

            store_px(px, w, x, y, r, g, b);
        }
    }

    /* Stars, moon bloom, window bloom and a low fog band. */
    uint32_t s = 0x6d2b79f5u ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 130; ++i) {
        float cu = rng_f(&s);
        float cv = rng_f(&s) * 0.52f;
        float dmx = (cu - moon_u) * 1.78f;
        float dmy = cv - moon_v;
        if (dmx * dmx + dmy * dmy < 0.010f) continue;
        if (cu > 0.66f && cu < 0.95f && cv > 0.14f) continue;
        add_glow(px, w, h, cu * (float)w, cv * (float)h,
                 0.5f + 1.2f * rng_f(&s), 200.0f, 220.0f, 255.0f,
                 0.15f + 0.45f * rng_f(&s));
    }
    add_glow(px, w, h, moon_u * (float)w, moon_v * (float)h,
             0.07f * (float)w, 100.0f, 140.0f, 200.0f, 0.18f);
    add_glow(px, w, h, 0.805f * (float)w, 0.460f * (float)h,
             0.016f * (float)w, 255.0f, 190.0f, 110.0f, 0.18f);
    add_glow(px, w, h, 0.7225f * (float)w, 0.520f * (float)h,
             0.012f * (float)w, 255.0f, 190.0f, 110.0f, 0.25f);
    add_glow(px, w, h, 0.8895f * (float)w, 0.500f * (float)h,
             0.012f * (float)w, 255.0f, 190.0f, 110.0f, 0.25f);
    add_glow(px, w, h, 0.810f * (float)w, 0.660f * (float)h,
             0.015f * (float)w, 255.0f, 160.0f, 90.0f, 0.22f);
    for (int k = 0; k < 3; ++k) {
        float bt = 0.15f + 0.35f * (float)k;
        float bx = 0.810f - 0.110f * bt;
        float by = 0.665f + 0.077f * bt - 0.016f;
        add_glow(px, w, h, bx * (float)w, by * (float)h,
                 5.0f, 255.0f, 145.0f, 55.0f, 0.40f);
    }
    add_glow(px, w, h, 0.700f * (float)w, 0.620f * (float)h,
             4.0f, 255.0f, 150.0f, 60.0f, 0.40f);
    add_glow(px, w, h, 0.912f * (float)w, 0.620f * (float)h,
             4.0f, 255.0f, 150.0f, 60.0f, 0.40f);
    add_glow(px, w, h, 0.805f * (float)w, 0.560f * (float)h,
             0.030f * (float)w, 255.0f, 160.0f, 90.0f, 0.06f);
    add_glow(px, w, h, 0.55f * (float)w, 0.66f * (float)h,
             0.25f * (float)w, 60.0f, 90.0f, 140.0f, 0.05f);
    add_glow(px, w, h, 0.66f * (float)w, 0.74f * (float)h,
             0.18f * (float)w, 60.0f, 90.0f, 140.0f, 0.04f);
}

/* ---------------------------------------------------------------------------------------------
 * Desert: dunes, a mesa ruin and a low sun
 * ------------------------------------------------------------------------------------------- */

static void scene_desert(uint8_t *px, int w, int h) {
    const float hz = 0.560f;
    const float sun_u = 0.760f, sun_v = 0.450f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);
            float su = (u - sun_u) * 1.45f;
            float sv = v - sun_v;
            float sd = su * su + sv * sv;
            float r, g, b;

            if (v < hz) {
                float t = v / hz;
                if (t < 0.55f) {
                    float k = fsmooth(0.0f, 1.0f, t / 0.55f);
                    r = fmix(30.0f, 96.0f, k);
                    g = fmix(55.0f, 124.0f, k);
                    b = fmix(112.0f, 166.0f, k);
                } else {
                    float k = powf((t - 0.55f) / 0.45f, 1.3f);
                    r = fmix(96.0f, 255.0f, k);
                    g = fmix(124.0f, 190.0f, k);
                    b = fmix(166.0f, 128.0f, k);
                }
                float glow = expf(-sd * 30.0f);
                r += 180.0f * glow;
                g += 120.0f * glow;
                b += 50.0f * glow;
                float core = expf(-sd * 900.0f);
                r += 100.0f * core;
                g += 90.0f * core;
                b += 70.0f * core;
                float cn = vfbm(u * 3.0f + 1.4f, v * 9.0f + 0.6f, 4);
                float cover = fsmooth(0.55f, 0.75f, cn)
                            * expf(-fpow2((v - 0.28f) / 0.10f)) * 0.5f;
                float litc = 0.4f + 0.6f * expf(-sd * 8.0f);
                r = fmix(r, 120.0f + 135.0f * litc, cover);
                g = fmix(g, 100.0f + 100.0f * litc, cover);
                b = fmix(b, 130.0f + 80.0f * litc, cover);
            }

            /* Three dune layers; the nearest one is dark and detailed. */
            for (int k = 0; k < 3; ++k) {
                float fk = (float)k;
                float base = 0.555f + 0.095f * fk;
                float amp = 0.018f + 0.018f * fk;
                float f1 = 3.0f + 1.8f * fk;
                float f2 = 7.0f + 3.5f * fk;
                float ph = 1.2f + 2.1f * fk;
                float crest = base + amp * sinf(u * f1 + ph)
                            + 0.5f * amp * sinf(u * f2 + ph * 1.7f)
                            + 0.006f * vfbm(u * (2.0f + fk), 3.1f, 3);
                if (v > crest) {
                    float slope = amp * f1 * cosf(u * f1 + ph)
                                + 0.5f * amp * f2 * cosf(u * f2 + ph * 1.7f);
                    float lit = fclamp01(0.5f - slope * 6.0f);
                    if (k == 0) {
                        r = fmix(90.0f, 230.0f, lit);
                        g = fmix(80.0f, 180.0f, lit);
                        b = fmix(115.0f, 140.0f, lit);
                        r = fmix(r, 200.0f, 0.20f);
                        g = fmix(g, 165.0f, 0.20f);
                        b = fmix(b, 150.0f, 0.20f);
                    } else if (k == 1) {
                        r = fmix(65.0f, 220.0f, lit);
                        g = fmix(55.0f, 155.0f, lit);
                        b = fmix(85.0f, 105.0f, lit);
                    } else {
                        r = fmix(28.0f, 160.0f, lit);
                        g = fmix(22.0f, 105.0f, lit);
                        b = fmix(35.0f, 70.0f, lit);
                        float rip = 0.5f + 0.5f * sinf(u * 480.0f + v * 60.0f
                                      + vfbm(u * 20.0f, v * 20.0f, 3) * 6.0f);
                        if (rip > 0.86f) {
                            r += 12.0f;
                            g += 8.0f;
                            b += 4.0f;
                        }
                    }
                    if (v < crest + 0.003f) {
                        r += 26.0f;
                        g += 18.0f;
                        b += 8.0f;
                    }
                }
            }

            /* A mesa on the left with a broken gate on its plateau. */
            float mesa_top = 0.385f + 0.012f * sinf(u * 40.0f)
                           + 0.006f * vfbm(u * 20.0f, 2.0f, 3);
            float mleft = 0.140f - (v - mesa_top) * 0.18f;
            float mright = 0.280f + (v - mesa_top) * 0.18f;
            if (v > mesa_top && v < hz && u > mleft && u < mright) {
                float strata = 0.5f + 0.5f * sinf(v * 120.0f + u * 10.0f);
                r = 48.0f + 12.0f * strata;
                g = 32.0f + 8.0f * strata;
                b = 30.0f + 6.0f * strata;
                if (fabsf(u - mright) < 0.005f) {
                    r = 155.0f;
                    g = 105.0f;
                    b = 72.0f;
                }
            }
            if (v > mesa_top - 0.055f && v < mesa_top
                && ((u > 0.185f && u < 0.197f) || (u > 0.223f && u < 0.235f))) {
                r = 30.0f;
                g = 22.0f;
                b = 22.0f;
                if (fabsf(u - 0.235f) < 0.002f) {
                    r = 120.0f;
                    g = 82.0f;
                    b = 60.0f;
                }
            }
            if (v > mesa_top - 0.055f && v < mesa_top - 0.040f
                && u > 0.185f && u < 0.235f) {
                r = 30.0f;
                g = 22.0f;
                b = 22.0f;
            }

            /* A thin rock spire on the sunward side, for a second landmark. */
            float sp_top = 0.360f + 0.018f * sinf(u * 90.0f);
            float sp_half = 0.012f + (v - sp_top) * 0.060f;
            if (v > sp_top && v < hz && u > 0.880f - sp_half && u < 0.880f + sp_half) {
                float strata = 0.5f + 0.5f * sinf(v * 140.0f + u * 12.0f);
                r = 42.0f + 10.0f * strata;
                g = 30.0f + 7.0f * strata;
                b = 28.0f + 6.0f * strata;
                if (fabsf(u - (0.880f + sp_half)) < 0.004f) {
                    r = 170.0f;
                    g = 120.0f;
                    b = 84.0f;
                }
            }

            store_px(px, w, x, y, r, g, b);
        }
    }

    /* Sun bloom and dry haze. */
    add_glow(px, w, h, sun_u * (float)w, sun_v * (float)h,
             0.10f * (float)w, 255.0f, 200.0f, 130.0f, 0.18f);
    add_glow(px, w, h, 0.40f * (float)w, hz * (float)h,
             0.22f * (float)w, 255.0f, 190.0f, 120.0f, 0.05f);
    add_glow(px, w, h, 0.70f * (float)w, hz * (float)h,
             0.20f * (float)w, 255.0f, 190.0f, 120.0f, 0.04f);
}

/* ---------------------------------------------------------------------------------------------
 * Volcano: basalt and lava under a smoke plume
 * ------------------------------------------------------------------------------------------- */

static void scene_volcano(uint8_t *px, int w, int h) {
    const float hz = 0.575f;
    const float vu = 0.665f, va = 0.315f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            float t = v / hz;
            float r = 4.0f + 10.0f * t;
            float g = 4.0f + 7.0f * t;
            float b = 7.0f + 9.0f * t;

            /* Horizon glow, concentrated under the cone. */
            float hg = expf(-fpow2((v - hz) / 0.16f));
            float cone = expf(-fpow2((u - vu) / 0.24f));
            r += hg * (50.0f + 60.0f * cone);
            g += hg * (16.0f + 18.0f * cone);
            b += hg * (8.0f + 6.0f * cone);

            /* Small cold moon, so the frame is not only orange. */
            float mx = (u - 0.20f) * 1.78f;
            float my = v - 0.20f;
            float md = sqrtf(mx * mx + my * my);
            float moon = expf(-fpow2(md / 0.035f));
            r += 40.0f * moon;
            g += 55.0f * moon;
            b += 75.0f * moon;
            float halo = expf(-fpow2(md / 0.10f)) * 0.15f;
            r += 30.0f * halo;
            g += 40.0f * halo;
            b += 55.0f * halo;

            /* Smoke plume. */
            float smoke = vfbm(u * 6.0f + 2.0f, v * 5.5f, 4);
            float plume = expf(-fpow2((u - (vu + 0.02f * sinf(v * 9.0f)))
                                    / (0.05f + 0.10f * (hz - v))))
                        * fsmooth(hz, 0.12f, v) * smoke;
            r += 26.0f * plume;
            g += 10.0f * plume;
            b += 7.0f * plume;

            /* Cone silhouette with thin lava streams. */
            if (v < hz && v > va) {
                float ww = (v - va) / (hz - va) * 0.17f;
                if (fabsf(u - vu) < ww) {
                    r = 8.0f + 3.0f * smoke;
                    g = 6.0f + 2.0f * smoke;
                    b = 6.0f + 2.0f * smoke;
                    float lv = vfbm(u * 18.0f, v * 8.0f, 3);
                    if (lv > 0.62f) {
                        float a = (lv - 0.62f) * 1.6f;
                        r += 180.0f * a;
                        g += 50.0f * a;
                        b += 8.0f * a;
                    }
                }
            }

            /* Crater glow. */
            float cd = sqrtf(fpow2((u - vu) * 1.6f) + fpow2((v - va) / 0.05f));
            float crater = expf(-fpow2(cd / 0.06f)) * 0.6f;
            r += 255.0f * crater;
            g += 90.0f * crater;
            b += 20.0f * crater;

            /* Near ridge at the base. */
            float ridge = hz - 0.02f - 0.03f * sinf(u * 7.0f + 1.0f)
                        - 0.02f * vfbm(u * 4.0f, 3.0f, 3);
            if (v > ridge && v < hz) {
                r = 7.0f;
                g = 6.0f;
                b = 7.0f;
            }

            /* Foreground rock and lava veins. */
            if (v >= hz) {
                float d = (v - hz) / (1.0f - hz);
                float rock = vfbm(u * 9.0f + 1.0f, v * 9.0f, 4);
                r = 6.0f + 8.0f * rock;
                g = 6.0f + 7.0f * rock;
                b = 7.0f + 7.0f * rock;
                float n = vfbm(u * 4.2f + 0.7f, v * 6.8f + 1.4f, 5);
                float ridged = 1.0f - fabsf(2.0f * n - 1.0f);
                float crack = fsmooth(0.78f, 0.96f, ridged);
                float heat = expf(-(1.0f - ridged) * 24.0f) * crack
                           * (0.5f + 0.5f * (1.0f - d));
                r += 255.0f * heat;
                g += 80.0f * heat;
                b += 14.0f * heat;
                float n2 = vfbm(u * 12.0f + 3.0f, v * 16.0f + 0.4f, 4);
                float rid2 = 1.0f - fabsf(2.0f * n2 - 1.0f);
                float heat2 = expf(-(1.0f - rid2) * 30.0f)
                            * fsmooth(0.84f, 0.98f, rid2) * 0.5f;
                r += 220.0f * heat2;
                g += 60.0f * heat2;
                b += 8.0f * heat2;
                r += 8.0f * rock;
                g += 12.0f * rock;
                b += 18.0f * rock;
            }

            store_px(px, w, x, y, r, g, b);
        }
    }

    uint32_t s = 0x77aa11ffu ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 95; ++i) {
        float cx = rng_f(&s) * (float)w;
        float cy = (hz * 0.72f + 0.30f * rng_f(&s)) * (float)h;
        float t = rng_f(&s);
        float rad = 0.6f + 2.6f * t * t;
        add_glow(px, w, h, cx, cy, rad,
                 255.0f, 130.0f + 80.0f * rng_f(&s), 30.0f,
                 0.12f + 0.35f * rng_f(&s));
    }
    for (int i = 0; i < 4; ++i) {
        float cx = rng_f(&s) * (float)w;
        float cy = (0.70f + 0.25f * rng_f(&s)) * (float)h;
        add_glow(px, w, h, cx, cy, (0.010f + 0.025f * rng_f(&s)) * (float)w,
                 255.0f, 120.0f, 30.0f, 0.20f);
    }
}

/* ---------------------------------------------------------------------------------------------
 * Orbit: a planet in the corner and a field of stars
 * ------------------------------------------------------------------------------------------- */

static void scene_orbit(uint8_t *px, int w, int h) {
    const float aspect = (float)w / (float)(h > 0 ? h : 1);
    const float pcx = 1.14f, pcy = 1.38f, R = 1.02f;

    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            float neb = vfbm(u * 2.4f + 1.7f, v * 2.6f + 0.6f, 5);
            float neb2 = vfbm(u * 5.0f + 4.1f, v * 5.0f + 2.2f, 4);
            float r = 2.0f + 8.0f * neb + 10.0f * neb2;
            float g = 3.0f + 7.0f * neb + 4.0f * neb2;
            float b = 9.0f + 20.0f * neb + 24.0f * neb2;

            float du = (u - pcx) * aspect;
            float dv = v - pcy;
            float dist = sqrtf(du * du + dv * dv);
            if (dist < R) {
                float bands = 0.5f + 0.5f * sinf(v * 16.0f
                              + vfbm(u * 4.0f, v * 7.0f, 4) * 4.0f);
                float shade = 0.25f + 0.75f * fsmooth(0.0f, 1.0f,
                                                      u * 0.7f + (1.0f - v) * 0.3f);
                r = (10.0f + 24.0f * bands) * shade;
                g = (30.0f + 40.0f * bands) * shade;
                b = (70.0f + 60.0f * bands) * shade;
                float cl = vfbm(u * 9.0f, v * 9.0f, 5);
                float ca = fsmooth(0.58f, 0.75f, cl) * 0.35f
                         * (0.3f + 0.7f * shade);
                r = fmix(r, 220.0f * shade, ca);
                g = fmix(g, 235.0f * shade, ca);
                b = fmix(b, 255.0f * shade, ca);
                float rim = expf(-fpow2((dist - R) / 0.012f));
                r += 40.0f * rim;
                g += 120.0f * rim;
                b += 200.0f * rim;
            } else {
                float a = expf(-fpow2((dist - R) / 0.045f));
                r += 20.0f * a;
                g += 90.0f * a;
                b += 170.0f * a;
                float a2 = expf(-fpow2((dist - R) / 0.14f));
                r += 6.0f * a2;
                g += 22.0f * a2;
                b += 40.0f * a2;
            }

            /* Sun glare from just off the top-left corner. */
            float sx = (u + 0.04f) * aspect;
            float sy = v + 0.02f;
            float sun = expf(-fpow2(sqrtf(sx * sx + sy * sy) / 0.18f)) * 0.35f;
            r += 120.0f * sun;
            g += 100.0f * sun;
            b += 80.0f * sun;

            store_px(px, w, x, y, r, g, b);
        }
    }

    /* Stars across the open sky. */
    uint32_t s = 0x0badf00du ^ (uint32_t)w ^ ((uint32_t)h << 16);
    for (int i = 0; i < 300; ++i) {
        float u = rng_f(&s);
        float v = rng_f(&s) * 0.75f;
        float du = (u - pcx) * aspect;
        float dv = v - pcy;
        if (sqrtf(du * du + dv * dv) < R + 0.01f) continue;
        float rad = 0.5f + 1.4f * rng_f(&s);
        float br = 0.25f + 0.65f * rng_f(&s);
        float warm = rng_f(&s) < 0.2f ? 1.0f : 0.0f;
        add_glow(px, w, h, u * (float)w, v * (float)h, rad,
                 fmix(190.0f, 255.0f, warm),
                 fmix(220.0f, 190.0f, warm),
                 fmix(255.0f, 140.0f, warm), br);
    }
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