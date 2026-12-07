/* Internal state. Nothing here is public: hosts include only velum.h. */
#ifndef VELUM_INTERNAL_H
#define VELUM_INTERNAL_H

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "velum.h"

#define VELUM_MAX_CMDS 2048
#define VELUM_MAX_PTR_EVENTS 64
#define VELUM_TOAST_MAX 192
#define VELUM_PAD_NAME_MAX 64
#define VELUM_MAX_ROWS 96
#define VELUM_MAX_ZONES 1024
#define VELUM_PARAGRAPH_MAX_LINES 3   /* a confirm body is clamped to this many lines (§11) */
#define VELUM_TEXT_ARENA 8192   /* per-frame storage for strings longer than text_inline */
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

int64_t velum_now_ns(void);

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
    VELUM_STR_COUNT
} velum_string_kind_t;

const velum_strings_t *velum_strings(const velum_context_t *c);   /* never NULL */
const char *velum_str(const velum_context_t *c, velum_string_kind_t kind);
const char *velum_default_string(velum_string_kind_t kind);
/* The built-in default for one kind under a controller family; hint kinds vary, the rest is
 * the GENERIC default. */
const char *velum_type_string(velum_gamepad_type_t type, velum_string_kind_t kind);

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
    VELUM_SURFACE_PADTEST = 4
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
    VELUM_ZONE_PADTEST_CLOSE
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
} velum_cmd_t;

/* ---------------------------------------------------------------------------------------------
 * Backend
 * ------------------------------------------------------------------------------------------- */

typedef struct velum_backend_vt {
    void *impl;
    int   (*frame_begin)(void *impl, velum_context_t *ctx, const velum_frame_t *f);
    int   (*draw)(void *impl, const velum_cmd_t *cmds, int32_t n);
    void  (*frame_end)(void *impl);
    float (*measure)(void *impl, const char *text, int32_t tier, float size_px);
    void  (*destroy)(void *impl);
} velum_backend_vt;

/* ---------------------------------------------------------------------------------------------
 * Context
 * ------------------------------------------------------------------------------------------- */

struct velum_context_t {
    velum_config_t cfg;
    velum_theme_t theme;
    velum_layout_preset_t layout;
    velum_lifecycle_t state;
    velum_gamepad_type_t gamepad_type;  /* chrome labels only, never semantics */
    int32_t chrome_dirty;               /* at least one frame is needed after a chrome swap */

    velum_item_t *items;        /* owned flat copy of every page's items */
    velum_page_t *pages;        /* owned; items[i].items points into `items` */
    uint32_t page_count;
    uint32_t item_total;
    char *title, *subtitle;     /* owned copies */
    velum_value_t *snapshot;    /* values at open, for needs_restart */
    int snapshot_valid;

    int32_t page;               /* current page index */
    int32_t item;               /* index among the page's visible focusable items */
    int32_t overlay;            /* 0 none, 1 list overlay, 2 confirm modal */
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
    velum_spring_t page_anim;   /* 0 -> 1 when the page content changes */
    int32_t page_dir;           /* +1 or -1: the direction of that change */
    velum_spring_t scroll;
    velum_spring_t scroll_band_s;  /* band offset; released slowly from 0 */
    float scroll_target;
    float scroll_max;           /* max_scroll from the last layout, for pointer clamping */
    float scroll_band;          /* rubber-band offset beyond the logical end, px */
    int32_t wheel_mode;         /* a scroll gesture owns the list; focus-follow resumes on input */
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
    int32_t overlay_closing;           /* 0 none, 1 list overlay, 2 confirm modal */
    int32_t overlay_closing_item;
    int32_t overlay_closing_sel;
    int32_t overlay_closing_page;

    /* One spring per item, in the flat item array: switch thumb, slider fill, segmented
     * selection. Created with the schema, because the range is the item's own.
     */
    velum_spring_t *item_springs;

    uint32_t prev_btn;
    int32_t stick_dy;
    int32_t repeat_count;
    int64_t next_repeat_ns;
    int64_t close_wait_ns;
    int64_t last_advance_ns;
    int32_t have_advanced;

    char toast[VELUM_TOAST_MAX];
    int32_t toast_error;
    int64_t toast_until_ns;
    velum_spring_t toast_y;

    /* The controller test (overlay == 3) is a read-only surface: it belongs to no schema item
     * and holds no selection. `pad_live` is the last submitted pad, so it can be compared to
     * wake a frame and is also what the surface draws. `padtest_holding` runs the hold-to-exit
     * timer whose progress `padtest_hold_frac` reports to the layout. */
    char gamepad_name[VELUM_PAD_NAME_MAX];
    velum_gamepad_t pad_live;
    int32_t padtest_dirty;
    int32_t padtest_holding;
    int64_t padtest_hold_start_ns;
    float padtest_hold_frac;

    uint32_t last_w, last_h;
    float last_dpi;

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

    pthread_mutex_t mu;
    velum_gamepad_t q_pad;
    int32_t q_pad_valid;
    int64_t q_pad_ns;
    velum_pointer_t q_ptr[VELUM_MAX_PTR_EVENTS];
    int32_t q_ptr_head, q_ptr_tail;

    velum_backend_vt be;
};

/* core.c */
void velum_page_span(const velum_context_t *c, uint32_t page, uint32_t *first, uint32_t *count);
int32_t velum_item_visible(const velum_context_t *c, const velum_item_t *it);
int32_t velum_page_visible_focusable(const velum_context_t *c, uint32_t page);
const velum_item_t *velum_find_item(const velum_context_t *c, const char *id, uint32_t *page, uint32_t *index);
void    velum_advance(velum_context_t *c, int64_t now_ns);
void    velum_server_set_value(velum_context_t *c, const velum_item_t *it, velum_value_t v);
uint32_t velum_total_visible_focusable(const velum_context_t *c);
/* 1 when the item's value differs from the baseline taken at open, so it is waiting for a
 * restart. Uses the item's index inside the context's flat item array. */
int32_t velum_item_pending_restart(const velum_context_t *c, const velum_item_t *it);
/* The single source of truth for how many options one overlay page holds. */
uint32_t velum_option_page_size(const velum_item_t *it);

/* theme.c */
void velum_theme_builtin(velum_theme_t *t, velum_theme_preset_t preset);
void velum_theme_complete(velum_theme_t *t);   /* fill 0-valued fields with defaults */

/* layout.c */
void velum_layout_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi);
/* Pure hit query against the last layout's zones; never changes page/focus/selection. */
velum_hit_t velum_hit_test(const velum_context_t *c, float x, float y);
/* Restart the focused row's ticker dwell after a pointer-driven focus change. */
void velum_row_ticker_reset(velum_context_t *c);
/* The row's laid-out height in dp, from the theme's tokens and the row's content. Shared by
 * the layout and by core's focus-pill spring so both agree on every row. */
float velum_row_h_dp(const velum_theme_t *t, const velum_item_t *it);
/* The focused row's top and height in dp above the content origin. Returns 0 when the page
 * has no visible focusable item. There is no scroll or viewport in this measurement: the
 * layout adds those, so a focus change animates even when the list itself is not moving. */
int32_t velum_focus_rect_dp(const velum_context_t *c, float *y_dp, float *h_dp);

#endif /* VELUM_INTERNAL_H */