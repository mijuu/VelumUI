/* Glyph rasterization: three builds, one interface. See velum_vk_font.h for the contract.
 *
 * The CoreText build is a literal port of glyph_build() in src/metal/velum_metal.m. That is on
 * purpose: the macOS Vulkan snapshots are compared against the Metal ones, and if the two text
 * paths disagreed about a bearing or an advance the comparison would be measuring the port rather
 * than the renderer.
 *
 * The FreeType build is the shipping Android path. System fonts are opened as a *chain* rather
 * than one face: Android's default sans has no CJK and no controller glyphs, so a codepoint is
 * looked up in each face until one claims it. That is the same shape as the platform cascade
 * CoreText performs internally, done explicitly because FreeType does not do it for us.
 */
#include "velum_vk_font.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VELUM_FONT_MAX_FACES 24

#if defined(VELUM_FONT_FREETYPE)
/* ============================================================================================
 * FreeType: Android / Linux
 * ========================================================================================== */

#include <ft2build.h>
#include FT_FREETYPE_H

struct velum_vk_font_t {
    FT_Library lib;
    FT_Face    faces[VELUM_FONT_MAX_FACES];
    int32_t    n;
};

static int font_add(velum_vk_font_t *f, const char *path, int32_t face_index) {
    if (f->n >= VELUM_FONT_MAX_FACES) return 0;
    FT_Face face = NULL;
    if (FT_New_Face(f->lib, path, (FT_Long)face_index, &face) != 0 || !face) return 0;
    f->faces[f->n++] = face;
    return 1;
}

/* Loads just one face out of a collection, preferring the one whose style is "Regular".
 *
 * A .ttc holds every weight and width of a family (PingFang has six, Helvetica Neue fourteen), and
 * adding them all would fill the face array before the chain ever reached the symbols face -- the
 * controller glyphs (‹ › ▾ ✕ △) would silently fall back to a box. `family_substr`, when given,
 * picks a regional family first ("SC" / "TC" / "HK" / "JP" / "KR"), and "Regular" picks the
 * weight, so one collection contributes exactly one face. */
/* Loads exactly one face out of a file, preferring "Regular" and, when `family_substr` is given,
 * a family whose name contains it.
 *
 * A .ttc holds every weight and width of a family: PingFang has six, Helvetica Neue fourteen. Blindly
 * adding them all fills the face array before the chain ever reaches the symbols face, and the
 * controller glyphs (‹ › ▾ ✕ △ □ ○) silently become boxes. Scoring and opening a single face per
 * file keeps the chain at roughly six entries: Latin, One CJK family, One symbol family. */
static int font_add_selected(velum_vk_font_t *f, const char *path, const char *family_substr) {
    if (f->n >= VELUM_FONT_MAX_FACES) return 0;

    FT_Face probe = NULL;
    if (FT_New_Face(f->lib, path, 0, &probe) != 0 || !probe) return 0;
    FT_Long count = probe->num_faces > 0 ? probe->num_faces : 1;
    FT_Done_Face(probe);

    FT_Long best = -1;
    int32_t best_score = -1;
    for (FT_Long i = 0; i < count; ++i) {
        FT_Face face = NULL;
        if (FT_New_Face(f->lib, path, i, &face) != 0 || !face) continue;
        const char *style = face->style_name ? face->style_name : "";
        const char *family = face->family_name ? face->family_name : "";

        int32_t score = 0;
        if (strcmp(style, "Regular") == 0) score += 2;
        else if (strstr(style, "Regular")) score += 1;
        if (family_substr && *family_substr && strstr(family, family_substr)) score += 4;

        FT_Done_Face(face);
        if (score > best_score) { best_score = score; best = i; }
    }
    if (best < 0) best = 0;
    return font_add(f, path, (int32_t)best);
}

/* One face per file: the single face of a .ttf/.otf, or the best one out of a collection. */
static int font_add_any(velum_vk_font_t *f, const char *path) {
    return font_add_selected(f, path, NULL);
}

/* The CJK collection is a set of regional families; pick the one the locale names. */
static const char *cjk_family_for_locale(const char *locale) {
    if (!locale || !*locale) return "SC";
    if (strstr(locale, "zh-Hant") || strstr(locale, "zh-TW") || strstr(locale, "zh-HK")) return "TC";
    if (strstr(locale, "zh")) return "SC";
    if (strstr(locale, "ja")) return "JP";
    if (strstr(locale, "ko")) return "KR";
    return "SC";
}

static void font_open_chain(velum_vk_font_t *f, const char *locale) {
    const char *cjk_family = cjk_family_for_locale(locale);
#if defined(__ANDROID__)
    /* Android: the file set the platform itself uses. Roboto first for Latin, then one regional
     * face out of the CJK collection, then the symbol faces that carry ‹ › ▾ ✕ △. */
    static const char *const latin[] = {
        "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/RobotoStatic-Regular.ttf",
        "/system/fonts/DroidSans.ttf",
    };
    static const char *const cjk_collections[] = {
        "/system/fonts/NotoSansCJK-Regular.ttc",
        "/system/fonts/NotoSerifCJK-Regular.ttc",
    };
    static const char *const cjk_single[] = {
        "/system/fonts/NotoSansSC-Regular.otf",
        "/system/fonts/NotoSansTC-Regular.otf",
        "/system/fonts/NotoSansJP-Regular.otf",
        "/system/fonts/NotoSansKR-Regular.otf",
        "/system/fonts/DroidSansFallback.ttf",
    };
    static const char *const symbols[] = {
        "/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf",
        "/system/fonts/NotoSansSymbols-Regular-Subsetted2.ttf",
        "/system/fonts/NotoSansSymbols2-Regular.ttf",
        "/system/fonts/NotoSansMath-Regular.ttf",
        "/system/fonts/DejaVuSans.ttf",
    };
    for (size_t i = 0; i < sizeof latin / sizeof latin[0]; ++i) font_add_any(f, latin[i]);

    /* Noto CJK orders its families by region in the collection's name table, so the family
     * substring is what selects the right one; no index table to keep in sync. */
    for (size_t i = 0; i < sizeof cjk_collections / sizeof cjk_collections[0]; ++i)
        font_add_selected(f, cjk_collections[i], cjk_family);
    for (size_t i = 0; i < sizeof cjk_single / sizeof cjk_single[0]; ++i)
        font_add_any(f, cjk_single[i]);

    for (size_t i = 0; i < sizeof symbols / sizeof symbols[0]; ++i) font_add_any(f, symbols[i]);
#elif defined(__APPLE__)
    /* macOS (the FreeType verification build; the shipping macOS path is CoreText). SF covers
     * Latin, PingFang covers Han, Apple Symbols covers the controller glyphs. */
    static const char *const latin[] = {
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/HelveticaNeue.ttc",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
    };
    static const char *const cjk_collections[] = {
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/STHeiti Medium.ttc",
    };
    static const char *const symbols[] = {
        "/System/Library/Fonts/Apple Symbols.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    };
    for (size_t i = 0; i < sizeof latin / sizeof latin[0]; ++i) font_add_any(f, latin[i]);

    /* PingFang's families are named "PingFang SC" / "TC" / "HK"; the locale picks one. Hiragino
     * names its Han family "Hiragino Sans GB" for every locale, so it is a plain fallback. */
    char pingfang[32];
    snprintf(pingfang, sizeof pingfang, "PingFang %s", cjk_family);
    font_add_selected(f, cjk_collections[0], pingfang);
    font_add_selected(f, cjk_collections[1], "Hiragino Sans");
    font_add_selected(f, cjk_collections[2], "Heiti");

    for (size_t i = 0; i < sizeof symbols / sizeof symbols[0]; ++i) font_add_any(f, symbols[i]);
#else
    /* Linux: DejaVu for Latin, Noto for CJK and symbols. Enough for a developer desktop. */
    static const char *const paths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansSymbols-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
    };
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i) font_add_any(f, paths[i]);
    (void)locale;
#endif
}

velum_vk_font_t *velum_vk_font_create(const char *locale) {
    velum_vk_font_t *f = (velum_vk_font_t *)calloc(1, sizeof *f);
    if (!f) return NULL;
    if (FT_Init_FreeType(&f->lib) != 0) { free(f); return NULL; }

    font_open_chain(f, locale);
    if (f->n == 0) {
        FT_Done_FreeType(f->lib);
        free(f);
        return NULL;
    }
    return f;
}

void velum_vk_font_destroy(velum_vk_font_t *f) {
    if (!f) return;
    for (int32_t i = 0; i < f->n; ++i) FT_Done_Face(f->faces[i]);
    FT_Done_FreeType(f->lib);
    free(f);
}

int velum_vk_font_available(void) { return 1; }

int velum_vk_font_rasterize(velum_vk_font_t *f, uint32_t cp, float size_px, velum_glyph_bmp_t *out) {
    if (!f || !out) return 0;
    memset(out, 0, sizeof *out);
    if (size_px < 1.0f) size_px = 1.0f;

    for (int32_t i = 0; i < f->n; ++i) {
        FT_Face face = f->faces[i];
        FT_UInt index = FT_Get_Char_Index(face, (FT_ULong)cp);
        if (index == 0) continue;   /* this face has no such codepoint; ask the next one */

        /* 72 dpi, so one point is one pixel and `size_px` means what the theme says. */
        FT_F26Dot6 h = (FT_F26Dot6)(size_px * 64.0f + 0.5f);
        if (FT_Set_Char_Size(face, 0, h, 72, 72) != 0) continue;
        if (FT_Load_Glyph(face, index, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) continue;

        FT_GlyphSlot slot = face->glyph;
        if (!slot || slot->format != FT_GLYPH_FORMAT_BITMAP) continue;

        FT_Bitmap *bmp = &slot->bitmap;
        out->advance = (float)slot->advance.x / 64.0f;

        if (bmp->width == 0 || bmp->rows == 0) {
            /* A space, or a codepoint with no ink at this size: a valid result with a width. */
            out->pixels = NULL;
            out->w = out->h = 0;
            out->ox = out->oy = 0.0f;
            return 1;
        }

        int32_t pw = (int32_t)bmp->width + 2;
        int32_t ph = (int32_t)bmp->rows + 2;
        uint8_t *px = (uint8_t *)calloc((size_t)pw * (size_t)ph, 1);
        if (!px) return 0;

        for (int32_t y = 0; y < (int32_t)bmp->rows; ++y) {
            const uint8_t *src = bmp->buffer + (ptrdiff_t)y * bmp->pitch;
            uint8_t *dst = px + (size_t)(y + 1) * (size_t)pw + 1;
            switch (bmp->pixel_mode) {
                case FT_PIXEL_MODE_GRAY:
                    memcpy(dst, src, bmp->width);
                    break;
                case FT_PIXEL_MODE_MONO:
                    for (uint32_t x = 0; x < bmp->width; ++x)
                        dst[x] = (src[x >> 3] & (0x80u >> (x & 7u))) ? 0xFF : 0x00;
                    break;
                case FT_PIXEL_MODE_BGRA:
                    /* A colour glyph: its coverage is the alpha channel. Colour emoji would need
                     * an RGBA atlas, which this backend does not have. */
                    for (uint32_t x = 0; x < bmp->width; ++x) dst[x] = src[x * 4u + 3u];
                    break;
                default:
                    break;
            }
        }

        out->pixels = px;
        out->w = pw;
        out->h = ph;
        /* FreeType: bitmap_left is the ink's left edge from the pen; bitmap_top is the ink's top
         * edge above the baseline. The one-pixel border shifts both out by one, and `oy` is the
         * quad's bottom edge measured upward, which is the convention velum_metal.m uses. */
        out->ox = (float)slot->bitmap_left - 1.0f;
        out->oy = (float)(slot->bitmap_top - (int32_t)bmp->rows) - 1.0f;
        return 1;
    }
    return 0;   /* no face in the chain has this codepoint */
}

#elif defined(VELUM_FONT_CORETEXT)
/* ============================================================================================
 * CoreText: macOS / iOS (pure C, no Objective-C)
 * ========================================================================================== */

#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>

struct velum_vk_font_t {
    char locale[16];   /* BCP 47 hint handed to CTFontCreateUIFontForLanguage */
};

velum_vk_font_t *velum_vk_font_create(const char *locale) {
    velum_vk_font_t *f = (velum_vk_font_t *)calloc(1, sizeof *f);
    if (!f) return NULL;
    if (locale) {
        size_t n = strlen(locale);
        if (n >= sizeof f->locale) n = sizeof f->locale - 1u;
        memcpy(f->locale, locale, n);
        f->locale[n] = 0;
    }
    return f;
}

void velum_vk_font_destroy(velum_vk_font_t *f) { free(f); }

int velum_vk_font_available(void) { return 1; }

int velum_vk_font_rasterize(velum_vk_font_t *f, uint32_t cp, float size_px, velum_glyph_bmp_t *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);

    UniChar ch[2];
    int n = 0;
    if (cp < 0x10000u) { ch[0] = (UniChar)cp; n = 1; }
    else {
        uint32_t v = cp - 0x10000u;
        ch[0] = (UniChar)(0xD800u + (v >> 10));
        ch[1] = (UniChar)(0xDC00u + (v & 0x3FFu));
        n = 2;
    }

    CFStringRef lang = NULL;
    if (f && f->locale[0])
        lang = CFStringCreateWithCString(NULL, f->locale, kCFStringEncodingUTF8);
    CTFontRef base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size_px, lang);
    if (lang) CFRelease(lang);
    if (!base) return 0;
    CFStringRef str = CFStringCreateWithCharacters(NULL, ch, (CFIndex)n);
    CTFontRef font = str ? CTFontCreateForString(base, str, CFRangeMake(0, n)) : NULL;
    if (!font) font = (CTFontRef)CFRetain(base);

    CGGlyph gl = 0;
    if (!CTFontGetGlyphsForCharacters(font, ch, &gl, 1)) {
        CFRelease(font); if (str) CFRelease(str); CFRelease(base);
        return 0;
    }

    CGRect r = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, &gl, NULL, 1);
    CGSize adv = CGSizeMake(0, 0);
    CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &gl, &adv, 1);

    int pw = (int)ceilf((float)r.size.width) + 2;
    int ph = (int)ceilf((float)r.size.height) + 2;

    out->advance = (float)adv.width;
    out->ox = (float)r.origin.x - 1.0f;
    out->oy = (float)r.origin.y - 1.0f;

    if (pw <= 2 || ph <= 2) {
        /* No ink (a space, or a combining mark with an empty box). Valid, but nothing to upload. */
        out->pixels = NULL;
        out->w = out->h = 0;
        CFRelease(font); if (str) CFRelease(str); CFRelease(base);
        return 1;
    }

    uint8_t *buf = (uint8_t *)calloc((size_t)pw * (size_t)ph, 1);
    if (!buf) {
        CFRelease(font); if (str) CFRelease(str); CFRelease(base);
        return 0;
    }

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceGray();
    CGContextRef ctx = CGBitmapContextCreate(buf, (size_t)pw, (size_t)ph, 8, (size_t)pw, cs,
                                             (CGBitmapInfo)kCGImageAlphaNone);
    CGColorSpaceRelease(cs);
    if (ctx) {
        CGContextSetGrayFillColor(ctx, 1.0, 1.0);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetShouldSmoothFonts(ctx, false);
        CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
        CGPoint pos = CGPointMake(-out->ox, -out->oy);
        CTFontDrawGlyphs(font, &gl, &pos, 1, ctx);
        CGContextRelease(ctx);
    }

    out->pixels = buf;
    out->w = pw;
    out->h = ph;

    CFRelease(font); if (str) CFRelease(str); CFRelease(base);
    return 1;
}

#else
/* ============================================================================================
 * No rasterizer: the logic-test build, and an Android build that has not opted into FreeType.
 * ========================================================================================== */

struct velum_vk_font_t { int unused; };

velum_vk_font_t *velum_vk_font_create(const char *locale) { (void)locale; return NULL; }
void             velum_vk_font_destroy(velum_vk_font_t *f) { (void)f; }
int              velum_vk_font_available(void) { return 0; }

int velum_vk_font_rasterize(velum_vk_font_t *f, uint32_t cp, float size_px, velum_glyph_bmp_t *out) {
    (void)f; (void)cp; (void)size_px;
    if (out) memset(out, 0, sizeof *out);
    return 0;
}

#endif