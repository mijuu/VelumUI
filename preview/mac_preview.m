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
#import <GameController/GameController.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdatomic.h>
#include <mach/mach_time.h>

#include "velum.h"
#include "vk_host.h"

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
static int g_cheats_loaded = 0;      /* page 3 shows an imported file instead of the empty state */
static int g_cheats_legacy = 0;      /* --paged: keep the old single PAGED_LIST page shape */
static const char *T(str2 s) { return g_zh ? s.zh : s.en; }

static velum_item_t g_items[6][16];
static velum_page_t g_pages[6];
static velum_schema_t g_schema;
static int g_item_n[6];

/* Page 3 is replaced while the menu is open, so it owns two item sets of its own: an empty
 * state and an imported one. `set_page` swaps between them without touching any other page. */
static velum_item_t g_cheats_empty[4];
static velum_item_t g_cheats_loaded_items[16];
static int g_cheats_empty_n = 0;
static int g_cheats_loaded_n = 0;
/* A strip's buttons. The context copies every string and the array itself, so this storage only
 * has to live across the set_schema / set_page call. */
static velum_action_btn_t g_btn_empty[4];
static velum_action_btn_t g_btn_toolbar[4];
static velum_page_t g_page_cheats_empty;
static velum_page_t g_page_cheats_loaded;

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

/* A non-focusable presentation item: a section heading, a note, or a warning note. */
static velum_item_t *add_static(velum_item_t *arr, int *n, const char *id,
                                const char *label, const char *subtitle,
                                velum_static_style_t style) {
    velum_item_t *it = &arr[(*n)++];
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = label;
    it->subtitle = subtitle;
    it->kind = VELUM_ITEM_ROW;
    it->focusable = 0;
    it->static_style = style;
    return it;
}

static velum_item_t *add_focusable(velum_item_t *arr, int *n, const char *id,
                                   const char *label, velum_item_kind_t kind) {
    velum_item_t *it = &arr[(*n)++];
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = label;
    it->kind = kind;
    it->focusable = 1;
    return it;
}

/* ---------------------------------------------------------------------------------------------
 * Page 3: cheats — the two live states
 *
 * The host owns everything about a cheat file: reading it, parsing sections and notes, deciding
 * which codes exist and what they do. The library only draws what it is handed. So an import is
 * a `set_page` call, not a schema swap: the other pages, the user's other edits and the focus
 * row all survive it.
 * ------------------------------------------------------------------------------------------- */

#define CHEAT_TOTAL 6

/* How many cheat switches are on. The host answers this from its own state; the library never
 * inspects values to build chrome. */
static int cheats_active_count(void) {
    int n = 0;
    for (int i = 0; i < g_cheats_loaded_n; ++i)
        if (g_cheats_loaded_items[i].focusable && g_cheats_loaded_items[i].kind == VELUM_ITEM_SWITCH &&
            g_cheats_loaded_items[i].value.i)
            ++n;
    return n;
}

/* One button strip, built into host-owned storage that outlives the call. The strip is a single
 * focus row; the host still owns every verb's meaning. */
static velum_item_t *add_action_bar(velum_item_t *arr, int *n, const char *id,
                                   velum_action_btn_t *btns, uint32_t count) {
    velum_item_t *it = &arr[(*n)++];
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->kind = VELUM_ITEM_ACTION_BAR;
    it->focusable = 1;
    it->actions = btns;
    it->action_count = count;
    return it;
}

/* Fills one button descriptor. Every field is copied into the context, so this storage is only
 * needed for the duration of the set_schema / set_page call. */
static void set_btn(velum_action_btn_t *b, const char *id, const char *label) {
    memset(b, 0, sizeof *b);
    b->struct_size = (uint32_t)sizeof *b;
    b->id = id;
    b->label = label;
}

static void build_cheat_pages(void) {
    memset(g_cheats_empty, 0, sizeof g_cheats_empty);
    memset(g_cheats_loaded_items, 0, sizeof g_cheats_loaded_items);
    g_cheats_empty_n = 0;
    g_cheats_loaded_n = 0;
    memset(g_btn_empty, 0, sizeof g_btn_empty);
    memset(g_btn_toolbar, 0, sizeof g_btn_toolbar);

    /* Empty state: one instruction tip and the import button. Everything else appears only once
     * a file exists, so the page never advertises an action that cannot work. */
    {
        int *n = &g_cheats_empty_n;
        add_static(g_cheats_empty, n, "c_empty_note",
                   T(S("No cheat file loaded", "尚未导入金手指")),
                   T(S("Import a .txt file exported by the cheat tool. Its sections, notes and "
                       "individual codes will appear here.",
                       "导入金手指工具导出的 .txt 文件。其中的分段、说明与逐条金手指会显示在这里。")),
                   VELUM_STATIC_NOTE);
        set_btn(&g_btn_empty[0], "c_import", T(S("Import Cheat File", "导入金手指文件")));
        add_action_bar(g_cheats_empty, n, "c_empty_bar", g_btn_empty, 1);
    }

    /* Loaded state: the file's identity, the three file-level verbs, then the file's own
     * structure. The count lives on the header line, not on a button, so the verbs stay verbs. */
    {
        int *n = &g_cheats_loaded_n;
        velum_item_t *it = add_static(g_cheats_loaded_items, n, "c_file",
                                      g_zh ? "海拉鲁_v1.2.1.txt" : "Hyrule_v1.2.1.txt",
                                      NULL, VELUM_STATIC_SUMMARY);
        it->right_badge = T(S("0 / 6 active", "已启用 0 / 6"));

        set_btn(&g_btn_toolbar[0], "c_reimport", T(S("Re-import", "重新导入")));
        set_btn(&g_btn_toolbar[1], "c_disable_all", T(S("Disable All", "全部禁用")));
        set_btn(&g_btn_toolbar[2], "c_clear", T(S("Clear", "清除")));
        g_btn_toolbar[2].destructive = 1;
        g_btn_toolbar[2].confirm_title = T(S("Clear all cheats?", "清除所有金手指？"));
        g_btn_toolbar[2].confirm_body =
            T(S("The imported file and every code in it will be removed. This cannot be undone.",
                "已导入的文件及其中的所有金手指都会被移除。此操作无法撤销。"));
        add_action_bar(g_cheats_loaded_items, n, "c_toolbar", g_btn_toolbar, 3);

        add_static(g_cheats_loaded_items, n, "c_sec_combat", T(S("Combat", "战斗与生命")), NULL,
                   VELUM_STATIC_SECTION);
        add_static(g_cheats_loaded_items, n, "c_combat_note", NULL,
                   T(S("Toggles take effect immediately. Codes in this section do not touch save "
                       "data.",
                       "开关即时生效。本节金手指不会修改存档数据。")),
                   VELUM_STATIC_NOTE);

        it = add_focusable(g_cheats_loaded_items, n, "c_health",
                           T(S("Infinite Health", "无限生命")), VELUM_ITEM_SWITCH);
        it->subtitle = T(S("Health never drops below one heart.", "生命值不会低于一颗心。"));
        it->value.i = 1; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = T(S(
            "Keeps the health value pinned while the code is enabled.\n\n"
            "Falls, drowning and scripted damage still trigger their animations; only the "
            "value written to the health bar is clamped. Because the game never sees a "
            "zero-health event, death-triggered story beats will not fire while this is on.\n\n"
            "This matters more than it sounds. Several quest steps advance only when the "
            "player is defeated, and a handful of shrines teach a mechanic by killing you. "
            "Neither will happen with this code running, and the game gives no indication "
            "that it is waiting.\n\n"
            "Turn it off before a boss fight you want to lose, and before any quest whose "
            "next step you have been unable to trigger. Toggling it takes effect on the next "
            "damage event, so there is no need to reload a save.\n\n"
            "The code does not touch the maximum health value, so heart containers and "
            "temporary bonuses from food still apply normally. It also leaves the "
            "depletion sound alone: you will still hear the warning at one heart, even "
            "though the value can no longer fall further.\n\n"
            "Compatibility: this code writes a single float every frame, so it cannot "
            "conflict with anything that only reads health. It does conflict with codes "
            "that set health to a fixed value on a timer, because the two overwrite each "
            "other in an order you cannot control.\n\n"
            "Performance: one float write per frame is not measurable. There is no hook, "
            "no trampoline and no code patch, so frame pacing is unaffected.",
            "启用期间生命值会被固定。\n\n"
            "坠落、溺水与剧情伤害仍会播放相应动画，被限制的只是写入生命条的数值。"
            "由于游戏不会收到生命归零的事件，与死亡相关的剧情触发在此项开启时不会发生。\n\n"
            "这一点比听起来更重要。若干任务步骤只有在玩家被击败后才会推进，"
            "还有几座神庙通过让玩家死亡来教学机制。此项开启时，这些都不会发生，"
            "而游戏不会给出任何提示说明它在等待什么。\n\n"
            "如果某场首领战你希望失败，或某个任务的下一步始终无法触发，请先关闭此项。"
            "开关会在下一次受到伤害时立即生效，无需重新读取存档。\n\n"
            "此项不会修改生命上限，因此心之容器与食物提供的临时加成仍然正常生效。"
            "濒危提示音也保持原样：即使数值不再继续下降，你仍会在一颗心时听到警告。\n\n"
            "兼容性：此项每帧只写入一个浮点数，因此不会与任何只读取生命值的金手指冲突。"
            "但它会与那些按计时器把生命值设为固定值的金手指冲突，"
            "因为两者会以无法控制的顺序互相覆盖。\n\n"
            "性能：每帧一次浮点写入无法被测量。此项不使用钩子、不使用跳板，"
            "也不修改任何代码段，因此不会影响帧生成节奏。"));

        it = add_focusable(g_cheats_loaded_items, n, "c_stamina",
                           T(S("Infinite Stamina", "无限耐力")), VELUM_ITEM_SWITCH);
        it->subtitle = T(S("Sprint and climb without draining the wheel.",
                           "奔跑与攀爬不再消耗耐力环。"));
        it->value.i = 1; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = T(S(
            "The stamina wheel stops draining while sprinting, climbing or swimming. It still "
            "refills normally when you stop.\n\n"
            "Paragliding time is governed by a separate value and is not affected.",
            "奔跑、攀爬与游泳时耐力环不再消耗，停止后仍会正常恢复。\n\n"
            "滑翔时间由另一个数值控制，不受此项影响。"));

        it = add_focusable(g_cheats_loaded_items, n, "c_speed",
                           T(S("Movement Speed", "移动速度")), VELUM_ITEM_SEGMENTED);
        {
            static const char *const speed_en[] = { "1x", "1.5x", "2x" };
            static const char *const speed_zh[] = { "1 倍", "1.5 倍", "2 倍" };
            it->options = g_zh ? speed_zh : speed_en;
            it->option_count = 3; it->value.i = 1;
            it->default_value.i = 0; it->has_default = 1;
        }

        add_static(g_cheats_loaded_items, n, "c_sec_world", T(S("Inventory & World", "物品与探索")),
                   NULL, VELUM_STATIC_SECTION);
        add_static(g_cheats_loaded_items, n, "c_world_note",
                   T(S("One-shot codes", "一次性金手指")),
                   T(S("These fire once and switch themselves off. They are the only codes in "
                       "this file that write to save data.",
                       "这些金手指只触发一次并自动关闭。它们是本文件中唯一会写入存档的金手指。")),
                   VELUM_STATIC_NOTE_WARN);

        it = add_focusable(g_cheats_loaded_items, n, "c_arrows",
                           T(S("Refill Arrows", "补满箭矢")), VELUM_ITEM_ROW);
        it->right_badge = T(S("one-shot", "一次性"));
        it->detail_text = T(S(
            "Sets every arrow type to 999 once, then disables itself.\n\n"
            "This writes to the save file. If you keep more than 999 of a type the surplus is "
            "left alone.",
            "将每种箭矢一次性设为 999，随后自动关闭。\n\n"
            "此项会写入存档。若某种箭矢原本超过 999，多出的部分会保留。"));

        it = add_focusable(g_cheats_loaded_items, n, "c_rupees",
                           T(S("Max Rupees", "卢比上限")), VELUM_ITEM_SWITCH);
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = T(S(
            "Holds the rupee count at its maximum while enabled. Purchases still deduct from "
            "the wallet before the value is restored, so shopkeepers behave normally.",
            "启用期间卢比数量保持在上限。购买时仍会先扣除后再恢复，因此商店行为不受影响。"));

        it = add_focusable(g_cheats_loaded_items, n, "c_weather",
                           T(S("Clear Weather", "晴天")), VELUM_ITEM_SWITCH);
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = T(S(
            "Forces clear weather in the current region. Rain is suppressed, not removed: the "
            "moment you disable this the region's own weather schedule resumes.",
            "强制当前地区为晴天。降雨只是被抑制而非移除：关闭此项后，该地区原本的天气周期会立即恢复。"));
    }

    /* The page descriptors. `title` and `glyph` are the tab's own labels, so they stay in both
     * states; only the body changes. */
    g_page_cheats_empty.struct_size = (uint32_t)sizeof g_page_cheats_empty;
    g_page_cheats_empty.id = "cheats";
    g_page_cheats_empty.title = T(S("Cheats", "金手指"));
    g_page_cheats_empty.glyph = "✦";
    g_page_cheats_empty.items = g_cheats_empty;
    g_page_cheats_empty.item_count = (uint32_t)g_cheats_empty_n;

    g_page_cheats_loaded.struct_size = (uint32_t)sizeof g_page_cheats_loaded;
    g_page_cheats_loaded.id = "cheats";
    g_page_cheats_loaded.title = T(S("Cheats", "金手指"));
    g_page_cheats_loaded.glyph = "✦";
    g_page_cheats_loaded.items = g_cheats_loaded_items;
    g_page_cheats_loaded.item_count = (uint32_t)g_cheats_loaded_n;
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

        it = add_item(2, "pad_test", S("Controller Test", "手柄测试"), VELUM_ITEM_ROW);
    }

    /* Page 3: Cheats. Built from its own two item sets; `g_pages[3]` points at whichever state
     * is live. `--paged` keeps the old single-list shape for the paged-list snapshot. */
    build_cheat_pages();
    g_pages[3].struct_size = (uint32_t)sizeof g_pages[3];
    g_pages[3].id = "cheats";
    g_pages[3].title = T(S("Cheats", "金手指"));
    g_pages[3].glyph = "✦";
    if (g_cheats_legacy) {
        velum_item_t *it = &g_items[3][g_item_n[3]++];
        memset(it, 0, sizeof *it);
        it->struct_size = (uint32_t)sizeof *it;
        it->id = "cheat";
        it->label = T(S("Active Cheat", "当前金手指"));
        it->kind = VELUM_ITEM_PAGED_LIST;
        it->focusable = 1;
        it->options = k_cheats; it->option_count = 5; it->value.i = 0;
        it->page_size = 3;
        g_pages[3].items = g_items[3];
        g_pages[3].item_count = (uint32_t)g_item_n[3];
    } else if (g_cheats_loaded) {
        g_pages[3].items = g_cheats_loaded_items;
        g_pages[3].item_count = (uint32_t)g_cheats_loaded_n;
    } else {
        g_pages[3].items = g_cheats_empty;
        g_pages[3].item_count = (uint32_t)g_cheats_empty_n;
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
        if (p == 3) continue;    /* page 3 owns its own item sets (empty / loaded / legacy) */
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

/* The game frame bytes, RGBA8 and top-down. Shared by the Metal texture upload and by the Vulkan
 * host, so both backends sample identical input and the snapshot diff only measures the menu. */
static uint8_t *make_game_pixels(int w, int h) {
    uint8_t *px = (uint8_t *)malloc((size_t)w * h * 4);
    if (!px) return NULL;
    make_game_frame(px, w, h);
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

/* The three presets the previewer can render. Kept in one place so the headless flag, the
 * interactive start-up and the runtime Tab cycle cannot drift apart. */
static int theme_idx_from_name(const char *s) {
    if (s && !strcmp(s, "slate")) return 1;
    if (s && !strcmp(s, "parchment")) return 2;
    return 0;
}

static const velum_theme_preset_t k_themes[3] = {
    VELUM_THEME_CONSOLE_OBSIDIAN, VELUM_THEME_HORIZON_SLATE, VELUM_THEME_PARCHMENT
};

static velum_theme_preset_t theme_from_name(const char *s) {
    return k_themes[theme_idx_from_name(s)];
}

typedef struct {
    const char *out;
    const char *preset;
    const char *theme;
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
    const char *case_name;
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
} opts_t;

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
    g_cheat_active_n = cheats_active_count();
    snprintf(g_cheat_badge, sizeof g_cheat_badge,
             g_zh ? "已启用 %d / %d" : "%d / %d active", g_cheat_active_n, CHEAT_TOTAL);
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
        for (int i = 0; i < g_cheats_loaded_n; ++i) {
            velum_item_t *it = &g_cheats_loaded_items[i];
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
        api->set_page(ui, "cheats", &g_page_cheats_loaded);
        cheats_refresh(api, ui);
        api->post_toast_ex(ui, g_zh ? "已导入金手指文件：6 条" : "Cheat file imported: 6 codes",
                           VELUM_TOAST_ICON_SUCCESS, 3000);
    } else if (!strcmp(id, "c_disable_all")) {
        for (int i = 0; i < g_cheats_loaded_n; ++i) {
            velum_item_t *it = &g_cheats_loaded_items[i];
            if (!it->focusable || it->kind != VELUM_ITEM_SWITCH) continue;
            it->value.i = 0;
            set_value_i(api, ui, it->id, 0);
        }
        cheats_refresh(api, ui);
        api->post_toast_ex(ui, g_zh ? "已禁用全部金手指" : "All cheats disabled",
                           VELUM_TOAST_ICON_INFO, 2200);
    } else if (!strcmp(id, "c_clear")) {
        for (int i = 0; i < g_cheats_loaded_n; ++i) {
            velum_item_t *it = &g_cheats_loaded_items[i];
            if (it->focusable && it->kind == VELUM_ITEM_SWITCH) { it->value.i = 0; it->default_value.i = 0; }
        }
        api->set_page(ui, "cheats", &g_page_cheats_empty);
        api->post_toast_ex(ui, g_zh ? "已清除所有金手指" : "All cheats cleared",
                           VELUM_TOAST_ICON_WARN, 2600);
    } else if (!strcmp(id, "c_arrows")) {
        /* A one-shot code: it fires and switches itself back off. */
        set_value_i(api, ui, "c_arrows", 0);
        api->post_toast_ex(ui, g_zh ? "补满箭矢：已生效" : "Refill Arrows applied",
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
        api->set_page(ui, "cheats", &g_page_cheats_loaded);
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
    /* 75 frames = 600 ms: every spring is at rest and the long-value cases are still inside the
     * 0.7 s ticker dwell, so the snapshots show the pre-scroll state. */
    settle_frames(api, ui, now, (!strcmp(cn, "long-ticker") ||
                                 !strcmp(cn, "long-value-ticker")) ? 120 : 75);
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

        g_zh = o->zh;
        if (o->long_labels) g_long_labels = "Bildwiederholungsrate und vertikale Synchronisation";
        g_long_segmented = o->long_segmented;
        g_edge = (o->edge || o->case_name != NULL) ? 1 : 0;
        g_cheats_legacy = o->paged ? 1 : 0;
        g_cheats_loaded = (o->cheats_loaded || o->cheats_detail || o->cheats_jump) ? 1 : 0;
        build_schema();

        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_METAL;
        cfg.layout_preset = (o->preset && strcmp(o->preset, "card") == 0)
                                ? VELUM_LAYOUT_CARD_CENTER : VELUM_LAYOUT_DRAWER_LEFT;
        cfg.theme_preset = theme_from_name(o->theme);
        cfg.be.mtl.device = (void *)dev;
        cfg.user_scale = 0;
        cfg.locale = o->zh ? "zh-Hans" : "en";
        cfg.font_path = o->font_path;
        VELUM_INIT_STRUCT(&cfg.strings);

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
        apply_chrome(api, ui, o->zh, o->long_labels, label_type);
        api->set_schema(ui, &g_schema);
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
            api->post_toast_ex(ui, g_zh ? "已导入金手指文件：5 项"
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
            if (g_zh) {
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
            api->post_toast_ex(ui, g_zh ? "帧生成已设为 2x" : "Frame Generation: 2x",
                               VELUM_TOAST_ICON_SUCCESS, 6000);
            settle_frames(api, ui, &now, 12);
            api->post_toast_ex(ui, g_zh ? "分辨率比例：85%" : "Resolution Scale: 85%",
                               VELUM_TOAST_ICON_INFO, 6000);
            settle_frames(api, ui, &now, 65);
        }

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
        if (!use_vk) f.be.mtl.backdrop_texture = (void *)game;

        /* Two passes: the first warms the glyph atlas and blur cache, the second is the snapshot.
         * The cheat jump scene is settled again between them, so a section glide is not caught
         * mid-flight in the pass that is actually written out. */
        uint8_t *pixels = NULL;
        if (use_vk) pixels = (uint8_t *)malloc((size_t)W * (size_t)H * 4);

        for (int pass = 0; pass < 2; ++pass) {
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
 * Interactive mode
 * ------------------------------------------------------------------------------------------- */

@interface VelumView : NSView
@end

@interface VelumApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

static id<MTLDevice> g_dev;
static int g_theme_idx = 0;          /* index into k_themes; Tab cycles it */
static const char *g_font_path = NULL;   /* --font, carried across layout swaps */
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
        @"VelumUI — preview · WASD/Enter · [ ] page · %s", label_type_name(g_label_type)]];
}

static void apply_interactive_chrome(void) {
    apply_chrome(g_api, g_ui, g_zh, g_de, g_label_type);
    /* Detection stays in the host: the library only draws the name it is given. */
    g_api->set_gamepad_name(g_ui, (g_pad_ctl && g_pad_ctl.vendorName.length)
                                     ? [g_pad_ctl.vendorName UTF8String]
                                     : NULL);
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
 * Left/right sticks are deliberately not mapped: the core has no stick navigation yet.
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
    /* The sticks and triggers are values, not actions: they are forwarded raw so the test
     * surface can show them, and nothing else in the menu reads them. */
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
            return;
        }
        case '\t': {
            /* Runtime theme swap: page, focus, overlay and toast all survive. The family comes
             * from the preset, so cycling onto Parchment turns the serif face on in one step. */
            g_theme_idx = (g_theme_idx + 1) % 3;
            velum_theme_t t;
            g_api->theme_preset(&t, k_themes[g_theme_idx]);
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
            cfg.theme_preset = k_themes[g_theme_idx];
            cfg.font_path = g_font_path;
            cfg.layout_preset = g_layout_preset;
            cfg.be.mtl.device = (void *)g_dev;
            cfg.on_action = preview_on_action;
            cfg.user = &g_ui;
            g_ui = g_api->create(&cfg);
            g_api->set_schema(g_ui, &g_schema);
            g_api->set_on_change(g_ui, preview_on_change);
            apply_interactive_chrome();   /* the new context starts at GENERIC with no strings */
            g_api->set_toast_anchor(g_ui, g_toast_anchor);   /* ...and at the default anchor */
            g_api->open(g_ui, g_now);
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
    cfg.theme_preset = k_themes[g_theme_idx];
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.be.mtl.device = (void *)g_dev;
    cfg.font_path = g_font_path;
    cfg.on_action = preview_on_action;
    cfg.user = &g_ui;   /* never a stale context after the layout swap */
    g_api = velum_get_api(VELUM_API_VERSION);
    g_ui = g_api->create(&cfg);
    g_api->set_schema(g_ui, &g_schema);
    g_api->set_on_change(g_ui, preview_on_change);
    apply_interactive_chrome();
    g_api->set_toast_anchor(g_ui, g_toast_anchor);

    g_now = 1000000000ll;
    g_api->open(g_ui, g_now);

    /* A requested scenario is built on a synthetic startup timeline, then the real clock is
     * anchored to the end of that timeline so the first display-linked frame continues it. */
    if (g_case) {
        settle_frames(g_api, g_ui, &g_now, 120);
        run_case(g_api, g_ui, &g_now, g_case);
    }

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
    o.srgb = 1;
    o.pad_type = "auto";
    o.backend = "metal";
    o.vk_dynamic = 1;
    o.w = 2400;
    o.h = 1080;

    int headless = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) o.out = argv[++i];
        else if (!strcmp(argv[i], "--preset") && i + 1 < argc) o.preset = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) o.theme = argv[++i];
        else if (!strcmp(argv[i], "--font") && i + 1 < argc) o.font_path = argv[++i];
        else if (!strcmp(argv[i], "--lang") && i + 1 < argc) o.zh = !strcmp(argv[++i], "zh");
        else if (!strcmp(argv[i], "--srgb") && i + 1 < argc) o.srgb = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--modal")) o.modal = 1;
        else if (!strcmp(argv[i], "--dropdown")) o.dropdown = 1;
        else if (!strcmp(argv[i], "--paged")) { o.paged = 1; g_cheats_legacy = 1; }
        else if (!strcmp(argv[i], "--cheats-empty")) o.cheats_empty = 1;
        else if (!strcmp(argv[i], "--cheats-loaded")) o.cheats_loaded = 1;
        else if (!strcmp(argv[i], "--cheats-detail")) o.cheats_detail = 1;
        else if (!strcmp(argv[i], "--cheats-jump")) o.cheats_jump = 1;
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
                   "options: --preset drawer|card --theme obsidian|slate|parchment --lang en|zh "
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

    if (headless) return run_headless(&o);

    @autoreleasepool {
        g_case = o.case_name;
        g_edge = (o.edge || o.case_name != NULL) ? 1 : 0;
        g_zh = o.zh;
        g_theme_idx = theme_idx_from_name(o.theme);
        g_font_path = o.font_path;
        g_toast_anchor = toast_anchor;
        g_de = o.long_labels;
        if (o.long_labels) g_long_labels = "Bildwiederholungsrate und vertikale Synchronisation";
        g_pad_debug = o.pad_debug;
        if (label_mode == 1) {
            g_label_override_on = 1;
            g_label_override = label_type;
            g_label_type = label_type;
        }
        build_schema();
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