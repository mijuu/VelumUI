/* macOS previewer.
 *
 * Two modes:
 *   ./build/velum_preview                       interactive window (keyboard/mouse)
 *   ./build/velum_preview --headless --out x.png [options]
 *
 * The backdrop is a procedurally generated game frame (a painted dusk over a still lake:
 * clouds, sun, mountains and water detail), deliberately 16:9 inside a wider target so the
 * aspect-cover ambient fill and the safe-area layout are both exercised. No image file is
 * involved. */

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <GameController/GameController.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdatomic.h>
#include <stddef.h>
#include <mach/mach_time.h>

#include "velum.h"
#include "scenarios.h"
#include "vk_host.h"
#include "frame.h"

/* The preview scene is selected by --scene; preview/frame.c owns the pixels. */
static velum_preview_scene_t g_scene = VELUM_PREVIEW_SCENE_DEFAULT;


/* -1 = the procedural frame, 0..255 = a flat grey. Renderer state, not scenario data. */
static int g_flat_background = -1;

/* ---------------------------------------------------------------------------------------------
 * Rendering a frame
 * ------------------------------------------------------------------------------------------- */

typedef struct {
    id<MTLDevice> dev;
    id<MTLTexture> backdrop;
    int gw, gh;
} scene_t;

/* The game frame bytes, RGBA8 and top-down. Shared by the Metal texture upload and by the Vulkan
 * host, so both backends sample identical input and the snapshot diff only measures the menu. */
static uint8_t *make_game_pixels(int w, int h) {
    uint8_t *px = (uint8_t *)malloc((size_t)w * h * 4);
    if (!px) return NULL;
    velum_preview_frame(px, w, h, g_scene);
    /* A flat backdrop isolates the composited contrast from the frame's own gradients. */
    if (g_flat_background >= 0) {
        uint8_t v = (uint8_t)g_flat_background;
        for (size_t i = 0; i < (size_t)w * h; ++i) {
            px[i * 4 + 0] = v; px[i * 4 + 1] = v;
            px[i * 4 + 2] = v; px[i * 4 + 3] = 255;
        }
    }
    return px;
}

static id<MTLTexture> make_game_texture(id<MTLDevice> dev, int w, int h) {
    MTLTextureDescriptor *d = [[MTLTextureDescriptor alloc] init];
    d.pixelFormat = MTLPixelFormatRGBA8Unorm_sRGB;
    d.width = (NSUInteger)w; d.height = (NSUInteger)h;
    d.usage = MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    [d release];
    if (!t) return nil;

    uint8_t *px = make_game_pixels(w, h);
    if (!px) return t;
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0
           withBytes:px bytesPerRow:(NSUInteger)w * 4];
    free(px);
    return t;
}

static void write_png_bgra(const uint8_t *px, size_t w, size_t h, const char *path) {
    size_t row = w * 4;
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate((void *)px, w, h, 8, row, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    if (!ctx) return;
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!img) return;

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path,
                                                           (CFIndex)strlen(path), false);
    CGImageDestinationRef dst = url ? CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL) : NULL;
    if (dst) {
        CGImageDestinationAddImage(dst, img, NULL);
        CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    if (url) CFRelease(url);
    CGImageRelease(img);
}

static void write_png(id<MTLTexture> tex, const char *path) {
    NSUInteger w = tex.width, h = tex.height;
    NSUInteger row = w * 4;
    uint8_t *px = (uint8_t *)malloc(row * h);
    if (!px) return;
    [tex getBytes:px bytesPerRow:row fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    write_png_bgra(px, w, h, path);
    free(px);
}

/* ---------------------------------------------------------------------------------------------
 * Headless snapshots
 * ------------------------------------------------------------------------------------------- */

/* The six built-in presets, in Tab order. One table so the headless flag, the interactive
 * start-up and the runtime cycle cannot drift apart. */
static const char *const k_theme_names[] = {
    "obsidian", "slate", "parchment", "blackout", "gunmetal", "phosphor"
};
static const velum_theme_preset_t k_presets[6] = {
    VELUM_THEME_CONSOLE_OBSIDIAN, VELUM_THEME_HORIZON_SLATE, VELUM_THEME_PARCHMENT,
    VELUM_THEME_BLACKOUT, VELUM_THEME_GUNMETAL, VELUM_THEME_PHOSPHOR
};
enum { PREVIEW_THEME_COUNT = (int)(sizeof k_theme_names / sizeof k_theme_names[0]) };

static int theme_idx_from_name(const char *s) {
    if (s)
        for (int i = 0; i < PREVIEW_THEME_COUNT; ++i)
            if (!strcmp(s, k_theme_names[i])) return i;
    return 0;
}

/* The preset filler is part of the API table, so the previewer needs no internal header. */
static void preview_theme_fill(int idx, velum_theme_t *t) {
    if (idx < 0 || idx >= PREVIEW_THEME_COUNT) idx = 0;
    const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
    api->theme_preset(t, k_presets[idx]);
}

typedef struct {
    const char *out;
    const char *preset;
    const char *theme;
    const char *scene;       /* castle | desert | volcano | orbit */
    const char *font_path;   /* optional primary face file; NULL = platform chain */
    int zh;
    int srgb;
    int modal;
    int dropdown;
    int paged;
    int changed;
    int stepper;
    int stepper_last;
    int long_segmented;
    int edge;
    int rail_action;        /* set a quit rail action (exit icon at the rail's foot) */
    const char *case_name;
    const char *state_name;   /* the --state name, for the panel */
    int toast;
    int long_labels;
    const char *pad_type;   /* auto | generic | xbox | playstation | switch: labels only */
    int pad_debug;
    int pad_test;           /* open the controller test surface */
    int pad_test_hold;      /* ... with the hold-to-exit progress part-way through */
    int cheats_empty;       /* page 3 in its "no file yet" state */
    int cheats_loaded;      /* page 3 with a file imported */
    int cheats_detail;      /* loaded, focused on a row with a detail text, info modal open */
    int cheats_jump;        /* loaded, then one R2 section jump */
    int toast_stack;        /* four staggered notices covering all four tones */
    int toast_combat;       /* two notices over a closed menu: the combat case */
    const char *toast_anchor;   /* top-center (default) | top-left | top-right | bottom-* */
    int w, h;
    const char *backend;    /* "metal" (default) or "vulkan": which renderer writes the PNG */
    int vk_dynamic;         /* 1 = ask for VK_KHR_dynamic_rendering, 0 = use a render pass */
    const char *locale;     /* BCP 47 tag handed to the library; NULL derives it from `zh` */
    velum_display_class_t display_class;  /* shot: which screen class the layout assumes */
    float dpi;              /* shot: logical density handed to the library; 0 = 320 */
    int overscan;           /* shot: simulate a TV's 5% overscan on all four sides */
} opts_t;

/* Named preview states. A state owns the menu content: which overlay, page, toast or edge case
 * is on screen. Presentation (scene, theme, layout, language, pad family, anchor) stays
 * orthogonal and is set separately by the flags or the interactive panel. */
typedef struct {
    const char *name;
    int modal, dropdown, paged, changed, stepper, stepper_last;
    const char *case_name;
    int cheats_empty, cheats_loaded, cheats_detail, cheats_jump;
    int toast, toast_stack, toast_combat;
    int pad_test, pad_test_hold;
    int edge;
    int long_labels, long_segmented;
} state_def_t;

static const state_def_t k_states[] = {
    { .name = "default" },
    { "modal", .modal = 1 },
    { "dropdown", .dropdown = 1 },
    { "paged", .paged = 1 },
    { "changed", .changed = 1 },
    { "stepper", .stepper = 1 },
    { "stepper-last", .stepper_last = 1 },
    { "long", .long_labels = 1 },
    { "long-segmented", .long_segmented = 1 },
    { "toast", .toast = 1 },
    { "toast-stack", .toast_stack = 1 },
    { "toast-combat", .toast_combat = 1 },
    { "cheats-empty", .cheats_empty = 1 },
    { "cheats-loaded", .cheats_loaded = 1 },
    { "cheats-detail", .cheats_detail = 1 },
    { "cheats-jump", .cheats_jump = 1 },
    { "pad-test", .pad_test = 1 },
    { "pad-test-hold", .pad_test = 1, .pad_test_hold = 1 },
    { "edge", .edge = 1 },
    { "paged-mid", .case_name = "paged-mid" },
    { "paged-last", .case_name = "paged-last" },
    { "autopage-first", .case_name = "autopage-first" },
    { "autopage-last", .case_name = "autopage-last" },
    { "long-value", .case_name = "long-value" },
    { "long-overlay", .case_name = "long-overlay" },
    { "long-ticker", .case_name = "long-ticker" },
    { "long-value-ticker", .case_name = "long-value-ticker" },
    { "long-seg", .case_name = "long-seg" },
    { "single", .case_name = "single" },
    { "disabled", .case_name = "disabled" },
    { "long-label", .case_name = "long-label" },
    { "long-confirm", .case_name = "long-confirm" },
    { "picker", .case_name = "picker" },
    { "picker-list", .case_name = "picker-list" },
    { "picker-confirm", .case_name = "picker-confirm" },
    { "rail-focus", .case_name = "rail-focus" },
    { "stick-nav", .case_name = "stick-nav" },
    { "touch-tap", .case_name = "touch-tap" },
};

static const size_t k_state_count = sizeof k_states / sizeof k_states[0];

static const state_def_t *state_find(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < k_state_count; ++i)
        if (strcmp(k_states[i].name, name) == 0) return &k_states[i];
    return NULL;
}

static void state_apply(opts_t *o, const state_def_t *d) {
    o->modal = d->modal;
    o->dropdown = d->dropdown;
    o->paged = d->paged;
    o->changed = d->changed;
    o->stepper = d->stepper;
    o->stepper_last = d->stepper_last;
    o->case_name = d->case_name;
    o->cheats_empty = d->cheats_empty;
    o->cheats_loaded = d->cheats_loaded;
    o->cheats_detail = d->cheats_detail;
    o->cheats_jump = d->cheats_jump;
    o->toast = d->toast;
    o->toast_stack = d->toast_stack;
    o->toast_combat = d->toast_combat;
    o->pad_test = d->pad_test;
    o->pad_test_hold = d->pad_test_hold;
    o->edge = d->edge || d->case_name != NULL;
    o->long_labels = d->long_labels;
    o->long_segmented = d->long_segmented;
}

static void print_states(FILE *out) {
    for (size_t i = 0; i < k_state_count; ++i)
        fprintf(out, "%s%s", i ? " " : "", k_states[i].name);
    fprintf(out, "\n");
}

/* ---------------------------------------------------------------------------------------------
 * Controller family and chrome labels
 * ------------------------------------------------------------------------------------------- */

typedef enum pad_family_t {
    PAD_FAMILY_NONE = 0,
    PAD_FAMILY_GENERIC,
    PAD_FAMILY_XBOX,
    PAD_FAMILY_PLAYSTATION,
    PAD_FAMILY_SWITCH
} pad_family_t;

static const char *pad_family_name(pad_family_t f) {
    switch (f) {
        case PAD_FAMILY_XBOX:        return "xbox";
        case PAD_FAMILY_PLAYSTATION: return "playstation";
        case PAD_FAMILY_SWITCH:      return "switch";
        case PAD_FAMILY_GENERIC:     return "generic";
        default:                     return "none";
    }
}

static const char *label_type_name(velum_gamepad_type_t t) {
    switch (t) {
        case VELUM_GAMEPAD_XBOX:        return "xbox";
        case VELUM_GAMEPAD_PLAYSTATION: return "playstation";
        case VELUM_GAMEPAD_SWITCH:      return "switch";
        default:                        return "generic";
    }
}

static velum_gamepad_type_t label_type_for_family(pad_family_t f) {
    switch (f) {
        case PAD_FAMILY_XBOX:        return VELUM_GAMEPAD_XBOX;
        case PAD_FAMILY_PLAYSTATION: return VELUM_GAMEPAD_PLAYSTATION;
        case PAD_FAMILY_SWITCH:      return VELUM_GAMEPAD_SWITCH;
        default:                     return VELUM_GAMEPAD_GENERIC;
    }
}

/* Position semantics: the bottom face button is confirm, the right one back, the left one
 * reset. The printed glyph follows the physical label on that spot. */
static const char *const k_hints_zh[4][4] = {
    { "A  选择", "B  返回", "X  重置", "L1 / R1  分类" },   /* GENERIC */
    { "A  选择", "B  返回", "X  重置", "LB / RB  分类" },   /* XBOX */
    { "✕  选择", "○  返回", "□  重置", "L1 / R1  分类" },   /* PLAYSTATION */
    { "B  选择", "A  返回", "Y  重置", "L / R  分类" }      /* SWITCH */
};

static const char *const k_hints_de[4][4] = {
    { "A  Auswählen", "B  Zurück", "X  Zurücksetzen", "L1 / R1  Kategorie" },
    { "A  Auswählen", "B  Zurück", "X  Zurücksetzen", "LB / RB  Kategorie" },
    { "✕  Auswählen", "○  Zurück", "□  Zurücksetzen", "L1 / R1  Kategorie" },
    { "B  Auswählen", "A  Zurück", "Y  Zurücksetzen", "L / R  Kategorie" }
};

/* Build the whole localized chrome for one language and family. English is never built here:
 * leaving the hint fields NULL lets the library supply the family default itself. */
static void compose_strings(int zh, int de, velum_gamepad_type_t type, velum_strings_t *s) {
    VELUM_INIT_STRUCT(s);
    int idx = ((int)type >= 0 && (int)type <= 3) ? (int)type : 0;
    if (zh) {
        s->hint_select = k_hints_zh[idx][0];
        s->hint_back = k_hints_zh[idx][1];
        s->hint_reset = k_hints_zh[idx][2];
        s->hint_category = k_hints_zh[idx][3];
        s->cancel = "取消";
        s->confirm = "确认";
        s->restart_badge = "需重启";
        s->settings_title = "设置";
        s->confirm_title = "确认";
        s->reset_to_default = "已重置为默认值";
        s->hint_page = "← / →  翻页";
        s->padtest_title = "手柄测试";
        s->padtest_close = "关闭";
        s->padtest_hint = "按任意键或推动摇杆";
        s->padtest_hold_exit = idx == 2 ? "按住 ○ 退出"
                             : idx == 3 ? "按住 A 退出" : "按住 B 退出";
        s->hint_detail = idx == 2 ? "△  说明" : idx == 3 ? "X  说明" : "Y  说明";
        s->hint_section = idx == 3 ? "ZL / ZR  跳转"
                        : idx == 1 ? "LT / RT  跳转" : "L2 / R2  跳转";
        s->info_close = "关闭";
        s->info_scroll_hint = "↑ / ↓  滚动";
    } else if (de) {
        s->hint_select = k_hints_de[idx][0];
        s->hint_back = k_hints_de[idx][1];
        s->hint_reset = k_hints_de[idx][2];
        s->hint_category = k_hints_de[idx][3];
        s->cancel = "Abbrechen";
        s->confirm = "Bestätigen";
        s->restart_badge = "NEUSTART";
        s->settings_title = "Einstellungen";
        s->reset_to_default = "Auf Standard zurückgesetzt";
        s->hint_page = "← / →  Seite";
        s->padtest_title = "Controller-Test";
        s->padtest_close = "Schließen";
        s->padtest_hint = "Taste drücken oder Stick bewegen";
        s->padtest_hold_exit = idx == 2 ? "○  halten zum Verlassen"
                             : idx == 3 ? "A  halten zum Verlassen"
                                        : "B  halten zum Verlassen";
        s->hint_detail = idx == 2 ? "△  Details" : idx == 3 ? "X  Details" : "Y  Details";
        s->hint_section = idx == 3 ? "ZL / ZR  Springen"
                        : idx == 1 ? "LT / RT  Springen" : "L2 / R2  Springen";
        s->info_close = "Schließen";
        s->info_scroll_hint = "↑ / ↓  Scrollen";
    }
}

/* Push the family labels and locale strings into an open context. The two setters are
 * idempotent and each asks for at most one extra frame. */
static void apply_chrome(const velum_api_t *api, velum_context_t *ui, int zh, int de,
                         velum_gamepad_type_t type) {
    if (!api || !ui) return;
    if (zh || de) {
        velum_strings_t s;
        compose_strings(zh, de, type, &s);
        api->set_strings(ui, &s);
    } else {
        api->set_strings(ui, NULL);
    }
    api->set_gamepad_type(ui, type);
}

/* 1 = explicit, 0 = auto, -1 = unknown. */
static int parse_label_type(const char *name, velum_gamepad_type_t *out) {
    if (!name || !*name || !strcmp(name, "auto")) return 0;
    if (!strcmp(name, "generic"))     { *out = VELUM_GAMEPAD_GENERIC; return 1; }
    if (!strcmp(name, "xbox"))        { *out = VELUM_GAMEPAD_XBOX; return 1; }
    if (!strcmp(name, "playstation")) { *out = VELUM_GAMEPAD_PLAYSTATION; return 1; }
    if (!strcmp(name, "ps"))          { *out = VELUM_GAMEPAD_PLAYSTATION; return 1; }
    if (!strcmp(name, "switch"))      { *out = VELUM_GAMEPAD_SWITCH; return 1; }
    return -1;
}

/* Split a manifest/CLI language token into the two things it actually decides.
 *
 * `locale` is the BCP 47 tag handed to the library, which selects a built-in *chrome* preset
 * (SPEC §3c). `content_zh` picks the scenario's own strings, and those only exist in English and
 * Simplified Chinese — the scenario is demo content, not part of the library. Keeping the two
 * apart is what lets a `ja` snapshot prove the thing worth proving: the chrome is Japanese while
 * the host contributes no translated string at all, so the words can only have come from the
 * preset. A Traditional Chinese tag therefore leaves the content English on purpose: pairing it
 * with Simplified content would look like a translation bug rather than the preset working. */
static void lang_split(const char *tag, int *content_zh, const char **locale) {
    *content_zh = 0;
    *locale = (tag && *tag) ? tag : "en";
    if (!strcmp(*locale, "zh") || !strcmp(*locale, "zh-Hans")) {
        *content_zh = 1;
        *locale = "zh-Hans";
    } else if (!strcmp(*locale, "zh-Hant") || !strcmp(*locale, "zh-TW") ||
               !strcmp(*locale, "zh-HK") || !strcmp(*locale, "zh-MO")) {
        *locale = "zh-Hant";
    }
    /* en, ja and anything else: chrome from the tag, content English. */
}

/* -1 = unknown, so an interactive typo fails loudly instead of silently using the default. */
static int parse_toast_anchor(const char *name, velum_toast_anchor_t *out) {
    if (!name || !*name) return 0;
    if (!strcmp(name, "top-center"))    { *out = VELUM_TOAST_ANCHOR_TOP_CENTER; return 1; }
    if (!strcmp(name, "top-left"))      { *out = VELUM_TOAST_ANCHOR_TOP_LEFT; return 1; }
    if (!strcmp(name, "top-right"))     { *out = VELUM_TOAST_ANCHOR_TOP_RIGHT; return 1; }
    if (!strcmp(name, "bottom-center")) { *out = VELUM_TOAST_ANCHOR_BOTTOM_CENTER; return 1; }
    if (!strcmp(name, "bottom-left"))   { *out = VELUM_TOAST_ANCHOR_BOTTOM_LEFT; return 1; }
    if (!strcmp(name, "bottom-right"))  { *out = VELUM_TOAST_ANCHOR_BOTTOM_RIGHT; return 1; }
    return -1;
}

static const char *toast_anchor_name(velum_toast_anchor_t anchor) {
    switch (anchor) {
        case VELUM_TOAST_ANCHOR_TOP_LEFT:      return "top-left";
        case VELUM_TOAST_ANCHOR_TOP_RIGHT:     return "top-right";
        case VELUM_TOAST_ANCHOR_BOTTOM_CENTER: return "bottom-center";
        case VELUM_TOAST_ANCHOR_BOTTOM_LEFT:   return "bottom-left";
        case VELUM_TOAST_ANCHOR_BOTTOM_RIGHT:  return "bottom-right";
        case VELUM_TOAST_ANCHOR_TOP_CENTER:
        default:                               return "top-center";
    }
}

/* One stick nudge: the axis is held for a frame and released on the next, so the fold sees an
 * enter and a release exactly like a tap of the matching D-pad bit. No button bit is ever set. */
static void stick_tap(const velum_api_t *api, velum_context_t *ui, int64_t *now,
                      float lx, float ly) {
    for (int phase = 0; phase < 2; ++phase) {
        velum_gamepad_t pad;
        VELUM_INIT_STRUCT(&pad);
        pad.lx = phase == 0 ? lx : 0.0f;
        pad.ly = phase == 0 ? ly : 0.0f;
        api->submit_gamepad(ui, &pad, *now);
        *now += 16000000ll;
        (void)api->want_frame(ui, *now);
    }
}

/* One press + release, each with its own frame, so the core drains both transitions. */
static void press_btn(const velum_api_t *api, velum_context_t *ui, int64_t *now, uint32_t btn) {
    velum_gamepad_t pad;
    for (int phase = 0; phase < 2; ++phase) {
        VELUM_INIT_STRUCT(&pad);
        pad.buttons = phase == 0 ? btn : 0;
        api->submit_gamepad(ui, &pad, *now);
        *now += 16000000ll;
        (void)api->want_frame(ui, *now);
    }
}

static void press_n(const velum_api_t *api, velum_context_t *ui, int64_t *now, uint32_t btn,
                    int n) {
    for (int i = 0; i < n; ++i) press_btn(api, ui, now, btn);
}

static void settle_frames(const velum_api_t *api, velum_context_t *ui, int64_t *now, int n) {
    for (int i = 0; i < n; ++i) {
        *now += 8000000ll;
        (void)api->want_frame(ui, *now);
    }
}

static void set_value_i(const velum_api_t *api, velum_context_t *ui, const char *id, int32_t v) {
    velum_value_t val;
    memset(&val, 0, sizeof val);
    val.i = v;
    api->set_value(ui, id, &val);
}

/* ---------------------------------------------------------------------------------------------
 * The cheat file, as the host models it
 *
 * This is the split the whole design rests on: the host parses the file, knows which codes exist
 * and what they do, and decides what a change means. The library is told the shape and the
 * counts; it never parses anything and never reads a value to build its own chrome.
 * ------------------------------------------------------------------------------------------- */

static char g_cheat_badge[32];      /* the live "已启用 N / 6" badge, rebuilt on every change */
static int g_cheat_active_n = 0;

/* The one context and api table the host holds. Declared here because the host-side change
 * handler and the cheat actions both need them; the interactive section below owns the rest. */
static velum_context_t *g_ui;
static const velum_api_t *g_api;

/* Refresh the two pieces of chrome that depend on how many codes are on. Both are cheap,
 * id-less writes: an existing row changes its badge and its disabled flag, nothing else moves. */
static void cheats_refresh(const velum_api_t *api, velum_context_t *ui) {
    if (!api || !ui) return;
    g_cheat_active_n = velum_scenario_cheats_active();
    snprintf(g_cheat_badge, sizeof g_cheat_badge,
             velum_scenario_zh ? "已启用 %d / %d" : "%d / %d active", g_cheat_active_n, VELUM_SCENARIO_CHEAT_TOTAL);
    /* The count belongs to the file, so it lives on the file's own line. */
    api->set_item_state(ui, "c_file", -1, g_cheat_badge);
    /* Nothing to disable once every code is already off. */
    api->set_item_state(ui, "c_disable_all", g_cheat_active_n == 0 ? 1 : 0, NULL);
}

/* A value the user changed in the library. The host owns what happens next: here it only keeps
 * the counts honest. A real host would write the flag into the game's memory. */
static void preview_on_change(void *user, const char *item_id, velum_value_t value) {
    if (!user) return;
    velum_context_t *ctx = *(velum_context_t **)user;
    if (!ctx) return;
    /* The library reports; the host decides. Mirroring the value into the host's own model is
     * what a real host would do before writing it into the game. */
    if (item_id) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->id && !strcmp(it->id, item_id)) { it->value = value; break; }
        }
    }
    cheats_refresh(g_api, ctx);
}

/* Page-level actions. Each one is a `set_page`, so the other pages, their edited values and the
 * focus row all survive: importing a file is not a reason to throw the menu away. */
static void cheats_action(const velum_api_t *api, velum_context_t *ui, int64_t *now,
                          const char *id) {
    if (!api || !ui || !id) return;
    if (!strcmp(id, "c_import") || !strcmp(id, "c_reimport")) {
        api->set_page(ui, "cheats", &velum_scenario_page_cheats_loaded);
        cheats_refresh(api, ui);
        api->post_toast_ex(ui, velum_scenario_zh ? "已导入金手指文件：6 条" : "Cheat file imported: 6 codes",
                           VELUM_TOAST_ICON_SUCCESS, 3000);
    } else if (!strcmp(id, "c_disable_all")) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->is_static || it->kind != VELUM_ITEM_SWITCH) continue;
            it->value.i = 0;
            set_value_i(api, ui, it->id, 0);
        }
        cheats_refresh(api, ui);
        api->post_toast_ex(ui, velum_scenario_zh ? "已禁用全部金手指" : "All cheats disabled",
                           VELUM_TOAST_ICON_INFO, 2200);
    } else if (!strcmp(id, "c_clear")) {
        for (int i = 0; i < velum_scenario_cheat_count; ++i) {
            velum_item_t *it = &velum_scenario_cheat_items[i];
            if (it->is_static == 0 && it->kind == VELUM_ITEM_SWITCH) { it->value.i = 0; it->default_value.i = 0; }
        }
        api->set_page(ui, "cheats", &velum_scenario_page_cheats_empty);
        api->post_toast_ex(ui, velum_scenario_zh ? "已清除所有金手指" : "All cheats cleared",
                           VELUM_TOAST_ICON_WARN, 2600);
    } else if (!strcmp(id, "c_arrows")) {
        /* A one-shot code: it fires and switches itself back off. */
        set_value_i(api, ui, "c_arrows", 0);
        api->post_toast_ex(ui, velum_scenario_zh ? "补满箭矢：已生效" : "Refill Arrows applied",
                           VELUM_TOAST_ICON_SUCCESS, 2200);
    }
    (void)now;
}

/* Puts an open context on page 3 in one of the cheat states. Shared by the headless
 * snapshotter and the interactive window. */
static void run_cheats_scene(const velum_api_t *api, velum_context_t *ui, int64_t *now,
                             int loaded, int focus_row, int open_detail, int jump) {
    press_n(api, ui, now, VELUM_BTN_R1, 3);    /* page index 3: Cheats */
    settle_frames(api, ui, now, 20);
    if (loaded) {
        api->set_page(ui, "cheats", &velum_scenario_page_cheats_loaded);
        cheats_refresh(api, ui);
        settle_frames(api, ui, now, 20);
    }
    if (jump) {
        /* Two jumps: past the first section, so the snapshot shows the second one. */
        press_n(api, ui, now, VELUM_BTN_R2, 2);
        settle_frames(api, ui, now, 60);
    }
    if (focus_row > 0) {
        press_n(api, ui, now, VELUM_BTN_DOWN, focus_row);
        settle_frames(api, ui, now, 30);
    }
    if (open_detail) {
        press_btn(api, ui, now, VELUM_BTN_Y);
        settle_frames(api, ui, now, 75);
    }
}

/* Headless edge cases. Each navigates to the Edge page (index 5), focuses a row, optionally
 * changes a value and/or opens its overlay, then settles. */
static const char *const k_cases[] = {
    "paged-mid", "paged-last", "autopage-first", "autopage-last",
    "long-value", "long-overlay", "long-ticker", "long-value-ticker", "long-seg", "single",
    "disabled", "long-label", "long-confirm", "rail-focus", "stick-nav", "touch-tap",
    "picker", "picker-list", "picker-confirm"
};

static int case_known(const char *name) {
    if (!name) return 1;
    for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; ++i)
        if (strcmp(name, k_cases[i]) == 0) return 1;
    return 0;
}

/* The rail action the previewer offers: one quit entry, destructive, with its confirmation. */
static void apply_rail_action(const velum_api_t *api, velum_context_t *ui, int zh) {
    velum_rail_action_t ra;
    VELUM_INIT_STRUCT(&ra);
    ra.id = "quit";
    ra.label = zh ? "退出游戏" : "Quit Game";
    ra.confirm_title = zh ? "退出游戏？" : "Quit the game?";
    ra.confirm_body = zh ? "未保存的进度会丢失。" : "Unsaved progress is lost.";
    ra.destructive = 1;
    ra.icon = VELUM_RAIL_ICON_EXIT;
    api->set_rail_action(ui, &ra);
}

/* Puts an existing context into one of the named edge scenarios. Shared by the headless
 * snapshotter and the interactive window, so both show the same state. */
static void run_case(const velum_api_t *api, velum_context_t *ui, int64_t *now,
                     const char *case_name) {
    const char *cn = case_name;
    const char *id = NULL;
    int32_t val = 0;
    int row = 0;
    int open = 0;
    if (!strcmp(cn, "touch-tap")) {
        /* Keeps the default Graphics page; the snapshotter lands the finger tap after the first
         * render, when hit zones exist (a tap before any layout would be a tap outside). */
        return;
    }
    if (!strcmp(cn, "rail-focus")) {
        press_n(api, ui, now, VELUM_BTN_DOWN, 5);   /* page 0 holds five rows: the fifth Down is the rail action (the next would wrap) */
        settle_frames(api, ui, now, 75);
        return;
    }
    if (!strcmp(cn, "stick-nav")) {
        /* Page 0 (Graphics) is where the menu opens and focus starts on its first row. Two Down
         * nudges put focus on Sharpness, which only exists while Super Resolution is on; one
         * Right nudge then steps it 55 -> 60. `pad.buttons` is never set, so every pixel of focus
         * and value movement here came from `lx`/`ly` through the same fold a D-pad press uses. */
        stick_tap(api, ui, now, 0.0f, 0.90f);
        stick_tap(api, ui, now, 0.0f, 0.90f);
        stick_tap(api, ui, now, 0.90f, 0.0f);
        settle_frames(api, ui, now, 75);
        return;
    }
    if (!strcmp(cn, "paged-mid")) {
        id = "edge_paged"; val = 4; row = 0; open = 1;
    } else if (!strcmp(cn, "paged-last")) {
        id = "edge_paged"; val = 8; row = 0; open = 1;
    } else if (!strcmp(cn, "autopage-first")) {
        id = "edge_auto"; val = 0; row = 1; open = 1;
    } else if (!strcmp(cn, "autopage-last")) {
        id = "edge_auto"; val = 9; row = 1; open = 1;
    } else if (!strcmp(cn, "long-value")) {
        id = "edge_long"; val = 0; row = 2;
    } else if (!strcmp(cn, "long-overlay")) {
        id = "edge_long"; val = 0; row = 2; open = 1;
    } else if (!strcmp(cn, "long-ticker")) {
        id = "edge_long"; val = 0; row = 2; open = 1;
    } else if (!strcmp(cn, "long-value-ticker")) {
        id = "edge_long"; val = 0; row = 2;
    } else if (!strcmp(cn, "long-seg")) {
        row = 3;
    } else if (!strcmp(cn, "single")) {
        row = 4;
    } else if (!strcmp(cn, "disabled")) {
        row = 5;
    } else if (!strcmp(cn, "long-label")) {
        id = "edge_label"; val = 1; row = 6;
    } else if (!strcmp(cn, "long-confirm")) {
        row = 7; open = 1;
    } else if (!strcmp(cn, "picker") || !strcmp(cn, "picker-list") ||
               !strcmp(cn, "picker-confirm")) {
        row = 8;   /* the Edge page's last row: the import-save picker */
        open = strcmp(cn, "picker") != 0;
    }

    press_n(api, ui, now, VELUM_BTN_R1, 5);   /* page index 5: Edge cases */
    settle_frames(api, ui, now, 120);        /* the page enter spring, before the rows are walked */
    if (id) set_value_i(api, ui, id, val);
    press_n(api, ui, now, VELUM_BTN_DOWN, row);
    if (open) press_btn(api, ui, now, VELUM_BTN_A);
    if (!strcmp(cn, "picker-confirm")) {
        /* Skip the disabled second save and open the destructive one's confirmation. */
        press_n(api, ui, now, VELUM_BTN_DOWN, 2);
        press_btn(api, ui, now, VELUM_BTN_A);
    }
    /* The two ticker demos wait past the 0.7 s dwell so the scroll offset is visible. */
    /* 75 frames = 600 ms: every spring is at rest and the long-value cases are still inside the
     * 0.7 s ticker dwell, so the snapshots show the pre-scroll state. */
    settle_frames(api, ui, now, (!strcmp(cn, "long-ticker") ||
                                 !strcmp(cn, "long-value-ticker")) ? 120 : 75);
}

static void apply_state(const velum_api_t *api, velum_context_t *ui, int64_t *now_in,
                        const opts_t *o, velum_gamepad_type_t label_type) {
    int64_t now = *now_in;
        /* A closed menu is the whole point of --toast-combat: nothing opens, and the notices are
         * the only thing the library draws. */
        if (!o->toast_combat) {
            api->open(ui, now);

            /* Settle the open spring, then optionally open an overlay. */
            for (int i = 0; i < 120; ++i) {
                now += 8000000ll;
                (void)api->want_frame(ui, now);
            }
        } else {
            (void)api->want_frame(ui, now);
        }

        if (o->cheats_empty || o->cheats_loaded || o->cheats_detail || o->cheats_jump) {
            /* Row 1 is "Infinite Health", which carries the long detail text; the jump scene
             * lands on the first row of the second section ("Refill Arrows"). */
            run_cheats_scene(api, ui, &now, o->cheats_loaded || o->cheats_detail || o->cheats_jump,
                             (o->cheats_loaded || o->cheats_detail) ? 1 : 0,
                             o->cheats_detail, o->cheats_jump);
        } else if (o->modal) {
            /* Page 0 -> 4 (System), then row 0 -> 1 (Reset All Settings), then open it. */
            press_btn(api, ui, &now, VELUM_BTN_L1);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 75; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->dropdown) {
            /* sr is on, so "sharp" is visible: row 0 -> 3 is Scaling Filter. */
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 75; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->paged) {
            /* Page 0 -> 3 (Cheats); focus is row 0, the PAGED_LIST. */
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 75; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->changed) {
            /* Change the focused restart-required row so the badge has state to show. */
            press_btn(api, ui, &now, VELUM_BTN_RIGHT);
            for (int i = 0; i < 75; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->stepper || o->stepper_last) {
            /* Focus the Scaling Filter row without pressing A, so the stepper is visible. */
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            velum_value_t v;
            memset(&v, 0, sizeof v);
            v.i = o->stepper_last ? 4 : 2;
            api->set_value(ui, "filter", &v);
            for (int i = 0; i < 75; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        }

        if (o->pad_test) {
            /* The host identifies the device; the library only draws the name. */
            const char *dev = label_type == VELUM_GAMEPAD_PLAYSTATION ? "DualSense Wireless Controller"
                            : label_type == VELUM_GAMEPAD_XBOX ? "Xbox Wireless Controller"
                            : label_type == VELUM_GAMEPAD_SWITCH ? "Pro Controller" : NULL;
            api->set_gamepad_name(ui, dev);
            api->open_gamepad_test(ui, now);
            settle_frames(api, ui, &now, 75);
            /* One synthetic frame of input, so every active state is visible at once. */
            velum_gamepad_t gp; VELUM_INIT_STRUCT(&gp);
            gp.buttons = VELUM_BTN_A | VELUM_BTN_R1 | VELUM_BTN_UP | VELUM_BTN_L3;
            if (o->pad_test_hold) gp.buttons |= VELUM_BTN_B;
            gp.lx = 0.65f; gp.ly = -0.45f; gp.rx = -0.30f; gp.ry = 0.72f;
            gp.lt = 0.72f; gp.rt = 0.35f;
            api->submit_gamepad(ui, &gp, now);
            (void)api->want_frame(ui, now);
            /* 75 frames = 600 ms: 60% of the 1 s hold, so the bar shows without closing. */
            settle_frames(api, ui, &now, o->pad_test_hold ? 75 : 2);
        }

        if (o->case_name) run_case(api, ui, &now, o->case_name);

        if (o->toast) {
            api->post_toast_ex(ui, velum_scenario_zh ? "已导入金手指文件：5 项"
                                        : "Cheat file imported: 5 cheats",
                               VELUM_TOAST_ICON_SUCCESS, 4000);
            /* 60 frames = 480 ms: fully entered, far inside the 4 s dwell. */
            settle_frames(api, ui, &now, 60);
        }

        if (o->toast_stack) {
            /* Four notices, one of each tone, each given a full 8 ms frame so the stack has
             * settled: the older rows must read as a column, not as one pill on top of another. */
            static const velum_toast_icon_t tones[4] = {
                VELUM_TOAST_ICON_INFO, VELUM_TOAST_ICON_SUCCESS,
                VELUM_TOAST_ICON_WARN, VELUM_TOAST_ICON_ERROR
            };
            const char *msg[4];
            if (velum_scenario_zh) {
                msg[0] = "已应用：帧生成 2x";
                msg[1] = "着色器缓存已更新";
                msg[2] = "温度偏高，已降至 720p";
                msg[3] = "无法加载金手指文件";
            } else {
                msg[0] = "Applied: Frame Generation 2x";
                msg[1] = "Shader cache updated";
                msg[2] = "Thermal throttle: scaled to 720p";
                msg[3] = "Failed to load cheat file";
            }
            for (int k = 0; k < 4; ++k) {
                api->post_toast_ex(ui, msg[k], tones[k], 6000);
                settle_frames(api, ui, &now, 12);
            }
            /* Long enough for every push-up spring to settle, far inside the dwell. */
            settle_frames(api, ui, &now, 65);
        }

        if (o->toast_combat) {
            /* The menu is CLOSED: these two are the only commands the library emits, and the
             * backend must keep the live game frame underneath them. */
            api->post_toast_ex(ui, velum_scenario_zh ? "帧生成已设为 2x" : "Frame Generation: 2x",
                               VELUM_TOAST_ICON_SUCCESS, 6000);
            settle_frames(api, ui, &now, 12);
            api->post_toast_ex(ui, velum_scenario_zh ? "分辨率比例：85%" : "Resolution Scale: 85%",
                               VELUM_TOAST_ICON_INFO, 6000);
            settle_frames(api, ui, &now, 65);
        }

    *now_in = now;
}

static int run_headless(const opts_t *o) {
    @autoreleasepool {
        int use_vk = o->backend && strcmp(o->backend, "vulkan") == 0;
        if (o->backend && strcmp(o->backend, "metal") != 0 && !use_vk) {
            fprintf(stderr, "velum preview: unknown --backend '%s' (metal|vulkan)\n", o->backend);
            return 2;
        }

        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) { fprintf(stderr, "velum preview: no Metal device\n"); return 1; }

        velum_scenario_zh = o->zh;
        velum_scenario_long_labels = o->long_labels
            ? "Bildwiederholungsrate und vertikale Synchronisation" : NULL;
        velum_scenario_long_segmented = o->long_segmented;
        velum_scenario_edge = (o->edge || o->case_name != NULL) ? 1 : 0;
        velum_scenario_cheats_legacy = o->paged ? 1 : 0;
        velum_scenario_cheats_loaded = (o->cheats_loaded || o->cheats_detail || o->cheats_jump) ? 1 : 0;
        velum_scenario_build();

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_METAL;
        cfg.layout_preset = (o->preset && strcmp(o->preset, "card") == 0)
                                ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
        cfg.theme_preset = k_presets[theme_idx_from_name(o->theme)];
        cfg.be.mtl.device = (void *)dev;
        cfg.user_scale = 0;
        cfg.locale = o->locale ? o->locale : (o->zh ? "zh-Hans" : "en");
        cfg.font_path = o->font_path;
        cfg.display_class = o->display_class;

        int W = o->w, H = o->h;

        /* The game frame bytes are built once and handed to whichever backend renders, so the
         * two PNGs differ only where the two menu renderers differ. */
        uint8_t *game_px = make_game_pixels(1280, 720);
        if (!game_px) { fprintf(stderr, "velum preview: out of memory\n"); return 1; }

        vk_host *vk = NULL;
        if (use_vk) {
            vk = vk_host_create(W, H, o->srgb ? 1 : 0, o->vk_dynamic, game_px, 1280, 720);
            free(game_px);
            game_px = NULL;
            if (!vk) { fprintf(stderr, "velum preview: Vulkan host creation failed\n"); return 1; }
            vk_host_fill_config(vk, &cfg);
            printf("velum preview: vulkan (%s)\n",
                   vk_host_has_dynamic_rendering(vk) ? "dynamic rendering" : "render pass");
        }
        velum_gamepad_type_t label_type = VELUM_GAMEPAD_GENERIC;
        if (o->pad_type) (void)parse_label_type(o->pad_type, &label_type);

        const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
        velum_context_t *ui = api->create(&cfg);
        if (!ui) {
            fprintf(stderr, "velum preview: context creation failed\n");
            if (vk) vk_host_destroy(vk);
            return 1;
        }
        /* Chinese comes from the library's built-in zh-Hans preset, selected by cfg.locale above;
         * only the German long-label scenario still needs the host to compose its own strings. */
        apply_chrome(api, ui, 0, o->long_labels, label_type);
        api->set_schema(ui, &velum_scenario_schema);
        if (o->rail_action) apply_rail_action(api, ui, o->zh);
        /* Only touch the anchor when the command line asked for one, so the default snapshots
         * exercise the library's own TOP_CENTER default with no host intervention. */
        if (o->toast_anchor) {
            velum_toast_anchor_t anchor = VELUM_TOAST_ANCHOR_TOP_CENTER;
            (void)parse_toast_anchor(o->toast_anchor, &anchor);   /* validated in main */
            api->set_toast_anchor(ui, anchor);
        }
        /* The host answers value changes; the library only reports them. */
        api->set_on_change(ui, preview_on_change);

        MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
        td.pixelFormat = o->srgb ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
        td.width = (NSUInteger)W; td.height = (NSUInteger)H;
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> target = use_vk ? nil : [dev newTextureWithDescriptor:td];
        [td release];

        id<MTLTexture> game = use_vk ? nil : make_game_texture(dev, 1280, 720);
        id<MTLCommandQueue> q = use_vk ? nil : [dev newCommandQueue];

        int64_t now = 1000000000ll;
        apply_state(api, ui, &now, o, label_type);

        velum_frame_t f;
        VELUM_INIT_STRUCT(&f);
        f.width = (uint32_t)W;
        f.height = (uint32_t)H;
        f.dpi = o->dpi > 0.0f ? o->dpi : 320.0f;
        f.safe_insets[0] = 0.0f; f.safe_insets[1] = 0.0f;
        f.safe_insets[2] = 0.0f; f.safe_insets[3] = 0.0f;
        if (o->overscan) {
            /* A television may crop the scan-out: 5% off every edge is the conservative case, and
             * it is exactly what makes the TV class's fit cap visible in shot 57. */
            f.safe_insets[0] = (float)W * 0.05f;
            f.safe_insets[1] = (float)H * 0.05f;
            f.safe_insets[2] = (float)W * 0.05f;
            f.safe_insets[3] = (float)H * 0.05f;
        } else if (W > H * 2) {                /* a 20:9 phone: a camera cutout on the left */
            f.safe_insets[0] = 64.0f;
        } else if (H > W * 2) {                /* portrait: the same cutout on the top edge */
            f.safe_insets[1] = 64.0f;
        }
        f.target_is_srgb = o->srgb ? 1 : 0;
        f.backdrop_uv_rect[0] = 0.0f; f.backdrop_uv_rect[1] = 0.0f;
        f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
        f.backdrop_revision = 1;
        if (!use_vk) f.be.mtl.backdrop_texture = (void *)game;

        /* Two passes: the first warms the glyph atlas and blur cache, the second is the snapshot.
         * The cheat jump scene is settled again between them, so a section glide is not caught
         * mid-flight in the pass that is actually written out. */
        uint8_t *pixels = NULL;
        if (use_vk) pixels = (uint8_t *)malloc((size_t)W * (size_t)H * 4);

        for (int pass = 0; pass < 2; ++pass) {
            /* The first render lays the page out, which is when focus-follow can move the
             * scroll target; settle the springs on that target before the frame is kept. */
            if (pass == 1) settle_frames(api, ui, &now, 45);
            if (pass == 1 && o->cheats_jump) settle_frames(api, ui, &now, 90);
            if (use_vk) {
                if (!vk_host_begin_frame(vk, &f)) {
                    fprintf(stderr, "velum preview: Vulkan frame begin failed\n");
                    break;
                }
                api->render(ui, now, &f);
                if (!vk_host_end_frame(vk, pass == 1 ? pixels : NULL)) {
                    fprintf(stderr, "velum preview: Vulkan frame end failed\n");
                    break;
                }
            } else {
                id<MTLCommandBuffer> cb = [q commandBuffer];
                f.be.mtl.cmd_buffer = (void *)cb;
                f.be.mtl.target_texture = (void *)target;
                api->render(ui, now, &f);
                [cb commit];
                [cb waitUntilCompleted];
            }
            if (pass == 0 && o->case_name && !strcmp(o->case_name, "touch-tap")) {
                /* Hit zones exist now. A finger tap on the second row's label: the shared focus
                 * moves, but the pill is the pad's cursor, so this frame draws no emphasis. */
                velum_pointer_t p;
                VELUM_INIT_STRUCT(&p);
                p.kind = VELUM_POINTER_DOWN;
                p.x = 400.0f;
                p.y = 360.0f;
                api->submit_pointer(ui, &p, now);
                (void)api->want_frame(ui, now);
                p.kind = VELUM_POINTER_UP;
                api->submit_pointer(ui, &p, now);
                (void)api->want_frame(ui, now);
            }
        }

        if (use_vk) {
            if (pixels) write_png_bgra(pixels, (size_t)W, (size_t)H, o->out);
            free(pixels);
        } else {
            write_png(target, o->out);
        }
        printf("wrote %s (%dx%d)\n", o->out, W, H);

        /* The context must go first: the backend owns Vulkan images that live as long as it does. */
        api->destroy(ui);
        if (vk) vk_host_destroy(vk);
        [q release];
        [game release];
        [target release];
    }
    return 0;
}


/* ---------------------------------------------------------------------------------------------
 * Shot manifest
 * ------------------------------------------------------------------------------------------- */

static void apply_shot_extras(const char *extra, opts_t *o) {
    char buf[128];
    if (!extra || !*extra || !strcmp(extra, "-")) return;
    snprintf(buf, sizeof buf, "%s", extra);
    char *p = buf;
    while (p && *p) {
        char *comma = strchr(p, ',');
        if (comma) *comma = '\0';
        if (!strcmp(p, "toast")) o->toast = 1;
        else if (!strcmp(p, "long")) o->long_labels = 1;
        else if (!strcmp(p, "longseg")) o->long_segmented = 1;
        else if (!strcmp(p, "overscan")) o->overscan = 1;
        else if (!strncmp(p, "display=", 8)) {
            const char *v = p + 8;
            if (!strcmp(v, "auto")) o->display_class = VELUM_DISPLAY_AUTO;
            else if (!strcmp(v, "handheld")) o->display_class = VELUM_DISPLAY_HANDHELD;
            else if (!strcmp(v, "tablet")) o->display_class = VELUM_DISPLAY_TABLET;
            else if (!strcmp(v, "desktop")) o->display_class = VELUM_DISPLAY_DESKTOP;
            else if (!strcmp(v, "tv")) o->display_class = VELUM_DISPLAY_TV;
            else fprintf(stderr, "velum preview: unknown display class '%s'\n", v);
        } else if (!strncmp(p, "dpi=", 4)) {
            o->dpi = (float)atof(p + 4);
        }
        p = comma ? comma + 1 : NULL;
    }
}

/* One data file drives every headless target. Rows are:
 * targets|out|scene|theme|layout|lang|state|extra|size|srgb|pad|anchor|rail|vk_dynamic
 * `targets` is a string of m/v/f; `extra` is a comma list of toast/long/longseg, plus the
 * display rows: display=auto|handheld|tablet|desktop|tv, dpi=<number>, overscan. */
static int run_shots(const char *path, char target, const char *outdir) {
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "velum preview: cannot open shots file '%s'\n", path);
        return 2;
    }
    char line[1024];
    int count = 0, failed = 0;
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (!len || line[0] == '#') continue;

        char *field[14];
        int nf = 0;
        char *p = line;
        while (nf < 14) {
            field[nf++] = p;
            char *bar = strchr(p, '|');
            if (!bar) break;
            *bar = '\0';
            p = bar + 1;
        }
        if (nf != 14) {
            fprintf(stderr, "velum preview: bad shot row (%d fields): %s\n", nf, line);
            failed++;
            continue;
        }
        if (!strchr(field[0], target)) continue;

        opts_t o;
        memset(&o, 0, sizeof o);
        o.preset = field[4];
        o.theme = field[3];
        lang_split(field[5], &o.zh, &o.locale);
        o.srgb = atoi(field[9]);
        o.pad_type = strcmp(field[10], "-") ? field[10] : NULL;
        o.toast_anchor = strcmp(field[11], "-") ? field[11] : NULL;
        o.rail_action = atoi(field[12]);
        o.vk_dynamic = atoi(field[13]);
        o.backend = target == 'm' ? "metal" : "vulkan";
        if (sscanf(field[8], "%dx%d", &o.w, &o.h) != 2 || o.w <= 0 || o.h <= 0) {
            fprintf(stderr, "velum preview: bad shot size '%s' for %s\n", field[8], field[1]);
            failed++;
            continue;
        }

        const state_def_t *state = state_find(field[6]);
        if (!state) {
            fprintf(stderr, "velum preview: unknown shot state '%s' for %s\n", field[6], field[1]);
            failed++;
            continue;
        }
        state_apply(&o, state);
        apply_shot_extras(field[7], &o);

        int scene = velum_preview_scene_from_name(field[2]);
        if (scene < 0) {
            fprintf(stderr, "velum preview: unknown shot scene '%s' for %s\n", field[2], field[1]);
            failed++;
            continue;
        }
        g_scene = (velum_preview_scene_t)scene;

        char out_path[1024];
        snprintf(out_path, sizeof out_path, "%s/%s", outdir, field[1]);
        o.out = out_path;
        printf("[%d] %s\n", ++count, field[1]);
        if (run_headless(&o) != 0) failed++;
    }
    fclose(f);
    if (failed) fprintf(stderr, "velum preview: %d shot(s) failed\n", failed);
    return failed ? 1 : 0;
}

/* ---------------------------------------------------------------------------------------------
 * Interactive mode
 * ------------------------------------------------------------------------------------------- */

@interface VelumView : NSView
@end

@interface VelumApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
- (void)togglePanel:(id)sender;
- (void)syncPanel;
- (void)buildPanel;
- (void)returnToPreview;
- (NSTextField *)panelLabel:(NSString *)text x:(CGFloat)x y:(CGFloat)y width:(CGFloat)w;
- (NSPopUpButton *)panelPopup:(NSView *)content title:(NSString *)title
                        items:(NSArray *)items y:(CGFloat *)y action:(SEL)action;
- (NSSlider *)panelSlider:(NSView *)content title:(NSString *)title
                    index:(int)index y:(CGFloat *)y;
- (void)sceneChanged:(id)sender;
- (void)themeChanged:(id)sender;
- (void)layoutChanged:(id)sender;
- (void)languageChanged:(id)sender;
- (void)stateChanged:(id)sender;
- (void)padChanged:(id)sender;
- (void)anchorChanged:(id)sender;
- (void)railChanged:(id)sender;
- (void)tokenChanged:(id)sender;
- (void)accentChanged:(id)sender;
- (void)resetTokens:(id)sender;
@end

static id<MTLDevice> g_dev;
static int g_theme_idx = 0;          /* index into k_theme_names; Tab cycles it */
static const char *g_font_path = NULL;   /* --font, carried across layout swaps */
static const char *g_locale = NULL;      /* --locale, carried across layout swaps */
static int g_layout_flip = 0;
static velum_toast_anchor_t g_toast_anchor = VELUM_TOAST_ANCHOR_TOP_CENTER;
static velum_layout_preset_t g_layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
static id<MTLCommandQueue> g_q;
static id<MTLTexture> g_game;
static float g_dpr = 1.0f;
static uint32_t g_btn = 0;         /* keyboard-held semantic bits */
static uint32_t g_pad_bits = 0;    /* controller-held semantic bits (main thread only) */
static uint32_t g_pad_legacy_bits = 0;  /* what the extendedGamepad profile reported */
static uint32_t g_pad_live_bits = 0;    /* what GCControllerLiveInput reported (macOS 14+) */
static int g_pad_live_in = 0;           /* live input object was present this frame */
static int g_de = 0;               /* German chrome, like --long */
static int g_pad_debug = 0;
static velum_gamepad_type_t g_label_type = VELUM_GAMEPAD_GENERIC;
static int g_label_override_on = 0;
static velum_gamepad_type_t g_label_override = VELUM_GAMEPAD_GENERIC;
static GCController *g_pad_ctl = NULL;   /* the framework owns controllers; cleared on disconnect */
static pad_family_t g_pad_family = PAD_FAMILY_NONE;
static int g_lt_down = 0, g_rt_down = 0;  /* trigger hysteresis state */
static char g_pad_debug_last[320];
static float g_pad_lx = 0.0f, g_pad_ly = 0.0f, g_pad_rx = 0.0f, g_pad_ry = 0.0f;
static float g_pad_lt = 0.0f, g_pad_rt = 0.0f;
static int64_t g_now = 0;          /* monotonic ns used by input and the case runner */
static uint32_t g_rev = 1;
static NSWindow *g_win;
static CAMetalLayer *g_metal_layer;
static CVDisplayLinkRef g_link = NULL;
static NSTimer *g_timer = NULL;    /* fallback only when CVDisplayLink is unavailable */
static int g_quit_after_close = 0;
static int g_shutting_down = 0;
static const char *g_case = NULL;   /* interactive: scenario to apply after open */
static int g_rail_action_opt;       /* interactive: the quit rail action is shown */

/* Interactive hub state. The panel and the keyboard drive the same globals. */
static int g_state_idx = 0;          /* index into k_states */
static velum_theme_t g_theme;        /* preset plus any live token edits */
static int g_theme_ready = 0;
static NSPanel *g_panel = NULL;
static NSPopUpButton *g_panel_scene, *g_panel_theme, *g_panel_layout, *g_panel_lang;
static NSPopUpButton *g_panel_state, *g_panel_pad, *g_panel_anchor;
static NSButton *g_panel_rail;
static NSSlider *g_panel_tokens[8];
static NSColorWell *g_panel_accent;
static int g_panel_syncing = 0;

typedef struct {
    const char *label;
    size_t offset;
    double min_value, max_value;
} token_desc_t;

/* A curated slice of the theme, not all 80 tokens: the ones worth feeling live. */
static const token_desc_t k_token_desc[] = {
    { "Backdrop blur", offsetof(velum_theme_t, backdrop_blur), 0.0, 1.0 },
    { "Panel radius",  offsetof(velum_theme_t, radius_panel),  0.0, 40.0 },
    { "Row radius",    offsetof(velum_theme_t, radius_row),    0.0, 30.0 },
    { "Shadow blur",   offsetof(velum_theme_t, shadow_blur),   0.0, 80.0 },
    { "Body size",     offsetof(velum_theme_t, type_body),    10.0, 32.0 },
    { "Row height",    offsetof(velum_theme_t, row_height),   30.0, 96.0 },
    { "Rail content",  offsetof(velum_theme_t, rail_dim),      0.0, 1.0 },
    { "Rail tab bar",  offsetof(velum_theme_t, rail_tab_dim),  0.0, 1.0 },
};
enum { PREVIEW_TOKEN_COUNT = (int)(sizeof k_token_desc / sizeof k_token_desc[0]) };

static float *theme_token_ptr(velum_theme_t *t, int idx) {
    return (float *)(void *)((char *)t + k_token_desc[idx].offset);
}

/* Real time base: g_epoch_ns at g_epoch_host (mach absolute). The case runner anchors the epoch
 * after its synthetic setup, so the first display-linked frame continues the same timeline. */
static int64_t g_epoch_ns = 0;
static uint64_t g_epoch_host = 0;
static uint32_t g_tb_numer = 1, g_tb_denom = 1;
static _Atomic(uint64_t) g_latest_host;
static _Atomic(int) g_frame_queued;

/* Keyboard and controller are merged with OR and submitted once per frame, so one source can
 * never erase the other. A disconnect submits the reduced state immediately. */
static void submit_input(void) {
    if (!g_api || !g_ui) return;
    velum_gamepad_t p; VELUM_INIT_STRUCT(&p);
    p.buttons = g_btn | g_pad_bits;
    p.lx = g_pad_lx; p.ly = g_pad_ly;
    p.rx = g_pad_rx; p.ry = g_pad_ry;
    p.lt = g_pad_lt; p.rt = g_pad_rt;
    g_api->submit_gamepad(g_ui, &p, g_now);
}

/* "Controller Test" on the Gamepad page: the surface is the library's, the page is the host's.
 * `user` is the address of the live context pointer (it is replaced by the 't' layout swap),
 * so the callback never holds a stale context. */
static void preview_on_action(void *user, const char *item_id) {
    if (!user || !item_id) return;
    velum_context_t *ctx = *(velum_context_t **)user;
    if (!ctx) return;
    if (!strcmp(item_id, "pad_test")) {
        g_api->open_gamepad_test(ctx, g_now);
        return;
    }
    cheats_action(g_api, ctx, &g_now, item_id);
}

/* The menu is gone and the previewer is the only thing on screen: leave the way back visible
 * for a few seconds. The hint is host chrome, not a library surface: only the previewer knows
 * that M and the controller's menu button are what reopen it. */
static void preview_on_closed(void *user) {
    (void)user;
    if (!g_api || !g_ui || g_quit_after_close || g_shutting_down) return;
    const char *msg;
    if (velum_scenario_zh) {
        switch (g_label_type) {
            case VELUM_GAMEPAD_XBOX:        msg = "按 M / Menu 打开菜单"; break;
            case VELUM_GAMEPAD_PLAYSTATION: msg = "按 M / Options 打开菜单"; break;
            case VELUM_GAMEPAD_SWITCH:      msg = "按 M / + 打开菜单"; break;
            default:                        msg = "按 M / 菜单键打开菜单"; break;
        }
    } else {
        switch (g_label_type) {
            case VELUM_GAMEPAD_PLAYSTATION: msg = "M / Options to open"; break;
            case VELUM_GAMEPAD_SWITCH:      msg = "M / + to open"; break;
            default:                        msg = "M / Menu to open"; break;
        }
    }
    g_api->post_toast_ex(g_ui, msg, VELUM_TOAST_ICON_INFO, 4000);
}

static void sync_layer_size(void) {
    if (!g_win || !g_metal_layer) return;
    CGSize ds = g_win.contentView.bounds.size;
    float sc = g_win.backingScaleFactor;
    g_dpr = sc;
    g_metal_layer.drawableSize = CGSizeMake(ds.width * sc, ds.height * sc);
    g_metal_layer.contentsScale = sc;
}

static void draw_once(void) {
    if (!g_metal_layer) return;
    id<CAMetalDrawable> d = [g_metal_layer nextDrawable];
    if (!d) return;
    id<MTLCommandBuffer> cb = [g_q commandBuffer];

    velum_frame_t f; VELUM_INIT_STRUCT(&f);
    f.width = (uint32_t)g_metal_layer.drawableSize.width;
    f.height = (uint32_t)g_metal_layer.drawableSize.height;
    f.dpi = 160.0f * g_dpr;
    f.target_is_srgb = 1;
    f.backdrop_uv_rect[0] = 0; f.backdrop_uv_rect[1] = 0;
    f.backdrop_uv_rect[2] = 1; f.backdrop_uv_rect[3] = 1;
    f.backdrop_revision = g_rev;
    f.be.mtl.cmd_buffer = (void *)cb;
    f.be.mtl.target_texture = (void *)d.texture;
    f.be.mtl.backdrop_texture = (void *)g_game;

    g_api->render(g_ui, g_now, &f);
    [cb presentDrawable:d];
    [cb commit];
}

/* mach absolute -> the preview's monotonic ns timeline. */
static int64_t interactive_time(uint64_t host) {
    uint64_t delta = host > g_epoch_host ? host - g_epoch_host : 0;
    uint64_t ns = g_tb_denom ? (delta * g_tb_numer) / g_tb_denom : delta;
    return g_epoch_ns + (int64_t)ns;
}

static void pad_poll(void);   /* retries discovery; defined with the pad helpers below */

/* Runs on the main thread from a display-link frame (coalesced to at most one pending task). */
static void frame_on_main(uint64_t host) {
    if (g_shutting_down || !g_win || !g_ui || !g_metal_layer) return;
    g_now = interactive_time(host);
    pad_poll();
    submit_input();
    int32_t want = g_api->want_frame(g_ui, g_now);
    if (g_quit_after_close && g_api->lifecycle(g_ui) == VELUM_STATE_CLOSED) {
        /* The close spring has finished and the menu is gone: shut down through AppKit so the
         * previewer exits with a normal status instead of dying inside a frame callback. */
        [NSApp terminate:nil];
        return;
    }
    sync_layer_size();
    if (want || g_api->lifecycle(g_ui) != VELUM_STATE_CLOSED) draw_once();
}

static CVReturn display_link_cb(CVDisplayLinkRef link, const CVTimeStamp *inNow,
                                const CVTimeStamp *inOutput, CVOptionFlags flagsIn,
                                CVOptionFlags *flagsOut, void *ctx) {
    (void)link; (void)flagsIn; (void)flagsOut; (void)ctx;
    uint64_t host = (inOutput && inOutput->hostTime) ? inOutput->hostTime
                  : (inNow && inNow->hostTime) ? inNow->hostTime : mach_absolute_time();
    atomic_store(&g_latest_host, host);
    /* If the main thread is still busy with the previous frame, just record the newest time:
     * the queued block will pick it up. This keeps the queue from growing. */
    if (atomic_exchange(&g_frame_queued, 1) == 0) {
        dispatch_async(dispatch_get_main_queue(), ^{
            atomic_store(&g_frame_queued, 0);
            frame_on_main(atomic_load(&g_latest_host));
        });
    }
    return kCVReturnSuccess;
}

/* ---------------------------------------------------------------------------------------------
 * Real controller input (GameController.framework)
 *
 * Every handler runs on the main queue, where the frame loop also runs, so the held state is a
 * plain global. Nothing here touches the context directly: the frame loop submits the merged
 * keyboard+controller state once per frame.
 * ------------------------------------------------------------------------------------------- */

static void update_window_title(void) {
    if (!g_win) return;
    [g_win setTitle:[NSString stringWithFormat:
        @"VelumUI — preview · WASD/Enter · [ ] page · ` panel · %s", label_type_name(g_label_type)]];
}

static void apply_interactive_chrome(void) {
    apply_chrome(g_api, g_ui, velum_scenario_zh, g_de, g_label_type);
    /* Detection stays in the host: the library only draws the name it is given. */
    g_api->set_gamepad_name(g_ui, (g_pad_ctl && g_pad_ctl.vendorName.length)
                                     ? [g_pad_ctl.vendorName UTF8String]
                                     : NULL);
    update_window_title();
}

/* Rebuild the whole interactive session for a language, layout, state or schema change.
 * Theme and scene changes are live and do not come through here. */
static void interactive_rebuild(void) {
    if (!g_api || !g_dev) return;
    opts_t o;
    memset(&o, 0, sizeof o);
    o.preset = g_layout_preset == VELUM_LAYOUT_CARD_CENTER ? "card" : "drawer";
    o.theme = k_theme_names[g_theme_idx];
    o.scene = velum_preview_scene_name(g_scene);
    o.zh = velum_scenario_zh;
    o.font_path = g_font_path;
    o.rail_action = g_rail_action_opt;
    o.toast_anchor = toast_anchor_name(g_toast_anchor);
    state_apply(&o, &k_states[g_state_idx]);
    if (g_de) o.long_labels = 1;
    g_case = o.case_name;

    velum_scenario_zh = o.zh;
    velum_scenario_long_labels = o.long_labels
        ? "Bildwiederholungsrate und vertikale Synchronisation" : NULL;
    velum_scenario_long_segmented = o.long_segmented;
    velum_scenario_edge = (o.edge || o.case_name) ? 1 : 0;
    velum_scenario_cheats_legacy = o.paged;
    velum_scenario_cheats_loaded = (o.cheats_loaded || o.cheats_detail || o.cheats_jump) ? 1 : 0;
    velum_scenario_build();

    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_METAL;
    cfg.theme_preset = k_presets[g_theme_idx];
    cfg.layout_preset = g_layout_preset;
    cfg.be.mtl.device = (void *)g_dev;
    cfg.locale = g_locale ? g_locale : (o.zh ? "zh-Hans" : "en");
    cfg.font_path = g_font_path;
    cfg.on_action = preview_on_action;
    cfg.on_closed = preview_on_closed;
    cfg.user = &g_ui;
    g_ui = g_api->create(&cfg);
    if (!g_ui) return;
    g_api->set_schema(g_ui, &velum_scenario_schema);
    g_api->set_on_change(g_ui, preview_on_change);
    apply_interactive_chrome();
    g_api->set_toast_anchor(g_ui, g_toast_anchor);
    if (g_rail_action_opt) apply_rail_action(g_api, g_ui, o.zh);
    if (g_theme_ready) g_api->set_theme(g_ui, &g_theme);

    int64_t now = g_now > 0 ? g_now : 1000000000ll;
    apply_state(g_api, g_ui, &now, &o, g_label_type);
    g_now = now;
    g_epoch_ns = now;
    g_epoch_host = mach_absolute_time();
    update_window_title();
}

static pad_family_t family_for_controller(GCController *ctl) {
    if (!ctl) return PAD_FAMILY_NONE;
    GCExtendedGamepad *p = ctl.extendedGamepad;

    /* The profile subclass is the most reliable family signal on macOS 11+. */
    if (@available(macOS 11.0, *)) {
        if ([p isKindOfClass:[GCXboxGamepad class]]) return PAD_FAMILY_XBOX;
        if ([p isKindOfClass:[GCDualShockGamepad class]]) return PAD_FAMILY_PLAYSTATION;
    }
    if (@available(macOS 11.3, *)) {
        if ([p isKindOfClass:[GCDualSenseGamepad class]]) return PAD_FAMILY_PLAYSTATION;
    }
    /* Product categories do not exist before 12.0 and never name a Switch controller. */
    if (@available(macOS 12.0, *)) {
        NSString *pc = ctl.productCategory;
        if ([pc isEqualToString:GCProductCategoryXboxOne]) return PAD_FAMILY_XBOX;
        if ([pc isEqualToString:GCProductCategoryDualShock4] ||
            [pc isEqualToString:GCProductCategoryDualSense]) return PAD_FAMILY_PLAYSTATION;
    }
    NSString *vendor = ctl.vendorName;
    if (vendor.length) {
        NSString *v = [vendor lowercaseString];
        if ([v containsString:@"nintendo"] || [v containsString:@"switch"] ||
            [v containsString:@"joy-con"] || [v containsString:@"pro controller"])
            return PAD_FAMILY_SWITCH;
        if ([v containsString:@"xbox"]) return PAD_FAMILY_XBOX;
        if ([v containsString:@"dualsense"] || [v containsString:@"dualshock"] ||
            [v containsString:@"playstation"] || [v containsString:@"sony"])
            return PAD_FAMILY_PLAYSTATION;
    }
    return PAD_FAMILY_GENERIC;
}

/* Only prints when the formatted state actually changes, so an idle pad is silent. */
static void pad_debug_state(const char *note) {
    if (!g_pad_debug) return;
    GCExtendedGamepad *p = g_pad_ctl.extendedGamepad;
    char buf[sizeof g_pad_debug_last];
    snprintf(buf, sizeof buf,
             "%s vendor=%s family=%s label=%s bits=0x%x legacy=0x%x live=0x%x livein=%d "
             "lt=%.2f rt=%.2f lx=%.2f ly=%.2f opt=%.2f",
             note,
             g_pad_ctl.vendorName ? [g_pad_ctl.vendorName UTF8String] : "-",
             pad_family_name(g_pad_family), label_type_name(g_label_type), g_pad_bits,
             g_pad_legacy_bits, g_pad_live_bits, g_pad_live_in,
             p ? p.leftTrigger.value : 0.0f, p ? p.rightTrigger.value : 0.0f,
             p ? p.leftThumbstick.xAxis.value : 0.0f,
             p ? p.leftThumbstick.yAxis.value : 0.0f,
             p && p.buttonOptions ? p.buttonOptions.value : 0.0f);
    if (strcmp(buf, g_pad_debug_last) == 0) return;
    snprintf(g_pad_debug_last, sizeof g_pad_debug_last, "%s", buf);
    printf("pad: %s\n", buf);
    fflush(stdout);
}

/* Re-read the whole input state on the main queue. Physical to semantic mapping is the host's
 * job; Switch prints A on the right and B at the bottom, so that pair (and X/Y) swaps.
 * Left/right sticks are forwarded raw, with y negated to the library's y-down convention: the
 * core folds the left stick into the four direction bits itself (unless cfg.disable_stick_nav is
 * set), so a stick press and a D-pad press are one path and neither needs a second state machine.
 *
 * Two paths are read and OR-ed. The legacy extendedGamepad profile is what older macOS exposes,
 * but for some HID-emulated pads (e.g. Stadia appearing as a synthetic Xbox controller) that
 * compatibility shell never updates. macOS 14's GCControllerLiveInput reads the real HID state,
 * so prefer it whenever it exists. */
static void pad_recompute(void) {
    uint32_t legacy_bits = 0;
    float lt_legacy = 0.0f, rt_legacy = 0.0f;
    float lx_legacy = 0.0f, ly_legacy = 0.0f, rx_legacy = 0.0f, ry_legacy = 0.0f;

    GCExtendedGamepad *p = g_pad_ctl.extendedGamepad;
    if (p) {
        int sw = (g_pad_family == PAD_FAMILY_SWITCH);
        if (p.buttonA.isPressed) legacy_bits |= sw ? VELUM_BTN_B : VELUM_BTN_A;
        if (p.buttonB.isPressed) legacy_bits |= sw ? VELUM_BTN_A : VELUM_BTN_B;
        if (p.buttonX.isPressed) legacy_bits |= sw ? VELUM_BTN_Y : VELUM_BTN_X;
        if (p.buttonY.isPressed) legacy_bits |= sw ? VELUM_BTN_X : VELUM_BTN_Y;
        if (p.leftShoulder.isPressed) legacy_bits |= VELUM_BTN_L1;
        if (p.rightShoulder.isPressed) legacy_bits |= VELUM_BTN_R1;
        if (p.dpad.up.isPressed) legacy_bits |= VELUM_BTN_UP;
        if (p.dpad.down.isPressed) legacy_bits |= VELUM_BTN_DOWN;
        if (p.dpad.left.isPressed) legacy_bits |= VELUM_BTN_LEFT;
        if (p.dpad.right.isPressed) legacy_bits |= VELUM_BTN_RIGHT;
        if (p.buttonMenu.isPressed) legacy_bits |= VELUM_BTN_MENU;
        if (p.leftThumbstickButton.isPressed) legacy_bits |= VELUM_BTN_L3;
        if (p.rightThumbstickButton.isPressed) legacy_bits |= VELUM_BTN_R3;
        if (p.buttonOptions.isPressed) legacy_bits |= VELUM_BTN_SELECT;
        lt_legacy = p.leftTrigger.value;
        rt_legacy = p.rightTrigger.value;
        lx_legacy = p.leftThumbstick.xAxis.value;
        ly_legacy = -p.leftThumbstick.yAxis.value;   /* the library's y is down-positive */
        rx_legacy = p.rightThumbstick.xAxis.value;
        ry_legacy = -p.rightThumbstick.yAxis.value;
    }

    uint32_t live_bits = 0;
    float lt_live = 0.0f, rt_live = 0.0f;
    float lx_live = 0.0f, ly_live = 0.0f, rx_live = 0.0f, ry_live = 0.0f;
    int live_in = 0;
    if (@available(macOS 14.0, *)) {
        GCControllerLiveInput *in = g_pad_ctl.input;
        if (in) {
            live_in = 1;
            int sw = (g_pad_family == PAD_FAMILY_SWITCH);
            if (in.buttons[GCInputButtonA].pressedInput.pressed)
                live_bits |= sw ? VELUM_BTN_B : VELUM_BTN_A;
            if (in.buttons[GCInputButtonB].pressedInput.pressed)
                live_bits |= sw ? VELUM_BTN_A : VELUM_BTN_B;
            if (in.buttons[GCInputButtonX].pressedInput.pressed)
                live_bits |= sw ? VELUM_BTN_Y : VELUM_BTN_X;
            if (in.buttons[GCInputButtonY].pressedInput.pressed)
                live_bits |= sw ? VELUM_BTN_X : VELUM_BTN_Y;
            if (in.buttons[GCInputLeftShoulder].pressedInput.pressed) live_bits |= VELUM_BTN_L1;
            if (in.buttons[GCInputRightShoulder].pressedInput.pressed) live_bits |= VELUM_BTN_R1;
            if (in.buttons[GCInputButtonMenu].pressedInput.pressed) live_bits |= VELUM_BTN_MENU;
            if (in.buttons[GCInputLeftThumbstickButton].pressedInput.pressed)
                live_bits |= VELUM_BTN_L3;
            if (in.buttons[GCInputRightThumbstickButton].pressedInput.pressed)
                live_bits |= VELUM_BTN_R3;
            if (in.buttons[GCInputButtonOptions].pressedInput.pressed)
                live_bits |= VELUM_BTN_SELECT;
            lt_live = in.buttons[GCInputLeftTrigger].pressedInput.value;
            rt_live = in.buttons[GCInputRightTrigger].pressedInput.value;

            id<GCDirectionPadElement> ls = in.dpads[GCInputLeftThumbstick];
            if (ls) {
                lx_live = ls.xAxis.value;
                ly_live = -ls.yAxis.value;
            }
            id<GCDirectionPadElement> rs = in.dpads[GCInputRightThumbstick];
            if (rs) {
                rx_live = rs.xAxis.value;
                ry_live = -rs.yAxis.value;
            }

            id<GCDirectionPadElement> dp = in.dpads[GCInputDirectionPad];
            if (dp) {
                if (dp.up.pressed) live_bits |= VELUM_BTN_UP;
                if (dp.down.pressed) live_bits |= VELUM_BTN_DOWN;
                if (dp.left.pressed) live_bits |= VELUM_BTN_LEFT;
                if (dp.right.pressed) live_bits |= VELUM_BTN_RIGHT;
            }
        }
    }

    g_pad_legacy_bits = legacy_bits;
    g_pad_live_bits = live_bits;
    g_pad_live_in = live_in;

    uint32_t bits = legacy_bits | live_bits;
    float lt_val = lt_legacy > lt_live ? lt_legacy : lt_live;
    float rt_val = rt_legacy > rt_live ? rt_legacy : rt_live;

    /* Analog triggers: press at 0.50, release at 0.35. */
    if (lt_val >= (g_lt_down ? 0.35f : 0.50f)) {
        g_lt_down = 1; bits |= VELUM_BTN_L2;
    } else {
        g_lt_down = 0;
    }
    if (rt_val >= (g_rt_down ? 0.35f : 0.50f)) {
        g_rt_down = 1; bits |= VELUM_BTN_R2;
    } else {
        g_rt_down = 0;
    }
    g_pad_bits = bits;
    /* The sticks and triggers are forwarded raw. The library folds the left stick into the
     * direction bits itself (§8 of the design spec) and the test surface displays both sticks, so
     * the previewer adds no quantizer of its own. */
    g_pad_lt = lt_val;
    g_pad_rt = rt_val;
    if (live_in) {
        g_pad_lx = lx_live; g_pad_ly = ly_live;
        g_pad_rx = rx_live; g_pad_ry = ry_live;
    } else {
        g_pad_lx = lx_legacy; g_pad_ly = ly_legacy;
        g_pad_rx = rx_legacy; g_pad_ry = ry_legacy;
    }
    pad_debug_state("input");
}

static void pad_attach(GCController *ctl) {
    if (!ctl) {
        g_pad_bits = g_pad_legacy_bits = g_pad_live_bits = 0;
        g_pad_live_in = 0;
        g_lt_down = g_rt_down = 0;
        g_pad_lx = g_pad_ly = g_pad_rx = g_pad_ry = 0.0f;
        g_pad_lt = g_pad_rt = 0.0f;
    }
    if (g_pad_ctl != ctl) {
        if (g_pad_ctl.extendedGamepad) g_pad_ctl.extendedGamepad.valueChangedHandler = nil;
        g_pad_ctl = ctl;
        g_pad_bits = g_pad_legacy_bits = g_pad_live_bits = 0;
        g_pad_live_in = 0;
        g_lt_down = g_rt_down = 0;
        g_pad_lx = g_pad_ly = g_pad_rx = g_pad_ry = 0.0f;
        g_pad_lt = g_pad_rt = 0.0f;
    }
    g_pad_family = ctl ? family_for_controller(ctl) : PAD_FAMILY_NONE;
    g_label_type = g_label_override_on ? g_label_override : label_type_for_family(g_pad_family);

    if (ctl) {
        ctl.handlerQueue = dispatch_get_main_queue();
        GCExtendedGamepad *p = ctl.extendedGamepad;
        if (p) {
            p.valueChangedHandler = ^(GCExtendedGamepad *gp, GCControllerElement *el) {
                (void)gp; (void)el;
                pad_recompute();
            };
        }
    }

    apply_interactive_chrome();
    if (g_pad_debug) {
        if (!ctl) {
            printf("pad: disconnected family=none label=%s\n", label_type_name(g_label_type));
            fflush(stdout);
            g_pad_debug_last[0] = 0;
        } else {
            NSString *pc = nil;
            if (@available(macOS 10.15, *)) pc = ctl.productCategory;
            printf("pad: connected vendor=%s category=%s family=%s label=%s\n",
                   ctl.vendorName ? [ctl.vendorName UTF8String] : "-",
                   pc.length ? [pc UTF8String] : "-",
                   pad_family_name(g_pad_family), label_type_name(g_label_type));
            g_pad_debug_last[0] = 0;
            pad_debug_state("state");
        }
    }
    submit_input();
}

static GCController *pad_pick_controller(void) {
    GCController *ctl = nil;
    if (@available(macOS 11.0, *)) ctl = GCController.current;
    if (!ctl) {
        NSArray<GCController *> *all = [GCController controllers];
        if (all.count) ctl = all.firstObject;
    }
    return ctl;
}

/* GameController populates its controller array asynchronously after the run loop starts. A
 * pad connected before launch never emits a connect notification, so keep checking until one
 * appears; afterwards the notifications own attach/disconnect and we only refresh the held
 * state (which also covers a missed valueChangedHandler). */
static void pad_poll(void) {
    if (!g_pad_ctl) {
        GCController *ctl = pad_pick_controller();
        if (ctl) { pad_attach(ctl); return; }
    }
    if (g_pad_ctl) pad_recompute();
}

@implementation VelumView
- (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent *)e {
    NSString *s = e.charactersIgnoringModifiers;
    if (![s length]) return;
    unichar c = [s characterAtIndex:0];
    if (c == '`') {
        [(VelumApp *)[NSApp delegate] togglePanel:nil];
        return;
    }
    uint32_t bit = 0;
    switch (c) {
        case NSUpArrowFunctionKey: case 'w': bit = VELUM_BTN_UP; break;
        case NSDownArrowFunctionKey: case 's': bit = VELUM_BTN_DOWN; break;
        case NSLeftArrowFunctionKey: case 'a': bit = VELUM_BTN_LEFT; break;
        case NSRightArrowFunctionKey: case 'd': bit = VELUM_BTN_RIGHT; break;
        case 13: case ' ': bit = VELUM_BTN_A; break;
        case 127: case 27: bit = VELUM_BTN_B; break;
        case 'r': bit = VELUM_BTN_X; break;
        case 'q': bit = VELUM_BTN_L1; break;
        case 'e': bit = VELUM_BTN_R1; break;
        case '[': bit = VELUM_BTN_L2; break;
        case ']': bit = VELUM_BTN_R2; break;
        case 'm': bit = VELUM_BTN_MENU; break;
        case 'f': bit = VELUM_BTN_Y; break;
        case 'c': bit = VELUM_BTN_SELECT; break;
        case 'z': bit = VELUM_BTN_L3; break;
        case 'x': bit = VELUM_BTN_R3; break;
        case '1': case '2': case '3': case '4': {
            /* Post a notice without touching the menu: the channel works open or closed, which is
             * the whole point. Keys 1-4 are INFO, SUCCESS, WARN, ERROR. */
            velum_toast_icon_t tone = c == '1' ? VELUM_TOAST_ICON_INFO
                                    : c == '2' ? VELUM_TOAST_ICON_SUCCESS
                                    : c == '3' ? VELUM_TOAST_ICON_WARN
                                               : VELUM_TOAST_ICON_ERROR;
            g_api->post_toast_ex(g_ui, "Toast preview", tone, 2600);
            return;
        }
        case '5': {
            /* Walk the six anchors, so a host developer can see where the stack lands on a
             * phone (top centre) and next to the thumb zones (the bottom corners). */
            g_toast_anchor = (velum_toast_anchor_t)(((int)g_toast_anchor + 1) % 6);
            g_api->set_toast_anchor(g_ui, g_toast_anchor);
            g_api->post_toast_ex(g_ui, toast_anchor_name(g_toast_anchor), VELUM_TOAST_ICON_INFO,
                                 2600);
            [(VelumApp *)[NSApp delegate] syncPanel];
            return;
        }
        case '\t': {
            /* Runtime theme swap: page, focus, overlay and toast all survive. A preset brings its
             * family with it, so cycling onto Parchment turns the serif face on and cycling onto
             * Phosphor turns the fixed-pitch face on in one step. */
            g_theme_idx = (g_theme_idx + 1) % PREVIEW_THEME_COUNT;
            preview_theme_fill(g_theme_idx, &g_theme);
            g_theme_ready = 1;
            g_api->set_theme(g_ui, &g_theme);
            [(VelumApp *)[NSApp delegate] syncPanel];
            return;
        }
        case 't': {
            /* Runtime layout swap: switch preset and keep the session state. */
            g_layout_flip = !g_layout_flip;
            g_layout_preset = g_layout_flip ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
            interactive_rebuild();
            [(VelumApp *)[NSApp delegate] syncPanel];
            return;
        }
        default: return;
    }
    g_btn |= bit;
    printf("buttons 0x%x state %d\n", g_btn, (int)g_api->lifecycle(g_ui));
}
- (void)keyUp:(NSEvent *)e {
    NSString *s = e.charactersIgnoringModifiers;
    if (![s length]) return;
    unichar c = [s characterAtIndex:0];
    uint32_t bit = 0;
    switch (c) {
        case NSUpArrowFunctionKey: case 'w': bit = VELUM_BTN_UP; break;
        case NSDownArrowFunctionKey: case 's': bit = VELUM_BTN_DOWN; break;
        case NSLeftArrowFunctionKey: case 'a': bit = VELUM_BTN_LEFT; break;
        case NSRightArrowFunctionKey: case 'd': bit = VELUM_BTN_RIGHT; break;
        case 13: case ' ': bit = VELUM_BTN_A; break;
        case 127: case 27: bit = VELUM_BTN_B; break;
        case 'r': bit = VELUM_BTN_X; break;
        case 'q': bit = VELUM_BTN_L1; break;
        case 'e': bit = VELUM_BTN_R1; break;
        case '[': bit = VELUM_BTN_L2; break;
        case ']': bit = VELUM_BTN_R2; break;
        case 'm': bit = VELUM_BTN_MENU; break;
        case 'f': bit = VELUM_BTN_Y; break;
        case 'c': bit = VELUM_BTN_SELECT; break;
        case 'z': bit = VELUM_BTN_L3; break;
        case 'x': bit = VELUM_BTN_R3; break;
        default: return;
    }
    g_btn &= ~bit;
}
- (void)mouseDown:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    float sc = g_metal_layer.contentsScale;
    velum_pointer_t pe; VELUM_INIT_STRUCT(&pe);
    pe.kind = VELUM_POINTER_DOWN;
    pe.x = (float)p.x * sc;
    pe.y = (float)(self.bounds.size.height - p.y) * sc;
    g_api->submit_pointer(g_ui, &pe, g_now);
}
- (void)mouseUp:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    float sc = g_metal_layer.contentsScale;
    velum_pointer_t pe; VELUM_INIT_STRUCT(&pe);
    pe.kind = VELUM_POINTER_UP;
    pe.x = (float)p.x * sc;
    pe.y = (float)(self.bounds.size.height - p.y) * sc;
    g_api->submit_pointer(g_ui, &pe, g_now);
}
- (void)mouseDragged:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    float sc = g_metal_layer.contentsScale;
    velum_pointer_t pe; VELUM_INIT_STRUCT(&pe);
    pe.kind = VELUM_POINTER_MOVE;
    pe.x = (float)p.x * sc;
    pe.y = (float)(self.bounds.size.height - p.y) * sc;
    g_api->submit_pointer(g_ui, &pe, g_now);
}
- (void)scrollWheel:(NSEvent *)e {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    float sc = g_metal_layer.contentsScale;
    velum_pointer_t pe; VELUM_INIT_STRUCT(&pe);
    pe.kind = VELUM_POINTER_SCROLL;
    pe.x = (float)p.x * sc;
    pe.y = (float)(self.bounds.size.height - p.y) * sc;
    /* AppKit is positive when scrolling up (toward earlier content); the library's positive
     * scroll_dy advances the list, so invert to keep the gesture natural. */
    pe.scroll_dy = (float)(-e.scrollingDeltaY);
    g_api->submit_pointer(g_ui, &pe, g_now);
}
@end

@implementation VelumApp

/* ---------------------------------------------------------------------------------------------
 * Interactive preview hub
 * ------------------------------------------------------------------------------------------- */

- (NSTextField *)panelLabel:(NSString *)text x:(CGFloat)x y:(CGFloat)y width:(CGFloat)w {
    NSTextField *l = [[NSTextField alloc] initWithFrame:NSMakeRect(x, y, w, 18)];
    [l setStringValue:text];
    [l setBezeled:NO];
    [l setDrawsBackground:NO];
    [l setEditable:NO];
    [l setSelectable:NO];
    [l setFont:[NSFont systemFontOfSize:12]];
    return [l autorelease];
}

- (NSPopUpButton *)panelPopup:(NSView *)content title:(NSString *)title
                        items:(NSArray *)items y:(CGFloat *)y action:(SEL)action {
    NSTextField *l = [self panelLabel:title x:16 y:*y width:110];
    [content addSubview:l];
    NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(130, *y - 3, 240, 24)
                                                  pullsDown:NO];
    [p addItemsWithTitles:items];
    [p setTarget:self];
    [p setAction:action];
    [p setFont:[NSFont systemFontOfSize:12]];
    [content addSubview:p];
    *y -= 30;
    return [p autorelease];
}

- (NSSlider *)panelSlider:(NSView *)content title:(NSString *)title
                    index:(int)index y:(CGFloat *)y {
    NSTextField *l = [self panelLabel:title x:16 y:*y width:110];
    [content addSubview:l];
    NSSlider *s = [[NSSlider alloc] initWithFrame:NSMakeRect(130, *y - 3, 220, 20)];
    [s setMinValue:k_token_desc[index].min_value];
    [s setMaxValue:k_token_desc[index].max_value];
    [s setDoubleValue:(double)*theme_token_ptr(&g_theme, index)];
    [s setTag:index];
    [s setTarget:self];
    [s setAction:@selector(tokenChanged:)];
    [s setContinuous:YES];
    [content addSubview:s];
    *y -= 28;
    return [s autorelease];
}

- (void)buildPanel {
    if (g_panel) return;
    if (!g_theme_ready) {
        preview_theme_fill(g_theme_idx, &g_theme);
        g_theme_ready = 1;
    }
    NSRect pr = NSMakeRect(0, 0, 400, 660);
    g_panel = [[NSPanel alloc] initWithContentRect:pr
                                        styleMask:NSWindowStyleMaskTitled |
                                                  NSWindowStyleMaskClosable |
                                                  NSWindowStyleMaskUtilityWindow
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
    [g_panel setTitle:@"Preview hub"];
    [g_panel setReleasedWhenClosed:NO];
    [g_panel setHidesOnDeactivate:NO];
    [g_panel setFloatingPanel:YES];
    [g_panel setBecomesKeyOnlyIfNeeded:YES];
    NSView *content = [[NSView alloc] initWithFrame:pr];
    [g_panel setContentView:content];

    NSMutableArray *themes = [NSMutableArray array];
    for (int i = 0; i < PREVIEW_THEME_COUNT; ++i)
        [themes addObject:[NSString stringWithUTF8String:k_theme_names[i]]];
    NSMutableArray *states = [NSMutableArray array];
    for (size_t i = 0; i < k_state_count; ++i)
        [states addObject:[NSString stringWithUTF8String:k_states[i].name]];

    CGFloat y = 566;
    g_panel_scene = [self panelPopup:content title:@"Scene"
                               items:@[@"Castle", @"Desert", @"Volcano", @"Orbit"]
                                   y:&y action:@selector(sceneChanged:)];
    g_panel_theme = [self panelPopup:content title:@"Theme" items:themes
                                   y:&y action:@selector(themeChanged:)];
    g_panel_layout = [self panelPopup:content title:@"Layout"
                                items:@[@"Drawer", @"Card"]
                                    y:&y action:@selector(layoutChanged:)];
    g_panel_lang = [self panelPopup:content title:@"Language"
                              items:@[@"English", @"中文"]
                                  y:&y action:@selector(languageChanged:)];
    g_panel_state = [self panelPopup:content title:@"State" items:states
                                   y:&y action:@selector(stateChanged:)];
    g_panel_pad = [self panelPopup:content title:@"Pad family"
                             items:@[@"Generic", @"Xbox", @"PlayStation", @"Switch"]
                                 y:&y action:@selector(padChanged:)];
    g_panel_anchor = [self panelPopup:content title:@"Toast anchor"
                                items:@[@"Top center", @"Top left", @"Top right",
                                        @"Bottom center", @"Bottom left", @"Bottom right"]
                                    y:&y action:@selector(anchorChanged:)];

    NSButton *rail = [[NSButton alloc] initWithFrame:NSMakeRect(16, y, 368, 24)];
    [rail setButtonType:NSButtonTypeSwitch];
    [rail setTitle:@"Rail action (quit)"];
    [rail setTarget:self];
    [rail setAction:@selector(railChanged:)];
    [content addSubview:rail];
    g_panel_rail = rail;
    [rail release];
    y -= 30;

    NSTextField *section = [self panelLabel:@"Theme tokens" x:16 y:y width:240];
    [section setFont:[NSFont boldSystemFontOfSize:12]];
    [content addSubview:section];
    y -= 26;

    for (int i = 0; i < PREVIEW_TOKEN_COUNT; ++i) {
        g_panel_tokens[i] = [self panelSlider:content
                                        title:[NSString stringWithUTF8String:k_token_desc[i].label]
                                        index:i y:&y];
    }

    NSTextField *accent_label = [self panelLabel:@"Accent" x:16 y:y width:110];
    [content addSubview:accent_label];
    NSColorWell *well = [[NSColorWell alloc] initWithFrame:NSMakeRect(130, y - 3, 44, 24)];
    [well setTarget:self];
    [well setAction:@selector(accentChanged:)];
    [well setContinuous:YES];
    [content addSubview:well];
    g_panel_accent = well;
    [well release];
    y -= 30;

    NSButton *reset = [NSButton buttonWithTitle:@"Reset tokens"
                                         target:self
                                         action:@selector(resetTokens:)];
    [reset setFrame:NSMakeRect(16, y, 140, 26)];
    [content addSubview:reset];
    y -= 30;

    [content release];

    if (g_win) {
        NSRect wf = g_win.frame;
        [g_panel setFrameTopLeftPoint:NSMakePoint(NSMaxX(wf) + 12.0, NSMaxY(wf))];
    }
    [self syncPanel];
}

- (void)syncPanel {
    if (!g_panel) return;
    if (g_state_idx < 0 || g_state_idx >= (int)k_state_count) g_state_idx = 0;
    if (!g_theme_ready) {
        preview_theme_fill(g_theme_idx, &g_theme);
        g_theme_ready = 1;
    }
    g_panel_syncing = 1;
    [g_panel_scene selectItemAtIndex:(NSInteger)g_scene];
    [g_panel_theme selectItemAtIndex:g_theme_idx];
    [g_panel_layout selectItemAtIndex:g_layout_preset == VELUM_LAYOUT_CARD_CENTER ? 1 : 0];
    [g_panel_lang selectItemAtIndex:velum_scenario_zh ? 1 : 0];
    [g_panel_state selectItemAtIndex:g_state_idx];
    [g_panel_pad selectItemAtIndex:(NSInteger)g_label_type];
    [g_panel_anchor selectItemAtIndex:(NSInteger)g_toast_anchor];
    [g_panel_rail setState:g_rail_action_opt ? NSControlStateValueOn : NSControlStateValueOff];
    for (int i = 0; i < PREVIEW_TOKEN_COUNT; ++i)
        [g_panel_tokens[i] setDoubleValue:(double)*theme_token_ptr(&g_theme, i)];
    [g_panel_accent setColor:[NSColor colorWithSRGBRed:(CGFloat)g_theme.accent.r
                                                  green:(CGFloat)g_theme.accent.g
                                                   blue:(CGFloat)g_theme.accent.b
                                                  alpha:(CGFloat)g_theme.accent.a]];
    g_panel_syncing = 0;
}

- (void)returnToPreview {
    if (!g_win) return;
    [g_win makeKeyAndOrderFront:nil];
    [g_win makeFirstResponder:g_win.contentView];
}

- (void)togglePanel:(id)sender {
    (void)sender;
    if (!g_panel) [self buildPanel];
    if ([g_panel isVisible]) {
        [g_panel orderOut:nil];
    } else {
        [self syncPanel];
        [g_panel orderFront:nil];
    }
}

- (void)sceneChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_scene = (velum_preview_scene_t)[g_panel_scene indexOfSelectedItem];
    if (g_game) {
        [g_game release];
        g_game = make_game_texture(g_dev, 1280, 720);
        g_rev++;
    }
    if (g_api && g_ui && g_api->lifecycle(g_ui) != VELUM_STATE_CLOSED) draw_once();
    [self returnToPreview];
}

- (void)themeChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_theme_idx = (int)[g_panel_theme indexOfSelectedItem];
    preview_theme_fill(g_theme_idx, &g_theme);
    g_theme_ready = 1;
    if (g_api && g_ui) g_api->set_theme(g_ui, &g_theme);
    [self syncPanel];
    [self returnToPreview];
}

- (void)layoutChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_layout_preset = [g_panel_layout indexOfSelectedItem] == 1
                    ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
    g_layout_flip = g_layout_preset == VELUM_LAYOUT_CARD_CENTER;
    interactive_rebuild();
    [self syncPanel];
    [self returnToPreview];
}

- (void)languageChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    velum_scenario_zh = [g_panel_lang indexOfSelectedItem] == 1;
    /* The popup is the two content languages, so picking one clears any --locale the session
     * started with: otherwise choosing English would still draw Japanese chrome. */
    g_locale = NULL;
    interactive_rebuild();
    [self syncPanel];
    [self returnToPreview];
}

- (void)stateChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_state_idx = (int)[g_panel_state indexOfSelectedItem];
    if (k_states[g_state_idx].case_name &&
        !strcmp(k_states[g_state_idx].case_name, "rail-focus")) {
        /* The rail-focus state is only meaningful with the rail action present. */
        g_rail_action_opt = 1;
    }
    interactive_rebuild();
    [self syncPanel];
    [self returnToPreview];
}

- (void)padChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_label_type = (velum_gamepad_type_t)[g_panel_pad indexOfSelectedItem];
    g_label_override_on = 1;
    g_label_override = g_label_type;
    if (g_api && g_ui) apply_interactive_chrome();
    [self returnToPreview];
}

- (void)anchorChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_toast_anchor = (velum_toast_anchor_t)[g_panel_anchor indexOfSelectedItem];
    if (g_api && g_ui) g_api->set_toast_anchor(g_ui, g_toast_anchor);
    [self returnToPreview];
}

- (void)railChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    g_rail_action_opt = [g_panel_rail state] == NSControlStateValueOn;
    if (g_api && g_ui) {
        if (g_rail_action_opt) apply_rail_action(g_api, g_ui, velum_scenario_zh);
        else g_api->set_rail_action(g_ui, NULL);
    }
    [self returnToPreview];
}

- (void)tokenChanged:(id)sender {
    if (g_panel_syncing) return;
    int idx = (int)[(NSSlider *)sender tag];
    if (idx < 0 || idx >= PREVIEW_TOKEN_COUNT) return;
    *theme_token_ptr(&g_theme, idx) = (float)[(NSSlider *)sender doubleValue];
    if (idx == 0) g_theme.flags |= VELUM_THEME_LITERAL_BACKDROP;
    if (idx == 1 || idx == 2) g_theme.flags |= VELUM_THEME_LITERAL_RADIUS;
    if (idx == 3) g_theme.flags |= VELUM_THEME_LITERAL_SHADOW;
    if (g_api && g_ui) g_api->set_theme(g_ui, &g_theme);
}

- (void)accentChanged:(id)sender {
    (void)sender;
    if (g_panel_syncing) return;
    NSColor *c = [[g_panel_accent color] colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
    if (!c) return;
    g_theme.accent.r = (float)[c redComponent];
    g_theme.accent.g = (float)[c greenComponent];
    g_theme.accent.b = (float)[c blueComponent];
    g_theme.accent.a = (float)[c alphaComponent];
    if (g_api && g_ui) g_api->set_theme(g_ui, &g_theme);
}

- (void)resetTokens:(id)sender {
    (void)sender;
    preview_theme_fill(g_theme_idx, &g_theme);
    g_theme_ready = 1;
    if (g_api && g_ui) g_api->set_theme(g_ui, &g_theme);
    [self syncPanel];
    [self returnToPreview];
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    (void)n;
    g_dev = MTLCreateSystemDefaultDevice();
    if (!g_dev) { fprintf(stderr, "velum preview: no Metal device\n"); [NSApp terminate:nil]; return; }
    g_q = [g_dev newCommandQueue];
    g_game = make_game_texture(g_dev, 1280, 720);

    NSRect frame = NSMakeRect(0, 0, 1280, 720);
    g_win = [[NSWindow alloc] initWithContentRect:frame
                                       styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                 NSWindowStyleMaskResizable
                                         backing:NSBackingStoreBuffered
                                           defer:NO];
    [g_win setTitle:@"VelumUI — preview · WASD/Enter · [ ] page"];
    /* The timer keeps a raw pointer to the window, so it must outlive every tick. */
    [g_win setReleasedWhenClosed:NO];
    g_win.delegate = self;
    VelumView *v = [[VelumView alloc] initWithFrame:frame];
    g_metal_layer = [[CAMetalLayer layer] retain];   /* +[CALayer layer] is autoreleased */
    g_metal_layer.device = g_dev;
    g_metal_layer.pixelFormat = MTLPixelFormatBGRA8Unorm_sRGB;
    g_metal_layer.framebufferOnly = NO;
    v.wantsLayer = YES;
    v.layer = g_metal_layer;
    g_win.contentView = v;
    [g_win makeKeyAndOrderFront:nil];
    [g_win makeFirstResponder:v];
    [v release];   /* the window retains its content view */
    [NSApp activateIgnoringOtherApps:YES];
    g_dpr = g_win.backingScaleFactor;

    g_api = velum_get_api(VELUM_API_VERSION);
    preview_theme_fill(g_theme_idx, &g_theme);
    g_theme_ready = 1;
    interactive_rebuild();

    /* Real controllers: one main-queue handler per profile, and the most recently used pad
     * wins. Notifications may arrive before the app has finished launching, so also pick up
     * whatever is already paired. */
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
    [nc addObserver:self selector:@selector(gamepadConnected:)
               name:GCControllerDidConnectNotification object:nil];
    [nc addObserver:self selector:@selector(gamepadDisconnected:)
               name:GCControllerDidDisconnectNotification object:nil];
    if (@available(macOS 11.0, *)) {
        [nc addObserver:self selector:@selector(gamepadBecameCurrent:)
                   name:GCControllerDidBecomeCurrentNotification object:nil];
    }
    /* Keep receiving pad input while the previewer is not frontmost (11.3 defaults this off). */
    if (@available(macOS 11.3, *)) GCController.shouldMonitorBackgroundEvents = YES;
    pad_attach(pad_pick_controller());   /* may be nil until the run loop runs; pad_poll retries */

    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    g_tb_numer = tb.numer ? tb.numer : 1;
    g_tb_denom = tb.denom ? tb.denom : 1;
    g_epoch_ns = g_now;
    g_epoch_host = mach_absolute_time();

    int linked = 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* CVDisplayLink is deprecated on macOS 15 in favour of NSView.displayLink, but it is the
     * widest-compatibility display link for this tool; keep it deliberately. */
    if (CVDisplayLinkCreateWithActiveCGDisplays(&g_link) == kCVReturnSuccess && g_link) {
        CVDisplayLinkSetOutputCallback(g_link, display_link_cb, NULL);
        if (CVDisplayLinkStart(g_link) == kCVReturnSuccess) {
            linked = 1;
        } else {
            CVDisplayLinkRelease(g_link);
            g_link = NULL;
        }
    }
#pragma clang diagnostic pop

    if (linked) {
        printf("velum preview: CVDisplayLink running%s%s\n",
               g_case ? " · case " : "", g_case ? g_case : "");
    } else {
        g_link = NULL;
        fprintf(stderr, "velum preview: CVDisplayLink unavailable; using a 60 Hz real-time timer\n");
        g_timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60.0 repeats:YES block:^(NSTimer *t) {
            (void)t;
            uint64_t host = mach_absolute_time();
            atomic_store(&g_latest_host, host);
            frame_on_main(host);
        }];
    }
    fflush(stdout);
}
/* GameController handlers are main-queue, and these notifications are normally posted there
 * too; hop explicitly so the held state is never touched from another thread. */
- (void)gamepadConnected:(NSNotification *)n {
    if (![NSThread isMainThread]) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self gamepadConnected:n]; });
        return;
    }
    (void)n;
    pad_attach(pad_pick_controller());
}

- (void)gamepadBecameCurrent:(NSNotification *)n {
    if (![NSThread isMainThread]) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self gamepadBecameCurrent:n]; });
        return;
    }
    GCController *ctl = (GCController *)n.object;
    if (ctl) pad_attach(ctl);
}

- (void)gamepadDisconnected:(NSNotification *)n {
    if (![NSThread isMainThread]) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self gamepadDisconnected:n]; });
        return;
    }
    GCController *gone = (GCController *)n.object;
    if (gone != g_pad_ctl) return;
    if (gone.extendedGamepad) gone.extendedGamepad.valueChangedHandler = nil;
    g_pad_ctl = NULL;
    GCController *next = pad_pick_controller();
    if (next == gone) next = nil;
    pad_attach(next);   /* clears the held bits and submits the release immediately */
}

- (BOOL)windowShouldClose:(NSWindow *)w {
    (void)w;
    if (!g_ui) return YES;
    if (!g_quit_after_close) {
        /* Let the menu play its close spring and quit from the frame callback once it is gone. */
        g_quit_after_close = 1;
        g_api->request_close(g_ui, g_now);
        return NO;
    }
    return YES;
}
- (void)applicationWillTerminate:(NSNotification *)n {
    (void)n;
    g_shutting_down = 1;
    if (g_link) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CVDisplayLinkStop(g_link);
        CVDisplayLinkRelease(g_link);
#pragma clang diagnostic pop
        g_link = NULL;
    }
    [g_timer invalidate];
    g_timer = nil;
    if (g_ui) { g_api->destroy(g_ui); g_ui = NULL; }
    [g_q release]; g_q = nil;
    [g_game release]; g_game = nil;
    [g_metal_layer release]; g_metal_layer = nil;
    [g_win release]; g_win = nil;
    [g_dev release]; g_dev = nil;
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { (void)a; return YES; }
@end

/* --------------------------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    opts_t o;
    memset(&o, 0, sizeof o);
    o.out = "build/snapshot.png";
    o.preset = "drawer";
    o.theme = "obsidian";
    o.scene = "castle";
    o.srgb = 1;
    o.pad_type = "auto";
    o.backend = "metal";
    o.vk_dynamic = 1;
    o.w = 2400;
    o.h = 1080;

    int headless = 0;
    const char *shots_file = NULL;
    const char *shots_target = NULL;
    const char *shots_out = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) o.out = argv[++i];
        else if (!strcmp(argv[i], "--preset") && i + 1 < argc) o.preset = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) o.theme = argv[++i];
        else if (!strcmp(argv[i], "--scene") && i + 1 < argc) o.scene = argv[++i];
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots_file = argv[++i];
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) shots_target = argv[++i];
        else if (!strcmp(argv[i], "--shots-out") && i + 1 < argc) shots_out = argv[++i];
        else if (!strcmp(argv[i], "--state") && i + 1 < argc) {
            const char *state_name = argv[++i];
            const state_def_t *state = state_find(state_name);
            if (!state) {
                fprintf(stderr, "velum preview: unknown --state '%s'\nstates: ", state_name);
                print_states(stderr);
                return 2;
            }
            o.state_name = state_name;
            state_apply(&o, state);
        }
        else if (!strcmp(argv[i], "--list-states")) {
            print_states(stdout);
            return 0;
        }
        else if (!strcmp(argv[i], "--font") && i + 1 < argc) o.font_path = argv[++i];
        else if (!strcmp(argv[i], "--lang") && i + 1 < argc) lang_split(argv[++i], &o.zh, &o.locale);
        else if (!strcmp(argv[i], "--locale") && i + 1 < argc) o.locale = argv[++i];
        else if (!strcmp(argv[i], "--srgb") && i + 1 < argc) o.srgb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--modal")) o.modal = 1;
        else if (!strcmp(argv[i], "--dropdown")) o.dropdown = 1;
        else if (!strcmp(argv[i], "--paged")) { o.paged = 1; velum_scenario_cheats_legacy = 1; }
        else if (!strcmp(argv[i], "--cheats-empty")) o.cheats_empty = 1;
        else if (!strcmp(argv[i], "--cheats-loaded")) o.cheats_loaded = 1;
        else if (!strcmp(argv[i], "--cheats-detail")) o.cheats_detail = 1;
        else if (!strcmp(argv[i], "--cheats-jump")) o.cheats_jump = 1;
        else if (!strcmp(argv[i], "--changed")) o.changed = 1;
        else if (!strcmp(argv[i], "--stepper")) o.stepper = 1;
        else if (!strcmp(argv[i], "--stepper-last")) o.stepper_last = 1;
        else if (!strcmp(argv[i], "--long-segmented")) o.long_segmented = 1;
        else if (!strcmp(argv[i], "--edge")) o.edge = 1;
        else if (!strcmp(argv[i], "--rail-action")) o.rail_action = 1;
        else if (!strcmp(argv[i], "--case") && i + 1 < argc) {
            o.case_name = argv[++i];
            o.edge = 1;
        }
        else if (!strcmp(argv[i], "--toast")) o.toast = 1;
        else if (!strcmp(argv[i], "--toast-stack")) { o.toast_stack = 1; o.toast = 0; }
        else if (!strcmp(argv[i], "--toast-combat")) { o.toast_combat = 1; o.toast = 0; }
        else if (!strcmp(argv[i], "--toast-anchor") && i + 1 < argc) o.toast_anchor = argv[++i];
        else if (!strcmp(argv[i], "--long")) o.long_labels = 1;
        else if ((!strcmp(argv[i], "--pad-type") || !strcmp(argv[i], "--type")) &&
                 i + 1 < argc) o.pad_type = argv[++i];
        else if (!strcmp(argv[i], "--pad-debug")) o.pad_debug = 1;
        else if (!strcmp(argv[i], "--pad-test")) o.pad_test = 1;
        else if (!strcmp(argv[i], "--pad-test-hold")) { o.pad_test = 1; o.pad_test_hold = 1; }
        else if (!strcmp(argv[i], "--backend") && i + 1 < argc) o.backend = argv[++i];
        else if (!strcmp(argv[i], "--vk-dynamic") && i + 1 < argc) o.vk_dynamic = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--flat") && i + 1 < argc) g_flat_background = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            char *s = argv[++i];
            char *x = strchr(s, 'x');
            if (x) { o.w = atoi(s); o.h = atoi(x + 1); }
        } else if (!strcmp(argv[i], "--help")) {
            printf("usage:\n"
                   "  interactive: %s [--edge] [--case CASE] [window options]\n"
                   "  headless:    %s --headless --out p.png [--case CASE] [options]\n"
                   "  --state NAME  menu state (--list-states prints every name)\n"
                   "  --shots FILE --target metal|vk|ft --shots-out DIR  render a shot manifest\n"
                   "options: --preset drawer|card --theme obsidian|slate|parchment|blackout|gunmetal|phosphor "
                   "--scene castle|desert|volcano|orbit --lang en|zh|zh-Hant|ja --locale TAG "
                   "--srgb 0|1 --modal --dropdown --paged --changed --stepper "
                   "--stepper-last --long-segmented --toast --long --size WxH\n"
                   "  --font PATH  optional primary face file (falls back to the platform chain)\n"
                   "  --toast-stack  four staggered notices, one of each tone\n"
                   "  --toast-combat two notices over a closed menu (the combat case)\n"
                   "  --toast-anchor top-center (default) | top-left | top-right | "
                   "bottom-center | bottom-left | bottom-right\n"
                   "  --cheats-empty | --cheats-loaded | --cheats-detail | --cheats-jump"
                   "  page 3's cheat-file states\n"
                   "  --pad-type auto|generic|xbox|playstation|switch  hint labels only\n"
                   "  --backend metal|vulkan  which renderer writes the PNG (default metal)\n"
                   "  --vk-dynamic 0|1        ask Vulkan for VK_KHR_dynamic_rendering (default 1)\n"
                   "  --pad-debug print controller connection, buttons, triggers and sticks\n"
                   "  --pad-test  open the controller test surface "
                   "(--pad-test-hold: mid hold-to-exit)\n"
                   "  --edge      append the Edge cases page (index 5)\n"
                   "  --case NAME imply --edge and jump straight to that scenario "
                   "(interactive window and headless snapshot alike)\n"
                   "cases:", argv[0], argv[0]);
            for (size_t ci = 0; ci < sizeof k_cases / sizeof k_cases[0]; ++ci)
                printf(" %s", k_cases[ci]);
            printf("\n"
                   "  note: long-value/long-overlay stop before the 0.7 s dwell; "
                   "long-ticker/long-value-ticker scroll\n"
                   "keys: WASD/arrows move, Enter select, Esc back, R reset, Q/E category, "
                   "[ ] page (L2/R2), M close, Tab theme, T layout, 1-4 toast tone, "
                   "5 toast anchor\n");
            return 0;
        }
    }

    int scene_idx = velum_preview_scene_from_name(o.scene);
    if (scene_idx < 0) {
        fprintf(stderr, "velum preview: unknown --scene '%s' (castle|desert|volcano|orbit)\n",
                o.scene);
        return 2;
    }
    g_scene = (velum_preview_scene_t)scene_idx;

    if (o.case_name && !case_known(o.case_name)) {
        fprintf(stderr, "velum preview: unknown case '%s'\navailable cases:\n", o.case_name);
        for (size_t ci = 0; ci < sizeof k_cases / sizeof k_cases[0]; ++ci)
            fprintf(stderr, "  %s\n", k_cases[ci]);
        return 2;
    }

    velum_gamepad_type_t label_type = VELUM_GAMEPAD_GENERIC;
    int label_mode = parse_label_type(o.pad_type, &label_type);
    if (label_mode < 0) {
        fprintf(stderr, "velum preview: unknown --pad-type '%s' "
                        "(auto|generic|xbox|playstation|switch)\n", o.pad_type);
        return 2;
    }
    velum_toast_anchor_t toast_anchor = VELUM_TOAST_ANCHOR_TOP_CENTER;
    if (parse_toast_anchor(o.toast_anchor, &toast_anchor) < 0) {
        fprintf(stderr, "velum preview: unknown --toast-anchor '%s' (top-center|top-left|"
                        "top-right|bottom-center|bottom-left|bottom-right)\n", o.toast_anchor);
        return 2;
    }

    if (shots_file) {
        if (!shots_target || !shots_out) {
            fprintf(stderr, "velum preview: --shots needs --target metal|vk|ft and --shots-out DIR\n");
            return 2;
        }
        char target = 0;
        if (!strcmp(shots_target, "metal")) target = 'm';
        else if (!strcmp(shots_target, "vk") || !strcmp(shots_target, "vulkan")) target = 'v';
        else if (!strcmp(shots_target, "ft")) target = 'f';
        else {
            fprintf(stderr, "velum preview: unknown --target '%s' (metal|vk|ft)\n", shots_target);
            return 2;
        }
        return run_shots(shots_file, target, shots_out);
    }

    if (headless) return run_headless(&o);

    @autoreleasepool {
        g_case = o.case_name;
        g_rail_action_opt = o.rail_action;
        velum_scenario_edge = (o.edge || o.case_name != NULL) ? 1 : 0;
        velum_scenario_zh = o.zh;
        g_locale = o.locale;
        g_theme_idx = theme_idx_from_name(o.theme);
        g_layout_preset = (o.preset && !strcmp(o.preset, "card"))
                        ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
        g_layout_flip = g_layout_preset == VELUM_LAYOUT_CARD_CENTER;
        g_state_idx = 0;
        if (o.state_name) {
            const state_def_t *st = state_find(o.state_name);
            if (st) g_state_idx = (int)(st - k_states);
        } else if (o.case_name) {
            for (size_t si = 0; si < k_state_count; ++si)
                if (k_states[si].case_name && !strcmp(k_states[si].case_name, o.case_name)) {
                    g_state_idx = (int)si;
                    break;
                }
        } else if (o.edge) {
            for (size_t si = 0; si < k_state_count; ++si)
                if (!strcmp(k_states[si].name, "edge")) { g_state_idx = (int)si; break; }
        }
        g_font_path = o.font_path;
        g_toast_anchor = toast_anchor;
        g_de = o.long_labels;
        if (o.long_labels) velum_scenario_long_labels = "Bildwiederholungsrate und vertikale Synchronisation";
        g_pad_debug = o.pad_debug;
        if (label_mode == 1) {
            g_label_override_on = 1;
            g_label_override = label_type;
            g_label_type = label_type;
        }
        velum_scenario_build();
        printf("velum preview: keys  WASD/arrows move, Enter select, Esc back, R reset, "
               "Q/E category, [ ] page, M close, Tab theme, T layout, 1-4 toast, 5 anchor%s%s\n",
               g_case ? " · case " : "", g_case ? g_case : "");
        fflush(stdout);
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        VelumApp *delegate = [[VelumApp alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}