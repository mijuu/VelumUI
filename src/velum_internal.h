/* Internal state. Nothing here is public: hosts include only velum.h.
 *
 * Module map (one compilation unit each, all inside the single libvelum):
 *   core     context, lifecycle, focus/value motion, the exported table
 *   schema   owned copies of the host's schema, language packs, and the incremental updates
 *   input    gamepad/pointer queues and the root semantics; overlay input is delegated
 *   layout   hit zones, row planning, the two presets, the hit test
 *   canvas   draw primitives: rects, text, clips, paragraphs, measure, panel chrome
 *   widgets  the closed widget set (switch, segmented, select, slider)
 *   overlay  the option list and the confirm modal, plus the surface registry
 *   toast    the non-blocking notice channel: ring queue, springs, badge and pill layout
 *   padtest  the controller test, a self-contained read-only surface
 *   info     the read-only scrollable info modal
 *   theme    colors, text utilities, presets, struct_size-safe copies, chrome strings
 *   spring   the damped spring
 *   font     glyph lookup: a CoreText or FreeType face, or a stub
 *   atlas    glyph atlas, layout runs and quad emission, shared by both backends
 *
 * Backends live in src/metal/ and src/vk/ and see only velum_backend_vt: they own their own
 * GPU state and resolve every entry point from the host's function pointers.
 *
 * A surface (overlay) is not a schema item: it registers a velum_surface_ops_t so the
 * lifecycle, input, want_frame and layout each ask the active surface instead of switching on
 * a magic number. Adding a surface is one file plus one row in velum_overlay_ops(). */
#ifndef VELUM_INTERNAL_H
#define VELUM_INTERNAL_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "velum.h"
#include "velum_platform.h"

#define VELUM_MAX_CMDS 2048
#define VELUM_MAX_PTR_EVENTS 64
#define VELUM_TOAST_MAX 192
#define VELUM_TOAST_MAX_VISIBLE 4u  /* notices dwelling at once; a fifth retires the oldest */
#define VELUM_TOAST_RING_CAP 8u     /* peak alive slots, leaving ones included */
#define VELUM_TOAST_DEFAULT_MS 2200u
#define VELUM_PAD_NAME_MAX 64
#define VELUM_MAX_ROWS 256          /* rows drawn in one frame; larger pages are culled, not cut */
#define VELUM_MAX_ZONES 1024
#define VELUM_PARAGRAPH_MAX_LINES 3   /* a confirm body is clamped to this many lines (§11) */
#define VELUM_NOTE_MAX_LINES 6        /* an inline static note is clamped to this many lines */
#define VELUM_ACTION_BAR_MAX 4        /* buttons in one VELUM_ITEM_ACTION_BAR strip */
#define VELUM_TEXT_ARENA 16384  /* per-frame storage for strings longer than text_inline */
/* A progress spring below this is visually at rest: used to decide whether a closing surface
 * is worth drawing at all. Below a quarter of a pixel, so it never pops. */
#define VELUM_ANIM_SNAP 0.002f

/* ---------------------------------------------------------------------------------------------
 * Spring
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_spring_t {
    float x, v;      /* position, velocity */
    float target;
    float omega, zeta;
    float rest_pos, rest_vel;  /* rest thresholds; 0 = the dp defaults (see velum_spring.c) */
} velum_spring_t;

void  velum_spring_init(velum_spring_t *s, float omega, float zeta, float x);
/* Same spring with the normalized rest band, for channels that move through a 0..1 range
 * (panel progress, option index, toast progress). */
void  velum_spring_init_unit(velum_spring_t *s, float omega, float zeta, float x);
void  velum_spring_set(velum_spring_t *s, float target);
void  velum_spring_step(velum_spring_t *s, float dt);
void  velum_spring_snap(velum_spring_t *s, float x);
int   velum_spring_rest(const velum_spring_t *s);

/* ---------------------------------------------------------------------------------------------
 * Small math / color / text helpers
 * ------------------------------------------------------------------------------------------- */

velum_color_t velum_color_srgb(float r, float g, float b, float a);   /* 0..255 inputs */
velum_color_t velum_color_linear(const velum_color_t *c);             /* decode to linear */
velum_color_t velum_color_mul_a(const velum_color_t *c, float k);
velum_color_t velum_color_mix(const velum_color_t *a, const velum_color_t *b, float t);
float velum_srgb_to_linear1(float c);
float velum_linear_to_srgb1(float c);
float velum_clampf(float v, float lo, float hi);

uint32_t velum_utf8_count(const char *s);                 /* codepoints */
float    velum_text_estimate(const char *s, float size);  /* fallback measure, in px */
uint64_t velum_hash_bytes(uint64_t h, const void *p, size_t n);
uint64_t velum_hash_str(uint64_t h, const char *s);

/* ---------------------------------------------------------------------------------------------
 * Slider read-out
 *
 * The text to the right of a slider track. Auto (no format) shows as many decimals as the step
 * needs and never more; value_format overrides it with one validated float conversion. Shared
 * with the tests so the rounding rule can be proven without a display.
 * ------------------------------------------------------------------------------------------- */
void velum_format_slider_value(const velum_item_t *it, char *buf, size_t cap);

int64_t velum_now_ns(void);

/* ---------------------------------------------------------------------------------------------
 * struct_size-safe copies
 *
 * Every public descriptor is append-only, so a host built against an older header passes a
 * shorter struct. These copy only the bytes the host actually declared and leave the rest at
 * zero, which makes an appended field read as "not provided" instead of as garbage.
 *
 * `src_size == 0` means "the whole struct": a caller that never filled struct_size (a
 * zero-initialized custom theme is the common case) is still read whole, and the appended
 * fields complete from the theme defaults. velum_copy_strings is stricter: an all-zero
 * strings struct is "no chrome provided", so a zero size copies nothing.
 * ------------------------------------------------------------------------------------------- */

void velum_copy_struct(void *dst, size_t dst_size, const void *src, uint32_t src_size);
/* Deep-copies each chrome string field the source declares; a NULL or unprovided field stays
 * NULL, so velum_str falls back per field instead of dropping the host's whole chrome. The
 * destination owns every string it receives: the host may release its own copy on return. */
void velum_strings_dup(velum_strings_t *dst, const velum_strings_t *src);
/* Releases every owned chrome string and zeroes the descriptor. Safe on an empty struct. */
void velum_strings_free(velum_strings_t *s);

/* The element stride of a host-supplied array: the first element's declared struct_size when it
 * is at least sizeof(uint32_t), and `elem_size` otherwise. A host compiled against an older,
 * shorter descriptor is therefore indexed correctly instead of mis-aligned from element 1 on, and
 * one compiled against a newer, longer descriptor is too (only its declared prefix is copied). */
size_t velum_elem_stride(const void *base, size_t elem_size);

/* ---------------------------------------------------------------------------------------------
 * Diagnostics
 *
 * One funnel for everything the library wants to tell a host about its own input. `c` may be NULL
 * (a failure before a context exists); in that case only ERROR is reported, straight to stderr,
 * because there is no callback to reach. With a context, ERROR/WARN/INFO reach cfg.on_log when the
 * host set one, and ERROR also reaches stderr when it did not -- a backend that failed to attach
 * must never be silent.
 *
 * The format is printf-shaped and checked by the compiler, so no call site can drift.
 * ------------------------------------------------------------------------------------------- */

#if defined(__GNUC__) || defined(__clang__)
#define VELUM_PRINTF_ATTR(fmt_idx, arg_idx) \
    __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define VELUM_PRINTF_ATTR(fmt_idx, arg_idx)
#endif

void velum_log(const velum_context_t *c, velum_log_level_t level, const char *fmt, ...)
    VELUM_PRINTF_ATTR(3, 4);

/* ---------------------------------------------------------------------------------------------
 * Localized chrome
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_string_kind_t {
    VELUM_STR_HINT_SELECT = 0,
    VELUM_STR_HINT_BACK,
    VELUM_STR_HINT_RESET,
    VELUM_STR_HINT_CATEGORY,
    VELUM_STR_CANCEL,
    VELUM_STR_CONFIRM,
    VELUM_STR_RESTART_BADGE,
    VELUM_STR_SETTINGS,
    VELUM_STR_CONFIRM_TITLE,
    VELUM_STR_RESET_TOAST,
    VELUM_STR_COUNTER_FMT,
    VELUM_STR_HINT_PAGE,
    VELUM_STR_PADTEST_TITLE,
    VELUM_STR_PADTEST_CLOSE,
    VELUM_STR_PADTEST_HOLD_EXIT,
    VELUM_STR_PADTEST_HINT,
    VELUM_STR_HINT_DETAIL,
    VELUM_STR_HINT_SECTION,
    VELUM_STR_INFO_CLOSE,
    VELUM_STR_INFO_SCROLL,
    VELUM_STR_PICK,
    VELUM_STR_COUNT
} velum_string_kind_t;

const char *velum_str(const velum_context_t *c, velum_string_kind_t kind);
const char *velum_default_string(velum_string_kind_t kind);
/* The built-in default for one kind under a controller family; hint kinds vary, the rest is
 * the GENERIC default. */
const char *velum_type_string(velum_gamepad_type_t type, velum_string_kind_t kind);

/* ---------------------------------------------------------------------------------------------
 * Built-in chrome languages
 *
 * A host should not have to translate "Cancel" and "L2 / R2  Jump" to ship a Chinese or Japanese
 * menu, and it should not have to re-derive the button glyphs per family either -- the two are
 * orthogonal, and composing them by hand is where every localization bug lives. cfg.locale picks
 * one of these presets; a host string still wins field by field.
 *
 * `velum_locale_string` is the whole fallback chain below `velum_str`: language, then controller
 * family, then kind. Each preset is a complete table, so a missing translation is a build-time
 * omission rather than a runtime fallback to English.
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_chrome_lang_t {
    VELUM_LANG_EN = 0,
    VELUM_LANG_ZH_HANS,
    VELUM_LANG_ZH_HANT,
    VELUM_LANG_JA
} velum_chrome_lang_t;

/* BCP 47 prefix matching, case-insensitive: "zh-Hans", "zh_CN" and plain "zh" are Simplified;
 * "zh-Hant", "zh-TW", "zh-HK" and "zh-MO" are Traditional; "ja" and "ja-JP" are Japanese;
 * anything else, including NULL, is English. */
velum_chrome_lang_t velum_parse_lang(const char *locale);
const char *velum_locale_string(velum_chrome_lang_t lang, velum_gamepad_type_t type,
                                velum_string_kind_t kind);

/* ---------------------------------------------------------------------------------------------
 * Hit zones
 *
 * The layout emits one draw list plus a flat set of hit zones built from the same rectangles.
 * A pointer query is a pure lookup into the zones of the active surface; it never changes page,
 * focus or selection.
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_surface_t {
    VELUM_SURFACE_NONE = 0,
    VELUM_SURFACE_ROOT = 1,
    VELUM_SURFACE_OVERLAY = 2,
    VELUM_SURFACE_MODAL = 3,
    VELUM_SURFACE_PADTEST = 4,
    VELUM_SURFACE_INFO = 5
} velum_surface_t;

typedef enum velum_zone_part_t {
    VELUM_ZONE_NONE = 0,
    VELUM_ZONE_TAB,
    VELUM_ZONE_ROW,
    VELUM_ZONE_SWITCH,
    VELUM_ZONE_SEG_CELL,
    VELUM_ZONE_STEP_LEFT,
    VELUM_ZONE_STEP_VALUE,
    VELUM_ZONE_STEP_RIGHT,
    VELUM_ZONE_LIST_OPENER,
    VELUM_ZONE_SLIDER_TRACK,
    VELUM_ZONE_SLIDER_KNOB,
    VELUM_ZONE_OVERLAY_ROW,
    VELUM_ZONE_PAGER_PREV,
    VELUM_ZONE_PAGER_NEXT,
    VELUM_ZONE_MODAL_BUTTON,
    VELUM_ZONE_PADTEST_CLOSE,
    VELUM_ZONE_INFO_BTN,        /* the row's info marker: opens the detail modal */
    VELUM_ZONE_INFO_CLOSE,      /* the info modal's Close button */
    VELUM_ZONE_ACTION_BTN,      /* one button of a VELUM_ITEM_ACTION_BAR strip */
    VELUM_ZONE_RAIL_ACTION      /* the rail action's round button (chrome, not a row) */
} velum_zone_part_t;

typedef struct velum_zone_t {
    float x, y, w, h;
    int32_t surface;    /* velum_surface_t */
    int32_t part;       /* velum_zone_part_t */
    int32_t item;       /* raw index in c->items; -1 for tabs */
    int32_t focus;      /* visible focus index for a root row; -1 otherwise */
    int32_t index;      /* part-specific: page, cell, option, button; -1 if none */
    int32_t priority;   /* higher wins inside a surface */
} velum_zone_t;

typedef struct velum_hit_t {
    float x, y, w, h;   /* the matched zone rect (zero when nothing matched) */
    int32_t part;       /* velum_zone_part_t */
    int32_t surface;    /* velum_surface_t */
    int32_t item;
    int32_t focus;
    int32_t index;
    int32_t outside;    /* 1 = the point is outside the active panel */
} velum_hit_t;

/* A pointer press remembers the zone it started on. Activation requires the matching UP to
 * resolve to the same surface/part/item/index; a drag cancels it. */
typedef struct velum_press_t {
    int32_t valid;
    int32_t surface, part, item, focus, index;
    int32_t outside;    /* the DOWN was outside the active panel */
    int32_t dragging;   /* a slider drag is in progress */
    int32_t drag_item;  /* slider item index while dragging */
    int32_t scroll_drag;/* a root scroll drag is in progress (cancels activation) */
    float x, y;         /* DOWN point, display pixels */
    float drag_x, drag_w;  /* the track rect used to map x -> value */
    float scroll_start; /* scroll position at DOWN, for a scroll drag */
} velum_press_t;

/* ---------------------------------------------------------------------------------------------
 * Draw list
 * ------------------------------------------------------------------------------------------- */

typedef enum velum_cmd_kind_t {
    VELUM_CMD_BACKDROP = 0,
    VELUM_CMD_RECT     = 1,
    VELUM_CMD_TEXT     = 2,
    VELUM_CMD_CLIP     = 3
} velum_cmd_kind_t;

typedef struct velum_cmd_t {
    int32_t kind;
    float x, y, w, h;
    float radius;
    velum_color_t fill;      /* RECT: top; TEXT: color; BACKDROP: dim color */
    velum_color_t fill2;     /* RECT: bottom (equal to fill for a flat fill) */
    velum_color_t border;
    velum_color_t shadow;
    float border_w;
    float shadow_blur;
    float shadow_off;
    float shadow_alpha;
    float glass;             /* 0..1: how much of the cached blurred backdrop to sample */
    const char *text;
    /* Short strings built on the layout's stack (a slider value, a page counter) must outlive
     * the call that formatted them: the backend walks this list after layout has returned.
     * Anything longer is copied into the context's text arena instead. */
    char text_inline[32];
    int32_t tier;            /* 0 title, 1 body, 2 caption */
    int32_t align;           /* 0 left, 1 center, 2 right */
    float max_w;
    float size;              /* pixel size for TEXT */
    float scale;             /* TEXT: affine glyph scale about (x, y); 0 or 1 = unscaled */
    /* RECT surface finish (appended: internal only). [0] paper grain 0..1, [1] inner vignette
     * 0..1, [2] inner hairline inset in px (0 = off), [3] the frame's dp -> px factor, so a
     * grain cell stays the same optical size at every scale. All zero is a plain fill. */
    float effect[4];
} velum_cmd_t;

/* ---------------------------------------------------------------------------------------------
 * Backend
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_backend_vt {
    void *impl;
    /* Records the whole frame. Both backends emit every command inside this one entry point:
     * the Vulkan backend has work that is illegal inside a render pass (the atlas copy, the
     * cached blur) and the host hands over a command buffer that is already recording. There is
     * therefore no separate draw or frame_end step that could fall out of step with it. */
    int   (*render)(void *impl, velum_context_t *ctx, const velum_frame_t *f);
    float (*measure)(void *impl, const char *text, int32_t tier, float size_px);
    /* Optional: reopen the glyph rasterizer for a new locale. A backend that has no atlas (or
     * a build with no rasterizer) may leave this NULL; the chrome words still switch, because
     * they come from the context, not from the atlas. */
    void  (*set_locale)(void *impl, const char *locale, const char *font_path);
    void  (*destroy)(void *impl);
} velum_backend_vt;

/* ---------------------------------------------------------------------------------------------
 * Overlays
 * ------------------------------------------------------------------------------------------- */

/* Named values for c->overlay: the numeric values are part of the tests' expectations and of
 * the state the closing fade reads back. */
typedef enum velum_overlay_kind_t {
    VELUM_OVERLAY_NONE    = 0,
    VELUM_OVERLAY_LIST    = 1,
    VELUM_OVERLAY_CONFIRM = 2,
    VELUM_OVERLAY_PADTEST = 3,
    VELUM_OVERLAY_INFO    = 4
} velum_overlay_kind_t;

typedef struct velum_layout_t velum_layout_t;   /* defined in velum_draw.h, layout-private */

/* ---------------------------------------------------------------------------------------------
 * Toast channel
 * ------------------------------------------------------------------------------------------- */

/* One notice. `duration` and `elapsed` are seconds of dwell; the two springs are the visual
 * channels: `alpha` is the 0..1 fade (and the 0.96 -> 1.0 scale), `offset_y` is the slot's
 * displacement in dp away from the anchor edge, so a newly posted notice pushes the older ones
 * further into the stack instead of teleporting them. `just_posted` guards the first step against
 * a clock jump: a stall before the post must not be charged to the new notice's dwell. */
typedef struct velum_toast_slot_t {
    char text[VELUM_TOAST_MAX];
    velum_toast_icon_t icon;
    float duration, elapsed;
    int32_t exiting;            /* the dwell is over: only the fade is still running */
    int32_t just_posted;
    velum_spring_t alpha;
    velum_spring_t offset_y;
} velum_toast_slot_t;

/* Slot 0 is the oldest. The queue is compacted on retirement, so a slot removal closes the gap
 * even when a later notice leaves first. */
typedef struct velum_toast_queue_t {
    velum_toast_slot_t slots[VELUM_TOAST_RING_CAP];
    uint32_t head, count;
} velum_toast_queue_t;

/* What one surface contributes to the lifecycle. A member may be NULL: a surface that draws
 * only (the controller test has no schema-backed selection) leaves the rest out. */
typedef struct velum_surface_ops_t {
    velum_surface_t hit_surface;
    int32_t captures_menu;   /* 1 = owns the Menu button too, so Menu cannot close the menu */
    /* The surface is leaving: drop its own state. Called before c->overlay is cleared. */
    void    (*on_close)(velum_context_t *c);
    void    (*on_gamepad)(velum_context_t *c, uint32_t btn, uint32_t pressed, int64_t now_ns);
    /* Every advance, pad or no pad: a surface may run on the clock (a hold-to-exit timer). */
    void    (*on_pad_state)(velum_context_t *c, int32_t pad_changed, int64_t now_ns);
    void    (*on_pointer_down)(velum_context_t *c, const velum_hit_t *hit);
    void    (*on_pointer_activate)(velum_context_t *c, const velum_press_t *pr);
    /* A wheel or trackpad scroll while this surface is on top; the surface decides what scrolls. */
    void    (*on_scroll)(velum_context_t *c, float scroll_dy);
    int32_t (*want_frame)(velum_context_t *c, int64_t now_ns);
    int32_t (*hint_strings)(const velum_context_t *c, const char *out[4]);
    void    (*layout)(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                      float open_t, float ot, int32_t interactive);
} velum_surface_ops_t;

/* ---------------------------------------------------------------------------------------------
 * Language packs
 *
 * Content localization keeps two copies of every translatable string: the host's source (the
 * lookup key and the fallback) and the display copy for the active language. Only the display
 * copy lives on the item, so a language switch re-resolves in place without asking the host for
 * the schema again. Chrome gets a third layer: host strings > active pack > built-in preset.
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_btn_src_t {
    char *label, *confirm_title, *confirm_body, *subtitle;
} velum_btn_src_t;

typedef struct velum_item_src_t {
    char *label, *subtitle, *confirm_title, *confirm_body, *detail_text;
    char **options;
    char **option_subtitles;
    uint32_t option_count;
    velum_btn_src_t *actions;
    uint32_t action_count;
} velum_item_src_t;

typedef struct velum_page_src_t {
    char *title;
} velum_page_src_t;

typedef struct velum_lang_pack_t {
    char *locale;
    velum_translation_t *pairs;   /* owned: source and localized are copies */
    uint32_t pair_count;
    velum_strings_t strings;      /* owned copy; struct_size 0 when the pack has no chrome */
} velum_lang_pack_t;

/* ---------------------------------------------------------------------------------------------
 * Context
 * ------------------------------------------------------------------------------------------- */

/* The controller test surface (overlay == 3): read-only, belongs to no schema item and holds no
 * selection. `live` is the last submitted pad, so it can be compared to wake a frame and is also
 * what the surface draws. `holding` runs the hold-to-exit timer whose progress `hold_frac` reports
 * to the layout. */
typedef struct velum_padtest_state_t {
    char name[VELUM_PAD_NAME_MAX];
    velum_gamepad_t live;
    int32_t dirty;            /* the surface needs a frame: the pad or the timer moved */
    int32_t holding;
    int64_t hold_start_ns;
    float hold_frac;          /* 0..1 progress of the hold-to-exit bar */
} velum_padtest_state_t;

/* The read-only info modal (overlay == 4). The strings are owned copies, freed once the closing
 * surface has faded out. `from_row` is 1 when the surface was opened from the focused root row
 * rather than by the host, so that row can keep its detail chip lit while the modal is up. */
typedef struct velum_info_state_t {
    char *title;
    char *body;
    velum_spring_t scroll;
    float scroll_target;
    float scroll_max;
    float view_h;             /* viewport height from the last layout, for pointer clamping */
    int32_t from_row;
} velum_info_state_t;

/* The host-facing queues. One mutex covers both: a gamepad snapshot slot and a ring of pointer
 * events drained by the next submit. Kept apart from the rest of the context because every write
 * goes through this lock, while the menu itself is single-threaded. */
typedef struct velum_input_queue_t {
    velum_mutex_t mu;
    velum_gamepad_t pad;
    int32_t pad_valid;
    int64_t pad_ns;
    velum_pointer_t ptr[VELUM_MAX_PTR_EVENTS];
    int32_t ptr_head, ptr_tail;
} velum_input_queue_t;

struct velum_context_t {
    velum_config_t cfg;
    velum_theme_t theme;
    /* The host's custom theme, copied: cfg.custom_theme points here so a host may free the
     * struct it passed, and set_theme(NULL) still restores it after a live override. */
    velum_theme_t custom_theme;
    int32_t has_custom_theme;
    velum_layout_preset_t layout;
    velum_lifecycle_t state;
    velum_gamepad_type_t gamepad_type;  /* chrome labels only, never semantics */
    int32_t chrome_dirty;               /* at least one frame is needed after a chrome swap */
    velum_change_fn on_change;          /* user-driven value changes; NULL = not reported */
    char *font_path;                    /* owned copy of cfg.font_path, or NULL */
    /* The chrome the host handed over, deep-copied: cfg.strings is never retained, so a host may
     * free its own struct (and every string in it) as soon as the call returns. */
    velum_strings_t owned_strings;
    char *locale;                       /* owned copy of cfg.locale, or NULL */
    /* Derived once from `locale`: the chrome preset used under the host's own strings. */
    velum_chrome_lang_t lang;

    velum_item_t *items;        /* owned flat copy of every page's items */
    velum_page_t *pages;        /* owned; items[i].items points into `items` */
    uint32_t page_count;
    uint32_t item_total;
    char *title, *subtitle;     /* owned copies */
    /* The same pages, items and titles with the host's untranslated strings: what a language
     * switch re-resolves from. item_src is parallel to `items`, page_src to `pages`. */
    velum_item_src_t *item_src;
    velum_page_src_t *page_src;
    char *src_title, *src_subtitle;
    velum_value_t *snapshot;    /* values at open, for needs_restart */
    int snapshot_valid;

    /* Registered language packs and the one the current locale selected, plus its chrome layer.
     * `active_lang` is -1 when no pack matches (content stays at its source strings). */
    velum_lang_pack_t *langs;
    uint32_t lang_count;
    int32_t active_lang;
    velum_strings_t lang_strings;

    int32_t page;               /* current page index */
    int32_t item;               /* index among the page's visible focusable items */
    int32_t overlay;            /* velum_overlay_kind_t */
    int32_t overlay_sel;
    int32_t overlay_page;       /* PAGED_LIST page inside the overlay */

    /* Long-option ticker: the selected overlay row scrolls after a dwell. reset on every
     * selection/page change; only a list overlay (overlay == 1) can drive it. */
    int64_t ticker_start_ns;
    int32_t ticker_pending;     /* overflowed: at least one frame is needed */
    int32_t ticker_active;      /* past the dwell, scrolling */

    /* The same ticker for the focused list-backed value in the root list (mutually exclusive
     * with the overlay ticker above). */
    int64_t row_ticker_start_ns;
    int32_t row_ticker_pending;
    int32_t row_ticker_active;

    velum_spring_t panel;       /* 0 closed .. 1 open */
    velum_spring_t focus_y, focus_h;  /* focus pill, in dp above the content origin */
    int32_t focus_valid;        /* focus_y/focus_h carry a real rect */
    velum_spring_t tab_anim;    /* (float)page: the rail or sidebar indicator */
    velum_spring_t rail_anim;   /* 0 idle .. 1 the rail action has focus */
    velum_spring_t page_anim;   /* 0 -> 1 when the page content changes */
    int32_t page_dir;           /* +1 or -1: the direction of that change */
    velum_spring_t scroll;
    velum_spring_t scroll_band_s;  /* band offset; released slowly from 0 */
    float scroll_target;
    float scroll_max;           /* max_scroll from the last layout, for pointer clamping */
    float scroll_band;          /* rubber-band offset beyond the logical end, px */
    int32_t wheel_mode;         /* a scroll gesture owns the list; focus-follow resumes on input */
    int32_t pointer_input;      /* the last input was a pointer: draw no focus emphasis */
    int32_t wheel_end;          /* -1 top / +1 bottom while a wheel holds a band; 0 inside */
    int32_t wheel_live;         /* the wheel is still extending a band, not returning it */
    int64_t wheel_last_ns;      /* last wheel event, for the idle band release */

    /* Overlay and modal motion. `overlay_anim` runs 0 -> 1 on open and 1 -> 0 on close; a
     * closing surface keeps its last content in the `closing_*` snapshot so it can fade out
     * after the state has already returned to the root list. */
    velum_spring_t overlay_anim;
    velum_spring_t overlay_sel_anim;   /* row within the page, or the modal's button */
    velum_spring_t overlay_page_anim;  /* 0 -> 1 when the overlay page changes */
    int32_t overlay_page_dir;
    int32_t overlay_closing;           /* velum_overlay_kind_t */
    int32_t overlay_closing_item;
    int32_t overlay_closing_sel;
    int32_t overlay_closing_page;
    /* Which button of a VELUM_ITEM_ACTION_BAR the confirmation belongs to; -1 when the surface
     * was opened from an ordinary ROW. `overlay_closing_action_idx` survives the close so the
     * fading surface still knows which button it is confirming. */
    int32_t overlay_action_idx;
    int32_t overlay_closing_action_idx;

    /* The category rail's top-level action (velum_rail_action_t): chrome, not a page item, so it
     * owns no schema entry and survives page changes. `rail_confirm` marks an open confirmation
     * as the button's; the fading surface reads `overlay_closing_rail` instead. */
    char *rail_id, *rail_label, *rail_confirm_title, *rail_confirm_body;
    /* The rail action's source strings, for a live language switch. */
    char *rail_src_label, *rail_src_confirm_title, *rail_src_confirm_body;
    int32_t rail_set, rail_destructive, rail_icon;
    int32_t rail_focus;
    int32_t rail_confirm;
    int32_t overlay_closing_rail;

    /* A confirmation the host opened itself (api->open_confirm_modal): a verb with no schema row
     * behind it, so its strings live here rather than on an item. `host_confirm` marks the live
     * surface; `overlay_closing_host_confirm` is what the fading surface reads after the state
     * has already returned to the root list. */
    int32_t host_confirm;
    int32_t overlay_closing_host_confirm;
    int32_t host_confirm_destructive;
    char *host_confirm_id, *host_confirm_title, *host_confirm_body;

    /* One byte per item, parallel to `items`: 1 = hidden by api->set_item_hidden. Kept apart
     * from the item itself so a page replacement rebuilds the descriptors without losing which
     * rows the host has hidden for this session. */
    uint8_t *item_hidden;

    /* One spring per item, in the flat item array: switch thumb, slider fill, segmented
     * selection. Created with the schema, because the range is the item's own.
     */
    velum_spring_t *item_springs;

    uint32_t prev_btn;
    /* The direction a held left stick is currently standing in: one of the four nav bits, or 0.
     * Separate from `prev_btn` because the stick has its own release threshold (§8). */
    uint32_t stick_dir;
    int32_t repeat_count;
    int64_t next_repeat_ns;
    int64_t close_wait_ns;
    int64_t last_advance_ns;
    int32_t have_advanced;

    /* The toast channel is independent of the menu: it is not a surface, owns no focus and no
     * hit zones, and keeps running while the menu is closed. `toast_anchor` is the stack's
     * corner; it is read at layout time, so changing it moves live notices too. */
    velum_toast_queue_t toast_q;
    velum_toast_anchor_t toast_anchor;

    /* The controller test (overlay == 3) is a read-only surface: see velum_padtest_state_t. */
    velum_padtest_state_t padtest;

    uint32_t last_w, last_h;
    float last_dpi;
    /* Root page metrics from the last layout, so input can answer "is there anything to jump
     * to" without measuring text itself. */
    float page_total_h, page_view_h;
    float last_content_w;
    int32_t page_has_sections;

    /* One page's planned rows, rebuilt every layout and sized to that page. The buffer grows on
     * demand, so a 400-row imported list is one allocation, not a hard-coded cap. */
    void *plan_buf;
    uint32_t plan_cap;

    /* The read-only info modal (overlay == 4): see velum_info_state_t. */
    velum_info_state_t info;

    velum_cmd_t cmds[VELUM_MAX_CMDS];
    int32_t cmd_n;
    /* A label the host owns can be pointed at directly, but a string the layout formats
     * (a wrapped paragraph line, a slider value) lives on the layout's stack and must be
     * copied before layout returns. Short ones fit text_inline; the rest go here, and the
     * arena is emptied every frame together with the command list. */
    char text_arena[VELUM_TEXT_ARENA];
    uint32_t text_arena_used;

    /* `select_form` is decided once per row by the layout (a SEGMENTED row whose options do not
     * fit as pills renders as a select) and reused by input, so drawing and acting never
     * disagree about which form the user is looking at. */
    struct { float x, y, w, h; int32_t focusable; int32_t first, count, page, vis_index;
             int32_t select_form; } rows[VELUM_MAX_ROWS];
    int32_t row_n;
    struct { float x, y, w, h; int32_t index; } tabs[16];
    int32_t tab_n;
    /* Built fresh every layout from the same rects the draw list uses. */
    velum_zone_t zones[VELUM_MAX_ZONES];
    int32_t zone_n;
    velum_press_t press;
    float panel_x, panel_y, panel_w, panel_h;   /* last laid-out panel rect (hit testing) */
    float ui_scale;                             /* dp -> px for this frame */
    float ins_l, ins_t, ins_r, ins_b;           /* safe insets, display pixels */
    int64_t now_ns;                             /* the time the host last reported */

    /* The host's queues: see velum_input_queue_t. */
    velum_input_queue_t inq;

    velum_backend_vt be;
};

/* schema.c — owned copies of the host's schema, plus the incremental updates */
/* A heap copy of `s`, or NULL when `s` is NULL. Shared with info.c, which owns its strings the
 * same way. */
char *velum_dup_str(const char *s);
/* Releases every string the schema owns: item fields, options, actions and page headers. The
 * context keeps its pointers cleared, so a second call is safe. */
void  velum_schema_free(velum_context_t *c);
void  velum_set_schema(velum_context_t *c, const velum_schema_t *schema);
/* Replaces one page's items in place, matched by page id: every other page, the focus row (by
 * item id) and the scroll position survive. */
void  velum_set_page(velum_context_t *c, const char *page_id, const velum_page_t *page);
/* Cheap per-row state: a disabled flag and a short right-hand badge. Never moves focus. */
void  velum_set_item_state(velum_context_t *c, const char *item_id, int32_t disabled,
                           const char *right_badge);
/* Programmatic visibility, independent of `visible_if_id`: survives set_page on another page. */
void  velum_set_item_hidden(velum_context_t *c, const char *item_id, int32_t hidden);

/* schema.c — language packs. `set_languages` replaces the table; `select` re-matches the
 * current locale and applies content and chrome live. `tr_dup` returns an owned copy of `source`
 * translated through the active pack, or an owned copy of the source when there is no pair. */
void  velum_languages_set(velum_context_t *c, const velum_language_t *langs, uint32_t count);
void  velum_language_select(velum_context_t *c);
void  velum_languages_free(velum_context_t *c);
char *velum_tr_dup(velum_context_t *c, const char *source);

/* core.c — schema and focus */
void velum_page_span(const velum_context_t *c, uint32_t page, uint32_t *first, uint32_t *count);
int32_t velum_item_visible(const velum_context_t *c, const velum_item_t *it);
int32_t velum_page_visible_focusable(const velum_context_t *c, uint32_t page);
const velum_item_t *velum_find_item(const velum_context_t *c, const char *id, uint32_t *page, uint32_t *index);
/* 1 when the page shows at least one visible section header: L2/R2 then jump between sections
 * instead of by a viewport. */
int32_t velum_page_has_sections(const velum_context_t *c, uint32_t page);
/* One L2 (dir < 0) or R2 (dir > 0) press at the root. Returns 1 when focus moved. */
int32_t velum_jump_section_or_page(velum_context_t *c, int32_t dir);
/* A user-driven value change: velum_value_set plus the host's on_change callback. */
void    velum_value_set_user(velum_context_t *c, velum_item_t *it, velum_value_t v);
void    velum_advance(velum_context_t *c, int64_t now_ns);
/* Lifecycle entry points the input surface and the api table both call. */
void    velum_open(velum_context_t *c, int64_t now_ns);
void    velum_request_close(velum_context_t *c, int64_t now_ns);
void    velum_server_set_value(velum_context_t *c, const velum_item_t *it, velum_value_t v);
uint32_t velum_total_visible_focusable(const velum_context_t *c);
/* 1 when the item's value differs from the baseline taken at open, so it is waiting for a
 * restart. Uses the item's index inside the context's flat item array. */
int32_t velum_item_pending_restart(const velum_context_t *c, const velum_item_t *it);
/* The single source of truth for how many options one overlay page holds. */
uint32_t velum_option_page_size(const velum_item_t *it);
/* How many entries a pushed option list shows: `option_count` for a list-backed value, the
 * button count for a PICKER. */
uint32_t velum_list_count(const velum_item_t *it);

/* core.c — state transitions the input and overlay modules drive */
void velum_sfx(velum_context_t *c, velum_sfx_t id);
const velum_item_t *velum_focused_item(const velum_context_t *c);
/* 0 while a pointer drives the menu: the focus state exists, its emphasis is not drawn. */
int32_t velum_focus_visible(const velum_context_t *c);
velum_item_t *velum_item_at(velum_context_t *c, int32_t index);
void    velum_clamp_focus(velum_context_t *c);
void    velum_sync_focus_spring(velum_context_t *c, int32_t snap);
void    velum_switch_page(velum_context_t *c, int32_t new_page, int32_t dir);
void    velum_value_set(velum_context_t *c, velum_item_t *it, velum_value_t v);
void    velum_step_item(velum_context_t *c, velum_item_t *it, int32_t dir);
void    velum_row_ticker_clear(velum_context_t *c);
/* The spring target for a widget's rendered state, in the widget's own range: 0..1 for a switch
 * or slider, an option index for a segmented control or an action strip. schema.c seeds each
 * item's spring with it, and core drives it afterwards. */
float   velum_item_spring_target(const velum_item_t *it);
/* 0 -> target now, or 1 -> snap instead of animating. */
void    velum_sync_item_spring(velum_context_t *c, const velum_item_t *it, int32_t snap);
/* Records the values the schema opened with, for needs_restart. */
void    velum_snapshot_take(velum_context_t *c);
/* The layout decides whether a SEGMENTED row shows pills or a select; input reads it back. */
int32_t velum_row_select_form(const velum_context_t *c, const velum_item_t *it);

/* core.c — runtime setters, mirroring the config fields of the same name. Each preserves the
 * page, focus and values; only what the field controls changes, on the next frame. */
void velum_set_layout_preset(velum_context_t *c, velum_layout_preset_t preset);
void velum_set_user_scale(velum_context_t *c, float user_scale);
void velum_set_display_class(velum_context_t *c, velum_display_class_t display_class);
void velum_set_locale(velum_context_t *c, const char *locale);

/* Open on a named page. On a closed menu this opens it and fires on_open; on an open menu it is
 * a navigation and fires nothing. An unknown id falls back to the first page. */
void velum_open_page(velum_context_t *c, const char *page_id, int64_t now_ns);

/* The host's own confirmation (overlay.c): a verb with no schema row, so the strings live on the
 * context. `destructive` starts the cursor on Cancel. */
void velum_open_host_confirm(velum_context_t *c, const char *action_id, const char *title,
                             const char *body, int32_t destructive, int64_t now_ns);
void velum_host_confirm_free(velum_context_t *c);

/* Restore every item with a default, without reporting on_change. Returns how many changed. */
uint32_t velum_reset_all_defaults(velum_context_t *c);
/* Visit every value-bearing item in schema order, for a save or a mirror. */
void velum_for_each_value(velum_context_t *c, velum_visit_value_fn visit, void *user);

/* input.c */
void velum_submit_gamepad(velum_context_t *c, const velum_gamepad_t *pad, int64_t now_ns);
void velum_submit_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now_ns);
void velum_press_clear(velum_context_t *c);
void velum_scroll_gesture_end(velum_context_t *c);
/* Applies one gamepad snapshot: overlay surfaces first, then the root truth table. */
void velum_input_handle_gamepad(velum_context_t *c, uint32_t now_btn, uint32_t pressed,
                                int64_t now_ns);
void velum_input_handle_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now_ns);
/* One frame of scroll: the wheel band release and the two springs. */
void velum_input_step_scroll(velum_context_t *c, float dt, int64_t now_ns);

/* toast.c */
/* Both post paths own a copy of the string and never touch focus, the page, the overlay or a
 * hit zone: the channel is a display, not an input surface. */
void    velum_post_toast(velum_context_t *c, const char *message, int32_t is_error,
                         uint32_t duration_ms);
void    velum_post_toast_ex(velum_context_t *c, const char *message, velum_toast_icon_t icon,
                            uint32_t duration_ms);
void    velum_toast_init(velum_context_t *c);
/* Where the stack sits. An out-of-range value falls back to the top centre. */
void    velum_set_toast_anchor(velum_context_t *c, velum_toast_anchor_t anchor);
void    velum_toast_step(velum_context_t *c, float dt);
void    velum_toast_apply_theme(velum_context_t *c);
int32_t velum_toast_want_frame(const velum_context_t *c);
/* 1 while at least one notice is on screen: the menu may be fully closed and still need frames. */
int32_t velum_toast_has_visible(const velum_context_t *c);

/* overlay.c */
/* The active surface's contribution, or NULL at the root list. */
const velum_surface_ops_t *velum_overlay_ops(velum_overlay_kind_t kind);
void velum_overlay_enter(velum_context_t *c, int32_t kind, const velum_item_t *it);
void velum_overlay_close(velum_context_t *c);
void velum_open_option_overlay(velum_context_t *c, const velum_item_t *it);
void velum_open_confirm_modal(velum_context_t *c, const velum_item_t *it);
void velum_open_rail_confirm(velum_context_t *c);   /* the rail action's confirmation (chrome, no item) */
void velum_confirm_fire(velum_context_t *c, const velum_item_t *it, int32_t confirmed);
/* Opens the confirmation for one button of an ACTION_BAR strip or one option of a PICKER (or for
 * the item itself when it carries its own confirm_title). */
void velum_open_action_confirm(velum_context_t *c, const velum_item_t *it, int32_t btn_idx);
/* Dims the frame and asks the active (or closing) surface to lay itself out. */
void velum_layout_overlay(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                          float open_t);

/* padtest.c */
void velum_padtest_reset(velum_context_t *c);
void velum_open_gamepad_test(velum_context_t *c, int64_t now_ns);
extern const velum_surface_ops_t velum_surface_padtest;

/* info.c */
void velum_info_reset(velum_context_t *c);   /* drop the surface state, keep the strings */
void velum_info_free(velum_context_t *c);    /* release the copied title and body */
void velum_open_info_modal(velum_context_t *c, const char *title, const char *body,
                           int64_t now_ns);
/* Opens the details of the focused root row; 1 when the row had a detail_text. */
int32_t velum_open_row_info(velum_context_t *c, int64_t now_ns);
extern const velum_surface_ops_t velum_surface_info;

/* theme.c */
void velum_theme_builtin(velum_theme_t *t, velum_theme_preset_t preset);
void velum_theme_complete(velum_theme_t *t);   /* fill 0-valued fields with defaults */
/* Ink that reads on a solid accent/warn/danger fill. `text_on_accent` when the theme sets one,
 * otherwise the historical `toast_bg` (which is the dark ink on those dark themes). Always
 * returns full opacity: a translucent label on a solid disc is unreadable at any size. */
velum_color_t velum_ink_on_accent(const velum_theme_t *t);
/* The switch and slider knob. `control_thumb` when the theme sets one, otherwise
 * `text_primary`, which is what the dark presets have always drawn. */
velum_color_t velum_control_thumb(const velum_theme_t *t);

/* layout.c */
void velum_layout_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi);
/* Pure hit query against the last layout's zones; never changes page/focus/selection. */
velum_hit_t velum_hit_test(const velum_context_t *c, float x, float y);
/* Restart the focused row's ticker dwell after a pointer-driven focus change. */
void velum_row_ticker_reset(velum_context_t *c);
/* The row's laid-out height in dp, from the theme's tokens and the row's content. Shared by
 * the layout and by core's focus-pill spring so both agree on every row. */
float velum_row_h_dp(const velum_theme_t *t, const velum_item_t *it);
/* Any item's laid-out height in dp, static or focusable. `col_w_px` is the column the item is
 * laid out in, because a note wraps to its content width. Needs the context to measure. */
float velum_item_h_dp(velum_context_t *c, const velum_item_t *it, float col_w_px, float s);
/* The focused row's top and height in dp above the content origin. Returns 0 when the page
 * has no visible focusable item. There is no scroll or viewport in this measurement: the
 * layout adds those, so a focus change animates even when the list itself is not moving. */
int32_t velum_focus_rect_dp(const velum_context_t *c, float *y_dp, float *h_dp);

/* core.c — an ACTION_BAR strip. The bar is one focus stop; `value.i` is the selected button,
 * and a disabled button is skipped rather than selected. None of these ever call on_change: the
 * strip is an action, not a value. The strip is painted by widgets.c, but its semantics, like
 * every other value's, belong to core. */
void    velum_action_bar_step(velum_context_t *c, velum_item_t *it, int32_t dir);
void    velum_action_bar_select(velum_context_t *c, velum_item_t *it, int32_t idx);
void    velum_action_bar_activate(velum_context_t *c, velum_item_t *it, int32_t idx);
/* The next enabled button from `from` in `dir`, or -1 when none is enabled. schema.c uses it to
 * move a selection off a button that has just been disabled. */
int32_t velum_action_bar_next(const velum_item_t *it, int32_t from, int32_t dir, uint32_t n);

#endif /* VELUM_INTERNAL_H */