/* Glyph rasterization: three builds, one interface. See velum_font.h for the contract.
 *
 * Shared by both backends: the Metal backend and the Vulkan backend each own an atlas
 * (src/velum_atlas.c) but neither owns a rasterizer, so the two can never disagree about a
 * bearing or an advance. The snapshot harness relies on exactly that.
 *
 * The FreeType build is the shipping Android path. System fonts are opened as a *chain* rather
 * than one face: Android's default sans has no CJK and no controller glyphs, so a codepoint is
 * looked up in each face until one claims it. That is the same shape as the platform cascade
 * CoreText performs internally, done explicitly because FreeType does not do it for us.
 */
#include "velum_font.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VELUM_FONT_MAX_FACES 48

#if defined(VELUM_FONT_FREETYPE)
/* ============================================================================================
 * FreeType: Android / Linux
 * ========================================================================================== */

#include <ft2build.h>
#include FT_FREETYPE_H

struct velum_font_t {
    FT_Library lib;
    FT_Face    faces[VELUM_FONT_MAX_FACES];
    int32_t    n;
    /* The faces live in contiguous runs, one per style the theme can ask for: sans, serif,
     * bold serif, mono, bold mono. Rasterizing tries the requested run first and falls back
     * toward the sans run, so a serif or mono theme never loses a glyph that only the sans
     * chain happens to carry (Han and the controller glyphs, in practice). */
    int32_t    first[5];
    int32_t    count[5];
};

static int font_add(velum_font_t *f, const char *path, int32_t face_index) {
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
static int font_add_selected(velum_font_t *f, const char *path, const char *family_substr,
                             const char *style_substr) {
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
        if (style_substr && *style_substr) {
            if (strstr(style, style_substr)) score += 3;   /* "Bold" / "W6" / "Regular" */
        } else if (strcmp(style, "Regular") == 0) {
            score += 2;
        } else if (strstr(style, "Regular")) {
            score += 1;
        }
        if (family_substr && *family_substr && strstr(family, family_substr)) score += 4;

        FT_Done_Face(face);
        if (score > best_score) { best_score = score; best = i; }
    }
    if (best < 0) best = 0;
    return font_add(f, path, (int32_t)best);
}

/* One face per file: the single face of a .ttf/.otf, or the best one out of a collection. */
static int font_add_any(velum_font_t *f, const char *path) {
    return font_add_selected(f, path, NULL, NULL);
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

/* One (file, family hint, style hint) triple: the shape every chain below is written in, so the
 * serif runs do not need a second copy of the collection-scoring logic. */
typedef struct font_entry {
    const char *path;
    const char *family;   /* family_name substring, or NULL for "any family in the file" */
    const char *style;    /* style_name substring, or NULL for "prefer Regular" */
} font_entry;

static void font_open_entries(velum_font_t *f, const font_entry *e, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (e[i].family || e[i].style) font_add_selected(f, e[i].path, e[i].family, e[i].style);
        else font_add_any(f, e[i].path);
    }
}

/* One regional Han face from the fixed Windows font directory. The directory is the OS
 * location, not an environment lookup: the core never reads host state. Windows ships no
 * fixed-pitch Han face, so mono uses this same proportional face. */
#if defined(_WIN32)
static void font_open_windows_cjk(velum_font_t *f, const char *locale, int32_t serif) {
    const char *fam = cjk_family_for_locale(locale);
    if (strcmp(fam, "TC") == 0) {
        if (serif) font_add_selected(f, "C:/Windows/Fonts/mingliu.ttc", "MingLiU", NULL);
        else font_add_selected(f, "C:/Windows/Fonts/msjh.ttc", "Microsoft JhengHei", NULL);
    } else if (strcmp(fam, "JP") == 0) {
        if (serif) {
            font_add_selected(f, "C:/Windows/Fonts/yumin.ttf", "Yu Mincho", NULL);
            font_add_selected(f, "C:/Windows/Fonts/msmincho.ttc", "MS Mincho", NULL);
        } else {
            font_add_selected(f, "C:/Windows/Fonts/YuGothR.ttc", "Yu Gothic", NULL);
            font_add_selected(f, "C:/Windows/Fonts/meiryo.ttc", "Meiryo", NULL);
            font_add_selected(f, "C:/Windows/Fonts/msgothic.ttc", "MS Gothic", NULL);
        }
    } else if (strcmp(fam, "KR") == 0) {
        if (serif) font_add_selected(f, "C:/Windows/Fonts/batang.ttf", "Batang", NULL);
        else font_add_selected(f, "C:/Windows/Fonts/malgun.ttf", "Malgun Gothic", NULL);
    } else {
        if (serif) font_add_selected(f, "C:/Windows/Fonts/simsun.ttc", "SimSun", NULL);
        else font_add_selected(f, "C:/Windows/Fonts/msyh.ttc", "Microsoft YaHei", NULL);
    }
}
#endif

/* Closes the run that started at `start` and records where it begins and how long it is. */
static void font_close_run(velum_font_t *f, int32_t style, int32_t start) {
    f->first[style] = start;
    f->count[style] = f->n - start;
}

/* The sans chain, which is what every theme used before font_style existed. Byte-for-byte the
 * file list the library has always opened, so a sans theme's atlas is unchanged. */
static void font_open_sans(velum_font_t *f, const char *locale) {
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
    size_t i;
    for (i = 0; i < sizeof latin / sizeof latin[0]; ++i) font_add_any(f, latin[i]);

    /* Noto CJK orders its families by region in the collection's name table, so the family
     * substring is what selects the right one; no index table to keep in sync. */
    for (i = 0; i < sizeof cjk_collections / sizeof cjk_collections[0]; ++i)
        font_add_selected(f, cjk_collections[i], cjk_family, NULL);
    for (i = 0; i < sizeof cjk_single / sizeof cjk_single[0]; ++i)
        font_add_any(f, cjk_single[i]);

    for (i = 0; i < sizeof symbols / sizeof symbols[0]; ++i) font_add_any(f, symbols[i]);
#elif defined(__APPLE__)
    /* macOS (the FreeType verification build; the shipping macOS path is CoreText). SF covers
     * Latin, PingFang covers Han, Apple Symbols covers the controller glyphs. */
    static const char *const latin[] = {
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/HelveticaNeue.ttc",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
    };
    static const char *const symbols[] = {
        "/System/Library/Fonts/Apple Symbols.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    };
    size_t i;
    for (i = 0; i < sizeof latin / sizeof latin[0]; ++i) font_add_any(f, latin[i]);

    /* PingFang's families are named "PingFang SC" / "TC" / "HK"; the locale picks one. Hiragino
     * names its Han family "Hiragino Sans GB" for every locale, so it is a plain fallback. */
    char pingfang[32];
    snprintf(pingfang, sizeof pingfang, "PingFang %s", cjk_family);
    font_add_selected(f, "/System/Library/Fonts/PingFang.ttc", pingfang, NULL);
    font_add_selected(f, "/System/Library/Fonts/Hiragino Sans GB.ttc", "Hiragino Sans", NULL);
    font_add_selected(f, "/System/Library/Fonts/STHeiti Medium.ttc", "Heiti", NULL);

    for (i = 0; i < sizeof symbols / sizeof symbols[0]; ++i) font_add_any(f, symbols[i]);
#elif defined(_WIN32)
    /* Windows: Segoe UI for Latin, one regional Han face, then Segoe UI Symbol for the
     * controller glyphs (‹ › ▾ ← → ✕ △ □ ○ ✦). */
    static const font_entry latin[] = {
        { "C:/Windows/Fonts/segoeui.ttf", "Segoe UI", "Regular" },
        { "C:/Windows/Fonts/arial.ttf", "Arial", "Regular" },
        { "C:/Windows/Fonts/tahoma.ttf", "Tahoma", "Regular" },
    };
    static const font_entry symbols[] = {
        { "C:/Windows/Fonts/seguisym.ttf", "Segoe UI Symbol", NULL },
        { "C:/Windows/Fonts/segoeui.ttf", "Segoe UI", NULL },
    };
    font_open_entries(f, latin, sizeof latin / sizeof latin[0]);
    font_open_windows_cjk(f, locale, 0);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
    (void)cjk_family;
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
    (void)cjk_family;   /* the Linux collection is a plain fallback, not a family selector */
    (void)locale;
#endif
}

/* The serif chain: Latin serif, one regional Han serif, the Mincho face, then the symbol face.
 *
 * The FreeType build cannot reproduce the CoreText cascade exactly, but it can land on faces that
 * look the same: Palatino for Latin, Songti for Han, Hiragino Mincho for kana. Two chains, because
 * a variable-weight file is not something this build can be sure of: `bold` picks the Bold/W6 face
 * outright rather than synthesizing one. */
static void font_open_serif(velum_font_t *f, const char *locale, int32_t bold) {
    const char *cjk_family = cjk_family_for_locale(locale);
    int32_t hant = locale && (strstr(locale, "zh-Hant") || strstr(locale, "zh-TW") ||
                              strstr(locale, "zh-HK"));
    const char *weight = bold ? "Bold" : "Regular";
#if defined(__ANDROID__)
    /* Android has no Palatino; Noto Serif is the platform's serif and pairs with Noto Serif CJK.
     * Droid Serif is the older fallback for images that predate Noto. */
    static const font_entry latin_reg[] = {
        { "/system/fonts/NotoSerif-Regular.ttf", "Noto Serif", "Regular" },
        { "/system/fonts/DroidSerif-Regular.ttf", "Droid Serif", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "/system/fonts/NotoSerif-Bold.ttf", "Noto Serif", "Bold" },
        { "/system/fonts/DroidSerif-Bold.ttf", "Droid Serif", "Bold" },
    };
    static const font_entry symbols[] = {
        { "/system/fonts/NotoSerifCJK-Regular.ttc", NULL, NULL },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_add_selected(f, "/system/fonts/NotoSerifCJK-Regular.ttc", cjk_family, weight);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
    (void)hant;   /* the Android chain picks Han through cjk_family, not this flag */
#elif defined(__APPLE__)
    /* Palatino is the Latin serif CoreText uses here, so the two builds share a Latin face.
     * Songti supplies Han and Apple Symbols the controller glyphs -- a serif Latin face has
     * neither, and FreeType has no cascade to fall through. */
    static const font_entry latin_reg[] = {
        { "/System/Library/Fonts/Palatino.ttc", "Palatino", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "/System/Library/Fonts/Palatino.ttc", "Palatino", "Bold" },
    };
    static const font_entry symbols[] = {
        { "/System/Library/Fonts/Apple Symbols.ttf", NULL, NULL },
        { "/System/Library/Fonts/Supplemental/Arial Unicode.ttf", NULL, NULL },
    };
    char songti[32], mincho[32];
    snprintf(songti, sizeof songti, "Songti %s", hant ? "TC" : "SC");
    snprintf(mincho, sizeof mincho, "%s", bold ? "W6" : "W3");
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_add_selected(f, "/System/Library/Fonts/Supplemental/Songti.ttc", songti, weight);
    (void)cjk_family;   /* Songti names its families "Songti SC" / "TC", chosen above */
    font_add_selected(f, "/System/Library/Fonts/ヒラギノ明朝 ProN.ttc", "Hiragino Mincho ProN",
                      mincho);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
#elif defined(_WIN32)
    /* Times New Roman is the Windows serif; Georgia is the fallback. The Han face is chosen
     * by locale (SimSun / MingLiU / Yu Mincho / Batang), and Segoe UI Symbol carries the
     * controller glyphs a Latin serif lacks. */
    static const font_entry latin_reg[] = {
        { "C:/Windows/Fonts/times.ttf", "Times New Roman", "Regular" },
        { "C:/Windows/Fonts/georgia.ttf", "Georgia", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "C:/Windows/Fonts/timesbd.ttf", "Times New Roman", "Bold" },
        { "C:/Windows/Fonts/georgiab.ttf", "Georgia", "Bold" },
    };
    static const font_entry symbols[] = {
        { "C:/Windows/Fonts/seguisym.ttf", "Segoe UI Symbol", NULL },
        { "C:/Windows/Fonts/segoeui.ttf", "Segoe UI", NULL },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_open_windows_cjk(f, locale, 1);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
    (void)cjk_family;
    (void)hant;
    (void)weight;
#else
    static const font_entry latin_reg[] = {
        { "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf", "DejaVu Serif", "Book" },
        { "/usr/share/fonts/truetype/noto/NotoSerif-Regular.ttf", "Noto Serif", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf", "DejaVu Serif", "Bold" },
        { "/usr/share/fonts/truetype/noto/NotoSerif-Bold.ttf", "Noto Serif", "Bold" },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_add_selected(f, "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc", cjk_family,
                      weight);
    font_add_selected(f, "/usr/share/fonts/truetype/noto/NotoSerifCJK-Regular.ttc", cjk_family,
                      weight);
    (void)hant;
#endif
}

/* The mono chain: one fixed-pitch Latin face, then the sans cascade for everything it cannot
 * cover. No platform ships a fixed-pitch Han face, so Han stays proportional here on purpose;
 * a mono theme is a Latin idiom, and mixed widths beat a missing glyph. The controller glyphs
 * come from the same symbol faces the sans run uses. */
static void font_open_mono(velum_font_t *f, const char *locale, int32_t bold) {
    const char *cjk_family = cjk_family_for_locale(locale);
#if defined(__ANDROID__)
    static const font_entry latin_reg[] = {
        { "/system/fonts/NotoSansMono-Regular.ttf", "Noto Sans Mono", "Regular" },
        { "/system/fonts/RobotoMono-Regular.ttf", "Roboto Mono", "Regular" },
        { "/system/fonts/DroidSansMono.ttf", "Droid Sans Mono", "Regular" },
        { "/system/fonts/CutiveMono.ttf", NULL, NULL },
    };
    static const font_entry latin_bold[] = {
        { "/system/fonts/NotoSansMono-Bold.ttf", "Noto Sans Mono", "Bold" },
        { "/system/fonts/RobotoMono-Bold.ttf", "Roboto Mono", "Bold" },
    };
    static const font_entry symbols[] = {
        { "/system/fonts/NotoSansSymbols-Regular-Subsetted.ttf", NULL, NULL },
        { "/system/fonts/NotoSansSymbols-Regular-Subsetted2.ttf", NULL, NULL },
        { "/system/fonts/NotoSansSymbols2-Regular.ttf", NULL, NULL },
        { "/system/fonts/NotoSansMath-Regular.ttf", NULL, NULL },
        { "/system/fonts/DejaVuSans.ttf", NULL, NULL },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_add_selected(f, "/system/fonts/NotoSansCJK-Regular.ttc", cjk_family, "Regular");
    font_add_any(f, "/system/fonts/DroidSansFallback.ttf");
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
#elif defined(__APPLE__)
    /* The FreeType verification build shares the shipping CoreText faces where it can: Menlo is
     * the platform fixed-pitch Latin, PingFang the Han face, Apple Symbols the glyph set. */
    static const font_entry latin_reg[] = {
        { "/System/Library/Fonts/Menlo.ttc", "Menlo", "Regular" },
        { "/System/Library/Fonts/Supplemental/Courier New.ttf", "Courier New", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "/System/Library/Fonts/Menlo.ttc", "Menlo", "Bold" },
        { "/System/Library/Fonts/Supplemental/Courier New Bold.ttf", "Courier New", "Bold" },
    };
    static const font_entry symbols[] = {
        { "/System/Library/Fonts/Apple Symbols.ttf", NULL, NULL },
        { "/System/Library/Fonts/Supplemental/Arial Unicode.ttf", NULL, NULL },
    };
    char pingfang[32];
    snprintf(pingfang, sizeof pingfang, "PingFang %s", cjk_family);
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_add_selected(f, "/System/Library/Fonts/PingFang.ttc", pingfang, NULL);
    font_add_selected(f, "/System/Library/Fonts/Hiragino Sans GB.ttc", "Hiragino Sans", NULL);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
#elif defined(_WIN32)
    static const font_entry latin_reg[] = {
        { "C:/Windows/Fonts/consola.ttf", "Consolas", "Regular" },
        { "C:/Windows/Fonts/cour.ttf", "Courier New", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "C:/Windows/Fonts/consolab.ttf", "Consolas", "Bold" },
        { "C:/Windows/Fonts/courbd.ttf", "Courier New", "Bold" },
    };
    static const font_entry symbols[] = {
        { "C:/Windows/Fonts/seguisym.ttf", "Segoe UI Symbol", NULL },
        { "C:/Windows/Fonts/segoeui.ttf", "Segoe UI", NULL },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    font_open_windows_cjk(f, locale, 0);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
    (void)cjk_family;
#else
    static const font_entry latin_reg[] = {
        { "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "DejaVu Sans Mono", "Book" },
        { "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf", "Noto Sans Mono", "Regular" },
    };
    static const font_entry latin_bold[] = {
        { "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf", "DejaVu Sans Mono", "Bold" },
        { "/usr/share/fonts/truetype/noto/NotoSansMono-Bold.ttf", "Noto Sans Mono", "Bold" },
    };
    static const font_entry cjk[] = {
        { "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", NULL, NULL },
        { "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc", NULL, NULL },
    };
    static const font_entry symbols[] = {
        { "/usr/share/fonts/truetype/noto/NotoSansSymbols-Regular.ttf", NULL, NULL },
        { "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf", NULL, NULL },
    };
    font_open_entries(f, bold ? latin_bold : latin_reg,
                      bold ? sizeof latin_bold / sizeof latin_bold[0]
                           : sizeof latin_reg / sizeof latin_reg[0]);
    (void)cjk_family;   /* the collection's first face is the Sans SC family on this build */
    font_open_entries(f, cjk, sizeof cjk / sizeof cjk[0]);
    font_open_entries(f, symbols, sizeof symbols / sizeof symbols[0]);
#endif
}

static void font_open_chain(velum_font_t *f, const char *locale, const char *font_path) {
    int32_t start = 0;

    /* The host's face comes first in every run, so a theme that asks for sans still honours
     * font_path, and a serif theme gets the host's face with the platform's Han beneath it. */
    if (font_path && *font_path) font_add_any(f, font_path);
    font_open_sans(f, locale);
    font_close_run(f, 0, start);

    start = f->n;
    if (font_path && *font_path) font_add_any(f, font_path);
    font_open_serif(f, locale, 0);
    font_close_run(f, 1, start);

    start = f->n;
    if (font_path && *font_path) font_add_any(f, font_path);
    font_open_serif(f, locale, 1);
    font_close_run(f, 2, start);

    start = f->n;
    if (font_path && *font_path) font_add_any(f, font_path);
    font_open_mono(f, locale, 0);
    font_close_run(f, 3, start);

    start = f->n;
    if (font_path && *font_path) font_add_any(f, font_path);
    font_open_mono(f, locale, 1);
    font_close_run(f, 4, start);
}

velum_font_t *velum_font_create(const char *locale, const char *font_path) {
    velum_font_t *f = (velum_font_t *)calloc(1, sizeof *f);
    if (!f) return NULL;
    if (FT_Init_FreeType(&f->lib) != 0) { free(f); return NULL; }

    font_open_chain(f, locale, font_path);
    if (f->n == 0) {
        FT_Done_FreeType(f->lib);
        free(f);
        return NULL;
    }
    return f;
}

void velum_font_destroy(velum_font_t *f) {
    if (!f) return;
    for (int32_t i = 0; i < f->n; ++i) FT_Done_Face(f->faces[i]);
    FT_Done_FreeType(f->lib);
    free(f);
}

int velum_font_available(void) { return 1; }

int velum_font_rasterize(velum_font_t *f, uint32_t cp, float size_px, int32_t style_key,
                            velum_glyph_bmp_t *out) {
    if (!f || !out) return 0;
    memset(out, 0, sizeof *out);
    if (size_px < 1.0f) size_px = 1.0f;

    /* Try the run the theme asked for, then walk down to the sans run: a serif or mono chain is
     * a narrower set of faces, and text must not lose a glyph just because the face this platform
     * shipped happens to be missing it. */
    if (style_key < 0 || style_key > 4) style_key = 0;
    int32_t tries[5];
    int32_t ntries = 0;
    tries[ntries++] = style_key;
    if (style_key == 2) tries[ntries++] = 1;   /* bold serif -> regular serif -> sans */
    if (style_key == 4) tries[ntries++] = 3;   /* bold mono  -> regular mono  -> sans */
    if (style_key != 0) tries[ntries++] = 0;

    for (int32_t t = 0; t < ntries; ++t) {
        int32_t run = tries[t];
        int32_t end = f->first[run] + f->count[run];
        for (int32_t i = f->first[run]; i < end && i < f->n; ++i) {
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
                /* A space, or a codepoint with no ink at this size: a valid result with a
                 * width. */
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
                        /* A colour glyph: its coverage is the alpha channel. Colour emoji would
                         * need an RGBA atlas, which this backend does not have. */
                        for (uint32_t x = 0; x < bmp->width; ++x) dst[x] = src[x * 4u + 3u];
                        break;
                    default:
                        break;
                }
            }

            out->pixels = px;
            out->w = pw;
            out->h = ph;
            /* FreeType: bitmap_left is the ink's left edge from the pen; bitmap_top is the ink's
             * top edge above the baseline. The one-pixel border shifts both out by one, and `oy`
             * is the quad's bottom edge measured upward, which is the convention
             * velum_metal.m uses. */
            out->ox = (float)slot->bitmap_left - 1.0f;
            out->oy = (float)(slot->bitmap_top - (int32_t)bmp->rows) - 1.0f;
            return 1;
        }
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

struct velum_font_t {
    char locale[16];             /* BCP 47 hint handed to CTFontCreateUIFontForLanguage */
    CTFontDescriptorRef custom;  /* NULL = platform faces only */
};

velum_font_t *velum_font_create(const char *locale, const char *font_path) {
    velum_font_t *f = (velum_font_t *)calloc(1, sizeof *f);
    if (!f) return NULL;
    if (locale) {
        size_t n = strlen(locale);
        if (n >= sizeof f->locale) n = sizeof f->locale - 1u;
        memcpy(f->locale, locale, n);
        f->locale[n] = 0;
    }
    if (font_path && *font_path) {
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(
            NULL, (const UInt8 *)font_path, (CFIndex)strlen(font_path), false);
        if (url) {
            CFArrayRef descs = CTFontManagerCreateFontDescriptorsFromURL(url);
            if (descs) {
                if (CFArrayGetCount(descs) > 0)
                    f->custom = (CTFontDescriptorRef)CFRetain(CFArrayGetValueAtIndex(descs, 0));
                CFRelease(descs);
            }
            CFRelease(url);
        }
        /* A path that does not open is not fatal: the platform chain is still there. */
    }
    return f;
}

void velum_font_destroy(velum_font_t *f) {
    if (!f) return;
    if (f->custom) CFRelease(f->custom);
    free(f);
}

int velum_font_available(void) { return 1; }

/* The platform fixed-pitch face. CoreText's own cascade covers Han and the controller glyphs
 * from the system fallback, which is exactly what a mono theme wants underneath: proportional
 * Han rather than a box, because no platform ships a fixed-pitch Han face. */
static CTFontRef ct_face_mono(velum_font_t *f, int32_t bold, float size) {
    CFStringRef lang = NULL;
    if (f && f->locale[0])
        lang = CFStringCreateWithCString(NULL, f->locale, kCFStringEncodingUTF8);
    CTFontRef out = CTFontCreateUIFontForLanguage(kCTFontUIFontUserFixedPitch, size, lang);
    if (lang) CFRelease(lang);
    if (out && bold) {
        CTFontRef b = CTFontCreateCopyWithSymbolicTraits(out, 0, NULL,
                                                         kCTFontTraitBold, kCTFontTraitBold);
        if (b) { CFRelease(out); out = b; }
    }
    return out;
}

/* The face for one (style, size). Style 0 with no host face is the platform UI sans, created
 * exactly as it always was. Styles 1/2 are the platform serif at regular and bold weight, and
 * styles 3/4 the platform fixed-pitch face; both non-sans families name an explicit cascade,
 * because a Latin family has no CJK of its own and CoreText only falls back past the list it is
 * given. */
static CTFontRef ct_face(velum_font_t *f, int32_t style, float size) {
    int32_t mono = (style >= 3);
    int32_t bold = (style == 2 || style == 4);
    int32_t hant = 0, ja = 0;
    if (f) {
        hant = f->locale[0] && (strstr(f->locale, "zh-Hant") || strstr(f->locale, "zh-TW") ||
                                strstr(f->locale, "zh-HK"));
        ja = f->locale[0] && strstr(f->locale, "ja");
    }

    if (style == 0 && (!f || !f->custom)) {
        CFStringRef lang = NULL;
        if (f && f->locale[0])
            lang = CFStringCreateWithCString(NULL, f->locale, kCFStringEncodingUTF8);
        CTFontRef out = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size, lang);
        if (lang) CFRelease(lang);
        return out;
    }
    if (mono && (!f || !f->custom)) return ct_face_mono(f, bold, size);

    const char *latin = mono ? (bold ? "Menlo-Bold" : "Menlo-Regular")
                             : (bold ? "Palatino-Bold" : "Palatino-Roman");
    const char *cjk = mono ? (hant ? "PingFang TC" : ja ? "Hiragino Sans" : "PingFang SC")
                    : hant ? (bold ? "STSongti-TC-Bold" : "STSongti-TC-Regular")
                    : ja   ? (bold ? "HiraMinProN-W6" : "HiraMinProN-W3")
                           : (bold ? "STSongti-SC-Bold" : "STSongti-SC-Regular");
    const char *second = mono ? "Hiragino Sans GB"
                              : (bold ? "HiraMinProN-W6" : "HiraMinProN-W3");
    const char *third = mono ? "Apple Symbols" : NULL;

    CFMutableArrayRef cascade = CFArrayCreateMutable(NULL, 3, &kCFTypeArrayCallBacks);
    if (cascade) {
        const char *names[3] = { cjk, second, third };
        for (int32_t i = 0; i < 3; ++i) {
            if (!names[i]) continue;
            CFStringRef s = CFStringCreateWithCString(NULL, names[i], kCFStringEncodingUTF8);
            if (!s) continue;
            CTFontDescriptorRef d = CTFontDescriptorCreateWithNameAndSize(s, size);
            if (d) { CFArrayAppendValue(cascade, d); CFRelease(d); }
            CFRelease(s);
        }
    }

    CTFontRef out = NULL;
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (attrs) {
        if (f && f->custom) {
            /* The host's face is the primary; the cascade (and the bold trait) rides along, so
             * a face that only covers Latin never turns Han or a controller glyph into a box. */
            CTFontDescriptorRef desc = NULL;
            if (cascade) CFDictionarySetValue(attrs, kCTFontCascadeListAttribute, cascade);
            desc = CTFontDescriptorCreateCopyWithAttributes(f->custom, attrs);
            if (desc && bold) {
                CTFontDescriptorRef b = CTFontDescriptorCreateCopyWithSymbolicTraits(
                    desc, kCTFontTraitBold, kCTFontTraitBold);
                if (b) { CFRelease(desc); desc = b; }
            }
            if (desc) { out = CTFontCreateWithFontDescriptor(desc, size, NULL); CFRelease(desc); }
        } else {
            CFStringRef latin_s = CFStringCreateWithCString(NULL, latin, kCFStringEncodingUTF8);
            if (latin_s) {
                CFDictionarySetValue(attrs, kCTFontNameAttribute, latin_s);
                CFRelease(latin_s);
            }
            if (cascade) CFDictionarySetValue(attrs, kCTFontCascadeListAttribute, cascade);
            CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes(attrs);
            if (desc) { out = CTFontCreateWithFontDescriptor(desc, size, NULL); CFRelease(desc); }
        }
        CFRelease(attrs);
    }
    if (cascade) CFRelease(cascade);
    return out;
}

int velum_font_rasterize(velum_font_t *f, uint32_t cp, float size_px, int32_t style_key,
                            velum_glyph_bmp_t *out) {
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

    CTFontRef base = ct_face(f, style_key, size_px);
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

struct velum_font_t { int unused; };

velum_font_t *velum_font_create(const char *locale, const char *font_path) {
    (void)locale; (void)font_path;
    return NULL;
}
void             velum_font_destroy(velum_font_t *f) { (void)f; }
int              velum_font_available(void) { return 0; }

int velum_font_rasterize(velum_font_t *f, uint32_t cp, float size_px, int32_t style_key,
                            velum_glyph_bmp_t *out) {
    (void)f; (void)cp; (void)size_px; (void)style_key;
    if (out) memset(out, 0, sizeof *out);
    return 0;
}

#endif