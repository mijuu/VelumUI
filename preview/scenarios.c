/* The previewer's scenario tree: a bilingual ported-game settings page set. Strict C11,
 * no framework headers, so a host other than the previewer can build the same tree. */
#include "scenarios.h"

#include <string.h>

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
static const char *const k_filter_sub_en[] = { "Fastest, hard pixels", "Smooth, softens detail",
                                               "Sharp upscale", "Best quality, slowest",
                                               "Temporal upscale" };
static const char *const k_filter_sub_zh[] = { "最快，像素硬朗", "平滑，细节略软",
                                               "锐利放大", "最佳画质，最慢",
                                               "时域放大" };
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
static const char *const k_edge_saves[] = { "20251208-140200", "20251207-221530",
                                            "20251206-040115" };
static const char *const k_edge_filter_en[] = { "Nearest", "Bilinear", "Bicubic (FSR)",
                                                "Lanczos" };
static const char *const k_edge_filter_zh[] = { "最近邻", "双线性", "双三次（FSR）", "Lanczos" };

static str2 S(const char *en, const char *zh) { str2 s = { en, zh }; return s; }

int velum_scenario_zh = 0;
const char *velum_scenario_long_labels = NULL;
int velum_scenario_long_segmented = 0;    /* demo long SEGMENTED options that must collapse */
int velum_scenario_edge = 0;              /* append the edge-case page (page index 5) */
int velum_scenario_cheats_loaded = 0;      /* page 3 shows an imported file instead of the empty state */
int velum_scenario_cheats_legacy = 0;      /* --paged: keep the old single PAGED_LIST page shape */
const char *velum_scenario_str(str2 s) { return velum_scenario_zh ? s.zh : s.en; }

static velum_item_t g_items[6][16];
static velum_page_t g_pages[6];
velum_schema_t velum_scenario_schema;
static int g_item_n[6];

/* Page 3 is replaced while the menu is open, so it owns two item sets of its own: an empty
 * state and an imported one. `set_page` swaps between them without touching any other page. */
static velum_item_t g_cheats_empty[4];
velum_item_t velum_scenario_cheat_items[16];
static int g_cheats_empty_n = 0;
int velum_scenario_cheat_count = 0;
/* A strip's buttons. The context copies every string and the array itself, so this storage only
 * has to live across the set_schema / set_page call. */
static velum_action_btn_t g_btn_empty[4];
static velum_action_btn_t g_btn_toolbar[4];
/* The picker's verbs: an imported save is a command, not a stored value. */
static velum_action_btn_t g_edge_pick_btns[3];
velum_page_t velum_scenario_page_cheats_empty;
velum_page_t velum_scenario_page_cheats_loaded;

static velum_item_t *add_item(int page, const char *id, str2 label, velum_item_kind_t kind) {
    velum_item_t *it = &g_items[page][g_item_n[page]++];
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = velum_scenario_str(label);
    it->kind = kind;
    it->is_static = 0;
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
    it->is_static = 1;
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
    it->is_static = 0;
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

#define VELUM_SCENARIO_CHEAT_TOTAL 6

/* How many cheat switches are on. The host answers this from its own state; the library never
 * inspects values to build chrome. */
int velum_scenario_cheats_active(void) {
    int n = 0;
    for (int i = 0; i < velum_scenario_cheat_count; ++i)
        if (velum_scenario_cheat_items[i].is_static == 0 && velum_scenario_cheat_items[i].kind == VELUM_ITEM_SWITCH &&
            velum_scenario_cheat_items[i].value.i)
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
    it->is_static = 0;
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
    memset(velum_scenario_cheat_items, 0, sizeof velum_scenario_cheat_items);
    g_cheats_empty_n = 0;
    velum_scenario_cheat_count = 0;
    memset(g_btn_empty, 0, sizeof g_btn_empty);
    memset(g_btn_toolbar, 0, sizeof g_btn_toolbar);

    /* Empty state: one instruction tip and the import button. Everything else appears only once
     * a file exists, so the page never advertises an action that cannot work. */
    {
        int *n = &g_cheats_empty_n;
        add_static(g_cheats_empty, n, "c_empty_note",
                   velum_scenario_str(S("No cheat file loaded", "尚未导入金手指")),
                   velum_scenario_str(S("Import a .txt file exported by the cheat tool. Its sections, notes and "
                       "individual codes will appear here.",
                       "导入金手指工具导出的 .txt 文件。其中的分段、说明与逐条金手指会显示在这里。")),
                   VELUM_STATIC_NOTE);
        set_btn(&g_btn_empty[0], "c_import", velum_scenario_str(S("Import Cheat File", "导入金手指文件")));
        add_action_bar(g_cheats_empty, n, "c_empty_bar", g_btn_empty, 1);
    }

    /* Loaded state: the file's identity, the three file-level verbs, then the file's own
     * structure. The count lives on the header line, not on a button, so the verbs stay verbs. */
    {
        int *n = &velum_scenario_cheat_count;
        velum_item_t *it = add_static(velum_scenario_cheat_items, n, "c_file",
                                      velum_scenario_zh ? "苍岚_v1.2.1.txt" : "Aetherfall_v1.2.1.txt",
                                      NULL, VELUM_STATIC_SUMMARY);
        it->right_badge = velum_scenario_str(S("0 / 6 active", "已启用 0 / 6"));

        set_btn(&g_btn_toolbar[0], "c_reimport", velum_scenario_str(S("Re-import", "重新导入")));
        set_btn(&g_btn_toolbar[1], "c_disable_all", velum_scenario_str(S("Disable All", "全部禁用")));
        set_btn(&g_btn_toolbar[2], "c_clear", velum_scenario_str(S("Clear", "清除")));
        g_btn_toolbar[2].destructive = 1;
        g_btn_toolbar[2].confirm_title = velum_scenario_str(S("Clear all cheats?", "清除所有金手指？"));
        g_btn_toolbar[2].confirm_body =
            velum_scenario_str(S("The imported file and every code in it will be removed. This cannot be undone.",
                "已导入的文件及其中的所有金手指都会被移除。此操作无法撤销。"));
        add_action_bar(velum_scenario_cheat_items, n, "c_toolbar", g_btn_toolbar, 3);

        add_static(velum_scenario_cheat_items, n, "c_sec_combat", velum_scenario_str(S("Combat", "战斗与生命")), NULL,
                   VELUM_STATIC_SECTION);
        add_static(velum_scenario_cheat_items, n, "c_combat_note", NULL,
                   velum_scenario_str(S("Toggles take effect immediately. Codes in this section do not touch save "
                       "data.",
                       "开关即时生效。本节金手指不会修改存档数据。")),
                   VELUM_STATIC_NOTE);

        it = add_focusable(velum_scenario_cheat_items, n, "c_health",
                           velum_scenario_str(S("Infinite Health", "无限生命")), VELUM_ITEM_SWITCH);
        it->subtitle = velum_scenario_str(S("Health never drops below one heart.", "生命值不会低于一颗心。"));
        it->value.i = 1; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = velum_scenario_str(S(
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

        it = add_focusable(velum_scenario_cheat_items, n, "c_stamina",
                           velum_scenario_str(S("Infinite Stamina", "无限耐力")), VELUM_ITEM_SWITCH);
        it->subtitle = velum_scenario_str(S("Sprint and climb without draining the wheel.",
                           "奔跑与攀爬不再消耗耐力环。"));
        it->value.i = 1; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = velum_scenario_str(S(
            "The stamina wheel stops draining while sprinting, climbing or swimming. It still "
            "refills normally when you stop.\n\n"
            "Paragliding time is governed by a separate value and is not affected.",
            "奔跑、攀爬与游泳时耐力环不再消耗，停止后仍会正常恢复。\n\n"
            "滑翔时间由另一个数值控制，不受此项影响。"));

        it = add_focusable(velum_scenario_cheat_items, n, "c_speed",
                           velum_scenario_str(S("Movement Speed", "移动速度")), VELUM_ITEM_SEGMENTED);
        {
            static const char *const speed_en[] = { "1x", "1.5x", "2x" };
            static const char *const speed_zh[] = { "1 倍", "1.5 倍", "2 倍" };
            it->options = velum_scenario_zh ? speed_zh : speed_en;
            it->option_count = 3; it->value.i = 1;
            it->default_value.i = 0; it->has_default = 1;
        }

        add_static(velum_scenario_cheat_items, n, "c_sec_world", velum_scenario_str(S("Inventory & World", "物品与探索")),
                   NULL, VELUM_STATIC_SECTION);
        add_static(velum_scenario_cheat_items, n, "c_world_note",
                   velum_scenario_str(S("One-shot codes", "一次性金手指")),
                   velum_scenario_str(S("These fire once and switch themselves off. They are the only codes in "
                       "this file that write to save data.",
                       "这些金手指只触发一次并自动关闭。它们是本文件中唯一会写入存档的金手指。")),
                   VELUM_STATIC_NOTE_WARN);

        it = add_focusable(velum_scenario_cheat_items, n, "c_arrows",
                           velum_scenario_str(S("Refill Arrows", "补满箭矢")), VELUM_ITEM_ROW);
        it->right_badge = velum_scenario_str(S("one-shot", "一次性"));
        it->detail_text = velum_scenario_str(S(
            "Sets every arrow type to 999 once, then disables itself.\n\n"
            "This writes to the save file. If you keep more than 999 of a type the surplus is "
            "left alone.",
            "将每种箭矢一次性设为 999，随后自动关闭。\n\n"
            "此项会写入存档。若某种箭矢原本超过 999，多出的部分会保留。"));

        it = add_focusable(velum_scenario_cheat_items, n, "c_rupees",
                           velum_scenario_str(S("Max Rupees", "卢比上限")), VELUM_ITEM_SWITCH);
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = velum_scenario_str(S(
            "Holds the rupee count at its maximum while enabled. Purchases still deduct from "
            "the wallet before the value is restored, so shopkeepers behave normally.",
            "启用期间卢比数量保持在上限。购买时仍会先扣除后再恢复，因此商店行为不受影响。"));

        it = add_focusable(velum_scenario_cheat_items, n, "c_weather",
                           velum_scenario_str(S("Clear Weather", "晴天")), VELUM_ITEM_SWITCH);
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;
        it->detail_text = velum_scenario_str(S(
            "Forces clear weather in the current region. Rain is suppressed, not removed: the "
            "moment you disable this the region's own weather schedule resumes.",
            "强制当前地区为晴天。降雨只是被抑制而非移除：关闭此项后，该地区原本的天气周期会立即恢复。"));
    }

    /* The page descriptors. `title` and `glyph` are the tab's own labels, so they stay in both
     * states; only the body changes. */
    velum_scenario_page_cheats_empty.struct_size = (uint32_t)sizeof velum_scenario_page_cheats_empty;
    velum_scenario_page_cheats_empty.id = "cheats";
    velum_scenario_page_cheats_empty.title = velum_scenario_str(S("Cheats", "金手指"));
    velum_scenario_page_cheats_empty.glyph = "✦";
    velum_scenario_page_cheats_empty.items = g_cheats_empty;
    velum_scenario_page_cheats_empty.item_count = (uint32_t)g_cheats_empty_n;

    velum_scenario_page_cheats_loaded.struct_size = (uint32_t)sizeof velum_scenario_page_cheats_loaded;
    velum_scenario_page_cheats_loaded.id = "cheats";
    velum_scenario_page_cheats_loaded.title = velum_scenario_str(S("Cheats", "金手指"));
    velum_scenario_page_cheats_loaded.glyph = "✦";
    velum_scenario_page_cheats_loaded.items = velum_scenario_cheat_items;
    velum_scenario_page_cheats_loaded.item_count = (uint32_t)velum_scenario_cheat_count;
}

void velum_scenario_build(void) {
    memset(g_items, 0, sizeof g_items);
    memset(g_pages, 0, sizeof g_pages);
    memset(g_item_n, 0, sizeof g_item_n);

    /* Page 0: Graphics */
    {
        velum_item_t *it;
        it = add_item(0, "gfx_mode", S("Graphics Mode", "画面模式"), VELUM_ITEM_SEGMENTED);
        it->options = velum_scenario_long_segmented ? (velum_scenario_zh ? k_res_long_zh : k_res_long_en) : k_res;
        it->option_count = 4; it->value.i = 1;
        it->default_value.i = 1; it->has_default = 1;
        it->apply_mode = VELUM_APPLY_RESTART_REQUIRED;

        it = add_item(0, "sr", S("Super Resolution", "超分辨率"), VELUM_ITEM_SWITCH);
        it->value.i = 1; it->default_value.i = 1; it->has_default = 1;
        if (velum_scenario_long_labels) it->label = velum_scenario_long_labels;

        it = add_item(0, "sharp", S("Sharpness", "锐度"), VELUM_ITEM_SLIDER);
        it->value.f = 55.0f; it->default_value.f = 55.0f; it->has_default = 1;
        it->min_f = 0.0f; it->max_f = 100.0f; it->step_f = 5.0f;
        it->visible_if_id = "sr"; it->visible_if_int = 1;

        it = add_item(0, "filter", S("Scaling Filter", "缩放滤镜"), VELUM_ITEM_DROPDOWN);
        it->options = k_filter; it->option_count = 5; it->value.i = 4;
        it->option_subtitles = velum_scenario_zh ? k_filter_sub_zh : k_filter_sub_en;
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
        if (velum_scenario_long_labels) {
            it = add_item(1, "vsync", S("Vertical Synchronisation", "垂直同步"),
                          VELUM_ITEM_SWITCH);
            it->label = velum_scenario_long_labels;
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
    g_pages[3].title = velum_scenario_str(S("Cheats", "金手指"));
    g_pages[3].glyph = "✦";
    if (velum_scenario_cheats_legacy) {
        velum_item_t *it = &g_items[3][g_item_n[3]++];
        memset(it, 0, sizeof *it);
        it->struct_size = (uint32_t)sizeof *it;
        it->id = "cheat";
        it->label = velum_scenario_str(S("Active Cheat", "当前金手指"));
        it->kind = VELUM_ITEM_PAGED_LIST;
        it->is_static = 0;
        it->options = k_cheats; it->option_count = 5; it->value.i = 0;
        it->page_size = 3;
        g_pages[3].items = g_items[3];
        g_pages[3].item_count = (uint32_t)g_item_n[3];
    } else if (velum_scenario_cheats_loaded) {
        g_pages[3].items = velum_scenario_cheat_items;
        g_pages[3].item_count = (uint32_t)velum_scenario_cheat_count;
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
        it->confirm_title = velum_scenario_str(S("Reset all settings?", "重置所有设置？"));
        it->confirm_body = velum_scenario_str(S("All settings will return to their defaults.",
                              "所有设置将恢复为默认值。"));
        it->confirm_destructive = 1;
        /* --long swaps in a body that cannot fit one line, to prove the wrapping. */
        if (velum_scenario_long_labels) {
            it->confirm_title = "Reset all settings?";
            it->confirm_body = "Every graphics, performance and gamepad setting will return "
                               "to its default value. Imported cheat files are kept. "
                               "This cannot be undone.";
        }

        it = add_item(4, "about", S("About", "关于"), VELUM_ITEM_ROW);
        it->right_badge = "v0.1";
    }

    /* Page 5: Edge cases — only when the caller opts in. */
    if (velum_scenario_edge) {
        velum_item_t *it;
        it = add_item(5, "edge_paged", S("Paged List", "分页列表"), VELUM_ITEM_PAGED_LIST);
        it->options = velum_scenario_zh ? k_edge_paged_zh : k_edge_paged_en;
        it->option_count = 9; it->page_size = 4; it->value.i = 8;
        it->default_value.i = 8; it->has_default = 1;

        it = add_item(5, "edge_auto", S("Auto-paged List", "自动分页列表"),
                      VELUM_ITEM_DROPDOWN);
        it->options = velum_scenario_zh ? k_edge_auto_zh : k_edge_auto_en;
        it->option_count = 10; it->value.i = 9;
        it->default_value.i = 9; it->has_default = 1;

        it = add_item(5, "edge_long", S("Long Values", "长选项"), VELUM_ITEM_DROPDOWN);
        it->options = velum_scenario_zh ? k_edge_long_zh : k_edge_long_en;
        it->option_count = 4; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_seg", S("Long Segmented", "长分段"), VELUM_ITEM_SEGMENTED);
        it->options = velum_scenario_zh ? k_edge_seg_zh : k_edge_seg_en;
        it->option_count = 4; it->value.i = 1;
        it->default_value.i = 1; it->has_default = 1;

        it = add_item(5, "edge_single", S("Single Option", "单一选项"), VELUM_ITEM_DROPDOWN);
        it->options = velum_scenario_zh ? k_edge_single_zh : k_edge_single_en;
        it->option_count = 1; it->value.i = 0;
        it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_disabled", S("Disabled Row", "禁用行"), VELUM_ITEM_DROPDOWN);
        it->options = velum_scenario_zh ? k_edge_filter_zh : k_edge_filter_en;
        it->option_count = 4; it->value.i = 1; it->disabled = 1;

        it = add_item(5, "edge_label", S("Experimental async compute pipeline",
                                         "实验性异步计算管线"), VELUM_ITEM_SWITCH);
        it->subtitle = velum_scenario_str(S("Requires a full game restart; may increase power draw on handhelds.",
                           "需要完全重启游戏；在掌机模式下可能增加功耗。"));
        it->apply_mode = VELUM_APPLY_RESTART_REQUIRED;
        it->value.i = 0; it->default_value.i = 0; it->has_default = 1;

        it = add_item(5, "edge_confirm", S("Reset experimental settings", "重置实验性设置"),
                      VELUM_ITEM_ROW);
        it->confirm_title = velum_scenario_str(S("Reset every experimental and performance setting?",
                                "重置所有实验性与性能设置？"));
        it->confirm_body = velum_scenario_str(S(
            "Graphics, performance and gamepad options will return to their defaults. "
            "Imported cheat files are kept, and no save data is touched. "
            "This cannot be undone.",
            "画质、性能与手柄选项都将恢复默认值。已导入的金手指文件会保留，存档不会受到影响。"
            "此操作无法撤销。"));
        it->confirm_destructive = 1;

        /* A picker whose verbs are chosen in its list: no step arrows, no value, no check.
         * Choosing a save fires an action; the destructive slot asks before it overwrites. */
        memset(g_edge_pick_btns, 0, sizeof g_edge_pick_btns);
        for (int b = 0; b < 3; ++b)
            g_edge_pick_btns[b].struct_size = (uint32_t)sizeof g_edge_pick_btns[b];
        set_btn(&g_edge_pick_btns[0], "save1", k_edge_saves[0]);
        g_edge_pick_btns[0].subtitle =
            velum_scenario_zh ? "12 小时 04 分 · 第四章" : "12 h 04 m · Chapter 4";
        set_btn(&g_edge_pick_btns[1], "save2", k_edge_saves[1]);
        g_edge_pick_btns[1].subtitle =
            velum_scenario_zh ? "08 小时 12 分 · 第三章" : "08 h 12 m · Chapter 3";
        g_edge_pick_btns[1].disabled = 1;
        set_btn(&g_edge_pick_btns[2], "save3", k_edge_saves[2]);
        g_edge_pick_btns[2].subtitle =
            velum_scenario_zh ? "01 小时 47 分 · 第一章" : "01 h 47 m · Chapter 1";
        g_edge_pick_btns[2].destructive = 1;
        g_edge_pick_btns[2].confirm_title =
            velum_scenario_zh ? "覆盖这个存档？" : "Overwrite this save?";
        g_edge_pick_btns[2].confirm_body =
            velum_scenario_zh ? "原存档将被替换。" : "The existing save will be replaced.";
        it = add_item(5, "edge_pick", S("Import save", "导入存档"), VELUM_ITEM_PICKER);
        it->actions = g_edge_pick_btns; it->action_count = 3;
    }

    static str2 titles[6] = { { "Graphics", "画面" }, { "Performance", "性能" },
                              { "Gamepad", "手柄" }, { "Cheats", "金手指" },
                              { "System", "系统" }, { "Edge cases", "边界" } };
    static const char *const glyphs[6] = { "◈", "◐", "⊕", "✦", "≡", "◇" };

    int pages = velum_scenario_edge ? 6 : 5;
    for (int p = 0; p < pages; ++p) {
        if (p == 3) continue;    /* page 3 owns its own item sets (empty / loaded / legacy) */
        g_pages[p].struct_size = (uint32_t)sizeof g_pages[p];
        g_pages[p].id = titles[p].en;
        g_pages[p].title = velum_scenario_zh ? titles[p].zh : titles[p].en;
        g_pages[p].glyph = glyphs[p];
        g_pages[p].items = g_items[p];
        g_pages[p].item_count = (uint32_t)g_item_n[p];
    }

    memset(&velum_scenario_schema, 0, sizeof velum_scenario_schema);
    velum_scenario_schema.struct_size = (uint32_t)sizeof velum_scenario_schema;
    /* A fictional title: the checked-in snapshots must not carry a real game's trademark. */
    velum_scenario_schema.game_title = velum_scenario_zh ? "苍岚纪行" : "Aetherfall";
    velum_scenario_schema.subtitle = velum_scenario_zh ? "1080p · 60 fps · 构建 2026.12" : "1080p · 60 fps · build 2026.12";
    velum_scenario_schema.pages = g_pages;
    velum_scenario_schema.page_count = (uint32_t)pages;
}
