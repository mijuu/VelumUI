/* macOS previewer.
 *
 * Two modes:
 *   ./build/velum_preview                       interactive window (keyboard/mouse)
 *   ./build/velum_preview --headless --out x.png [options]
 *
 * The backdrop is a procedurally generated pseudo-game frame, deliberately 16:9 inside a wider
 * target so the aspect-cover ambient fill and the safe-area layout are both exercised. */

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdatomic.h>
#include <mach/mach_time.h>

#include "velum.h"

/* ---------------------------------------------------------------------------------------------
 * Procedural "game frame"
 * ------------------------------------------------------------------------------------------- */

static void make_game_frame(uint8_t *px, int w, int h) {
    for (int y = 0; y < h; ++y) {
        float v = (float)y / (float)(h > 1 ? h - 1 : 1);
        for (int x = 0; x < w; ++x) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);

            /* Sky: deep teal to warm horizon. */
            float sky = powf(v, 1.35f);
            float r = 14.0f + 150.0f * sky * sky;
            float g = 26.0f + 96.0f * sky * sky;
            float b = 46.0f + 40.0f * (1.0f - sky);

            /* Sun glow near the horizon. */
            float dx = (u - 0.68f) * 1.7f, dy = (v - 0.52f) * 1.1f;
            float d = sqrtf(dx * dx + dy * dy);
            float glow = expf(-d * d * 26.0f);
            r += 210.0f * glow; g += 150.0f * glow; b += 70.0f * glow;

            /* Distant ridges. */
            float ridge = 0.50f + 0.055f * sinf(u * 9.0f + 0.7f) + 0.028f * sinf(u * 23.0f + 2.1f);
            if (v > ridge) {
                float depth = (v - ridge) * 3.4f;
                float shade = 0.42f + 0.30f * depth;
                r = 10.0f + 26.0f * shade;
                g = 18.0f + 34.0f * shade;
                b = 30.0f + 46.0f * shade;
            }

            /* A second, nearer ridge. */
            float ridge2 = 0.62f + 0.045f * sinf(u * 6.0f + 3.4f);
            if (v > ridge2) {
                float depth = (v - ridge2) * 4.0f;
                r = 8.0f + 12.0f * depth;
                g = 13.0f + 15.0f * depth;
                b = 22.0f + 18.0f * depth;
            }

            /* Perspective grid floor. */
            if (v > 0.70f) {
                float fy = (v - 0.70f) / 0.30f;
                float z = 1.0f / (fy + 0.06f);
                float gx = fabsf(fmodf(u * 26.0f * z, 1.0f) - 0.5f);
                float gz = fabsf(fmodf(z * 6.0f, 1.0f) - 0.5f);
                float line = fminf(gx, gz);
                float aa = 0.045f;
                float lum = 1.0f - fminf(line / aa, 1.0f);
                r += 90.0f * lum * (0.3f + 0.7f * (1.0f - fy));
                g += 190.0f * lum * (0.3f + 0.7f * (1.0f - fy));
                b += 210.0f * lum * (0.3f + 0.7f * (1.0f - fy));
            }

            /* Two floating blocks, so the blur has edges to soften. */
            for (int k = 0; k < 2; ++k) {
                float bx = k ? 0.80f : 0.20f;
                float by = k ? 0.60f : 0.44f;
                float bw = 0.085f, bh = 0.16f;
                if (fabsf(u - bx) < bw && fabsf(v - by) < bh) {
                    float t = (v - (by - bh)) / (2.0f * bh);
                    r = k ? 200.0f - 90.0f * t : 40.0f + 40.0f * t;
                    g = k ? 90.0f + 40.0f * t : 180.0f - 60.0f * t;
                    b = k ? 60.0f + 30.0f * t : 210.0f - 40.0f * t;
                }
            }

            uint8_t *p = px + ((size_t)y * w + x) * 4;
            p[0] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            p[1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            p[2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
            p[3] = 255;
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Schema: a realistic bilingual ported-game settings tree
 * ------------------------------------------------------------------------------------------- */

static const char *const k_lang[]   = { "System", "English", "中文", "日本語" };
static const char *const k_res[]    = { "720p", "1080p", "1440p", "Native" };
static const char *const k_res_long_en[] = { "Performance (30 fps)", "Balanced (40 fps)",
                                             "Quality (60 fps)", "Unlocked" };
static const char *const k_res_long_zh[] = { "性能优先（30 帧）", "均衡（40 帧）",
                                             "画质优先（60 帧）", "解锁帧率" };
static const char *const k_filter[] = { "Nearest", "Bilinear", "Bicubic (FSR)", "Lanczos", "SGSR 1.0" };
static const char *const k_pad[]    = { "Auto", "Nintendo", "Xbox", "PlayStation" };
static const char *const k_fps[]    = { "30", "40", "60", "Unlocked" };
static const char *const k_cheats[] = { "Infinite health", "Infinite stamina", "Max rupees",
                                        "No clip", "60 fps patch" };

/* Edge-case page: long values, paging, single option, disabled, long chrome. */
static const char *const k_edge_paged_en[] = {
    "Adaptive vertical sync", "High precision sampling", "Temporal upscaling",
    "Low latency mode", "Frame pacing assist", "Shader cache warmup",
    "Background streaming", "Input prediction", "Legacy renderer"
};
static const char *const k_edge_paged_zh[] = {
    "自适应垂直同步", "高精度采样", "时域超分", "低延迟模式", "帧节奏辅助",
    "着色器缓存预热", "后台流式加载", "输入预测", "兼容渲染器"
};
static const char *const k_edge_auto_en[] = {
    "Auto (recommended)", "Performance", "Balanced", "Quality", "Native",
    "Cinematic 24", "High frame rate", "Battery saver", "Custom profile A", "Custom profile B"
};
static const char *const k_edge_auto_zh[] = {
    "自动（推荐）", "性能", "均衡", "画质", "原生",
    "电影 24 帧", "高帧率", "省电", "自定义方案 A", "自定义方案 B"
};
static const char *const k_edge_long_en[] = {
    "Ultra Performance (Unlocked frame rate with forced vertical sync, experimental)",
    "Balanced (Dynamic resolution, 40-60 fps)",
    "Cinematic (Native resolution, 24 fps)",
    "Low Power (Battery saver, 30 fps)"
};
static const char *const k_edge_long_zh[] = {
    "极致性能（解锁帧率并强制垂直同步，仅在实验性模式下可用）",
    "均衡（动态分辨率，40–60 帧）",
    "电影（原生分辨率，24 帧）",
    "省电（电池模式，30 帧）"
};
static const char *const k_edge_seg_en[] = {
    "Performance+ (30 fps)", "Balanced (40-60 fps)", "Cinematic (24 fps)", "Unlocked (uncapped)"
};
static const char *const k_edge_seg_zh[] = {
    "性能增强（30 帧）", "均衡（40–60 帧）", "电影（24 帧）", "解锁（不限帧率）"
};
static const char *const k_edge_single_en[] = { "Only choice" };
static const char *const k_edge_single_zh[] = { "唯一选项" };
static const char *const k_edge_filter_en[] = { "Nearest", "Bilinear", "Bicubic (FSR)",
                                                "Lanczos" };
static const char *const k_edge_filter_zh[] = { "最近邻", "双线性", "双三次（FSR）", "Lanczos" };

typedef struct { const char *en, *zh; } str2;

static str2 S(const char *en, const char *zh) { str2 s = { en, zh }; return s; }

static int g_zh = 0;
static const char *g_long_labels = NULL;
static int g_long_segmented = 0;    /* demo long SEGMENTED options that must collapse */
static int g_edge = 0;              /* append the edge-case page (page index 5) */
static int g_flat_background = -1;   /* -1 = procedural frame, 0..255 = flat grey */
static const char *T(str2 s) { return g_zh ? s.zh : s.en; }

static velum_item_t g_items[6][8];
static velum_page_t g_pages[6];
static velum_schema_t g_schema;
static int g_item_n[6];

static velum_item_t *add_item(int page, const char *id, str2 label, velum_item_kind_t kind) {
    velum_item_t *it = &g_items[page][g_item_n[page]++];
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = T(label);
    it->kind = kind;
    it->focusable = 1;
    return it;
}

static void build_schema(void) {
    memset(g_items, 0, sizeof g_items);
    memset(g_pages, 0, sizeof g_pages);
    memset(g_item_n, 0, sizeof g_item_n);

    /* Page 0: Graphics */
    {
        velum_item_t *it;
        it = add_item(0, "gfx_mode", S("Graphics Mode", "画面模式"), VELUM_ITEM_SEGMENTED);
        it->options = g_long_segmented ? (g_zh ? k_res_long_zh : k_res_long_en) : k_res;
        it->option_count = 4; it->value.i = 1;
        it->default_value.i = 1; it->has_default = 1;
        it->apply_mode = VELUM_APPLY_RESTART_REQUIRED;

        it = add_item(0, "sr", S("Super Resolution", "超级分辨率"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;
        if (g_long_labels) it->label = g_long_labels;

        it = add_item(0, "sharp", S("Sharpness", "锐度"), VELUM_ITEM_SLIDER);
        it->value.f = 55.0f; it->default_value.f = 55.0f; it->has_default = 1;
        it->min_f = 0.0f; it->max_f = 100.0f; it->step_f = 5.0f;
        it->visible_if_id = "sr"; it->visible_if_int = 1;

        it = add_item(0, "filter", S("Scaling Filter", "缩放滤镜"), VELUM_ITEM_DROPDOWN);
        it->options = k_filter; it->option_count = 5; it->value.i = 4;
        it->default_value.i = 4; it->has_default = 1;

        it = add_item(0, "blur", S("Menu Blur", "菜单模糊"), VELUM_ITEM_SLIDER);
        it->value.f = 70.0f; it->default_value.f = 70.0f; it->has_default = 1;
        it->min_f = 0.0f; it->max_f = 100.0f; it->step_f = 10.0f;
    }

    /* Page 1: Performance */
    {
        velum_item_t *it;
        it = add_item(1, "fps", S("Frame Rate", "帧率"), VELUM_ITEM_SEGMENTED);
        it->options = k_fps; it->option_count = 4; it->value.i = 2;
        it->default_value.i = 2; it->has_default = 1;

        it = add_item(1, "gov", S("Adaptive Governor", "自适应调度"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;

        it = add_item(1, "dyn", S("Dynamic Resolution", "动态分辨率"), VELUM_ITEM_SWITCH);
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;
        it->apply_mode = VELUM_APPLY_RESTART_REQUIRED;

        /* A German label longer than the label column: proves the ellipsis truncation. */
        if (g_long_labels) {
            it = add_item(1, "vsync", S("Vertical Synchronisation", "垂直同步"),
                          VELUM_ITEM_SWITCH);
            it->label = g_long_labels;
            it->value.i = 1; it->default_value.i = 1; it->has_default = 1;
        }

        it = add_item(1, "turbo", S("GPU Turbo", "GPU 加速"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;
    }

    /* Page 2: Gamepad */
    {
        velum_item_t *it;
        it = add_item(2, "pad", S("Button Layout", "按键布局"), VELUM_ITEM_DROPDOWN);
        it->options = k_pad; it->option_count = 4; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(2, "gamepad", S("On-screen Gamepad", "虚拟手柄"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;

        it = add_item(2, "opacity", S("Gamepad Opacity", "手柄透明度"), VELUM_ITEM_SLIDER);
        it->value.f = 55.0f; it->default_value.f = 55.0f; it->has_default = 1;
        it->min_f = 20.0f; it->max_f = 80.0f; it->step_f = 5.0f;

        it = add_item(2, "haptic", S("Haptics", "振动"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;
    }

    /* Page 3: Cheats */
    {
        velum_item_t *it;
        it = add_item(3, "cheat", S("Active Cheat", "当前金手指"), VELUM_ITEM_PAGED_LIST);
        it->options = k_cheats; it->option_count = 5; it->value.i = 0;
        it->page_size = 3;

        it = add_item(3, "import", S("Import Cheat File", "导入金手指文件"), VELUM_ITEM_ROW);
        it->right_badge = ".txt";

        it = add_item(3, "clear", S("Clear All Cheats", "清除所有金手指"), VELUM_ITEM_ROW);
        it->confirm_title = T(S("Clear all cheats?", "清除所有金手指？"));
        it->confirm_body = T(S("This cannot be undone.", "此操作无法撤销。"));
        it->confirm_destructive = 1;
    }

    /* Page 4: System */
    {
        velum_item_t *it;
        it = add_item(4, "lang", S("Language", "语言"), VELUM_ITEM_DROPDOWN);
        it->options = k_lang; it->option_count = 4; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(4, "reset", S("Reset All Settings", "重置所有设置"), VELUM_ITEM_ROW);
        it->confirm_title = T(S("Reset all settings?", "重置所有设置？"));
        it->confirm_body = T(S("All settings will return to their defaults.",
                              "所有设置将恢复为默认值。"));
        it->confirm_destructive = 1;
        /* --long swaps in a body that cannot fit one line, to prove the wrapping. */
        if (g_long_labels) {
            it->confirm_title = "Reset all settings?";
            it->confirm_body = "Every graphics, performance and gamepad setting will return "
                               "to its default value. Imported cheat files are kept. "
                               "This cannot be undone.";
        }

        it = add_item(4, "about", S("About", "关于"), VELUM_ITEM_ROW);
        it->right_badge = "v0.1";
    }

    /* Page 5: Edge cases — only when the caller opts in. */
    if (g_edge) {
        velum_item_t *it;
        it = add_item(5, "edge_paged", S("Paged List", "分页列表"), VELUM_ITEM_PAGED_LIST);
        it->options = g_zh ? k_edge_paged_zh : k_edge_paged_en;
        it->option_count = 9; it->page_size = 4; it->value.i = 8;
        it->default_value.i = 8; it->has_default = 1;

        it = add_item(5, "edge_auto", S("Auto-paged List", "自动分页列表"),
                      VELUM_ITEM_DROPDOWN);
        it->options = g_zh ? k_edge_auto_zh : k_edge_auto_en;
        it->option_count = 10; it->value.i = 9;
        it->default_value.i = 9; it->has_default = 1;

        it = add_item(5, "edge_long", S("Long Values", "长选项"), VELUM_ITEM_DROPDOWN);
        it->options = g_zh ? k_edge_long_zh : k_edge_long_en;
        it->option_count = 4; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_seg", S("Long Segmented", "长分段"), VELUM_ITEM_SEGMENTED);
        it->options = g_zh ? k_edge_seg_zh : k_edge_seg_en;
        it->option_count = 4; it->value.i = 1;
        it->default_value.i = 1; it->has_default = 1;

        it = add_item(5, "edge_single", S("Single Option", "单一选项"), VELUM_ITEM_DROPDOWN);
        it->options = g_zh ? k_edge_single_zh : k_edge_single_en;
        it->option_count = 1; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_disabled", S("Disabled Row", "禁用行"), VELUM_ITEM_DROPDOWN);
        it->options = g_zh ? k_edge_filter_zh : k_edge_filter_en;
        it->option_count = 4; it->value.i = 1; it->disabled = 1;

        it = add_item(5, "edge_label", S("Experimental async compute pipeline",
                                         "实验性异步计算管线"), VELUM_ITEM_SWITCH);
        it->subtitle = T(S("Requires a full game restart; may increase power draw on handhelds.",
                           "需要完全重启游戏；在掌机模式下可能增加功耗。"));
        it->apply_mode = VELUM_APPLY_RESTART_REQUIRED;
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_confirm", S("Reset experimental settings", "重置实验性设置"),
                      VELUM_ITEM_ROW);
        it->confirm_title = T(S("Reset every experimental and performance setting?",
                                "重置所有实验性与性能设置？"));
        it->confirm_body = T(S(
            "Graphics, performance and gamepad options will return to their defaults. "
            "Imported cheat files are kept, and no save data is touched. "
            "This cannot be undone.",
            "画质、性能与手柄选项都将恢复默认值。已导入的金手指文件会保留，存档不会受到影响。"
            "此操作无法撤销。"));
        it->confirm_destructive = 1;
    }

    static str2 titles[6] = { { "Graphics", "画面" }, { "Performance", "性能" },
                              { "Gamepad", "手柄" }, { "Cheats", "金手指" },
                              { "System", "系统" }, { "Edge cases", "边界" } };
    static const char *const glyphs[6] = { "◈", "◐", "⊕", "✦", "≡", "◇" };

    int pages = g_edge ? 6 : 5;
    for (int p = 0; p < pages; ++p) {
        g_pages[p].struct_size = (uint32_t)sizeof g_pages[p];
        g_pages[p].id = titles[p].en;
        g_pages[p].title = g_zh ? titles[p].zh : titles[p].en;
        g_pages[p].glyph = glyphs[p];
        g_pages[p].items = g_items[p];
        g_pages[p].item_count = (uint32_t)g_item_n[p];
    }

    memset(&g_schema, 0, sizeof g_schema);
    g_schema.struct_size = (uint32_t)sizeof g_schema;
    g_schema.game_title = g_zh ? "塞尔达传说 王国之泪" : "Tears of the Kingdom";
    g_schema.subtitle = g_zh ? "1080p · 60 fps · 构建 2026.12" : "1080p · 60 fps · build 2026.12";
    g_schema.pages = g_pages;
    g_schema.page_count = (uint32_t)pages;
}

/* ---------------------------------------------------------------------------------------------
 * Rendering a frame
 * ------------------------------------------------------------------------------------------- */

typedef struct {
    id<MTLDevice> dev;
    id<MTLTexture> backdrop;
    int gw, gh;
} scene_t;

static id<MTLTexture> make_game_texture(id<MTLDevice> dev, int w, int h) {
    MTLTextureDescriptor *d = [[MTLTextureDescriptor alloc] init];
    d.pixelFormat = MTLPixelFormatRGBA8Unorm_sRGB;
    d.width = (NSUInteger)w; d.height = (NSUInteger)h;
    d.usage = MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    [d release];
    if (!t) return nil;

    uint8_t *px = (uint8_t *)malloc((size_t)w * h * 4);
    if (!px) return t;
    make_game_frame(px, w, h);
    /* A flat backdrop isolates the composited contrast from the frame's own gradients. */
    if (g_flat_background >= 0) {
        uint8_t v = (uint8_t)g_flat_background;
        for (size_t i = 0; i < (size_t)w * h; ++i) {
            px[i * 4 + 0] = v; px[i * 4 + 1] = v;
            px[i * 4 + 2] = v; px[i * 4 + 3] = 255;
        }
    }
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0
           withBytes:px bytesPerRow:(NSUInteger)w * 4];
    free(px);
    return t;
}

static void write_png(id<MTLTexture> tex, const char *path) {
    NSUInteger w = tex.width, h = tex.height;
    NSUInteger row = w * 4;
    uint8_t *px = (uint8_t *)malloc(row * h);
    if (!px) return;
    [tex getBytes:px bytesPerRow:row fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];

    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px, w, h, 8, row, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    if (!ctx) { free(px); return; }
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!img) { free(px); return; }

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
    free(px);
}

/* ---------------------------------------------------------------------------------------------
 * Headless snapshots
 * ------------------------------------------------------------------------------------------- */

typedef struct {
    const char *out;
    const char *preset;
    const char *theme;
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
    const char *case_name;
    int toast;
    int long_labels;
    int w, h;
} opts_t;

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

/* Headless edge cases. Each navigates to the Edge page (index 5), focuses a row, optionally
 * changes a value and/or opens its overlay, then settles. */
static const char *const k_cases[] = {
    "paged-mid", "paged-last", "autopage-first", "autopage-last",
    "long-value", "long-overlay", "long-ticker", "long-value-ticker", "long-seg", "single",
    "disabled", "long-label", "long-confirm"
};

static int case_known(const char *name) {
    if (!name) return 1;
    for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; ++i)
        if (strcmp(name, k_cases[i]) == 0) return 1;
    return 0;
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
    }

    press_n(api, ui, now, VELUM_BTN_R1, 5);   /* page index 5: Edge cases */
    if (id) set_value_i(api, ui, id, val);
    press_n(api, ui, now, VELUM_BTN_DOWN, row);
    if (open) press_btn(api, ui, now, VELUM_BTN_A);
    /* The two ticker demos wait past the 0.7 s dwell so the scroll offset is visible. */
    settle_frames(api, ui, now, (!strcmp(cn, "long-ticker") ||
                                 !strcmp(cn, "long-value-ticker")) ? 120 : 30);
}

static int run_headless(const opts_t *o) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) { fprintf(stderr, "velum preview: no Metal device\n"); return 1; }

        g_zh = o->zh;
        if (o->long_labels) g_long_labels = "Bildwiederholungsrate und vertikale Synchronisation";
        g_long_segmented = o->long_segmented;
        g_edge = (o->edge || o->case_name != NULL) ? 1 : 0;
        build_schema();

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_METAL;
        cfg.layout_preset = (o->preset && strcmp(o->preset, "card") == 0)
                                ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
        cfg.theme_preset = (o->theme && strcmp(o->theme, "slate") == 0)
                               ? VELUM_THEME_HORIZON_SLATE : VELUM_THEME_CONSOLE_OBSIDIAN;
        cfg.be.mtl.device = (void *)dev;
        cfg.user_scale = 0;
        cfg.locale = o->zh ? "zh-Hans" : "en";
        VELUM_INIT_STRUCT(&cfg.strings);
        if (o->zh) {
            cfg.strings.hint_select   = "A  选择";
            cfg.strings.hint_back     = "B  返回";
            cfg.strings.hint_reset    = "X  重置";
            cfg.strings.hint_category = "L1 / R1  分类";
            cfg.strings.cancel        = "取消";
            cfg.strings.confirm       = "确认";
            cfg.strings.restart_badge = "需重启";
            cfg.strings.settings_title = "设置";
            cfg.strings.confirm_title  = "确认";
            cfg.strings.reset_to_default = "已重置为默认值";
            cfg.strings.hint_page     = "← / →  翻页";
        } else if (o->long_labels) {
            cfg.strings.hint_select   = "A  Auswählen";
            cfg.strings.hint_back     = "B  Zurück";
            cfg.strings.hint_reset    = "X  Zurücksetzen";
            cfg.strings.hint_category = "L1 / R1  Kategorie";
            cfg.strings.cancel        = "Abbrechen";
            cfg.strings.confirm       = "Bestätigen";
            cfg.strings.restart_badge = "NEUSTART";
            cfg.strings.settings_title = "Einstellungen";
            cfg.strings.reset_to_default = "Auf Standard zurückgesetzt";
            cfg.strings.hint_page     = "← / →  Seite";
        }

        const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
        velum_context_t *ui = api->create(&cfg);
        if (!ui) { fprintf(stderr, "velum preview: context creation failed\n"); return 1; }
        api->set_schema(ui, &g_schema);

        int W = o->w, H = o->h;

        MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
        td.pixelFormat = o->srgb ? MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm;
        td.width = (NSUInteger)W; td.height = (NSUInteger)H;
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> target = [dev newTextureWithDescriptor:td];
        [td release];

        id<MTLTexture> game = make_game_texture(dev, 1280, 720);
        id<MTLCommandQueue> q = [dev newCommandQueue];

        int64_t now = 1000000000ll;
        api->open(ui, now);

        /* Settle the open spring, then optionally open an overlay. */
        for (int i = 0; i < 120; ++i) {
            now += 8000000ll;
            (void)api->want_frame(ui, now);
        }

        if (o->modal) {
            /* Page 0 -> 4 (System), then row 0 -> 1 (Reset All Settings), then open it. */
            press_btn(api, ui, &now, VELUM_BTN_L1);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 30; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->dropdown) {
            /* sr is on, so "sharp" is visible: row 0 -> 3 is Scaling Filter. */
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 30; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->paged) {
            /* Page 0 -> 3 (Cheats); focus is row 0, the PAGED_LIST. */
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_R1);
            press_btn(api, ui, &now, VELUM_BTN_A);
            for (int i = 0; i < 30; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->changed) {
            /* Change the focused restart-required row so the badge has state to show. */
            press_btn(api, ui, &now, VELUM_BTN_RIGHT);
            for (int i = 0; i < 30; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        } else if (o->stepper || o->stepper_last) {
            /* Focus the Scaling Filter row without pressing A, so the stepper is visible. */
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            press_btn(api, ui, &now, VELUM_BTN_DOWN);
            velum_value_t v;
            memset(&v, 0, sizeof v);
            v.i = o->stepper_last ? 4 : 2;
            api->set_value(ui, "filter", &v);
            for (int i = 0; i < 30; ++i) { now += 8000000ll; (void)api->want_frame(ui, now); }
        }

        if (o->case_name) run_case(api, ui, &now, o->case_name);

        if (o->toast)
            api->post_toast(ui, g_zh ? "已导入金手指文件：5 项"
                                        : "Cheat file imported: 5 cheats", 0, 4000);

        velum_frame_t f;
        VELUM_INIT_STRUCT(&f);
        f.width = (uint32_t)W;
        f.height = (uint32_t)H;
        f.dpi = 320.0f;
        f.safe_insets[0] = 0.0f; f.safe_insets[1] = 0.0f;
        f.safe_insets[2] = 0.0f; f.safe_insets[3] = 0.0f;
        if (W > H * 2) {                       /* a 20:9 phone: a camera cutout on the left */
            f.safe_insets[0] = 64.0f;
        }
        f.target_is_srgb = o->srgb ? 1 : 0;
        f.backdrop_uv_rect[0] = 0.0f; f.backdrop_uv_rect[1] = 0.0f;
        f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
        f.backdrop_revision = 1;
        f.be.mtl.backdrop_texture = (void *)game;

        /* Two passes: the first warms the glyph atlas and blur cache, the second is the snapshot. */
        for (int pass = 0; pass < 2; ++pass) {
            id<MTLCommandBuffer> cb = [q commandBuffer];
            f.be.mtl.cmd_buffer = (void *)cb;
            f.be.mtl.target_texture = (void *)target;
            api->render(ui, now, &f);
            [cb commit];
            [cb waitUntilCompleted];
        }

        write_png(target, o->out);
        printf("wrote %s (%dx%d)\n", o->out, W, H);

        api->destroy(ui);
        [q release];
        [game release];
        [target release];
    }
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Interactive mode
 * ------------------------------------------------------------------------------------------- */

@interface VelumView : NSView
@end

@interface VelumApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

static velum_context_t *g_ui;
static const velum_api_t *g_api;
static id<MTLDevice> g_dev;
static int g_theme_flip = 0;
static int g_layout_flip = 0;
static velum_layout_preset_t g_layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
static id<MTLCommandQueue> g_q;
static id<MTLTexture> g_game;
static float g_dpr = 1.0f;
static uint32_t g_btn = 0;
static int64_t g_now = 0;          /* monotonic ns used by input and the case runner */
static uint32_t g_rev = 1;
static NSWindow *g_win;
static CAMetalLayer *g_metal_layer;
static CVDisplayLinkRef g_link = NULL;
static NSTimer *g_timer = NULL;    /* fallback only when CVDisplayLink is unavailable */
static int g_quit_after_close = 0;
static int g_shutting_down = 0;
static const char *g_case = NULL;   /* interactive: scenario to apply after open */

/* Real time base: g_epoch_ns at g_epoch_host (mach absolute). The case runner anchors the epoch
 * after its synthetic setup, so the first display-linked frame continues the same timeline. */
static int64_t g_epoch_ns = 0;
static uint64_t g_epoch_host = 0;
static uint32_t g_tb_numer = 1, g_tb_denom = 1;
static _Atomic(uint64_t) g_latest_host;
static _Atomic(int) g_frame_queued;

static void push_buttons(uint32_t b) {
    velum_gamepad_t p; VELUM_INIT_STRUCT(&p);
    p.buttons = b;
    g_api->submit_gamepad(g_ui, &p, g_now);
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

/* Runs on the main thread from a display-link frame (coalesced to at most one pending task). */
static void frame_on_main(uint64_t host) {
    if (g_shutting_down || !g_win || !g_ui || !g_metal_layer) return;
    g_now = interactive_time(host);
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

@implementation VelumView
- (BOOL)acceptsFirstResponder { return YES; }
- (void)keyDown:(NSEvent *)e {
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
        case '\t': {
            /* Runtime theme swap: page, focus, overlay and toast all survive. */
            g_theme_flip = !g_theme_flip;
            velum_theme_t t;
            g_api->theme_preset(&t, g_theme_flip ? VELUM_THEME_HORIZON_SLATE
                                                 : VELUM_THEME_CONSOLE_OBSIDIAN);
            g_api->set_theme(g_ui, &t);
            return;
        }
        case 't': {
            /* Runtime layout swap: switch preset and keep the session state. */
            g_layout_flip = !g_layout_flip;
            g_layout_preset = g_layout_flip ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
            g_api->destroy(g_ui);
            velum_config_t cfg; VELUM_INIT_STRUCT(&cfg);
            cfg.backend = VELUM_BACKEND_METAL;
            cfg.theme_preset = g_theme_flip ? VELUM_THEME_HORIZON_SLATE : VELUM_THEME_CONSOLE_OBSIDIAN;
            cfg.layout_preset = g_layout_preset;
            cfg.be.mtl.device = (void *)g_dev;
            g_ui = g_api->create(&cfg);
            g_api->set_schema(g_ui, &g_schema);
            g_api->open(g_ui, g_now);
            return;
        }
        default: return;
    }
    g_btn |= bit;
    push_buttons(g_btn);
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
        default: return;
    }
    g_btn &= ~bit;
    push_buttons(g_btn);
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

    velum_config_t cfg; VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_METAL;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.be.mtl.device = (void *)g_dev;
    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    g_api->set_schema(g_ui, &g_schema);

    g_now = 1000000000ll;
    g_api->open(g_ui, g_now);

    /* A requested scenario is built on a synthetic startup timeline, then the real clock is
     * anchored to the end of that timeline so the first display-linked frame continues it. */
    if (g_case) {
        settle_frames(g_api, g_ui, &g_now, 120);
        run_case(g_api, g_ui, &g_now, g_case);
    }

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
    o.srgb = 1;
    o.w = 2400;
    o.h = 1080;

    int headless = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) o.out = argv[++i];
        else if (!strcmp(argv[i], "--preset") && i + 1 < argc) o.preset = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) o.theme = argv[++i];
        else if (!strcmp(argv[i], "--lang") && i + 1 < argc) o.zh = !strcmp(argv[++i], "zh");
        else if (!strcmp(argv[i], "--srgb") && i + 1 < argc) o.srgb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--modal")) o.modal = 1;
        else if (!strcmp(argv[i], "--dropdown")) o.dropdown = 1;
        else if (!strcmp(argv[i], "--paged")) o.paged = 1;
        else if (!strcmp(argv[i], "--changed")) o.changed = 1;
        else if (!strcmp(argv[i], "--stepper")) o.stepper = 1;
        else if (!strcmp(argv[i], "--stepper-last")) o.stepper_last = 1;
        else if (!strcmp(argv[i], "--long-segmented")) o.long_segmented = 1;
        else if (!strcmp(argv[i], "--edge")) o.edge = 1;
        else if (!strcmp(argv[i], "--case") && i + 1 < argc) {
            o.case_name = argv[++i];
            o.edge = 1;
        }
        else if (!strcmp(argv[i], "--toast")) o.toast = 1;
        else if (!strcmp(argv[i], "--long")) o.long_labels = 1;
        else if (!strcmp(argv[i], "--flat") && i + 1 < argc) g_flat_background = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            char *s = argv[++i];
            char *x = strchr(s, 'x');
            if (x) { o.w = atoi(s); o.h = atoi(x + 1); }
        } else if (!strcmp(argv[i], "--help")) {
            printf("usage:\n"
                   "  interactive: %s [--edge] [--case CASE] [window options]\n"
                   "  headless:    %s --headless --out p.png [--case CASE] [options]\n"
                   "options: --preset drawer|card --theme obsidian|slate --lang en|zh "
                   "--srgb 0|1 --modal --dropdown --paged --changed --stepper "
                   "--stepper-last --long-segmented --toast --long --size WxH\n"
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
                   "[ ] page (L2/R2), M close, Tab theme, T layout\n");
            return 0;
        }
    }

    if (o.case_name && !case_known(o.case_name)) {
        fprintf(stderr, "velum preview: unknown case '%s'\navailable cases:\n", o.case_name);
        for (size_t ci = 0; ci < sizeof k_cases / sizeof k_cases[0]; ++ci)
            fprintf(stderr, "  %s\n", k_cases[ci]);
        return 2;
    }

    if (headless) return run_headless(&o);

    @autoreleasepool {
        g_case = o.case_name;
        g_edge = (o.edge || o.case_name != NULL) ? 1 : 0;
        build_schema();
        printf("velum preview: keys  WASD/arrows move, Enter select, Esc back, R reset, "
               "Q/E category, [ ] page, M close, Tab theme, T layout%s%s\n",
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