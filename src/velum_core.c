/* Lifecycle, input, focus stack, overlays and the frame entry point.
 *
 * Threading model: any thread may submit input; only the render thread calls advance/render.
 * Everything else is single-threaded by contract. */
#define _DARWIN_C_SOURCE 1

#include "velum_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* ---------------------------------------------------------------------------------------------
 * Theme entry points (velum_theme.c)
 * ------------------------------------------------------------------------------------------- */

void  velum_theme_builtin(velum_theme_t *t, velum_theme_preset_t preset);

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

void velum_post_toast(velum_context_t *c, const char *message, int32_t is_error, uint32_t duration_ms);
void velum_open(velum_context_t *c, int64_t now_ns);
void velum_request_close(velum_context_t *c, int64_t now_ns);

static void sfx(velum_context_t *c, velum_sfx_t id) {
    if (c->cfg.on_sfx) c->cfg.on_sfx(c->cfg.user, id);
}

static void press_clear(velum_context_t *c) {
    memset(&c->press, 0, sizeof c->press);
}

/* The controller test keeps no state worth carrying across an open or a close: its hold timer
 * and its pending repaint are dropped with the surface. */
static void padtest_reset(velum_context_t *c) {
    c->padtest_holding = 0;
    c->padtest_hold_start_ns = 0;
    c->padtest_hold_frac = 0.0f;
    c->padtest_dirty = 0;
}

/* Forgets the current scroll gesture: focus-follow may resume and any held band is dropped.
 * The spring target itself is left alone, so an in-flight return can finish. */
static void scroll_gesture_end(velum_context_t *c) {
    c->wheel_mode = 0;
    c->scroll_band = 0.0f;
    c->wheel_end = 0;
    c->wheel_live = 0;
    c->wheel_last_ns = 0;
    velum_spring_snap(&c->scroll_band_s, 0.0f);
}

/* ---------------------------------------------------------------------------------------------
 * Schema helpers
 * ------------------------------------------------------------------------------------------- */

int32_t velum_item_visible(const velum_context_t *c, const velum_item_t *it) {
    if (!it->visible_if_id) return 1;
    for (uint32_t i = 0; i < c->item_total; ++i)
        if (strcmp(c->items[i].id, it->visible_if_id) == 0)
            return c->items[i].value.i == it->visible_if_int;
    return 1;   /* a dangling condition must not hide the item forever */
}

void velum_page_span(const velum_context_t *c, uint32_t page, uint32_t *first, uint32_t *count) {
    uint32_t f = 0;
    for (uint32_t i = 0; i < page && i < c->page_count; ++i) f += c->pages[i].item_count;
    *first = f;
    *count = page < c->page_count ? c->pages[page].item_count : 0;
}

int32_t velum_page_visible_focusable(const velum_context_t *c, uint32_t page) {
    uint32_t first, count;
    velum_page_span(c, page, &first, &count);
    int32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (it->focusable && velum_item_visible(c, it)) ++n;
    }
    return n;
}

uint32_t velum_total_visible_focusable(const velum_context_t *c) {
    uint32_t n = 0;
    for (uint32_t p = 0; p < c->page_count; ++p) n += (uint32_t)velum_page_visible_focusable(c, p);
    return n;
}

const velum_item_t *velum_find_item(const velum_context_t *c, const char *id, uint32_t *page_out, uint32_t *index_out) {
    if (!id) return NULL;
    for (uint32_t i = 0; i < c->item_total; ++i) {
        if (c->items[i].id && strcmp(c->items[i].id, id) == 0) {
            if (page_out || index_out) {
                uint32_t base = 0;
                for (uint32_t p = 0; p < c->page_count; ++p) {
                    if (i < base + c->pages[p].item_count) {
                        if (page_out) *page_out = p;
                        if (index_out) *index_out = i - base;
                        break;
                    }
                    base += c->pages[p].item_count;
                }
            }
            return &c->items[i];
        }
    }
    return NULL;
}

static const velum_item_t *focused_item(const velum_context_t *c) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!it->focusable || !velum_item_visible(c, it)) continue;
        if (k == c->item) return it;
        ++k;
    }
    return NULL;
}

/* Keeps focus valid after visibility flips or a page change. */
static void clamp_focus(velum_context_t *c) {
    if (c->page_count == 0) { c->page = 0; c->item = 0; return; }
    if (c->page < 0) c->page = 0;
    if ((uint32_t)c->page >= c->page_count) c->page = (int32_t)c->page_count - 1;
    int32_t n = velum_page_visible_focusable(c, (uint32_t)c->page);
    if (n <= 0) { c->item = 0; return; }
    if (c->item < 0) c->item = 0;
    if (c->item >= n) c->item = n - 1;
}

/* ---------------------------------------------------------------------------------------------
 * Focus pill and widget motion
 *
 * The focus pill and every widget animate in layout space, not in viewport space: the spring
 * tracks the row's own position above the content origin, so a focus move glides even while
 * the list itself is scrolling, and a wheel gesture does not make the pill chase the spring
 * that is already following it.
 * ------------------------------------------------------------------------------------------- */

float velum_row_h_dp(const velum_theme_t *t, const velum_item_t *it) {
    if (it && it->subtitle && *it->subtitle) return t->row_height + t->type_caption * 1.5f;
    return t->row_height;
}

int32_t velum_focus_rect_dp(const velum_context_t *c, float *y_dp, float *h_dp) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    float y = 0.0f;
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!it->focusable || !velum_item_visible(c, it)) continue;
        float rh = velum_row_h_dp(&c->theme, it);
        if (k == c->item) {
            if (y_dp) *y_dp = y;
            if (h_dp) *h_dp = rh;
            return 1;
        }
        y += rh + c->theme.row_gap;
        ++k;
    }
    return 0;
}

/* Re-derives the pill's target from the state. `snap` places it without a spring: on open, on
 * a page change, and in the first frame after a schema swap, where there is nothing to glide
 * from. Every other focus or visibility change sets the target and lets the spring run. */
static void sync_focus_spring(velum_context_t *c, int32_t snap) {
    float y_dp = 0.0f, h_dp = 0.0f;
    if (!velum_focus_rect_dp(c, &y_dp, &h_dp)) {
        c->focus_valid = 0;
        velum_spring_snap(&c->focus_y, 0.0f);
        velum_spring_snap(&c->focus_h, 0.0f);
        return;
    }
    if (snap || !c->focus_valid) {
        velum_spring_snap(&c->focus_y, y_dp);
        velum_spring_snap(&c->focus_h, h_dp);
        c->focus_valid = 1;
        return;
    }
    velum_spring_set(&c->focus_y, y_dp);
    velum_spring_set(&c->focus_h, h_dp);
}

/* A widget's spring position is its rendered state, in the widget's own range: 0..1 for a
 * switch or slider, an option index for a segmented control. */
static float item_spring_target(const velum_item_t *it) {
    switch (it->kind) {
        case VELUM_ITEM_SWITCH: return it->value.i ? 1.0f : 0.0f;
        case VELUM_ITEM_SLIDER: {
            float span = it->max_f - it->min_f;
            return span > 0.0f ? velum_clampf((it->value.f - it->min_f) / span, 0.0f, 1.0f)
                               : 0.0f;
        }
        case VELUM_ITEM_SEGMENTED: return (float)it->value.i;
        default: return 0.0f;
    }
}

static velum_spring_t *item_spring(velum_context_t *c, const velum_item_t *it) {
    if (!c->item_springs || !it) return NULL;
    if (it < c->items || it >= c->items + c->item_total) return NULL;
    return &c->item_springs[it - c->items];
}

static void sync_item_spring(velum_context_t *c, const velum_item_t *it, int32_t snap) {
    velum_spring_t *s = item_spring(c, it);
    if (!s) return;
    float tgt = item_spring_target(it);
    if (snap) velum_spring_snap(s, tgt);
    else velum_spring_set(s, tgt);
}

/* ---------------------------------------------------------------------------------------------
 * Value mutation
 * ------------------------------------------------------------------------------------------- */

static void snapshot_take(velum_context_t *c) {
    free(c->snapshot);
    c->snapshot = NULL;
    if (c->item_total == 0) { c->snapshot_valid = 0; return; }
    c->snapshot = (velum_value_t *)calloc(c->item_total, sizeof *c->snapshot);
    if (!c->snapshot) { c->snapshot_valid = 0; return; }
    for (uint32_t i = 0; i < c->item_total; ++i) c->snapshot[i] = c->items[i].value;
    c->snapshot_valid = 1;
}

int32_t velum_item_pending_restart(const velum_context_t *c, const velum_item_t *it) {
    if (!c || !it || !c->snapshot_valid) return 0;
    if (it->apply_mode != VELUM_APPLY_RESTART_REQUIRED) return 0;
    if (it < c->items || it >= c->items + c->item_total) return 0;
    size_t i = (size_t)(it - c->items);
    return memcmp(&it->value, &c->snapshot[i], sizeof(velum_value_t)) != 0;
}

uint32_t velum_option_page_size(const velum_item_t *it) {
    uint32_t n = it ? it->option_count : 0;
    if (it && it->page_size) return it->page_size;
    if (n > 8u) return 8u;
    return n ? n : 1u;
}

/* The root row ticker restarts its dwell whenever the focused value (or focus itself) changes.
 * `pending` is provisional so the first frame that must measure the new value is requested. */
static void row_ticker_reset(velum_context_t *c) {
    c->row_ticker_start_ns = c->now_ns;
    c->row_ticker_pending = 1;
    c->row_ticker_active = 0;
}

static void row_ticker_clear(velum_context_t *c) {
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;
}

/* One page change, in one place: the rail indicator glides to the new tab, the content enters
 * from the direction of travel, and the pill is placed on the new page's first row rather than
 * gliding from a row that no longer exists. */
static void switch_page(velum_context_t *c, int32_t new_page, int32_t dir) {
    c->page = new_page;
    c->item = 0;
    clamp_focus(c);
    c->scroll_target = 0.0f;
    velum_spring_snap(&c->scroll, 0.0f);
    scroll_gesture_end(c);
    sync_focus_spring(c, 1);
    velum_spring_set(&c->tab_anim, (float)c->page);
    c->page_dir = dir >= 0 ? 1 : -1;
    velum_spring_snap(&c->page_anim, 0.0f);
    velum_spring_set(&c->page_anim, 1.0f);
    row_ticker_reset(c);
}

/* layout.c changes focus from a pointer hit and must restart the dwell too. */
void velum_row_ticker_reset(velum_context_t *c) { row_ticker_reset(c); }

static void value_set(velum_context_t *c, velum_item_t *it, velum_value_t v) {
    it->value = v;
    /* A dependency may have flipped: a now-hidden item must not keep focus. */
    clamp_focus(c);
    /* A widget animates from its old value, but visibility may have moved every row below it,
     * so the pill takes a new target instead of teleporting. */
    sync_item_spring(c, it, 0);
    sync_focus_spring(c, 0);
    row_ticker_reset(c);
}

void velum_server_set_value(velum_context_t *c, const velum_item_t *it, velum_value_t v) {
    value_set(c, (velum_item_t *)it, v);
}

static void step_item(velum_context_t *c, velum_item_t *it, int32_t dir) {
    switch (it->kind) {
        case VELUM_ITEM_SWITCH:
            it->value.i = !it->value.i;
            sfx(c, VELUM_SFX_TICK);
            break;
        case VELUM_ITEM_SEGMENTED:
        case VELUM_ITEM_DROPDOWN:
        case VELUM_ITEM_PAGED_LIST: {
            int32_t n = (int32_t)it->option_count;
            if (n <= 0) break;
            int32_t v = it->value.i + dir;
            if (v < 0) v = 0;
            if (v >= n) v = n - 1;
            if (v != it->value.i) { it->value.i = v; sfx(c, VELUM_SFX_TICK); }
            break;
        }
        case VELUM_ITEM_SLIDER: {
            float step = it->step_f > 0.0f ? it->step_f : 1.0f;
            float v = it->value.f + (float)dir * step;
            if (v < it->min_f) v = it->min_f;
            if (v > it->max_f) v = it->max_f;
            if (v != it->value.f) {
                it->value.f = v;
                it->value.i = (int32_t)v;
                sfx(c, VELUM_SFX_TICK);
            }
            break;
        }
        default:
            break;
    }
    value_set(c, it, it->value);
}

/* ---------------------------------------------------------------------------------------------
 * Input handling
 * ------------------------------------------------------------------------------------------- */

static void overlay_close(velum_context_t *c, int32_t fire) {
    (void)fire;
    /* The root list becomes interactive immediately, but the closing surface keeps its own
     * content so it can fade out where it stood. Re-deriving it from the focused row would make
     * the panel jump to whatever the root now shows. */
    if (c->overlay != 0) {
        c->overlay_closing = c->overlay;
        c->overlay_closing_item = -1;
        {
            const velum_item_t *fit = focused_item(c);
            if (fit) c->overlay_closing_item = (int32_t)(fit - c->items);
        }
        c->overlay_closing_sel = c->overlay_sel;
        c->overlay_closing_page = c->overlay_page;
        velum_spring_set(&c->overlay_anim, 0.0f);
    }
    c->overlay = 0;
    c->overlay_sel = 0;
    c->overlay_page = 0;
    scroll_gesture_end(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    padtest_reset(c);
    press_clear(c);
    clamp_focus(c);
    /* The root row is focused again: start a fresh dwell for its current value. */
    row_ticker_reset(c);
}

/* A surface that is still fading out is reused when it reopens on the same item, so an
 * accidental double press does not blink the panel back to nothing. */
static void overlay_enter(velum_context_t *c, int32_t kind, const velum_item_t *it) {
    int32_t idx = it ? (int32_t)(it - c->items) : -1;
    if (c->overlay_closing != kind || c->overlay_closing_item != idx ||
        c->overlay_anim.x <= VELUM_ANIM_SNAP)
        velum_spring_snap(&c->overlay_anim, 0.0f);
    c->overlay = kind;
    c->overlay_closing = kind;
    c->overlay_closing_item = idx;
    velum_spring_set(&c->overlay_anim, 1.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
}

static void open_confirm_modal(velum_context_t *c, const velum_item_t *it) {
    if (!it) return;
    overlay_enter(c, 2, it);
    c->overlay_closing_sel = it->confirm_destructive ? 0 : 1;
    c->overlay_sel = c->overlay_closing_sel;
    velum_spring_snap(&c->overlay_sel_anim, (float)c->overlay_sel);
    row_ticker_clear(c);
    press_clear(c);
    sfx(c, VELUM_SFX_CONFIRM);
}

static void confirm_fire(velum_context_t *c, const velum_item_t *it, int32_t confirmed) {
    if (confirmed && c->cfg.on_action && it && it->id) {
        sfx(c, VELUM_SFX_CONFIRM);
        c->cfg.on_action(c->cfg.user, it->id);
    }
    overlay_close(c, 0);
}

/* The layout decides whether a SEGMENTED row shows pills or a select; input must act on the
 * form the user actually sees, so read it back from the row table instead of re-deriving the
 * measurement. Returns 0 before the first frame, which safely means "still pills". */
static int32_t row_select_form(const velum_context_t *c, const velum_item_t *it) {
    if (!it) return 0;
    int32_t idx = (int32_t)(it - c->items);
    for (int32_t i = 0; i < c->row_n; ++i)
        if (c->rows[i].first == idx) return c->rows[i].select_form;
    return 0;
}

/* Opens the built-in controller test. It belongs to no schema item, so it reuses the modal
 * surface channel for its enter/exit and registers its own surface for pointer input. */
static void open_padtest(velum_context_t *c, int64_t now_ns) {
    if (c->state == VELUM_STATE_CLOSED || c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;
    if (now_ns > c->now_ns) c->now_ns = now_ns;
    overlay_enter(c, 3, NULL);
    scroll_gesture_end(c);
    row_ticker_clear(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    c->padtest_holding = 0;
    c->padtest_hold_start_ns = 0;
    c->padtest_hold_frac = 0.0f;
    /* A new surface has nothing drawn yet: every reported value must be laid out once. */
    c->padtest_dirty = 1;
    press_clear(c);
    sfx(c, VELUM_SFX_CONFIRM);
}

/* Opens the option overlay for any list-backed widget, positioned on the current value's page
 * so the selected row is on screen immediately. */
static void open_option_overlay(velum_context_t *c, const velum_item_t *it) {
    int32_t n = (int32_t)it->option_count;
    if (n <= 0) return;
    uint32_t ps = velum_option_page_size(it);
    int32_t pages = (n + (int32_t)ps - 1) / (int32_t)ps;
    if (pages < 1) pages = 1;

    int32_t sel = it->value.i;
    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;

    c->overlay = 1;
    scroll_gesture_end(c);
    c->overlay_sel = sel;
    c->overlay_page = sel / (int32_t)ps;
    if (c->overlay_page >= pages) c->overlay_page = pages - 1;
    if (c->overlay_page < 0) c->overlay_page = 0;
    /* The row that was just tapped is the one that opens: reusing a fading panel on the same
     * item keeps a double press from blinking. */
    overlay_enter(c, 1, it);
    velum_spring_snap(&c->overlay_sel_anim,
                      (float)(c->overlay_sel - c->overlay_page * (int32_t)ps));
    c->overlay_closing_sel = c->overlay_sel;
    c->overlay_closing_page = c->overlay_page;
    c->ticker_start_ns = c->now_ns;
    /* Provisional: the layout clears this if the selected text fits, but the first frame must
     * still be requested so the layout gets a chance to decide. */
    c->ticker_pending = 1;
    c->ticker_active = 0;
    row_ticker_clear(c);
    press_clear(c);
    sfx(c, VELUM_SFX_CONFIRM);
}

static void handle_input(velum_context_t *c, uint32_t now_btn, uint32_t pressed, int64_t now) {
    const int32_t up = (pressed & VELUM_BTN_UP) != 0;
    const int32_t down = (pressed & VELUM_BTN_DOWN) != 0;
    const int32_t left = (pressed & VELUM_BTN_LEFT) != 0;
    const int32_t right = (pressed & VELUM_BTN_RIGHT) != 0;
    const int32_t a = (pressed & VELUM_BTN_A) != 0;
    const int32_t b = (pressed & VELUM_BTN_B) != 0;
    const int32_t x = (pressed & VELUM_BTN_X) != 0;
    const int32_t l1 = (pressed & VELUM_BTN_L1) != 0;
    const int32_t r1 = (pressed & VELUM_BTN_R1) != 0;
    const int32_t l2 = (pressed & VELUM_BTN_L2) != 0;
    const int32_t r2 = (pressed & VELUM_BTN_R2) != 0;
    const int32_t menu = (pressed & VELUM_BTN_MENU) != 0;

    /* Any gamepad action ends a wheel gesture; focus-follow may re-centre the list. */
    if (pressed) scroll_gesture_end(c);

    if (c->state == VELUM_STATE_CLOSED) {
        if (menu) velum_open(c, now);
        return;
    }

    /* CLOSING_WAIT_RELEASE and OPENING swallow everything: this is the anti-leak window. */
    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;

    /* The controller test owns every button, Menu included: it is the surface whose whole job is
     * to show them. It leaves on its own hold or on a tap, never on a root semantic action. This
     * check must come before the Menu branch, or Menu would close the menu behind it. */
    if (c->overlay == 3) return;

    if (menu) { velum_request_close(c, now); return; }

    if (c->overlay == 2) {
        const velum_item_t *fit = focused_item(c);
        if (l1 || r1 || left || right || up || down) {
            c->overlay_sel = !c->overlay_sel;
            velum_spring_set(&c->overlay_sel_anim, (float)c->overlay_sel);
            sfx(c, VELUM_SFX_MOVE);
        }
        else if (a) confirm_fire(c, fit, c->overlay_sel == 1);
        else if (b) { sfx(c, VELUM_SFX_BACK); overlay_close(c, 0); }
        return;
    }

    if (c->overlay == 1) {
        const velum_item_t *fit = focused_item(c);
        if (!fit) { overlay_close(c, 0); return; }
        int32_t n = (int32_t)fit->option_count;
        uint32_t ps = velum_option_page_size(fit);
        int32_t pages = (n + (int32_t)ps - 1) / (int32_t)ps;
        if (pages < 1) pages = 1;
        if (up || down) {
            int32_t d = down ? 1 : -1;
            int32_t v = c->overlay_sel + d;
            if (v < 0) v = 0;
            if (v >= n) v = n - 1;
            if (v != c->overlay_sel) {
                c->overlay_sel = v;
                /* The selection must never leave the page being drawn. If it does move to the
                 * next page, the rows enter from the direction of travel and the highlight is
                 * already at its new row rather than sliding off the panel. */
                int32_t new_page = v / (int32_t)ps;
                if (new_page != c->overlay_page) {
                    c->overlay_page_dir = new_page > c->overlay_page ? 1 : -1;
                    velum_spring_snap(&c->overlay_page_anim, 0.0f);
                    velum_spring_set(&c->overlay_page_anim, 1.0f);
                    velum_spring_snap(&c->overlay_sel_anim, (float)(v - new_page * (int32_t)ps));
                } else {
                    velum_spring_set(&c->overlay_sel_anim, (float)(v - new_page * (int32_t)ps));
                }
                c->overlay_page = new_page;
                c->ticker_start_ns = now;
                c->ticker_pending = 1;
                c->ticker_active = 0;
                sfx(c, VELUM_SFX_MOVE);
            }
        } else if (l2 || r2 || left || right) {
            /* Left/Right page exactly like L2/R2; the selection lands on the page's first row. */
            if (pages > 1) {
                int32_t dir = (r2 || right) ? 1 : -1;
                int32_t was = c->overlay_page;
                c->overlay_page += dir;
                if (c->overlay_page < 0) c->overlay_page = 0;
                if (c->overlay_page >= pages) c->overlay_page = pages - 1;
                c->overlay_sel = c->overlay_page * (int32_t)ps;
                if (c->overlay_sel >= n) c->overlay_sel = n - 1;
                if (c->overlay_page != was) {
                    c->overlay_page_dir = dir;
                    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
                    velum_spring_snap(&c->overlay_page_anim, 0.0f);
                    velum_spring_set(&c->overlay_page_anim, 1.0f);
                }
                c->ticker_start_ns = now;
                c->ticker_pending = 1;
                c->ticker_active = 0;
                sfx(c, VELUM_SFX_MOVE);
            }
        } else if (a) {
            velum_item_t *mit = (velum_item_t *)fit;
            mit->value.i = c->overlay_sel;
            sfx(c, VELUM_SFX_CONFIRM);
            value_set(c, mit, mit->value);
            overlay_close(c, 1);
        } else if (b) {
            sfx(c, VELUM_SFX_BACK);
            overlay_close(c, 0);
        }
        return;
    }

    /* Root list. */
    if (l1 || r1) {
        if (c->page_count > 1) {
            int32_t new_page = c->page + (r1 ? 1 : -1);
            if (new_page < 0) new_page = (int32_t)c->page_count - 1;
            if ((uint32_t)new_page >= c->page_count) new_page = 0;
            if (new_page != c->page) {
                switch_page(c, new_page, r1 ? 1 : -1);
                sfx(c, VELUM_SFX_MOVE);
            }
        }
        return;
    }

    if (up || down) {
        int32_t n = velum_page_visible_focusable(c, (uint32_t)c->page);
        int32_t v = c->item + (down ? 1 : -1);
        if (v < 0) v = 0;
        if (v >= n) v = n - 1;
        if (v != c->item) {
            c->item = v;
            sync_focus_spring(c, 0);
            row_ticker_reset(c);
            sfx(c, VELUM_SFX_MOVE);
        }
        return;
    }

    velum_item_t *it = (velum_item_t *)focused_item(c);
    if (!it) return;

    if (l2 || r2) {
        if (it->kind == VELUM_ITEM_PAGED_LIST) step_item(c, it, r2 ? 1 : -1);
        return;
    }

    if (left || right) {
        if (it->disabled) return;
        step_item(c, it, right ? 1 : -1);
        return;
    }

    if (x) {
        if (it->has_default && !it->disabled) {
            value_set(c, it, it->default_value);
            velum_post_toast(c, velum_str(c, VELUM_STR_RESET_TOAST), 0, 1200);
            sfx(c, VELUM_SFX_TICK);
        }
        return;
    }

    if (b) {
        if (c->page > 0) {
            switch_page(c, 0, -1);
            sfx(c, VELUM_SFX_BACK);
        }
        else velum_request_close(c, now);
        return;
    }

    if (a) {
        if (it->disabled) return;
        if (it->kind == VELUM_ITEM_DROPDOWN || it->kind == VELUM_ITEM_PAGED_LIST) {
            open_option_overlay(c, it);
        } else if (it->kind == VELUM_ITEM_SEGMENTED) {
            /* Only the collapsed form has something to open; a full pill strip is edited with
             * Left/Right per the truth table. */
            if (row_select_form(c, it)) open_option_overlay(c, it);
        } else if (it->kind == VELUM_ITEM_ROW) {
            if (it->confirm_title) {
                open_confirm_modal(c, it);
            }
            else if (c->cfg.on_action && it->id) { sfx(c, VELUM_SFX_CONFIRM); c->cfg.on_action(c->cfg.user, it->id); }
        } else {
            step_item(c, it, 1);
        }
        return;
    }
    (void)now_btn;
}

/* ---------------------------------------------------------------------------------------------
 * Pointer handling (DOWN locates, UP on the same target activates)
 * ------------------------------------------------------------------------------------------- */

static velum_item_t *item_at(velum_context_t *c, int32_t index) {
    if (!c || index < 0 || (uint32_t)index >= c->item_total) return NULL;
    return &c->items[index];
}

static const velum_zone_t *zone_find_track(const velum_context_t *c, int32_t item) {
    for (int32_t i = 0; i < c->zone_n; ++i) {
        const velum_zone_t *z = &c->zones[i];
        if (z->surface == VELUM_SURFACE_ROOT && z->part == VELUM_ZONE_SLIDER_TRACK &&
            z->item == item)
            return z;
    }
    return NULL;
}

/* Absolute x -> value, quantized to step_f and clamped. Called for the initial DOWN on a slider
 * and for every MOVE while dragging. */
static void slider_set_from_x(velum_context_t *c, velum_item_t *it, float x) {
    if (!it || it->kind != VELUM_ITEM_SLIDER || it->disabled) return;
    if (c->press.drag_w <= 0.0f) return;
    float f = (x - c->press.drag_x) / c->press.drag_w;
    f = velum_clampf(f, 0.0f, 1.0f);
    float span = it->max_f - it->min_f;
    float v = it->min_f + f * span;
    if (it->step_f > 0.0f)
        v = it->min_f + roundf((v - it->min_f) / it->step_f) * it->step_f;
    if (v < it->min_f) v = it->min_f;
    if (v > it->max_f) v = it->max_f;
    if (v != it->value.f) {
        velum_value_t nv = it->value;
        nv.f = v;
        nv.i = (int32_t)v;
        value_set(c, it, nv);
        sfx(c, VELUM_SFX_TICK);
    }
}

/* Outside a surface: overlay/modal behave like B (pop, keep the menu open); root closes. */
static void close_top_surface(velum_context_t *c, int64_t now) {
    if (c->overlay != 0) {
        sfx(c, VELUM_SFX_BACK);
        overlay_close(c, 0);
    } else {
        velum_request_close(c, now);
    }
}

/* A tap in the label area of a root row performs that row's A semantics, except that a SLIDER
 * is inert (its track/knob is the interactive part) and a pill strip stays Left/Right-only. */
static void pointer_activate_row(velum_context_t *c, velum_item_t *it) {
    if (!it || it->disabled) return;
    switch (it->kind) {
        case VELUM_ITEM_DROPDOWN:
        case VELUM_ITEM_PAGED_LIST:
            open_option_overlay(c, it);
            break;
        case VELUM_ITEM_SEGMENTED:
            if (row_select_form(c, it)) open_option_overlay(c, it);
            break;
        case VELUM_ITEM_SWITCH:
            step_item(c, it, 1);
            break;
        case VELUM_ITEM_ROW:
            if (it->confirm_title) {
                open_confirm_modal(c, it);
            } else if (c->cfg.on_action && it->id) {
                sfx(c, VELUM_SFX_CONFIRM);
                c->cfg.on_action(c->cfg.user, it->id);
            }
            break;
        default:   /* SLIDER: no activation from the label */
            break;
    }
}

static void pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    if (pr->surface == VELUM_SURFACE_ROOT) {
        if (pr->part == VELUM_ZONE_TAB) {
            if (pr->index >= 0 && pr->index < (int32_t)c->page_count && pr->index != c->page) {
                switch_page(c, pr->index, pr->index > c->page ? 1 : -1);
                sfx(c, VELUM_SFX_MOVE);
            }
            return;
        }
        velum_item_t *it = item_at(c, pr->item);
        if (!it || it->disabled) return;
        switch (pr->part) {
            case VELUM_ZONE_STEP_LEFT:
                step_item(c, it, -1);
                break;
            case VELUM_ZONE_STEP_RIGHT:
                step_item(c, it, 1);
                break;
            case VELUM_ZONE_STEP_VALUE:
            case VELUM_ZONE_LIST_OPENER:
                open_option_overlay(c, it);
                break;
            case VELUM_ZONE_SWITCH:
                step_item(c, it, 1);
                break;
            case VELUM_ZONE_SEG_CELL: {
                int32_t n = (int32_t)it->option_count;
                int32_t v = pr->index;
                if (v >= 0 && v < n && v != it->value.i) {
                    it->value.i = v;
                    value_set(c, it, it->value);
                    sfx(c, VELUM_SFX_TICK);
                }
                break;
            }
            case VELUM_ZONE_ROW:
                pointer_activate_row(c, it);
                break;
            default:   /* slider track/knob: DOWN/MOVE already did the work */
                break;
        }
        return;
    }

    if (pr->surface == VELUM_SURFACE_OVERLAY) {
        velum_item_t *it = item_at(c, pr->item);
        if (!it) return;
        int32_t n = (int32_t)it->option_count;
        if (pr->part == VELUM_ZONE_OVERLAY_ROW) {
            if (pr->index < 0 || pr->index >= n) return;
            it->value.i = pr->index;
            sfx(c, VELUM_SFX_CONFIRM);
            value_set(c, it, it->value);
            overlay_close(c, 1);
        } else if (pr->part == VELUM_ZONE_PAGER_PREV || pr->part == VELUM_ZONE_PAGER_NEXT) {
            uint32_t ps = velum_option_page_size(it);
            int32_t pages = (n + (int32_t)ps - 1) / (int32_t)ps;
            if (pages < 1) pages = 1;
            if (pages > 1) {
                int32_t was = c->overlay_page;
                c->overlay_page += (pr->part == VELUM_ZONE_PAGER_NEXT) ? 1 : -1;
                if (c->overlay_page < 0) c->overlay_page = 0;
                if (c->overlay_page >= pages) c->overlay_page = pages - 1;
                c->overlay_sel = c->overlay_page * (int32_t)ps;
                if (c->overlay_sel >= n) c->overlay_sel = n - 1;
                if (c->overlay_page != was) {
                    c->overlay_page_dir = pr->part == VELUM_ZONE_PAGER_NEXT ? 1 : -1;
                    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
                    velum_spring_snap(&c->overlay_page_anim, 0.0f);
                    velum_spring_set(&c->overlay_page_anim, 1.0f);
                }
                c->ticker_start_ns = c->now_ns;
                c->ticker_pending = 1;
                c->ticker_active = 0;
                sfx(c, VELUM_SFX_MOVE);
            }
        }
        return;
    }

    if (pr->surface == VELUM_SURFACE_MODAL && pr->part == VELUM_ZONE_MODAL_BUTTON) {
        const velum_item_t *it = item_at(c, pr->item);
        if (!it) it = focused_item(c);
        confirm_fire(c, it, pr->index == 1);
        return;
    }

    /* The controller test's only pointer action is its close button: everything else on the
     * surface is a read-out, not a control. */
    if (pr->surface == VELUM_SURFACE_PADTEST && pr->part == VELUM_ZONE_PADTEST_CLOSE) {
        sfx(c, VELUM_SFX_BACK);
        overlay_close(c, 0);
    }
}

/* A touch drag follows the finger one-to-one inside the list. Beyond either end the excess
 * is compressed into a bounded rubber band (scroll_over, scroll_resist); pointer_up hands the
 * band to its own slower return spring. */
static void scroll_drag_to(velum_context_t *c, float y) {
    /* A page that fits has no scroll range; a drag must not bounce it at all. */
    if (c->scroll_max <= 0.0f) {
        c->scroll_target = 0.0f;
        c->scroll_band = 0.0f;
        velum_spring_snap(&c->scroll_band_s, 0.0f);
        velum_spring_snap(&c->scroll, 0.0f);
        return;
    }
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    float desired = c->press.scroll_start + (c->press.y - y);
    float logical = desired, band = 0.0f;
    if (desired < 0.0f) {
        logical = 0.0f;
        band = desired * c->theme.scroll_resist;
        float lim = -c->theme.scroll_over * s;
        if (band < lim) band = lim;
    } else if (desired > c->scroll_max) {
        logical = c->scroll_max;
        band = (desired - c->scroll_max) * c->theme.scroll_resist;
        float lim = c->theme.scroll_over * s;
        if (band > lim) band = lim;
    }
    c->scroll_target = logical;
    c->scroll_band = band;
    velum_spring_snap(&c->scroll_band_s, band);
    velum_spring_snap(&c->scroll, logical + band);
}

static void pointer_down(velum_context_t *c, const velum_pointer_t *p) {
    scroll_gesture_end(c);
    velum_hit_t hit = velum_hit_test(c, p->x, p->y);
    memset(&c->press, 0, sizeof c->press);
    c->press.valid = 1;
    c->press.surface = hit.surface;
    c->press.part = hit.part;
    c->press.item = hit.item;
    c->press.focus = hit.focus;
    c->press.index = hit.index;
    c->press.x = p->x;
    c->press.y = p->y;
    c->press.scroll_start = c->scroll.x;
    c->press.outside = hit.outside;
    if (hit.outside) return;

    if (hit.surface == VELUM_SURFACE_OVERLAY) {
        if (hit.part == VELUM_ZONE_OVERLAY_ROW && hit.index >= 0) {
            c->overlay_sel = hit.index;
            /* The highlight slides to the tapped row instead of teleporting. */
            uint32_t ps = velum_option_page_size(item_at(c, hit.item));
            int32_t row_in_page = ps ? hit.index % (int32_t)ps : 0;
            velum_spring_set(&c->overlay_sel_anim, (float)row_in_page);
        }
        return;
    }
    if (hit.surface == VELUM_SURFACE_MODAL) {
        if (hit.part == VELUM_ZONE_MODAL_BUTTON && hit.index >= 0) {
            c->overlay_sel = hit.index;
            velum_spring_set(&c->overlay_sel_anim, (float)c->overlay_sel);
        }
        return;
    }
    if (hit.surface != VELUM_SURFACE_ROOT) return;

    if (hit.part == VELUM_ZONE_TAB) return;   /* page changes on UP */
    if (hit.focus >= 0 && c->item != hit.focus) {
        c->item = hit.focus;
        sync_focus_spring(c, 0);
        velum_row_ticker_reset(c);
    }
    if (hit.part == VELUM_ZONE_SLIDER_TRACK || hit.part == VELUM_ZONE_SLIDER_KNOB) {
        velum_item_t *it = item_at(c, hit.item);
        const velum_zone_t *track = zone_find_track(c, hit.item);
        if (it && track) {
            c->press.dragging = 1;
            c->press.drag_item = hit.item;
            c->press.drag_x = track->x;
            c->press.drag_w = track->w;
            slider_set_from_x(c, it, p->x);
        }
    }
}

static void pointer_move(velum_context_t *c, const velum_pointer_t *p) {
    if (!c->press.valid) return;
    if (c->press.dragging) {
        if (c->press.surface != VELUM_SURFACE_ROOT) return;
        velum_item_t *it = item_at(c, c->press.drag_item);
        slider_set_from_x(c, it, p->x);
        return;
    }
    if (c->press.scroll_drag) { scroll_drag_to(c, p->y); return; }
    if (c->press.outside || c->press.surface != VELUM_SURFACE_ROOT) return;
    if (c->press.part == VELUM_ZONE_TAB ||
        c->press.part == VELUM_ZONE_SLIDER_TRACK ||
        c->press.part == VELUM_ZONE_SLIDER_KNOB) return;

    /* Start a scroll only when the gesture is vertical; a diagonal or sideways drag keeps
     * its tap semantics and may still activate on release. */
    float dx = p->x - c->press.x;
    float dy = p->y - c->press.y;
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    float thresh = c->theme.button_gap * s;
    if (fabsf(dy) < thresh || fabsf(dy) <= fabsf(dx)) return;
    c->press.scroll_drag = 1;   /* cancels the tap: pointer_up will not activate */
    c->wheel_mode = 1;          /* focus-follow must not fight the gesture */
    scroll_drag_to(c, p->y);
}

static void pointer_up(velum_context_t *c, const velum_pointer_t *p, int64_t now) {
    velum_hit_t hit = velum_hit_test(c, p->x, p->y);
    if (!c->press.valid) {
        if (hit.outside) close_top_surface(c, now);
        return;
    }
    int32_t same = !hit.outside && hit.surface == c->press.surface &&
                   hit.part == c->press.part && hit.item == c->press.item &&
                   hit.index == c->press.index;
    int32_t was_outside = c->press.outside;
    int32_t was_drag = c->press.dragging;
    int32_t was_scroll = c->press.scroll_drag;
    velum_press_t press = c->press;
    press_clear(c);

    if (was_scroll) {               /* release the band; its own spring returns it */
        c->wheel_live = 0;
        velum_spring_set(&c->scroll_band_s, 0.0f);
        return;
    }
    if (was_outside) {
        if (hit.outside) close_top_surface(c, now);   /* DOWN and UP both outside */
        return;
    }
    if (hit.outside || !same) return;                 /* cancelled; no close, no activation */
    if (was_drag) return;                             /* slider drag ends here */
    pointer_activate(c, &press);
}

static void handle_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now) {
    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE || c->state == VELUM_STATE_CLOSED) return;
    if (p->kind == VELUM_POINTER_SCROLL) {
        /* Scrolling only applies to the root list; an overlay/modal owns its own input.
         * A wheel and a touch drag are the same overscroll behavior with different input:
         * the logical target is clamped first, then further travel accumulates into the same
         * bounded band. Wheel events keep arriving while momentum decays, so the band is held
         * while they continue, released once the stream idles, and same-direction momentum
         * after the release stays hard-clamped. A longer pause is a new gesture. */
        if (c->overlay != 0 || p->scroll_dy == 0.0f) return;
        c->wheel_mode = 1;
        int64_t delay_ns = (int64_t)(c->theme.scroll_over_delay * 1e9f);
        int64_t since = now - c->wheel_last_ns;
        c->wheel_last_ns = now;
        if (c->scroll_max <= 0.0f) {
            c->scroll_target = 0.0f;
            c->scroll_band = 0.0f;
            c->wheel_end = 0;
            c->wheel_live = 0;
            velum_spring_snap(&c->scroll_band_s, 0.0f);
            return;
        }
        float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
        float band_max = c->theme.scroll_over * s;
        float raw = c->scroll_target + p->scroll_dy * 40.0f;
        int32_t dir = p->scroll_dy > 0.0f ? 1 : -1;
        int32_t fresh = since > delay_ns * 2;
        if (raw >= 0.0f && raw <= c->scroll_max) {
            c->scroll_target = raw;
            c->scroll_band = 0.0f;
            c->wheel_end = 0;
            c->wheel_live = 0;
            velum_spring_snap(&c->scroll_band_s, 0.0f);
            return;
        }

        c->scroll_target = raw < 0.0f ? 0.0f : c->scroll_max;
        if (c->wheel_end != dir || fresh) {
            c->wheel_end = dir;   /* a new arrival starts the band from zero */
            c->wheel_live = 1;
            c->scroll_band = 0.0f;
            velum_spring_snap(&c->scroll_band_s, 0.0f);
        } else if (!c->wheel_live) {
            return;               /* momentum after the release stays hard-clamped */
        }
        float excess = raw < 0.0f ? raw : raw - c->scroll_max;
        c->scroll_band += excess * c->theme.scroll_resist;
        if (c->scroll_band > band_max) c->scroll_band = band_max;
        if (c->scroll_band < -band_max) c->scroll_band = -band_max;
        velum_spring_snap(&c->scroll_band_s, c->scroll_band);
        return;
    }
    if (p->kind == VELUM_POINTER_DOWN) pointer_down(c, p);
    else if (p->kind == VELUM_POINTER_MOVE) pointer_move(c, p);
    else if (p->kind == VELUM_POINTER_UP) pointer_up(c, p, now);
}

/* ---------------------------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------------------------- */

void velum_open(velum_context_t *c, int64_t now_ns) {
    if (!c) return;
    if (c->state == VELUM_STATE_OPEN || c->state == VELUM_STATE_OPENING) return;
    c->state = VELUM_STATE_OPENING;
    c->page = 0;
    c->item = 0;
    c->overlay = 0;
    c->item = 0;
    c->scroll_target = 0.0f;
    scroll_gesture_end(c);
    velum_spring_snap(&c->scroll, 0.0f);
    velum_spring_set(&c->panel, 1.0f);
    /* The first frame of a session has no previous geometry to glide from. */
    c->focus_valid = 0;
    sync_focus_spring(c, 1);
    velum_spring_snap(&c->tab_anim, (float)c->page);
    velum_spring_snap(&c->page_anim, 1.0f);
    c->page_dir = 1;
    velum_spring_snap(&c->overlay_anim, 0.0f);
    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
    c->overlay_page_dir = 1;
    c->overlay_closing = 0;
    c->overlay_closing_item = -1;
    c->prev_btn = 0;
    c->repeat_count = 0;
    c->next_repeat_ns = 0;
    c->close_wait_ns = 0;
    c->now_ns = now_ns;
    c->last_advance_ns = now_ns;
    c->have_advanced = 0;
    /* The baseline belongs to the schema, not to this menu session: closing and reopening the
     * menu must not silently clear "restart required". A real game restart is a new context. */
    if (!c->snapshot_valid) snapshot_take(c);
    /* The open spring already drives frames; the first layout arms the row ticker if needed. */
    c->row_ticker_start_ns = c->now_ns;
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;
    c->ticker_pending = 0;
    c->ticker_active = 0;
    padtest_reset(c);
    /* No held state survives a session: the next open starts from a neutral pad. */
    memset(&c->pad_live, 0, sizeof c->pad_live);
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    press_clear(c);
}

void velum_request_close(velum_context_t *c, int64_t now_ns) {
    if (!c || c->state == VELUM_STATE_CLOSED) return;
    c->state = VELUM_STATE_CLOSING_WAIT_RELEASE;
    c->overlay = 0;
    c->overlay_closing = 0;
    c->overlay_closing_item = -1;
    scroll_gesture_end(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    row_ticker_clear(c);
    padtest_reset(c);
    /* A pad held during the close must not look held on the next open. */
    memset(&c->pad_live, 0, sizeof c->pad_live);
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    press_clear(c);
    velum_spring_set(&c->panel, 0.0f);    /* The surface and the toast leave with the menu; nothing may pop back on reopen. */
    velum_spring_snap(&c->overlay_anim, 0.0f);
    c->toast[0] = 0;
    c->toast_until_ns = 0;
    velum_spring_snap(&c->toast_y, 0.0f);
    c->close_wait_ns = now_ns;
}

velum_lifecycle_t velum_lifecycle(velum_context_t *c) { return c ? c->state : VELUM_STATE_CLOSED; }

int32_t velum_is_capturing_input(velum_context_t *c) {
    return c && c->state != VELUM_STATE_CLOSED;
}

int32_t velum_want_frame(velum_context_t *c, int64_t now_ns) {
    if (!c) return 0;
    velum_advance(c, now_ns);
    if (c->state == VELUM_STATE_CLOSED) return 0;
    /* A chrome swap (labels or controller family) needs exactly one repaint even when every
     * spring is already at rest. */
    if (c->chrome_dirty) { c->chrome_dirty = 0; return 1; }
    /* The test surface animates nothing, so a changed input is its only reason to repaint... */
    if (c->padtest_dirty) { c->padtest_dirty = 0; return 1; }
    /* ...and a held back button is a running timer until it fires. */
    if (c->overlay == 3 && c->padtest_holding) return 1;
    if (!velum_spring_rest(&c->panel)) return 1;
    if (c->state == VELUM_STATE_OPENING) {
        c->state = VELUM_STATE_OPEN;
        return 1;
    }
    if (!velum_spring_rest(&c->focus_y) || !velum_spring_rest(&c->focus_h)) return 1;
    if (!velum_spring_rest(&c->tab_anim) || !velum_spring_rest(&c->page_anim)) return 1;
    if (!velum_spring_rest(&c->overlay_anim) || !velum_spring_rest(&c->overlay_sel_anim) ||
        !velum_spring_rest(&c->overlay_page_anim)) return 1;
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        if (!velum_spring_rest(&c->item_springs[i])) return 1;
    if (!velum_spring_rest(&c->scroll)) return 1;
    if (!velum_spring_rest(&c->scroll_band_s)) return 1;
    if (c->toast[0] && (c->toast_until_ns > now_ns || !velum_spring_rest(&c->toast_y))) return 1;
    /* A long value keeps producing frames through its dwell and scroll. The root row ticker and
     * the overlay ticker are mutually exclusive surfaces. */
    if (c->overlay == 1) {
        if (c->ticker_pending || c->ticker_active) return 1;
    } else if (c->overlay == 0) {
        if (c->row_ticker_pending || c->row_ticker_active) return 1;
    }
    /* An active touch drag, or a wheel band waiting out its idle delay, keeps producing frames. */
    if (c->press.scroll_drag) return 1;
    if (c->wheel_mode && c->scroll_band != 0.0f) return 1;
    if (c->next_repeat_ns > now_ns && c->prev_btn) return 1;
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Time step
 * ------------------------------------------------------------------------------------------- */

void velum_advance(velum_context_t *c, int64_t now_ns) {
    if (!c) return;

    float dt = 0.0f;
    if (c->have_advanced) {
        int64_t d = now_ns - c->last_advance_ns;
        if (d > 0) dt = (float)d / 1e9f;
    }
    c->now_ns = now_ns;
    c->last_advance_ns = now_ns;
    c->have_advanced = 1;
    if (dt > 0.25f) dt = 0.25f;

    /* Drain the input queue: a full pad state snapshot plus any pointer events. */
    velum_gamepad_t pad;
    int32_t have_pad = 0;
    velum_pointer_t ptrs[VELUM_MAX_PTR_EVENTS];
    int32_t ptr_n = 0;

    pthread_mutex_lock(&c->mu);
    if (c->q_pad_valid) { pad = c->q_pad; have_pad = 1; c->q_pad_valid = 0; }
    while (c->q_ptr_tail != c->q_ptr_head && ptr_n < VELUM_MAX_PTR_EVENTS) {
        ptrs[ptr_n++] = c->q_ptr[c->q_ptr_tail];
        c->q_ptr_tail = (c->q_ptr_tail + 1) % VELUM_MAX_PTR_EVENTS;
    }
    pthread_mutex_unlock(&c->mu);

    if (have_pad) {
        uint32_t btn = pad.buttons;
        uint32_t pressed = btn & ~c->prev_btn;
        uint32_t released = c->prev_btn & ~btn;
        if (pressed) { handle_input(c, btn, pressed, now_ns); c->repeat_count = 0; c->next_repeat_ns = now_ns + 320000000ll; }
        if (released) {
            uint32_t nav = VELUM_BTN_UP | VELUM_BTN_DOWN | VELUM_BTN_LEFT | VELUM_BTN_RIGHT;
            if (released & nav) { c->repeat_count = 0; c->next_repeat_ns = 0; }
        }
        c->prev_btn = btn;

        /* Held-direction repeat, with acceleration after eight steps. */
        if (c->state == VELUM_STATE_OPEN && c->overlay == 0) {
            uint32_t nav = btn & (VELUM_BTN_UP | VELUM_BTN_DOWN);
            if (nav && c->next_repeat_ns && now_ns >= c->next_repeat_ns) {
                uint32_t one = nav;
                handle_input(c, btn, one, now_ns);
                c->repeat_count++;
                int64_t step = c->repeat_count <= 8 ? 65000000ll : 40000000ll;
                c->next_repeat_ns = now_ns + step;
            }
        }
    }

    /* The controller test reads the pad as a value, not as actions: a trigger pull or a stick
     * nudge produces no semantic action yet must repaint, so compare the whole state. */
    if (have_pad) {
        if (c->pad_live.buttons != pad.buttons ||
            c->pad_live.lx != pad.lx || c->pad_live.ly != pad.ly ||
            c->pad_live.rx != pad.rx || c->pad_live.ry != pad.ry ||
            c->pad_live.lt != pad.lt || c->pad_live.rt != pad.rt) {
            c->pad_live = pad;
            c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
            if (c->overlay == 3) c->padtest_dirty = 1;
        }
    }

    /* Hold-to-exit runs on the clock, not on a press: it is the only way out of a surface that
     * has to ignore the back button. Progress is reported to the layout, which draws the bar. */
    if (c->overlay == 3 && c->state != VELUM_STATE_CLOSED &&
        c->state != VELUM_STATE_CLOSING_WAIT_RELEASE) {
        if (c->pad_live.buttons & VELUM_BTN_B) {
            if (!c->padtest_holding) {
                c->padtest_holding = 1;
                c->padtest_hold_start_ns = now_ns;
                c->padtest_hold_frac = 0.0f;
                c->padtest_dirty = 1;
            } else {
                float hold = c->theme.padtest_exit_hold > 0.0f ? c->theme.padtest_exit_hold : 1.0f;
                float elapsed = (float)(now_ns - c->padtest_hold_start_ns) / 1e9f;
                if (elapsed < 0.0f) elapsed = 0.0f;
                c->padtest_hold_frac = velum_clampf(elapsed / hold, 0.0f, 1.0f);
                if (elapsed >= hold) {
                    sfx(c, VELUM_SFX_BACK);
                    overlay_close(c, 0);
                }
            }
        } else if (c->padtest_holding) {
            c->padtest_holding = 0;
            c->padtest_hold_start_ns = 0;
            c->padtest_hold_frac = 0.0f;
            c->padtest_dirty = 1;
        }
    }

    for (int32_t i = 0; i < ptr_n; ++i) handle_pointer(c, &ptrs[i], now_ns);

    /* Springs. */
    velum_spring_step(&c->panel, dt);
    velum_spring_step(&c->focus_y, dt);
    velum_spring_step(&c->focus_h, dt);
    velum_spring_step(&c->tab_anim, dt);
    velum_spring_step(&c->page_anim, dt);
    velum_spring_step(&c->overlay_anim, dt);
    velum_spring_step(&c->overlay_sel_anim, dt);
    velum_spring_step(&c->overlay_page_anim, dt);
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        velum_spring_step(&c->item_springs[i], dt);
    /* A surface that has finished fading out stops being drawn. */
    if (c->overlay == 0 && c->overlay_closing != 0 && velum_spring_rest(&c->overlay_anim)) {
        velum_spring_snap(&c->overlay_anim, 0.0f);
        c->overlay_closing = 0;
        c->overlay_closing_item = -1;
    }

    /* Toast: it enters on its spring, lives for the caller's duration, then leaves on the same
     * spring. The string is only cleared once the exit has settled, so no glyph vanishes
     * mid-fade. */
    if (c->toast[0]) {
        if (c->toast_until_ns <= now_ns) velum_spring_set(&c->toast_y, 0.0f);
        velum_spring_step(&c->toast_y, dt);
        if (c->toast_until_ns <= now_ns && velum_spring_rest(&c->toast_y)) {
            velum_spring_snap(&c->toast_y, 0.0f);
            c->toast[0] = 0;
            c->toast_until_ns = 0;
        }
    }

    /* Scroll follows the focus, clamped in layout; step toward the target here. Clamp again
     * in case a host set a value before the first layout provided scroll_max. The band has its
     * own slower spring: the wheel releases it after the idle delay, and a touch release leaves
     * the finger's last offset for the same spring to carry back. Ordinary following keeps the
     * responsive scroll spring. */
    if (!c->press.scroll_drag && c->wheel_live && c->scroll_max > 0.0f) {
        int64_t delay = (int64_t)(c->theme.scroll_over_delay * 1e9f);
        if (now_ns - c->wheel_last_ns >= delay) {
            c->wheel_live = 0;
            velum_spring_set(&c->scroll_band_s, 0.0f);
        }
    }
    velum_spring_step(&c->scroll_band_s, dt);
    c->scroll_band = c->scroll_band_s.x;
    if (c->scroll_target < 0.0f) c->scroll_target = 0.0f;
    if (c->scroll_target > c->scroll_max) c->scroll_target = c->scroll_max;
    velum_spring_set(&c->scroll, c->scroll_target + c->scroll_band);
    velum_spring_step(&c->scroll, dt);

    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) {
        int32_t held = (c->prev_btn & ~VELUM_BTN_MENU) != 0;
        if (velum_spring_rest(&c->panel) && !held) {
            c->state = VELUM_STATE_CLOSED;
            c->toast[0] = 0;
            c->toast_until_ns = 0;
            velum_spring_snap(&c->toast_y, 0.0f);
            if (c->cfg.on_closed) c->cfg.on_closed(c->cfg.user);
        } else if (!c->close_wait_ns) {
            c->close_wait_ns = now_ns;
        } else if (now_ns - c->close_wait_ns > 500000000ll && velum_spring_rest(&c->panel)) {
            c->state = VELUM_STATE_CLOSED;
            c->toast[0] = 0;
            c->toast_until_ns = 0;
            velum_spring_snap(&c->toast_y, 0.0f);
            if (c->cfg.on_closed) c->cfg.on_closed(c->cfg.user);
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Public input
 * ------------------------------------------------------------------------------------------- */

void velum_submit_gamepad(velum_context_t *c, const velum_gamepad_t *pad, int64_t now_ns) {
    if (!c || !pad) return;
    /* An older host declares a shorter struct: copy what it actually has and leave the rest at
     * zero, so the appended trigger fields read as "released" instead of as garbage. */
    velum_gamepad_t copy;
    size_t n = pad->struct_size ? (size_t)pad->struct_size : sizeof copy;
    if (n > sizeof copy) n = sizeof copy;
    memset(&copy, 0, sizeof copy);
    memcpy(&copy, pad, n);
    copy.struct_size = (uint32_t)sizeof copy;
    copy.lx = velum_clampf(copy.lx, -1.0f, 1.0f);
    copy.ly = velum_clampf(copy.ly, -1.0f, 1.0f);
    copy.rx = velum_clampf(copy.rx, -1.0f, 1.0f);
    copy.ry = velum_clampf(copy.ry, -1.0f, 1.0f);
    copy.lt = velum_clampf(copy.lt, 0.0f, 1.0f);
    copy.rt = velum_clampf(copy.rt, 0.0f, 1.0f);
    pthread_mutex_lock(&c->mu);
    c->q_pad = copy;
    c->q_pad_ns = now_ns;
    c->q_pad_valid = 1;
    pthread_mutex_unlock(&c->mu);
}

void velum_submit_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now_ns) {
    if (!c || !p) return;
    pthread_mutex_lock(&c->mu);
    int32_t next = (c->q_ptr_head + 1) % VELUM_MAX_PTR_EVENTS;
    if (next != c->q_ptr_tail) {
        c->q_ptr[c->q_ptr_head] = *p;
        c->q_ptr_head = next;
    }
    pthread_mutex_unlock(&c->mu);
    (void)now_ns;
}

/* ---------------------------------------------------------------------------------------------
 * Schema mutation from the host
 * ------------------------------------------------------------------------------------------- */

void velum_set_value(velum_context_t *c, const char *item_id, const velum_value_t *value) {
    if (!c || !value) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) return;
    value_set(c, (velum_item_t *)found, *value);
}

int32_t velum_get_value(velum_context_t *c, const char *item_id, velum_value_t *out) {
    if (!c) return 0;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) return 0;
    if (out) *out = found->value;
    return 1;
}

int32_t velum_is_modified(velum_context_t *c, const char *item_id) {
    if (!c) return 0;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found || !found->has_default) return 0;
    return memcmp(&found->value, &found->default_value, sizeof(velum_value_t)) != 0;
}

int32_t velum_needs_restart(velum_context_t *c) {
    if (!c || !c->snapshot_valid) return 0;
    for (uint32_t i = 0; i < c->item_total; ++i)
        if (velum_item_pending_restart(c, &c->items[i])) return 1;
    return 0;
}

void velum_post_toast(velum_context_t *c, const char *message, int32_t is_error, uint32_t duration_ms) {
    if (!c) return;
    if (!message) return;
    size_t n = strlen(message);
    if (n >= VELUM_TOAST_MAX) n = VELUM_TOAST_MAX - 1;
    memcpy(c->toast, message, n);
    c->toast[n] = 0;
    c->toast_error = is_error;
    int64_t base = c->now_ns ? c->now_ns : velum_now_ns();
    c->toast_until_ns = base + (int64_t)(duration_ms ? duration_ms : 2200u) * 1000000ll;
    /* A toast that is still leaving restarts from where it is; one that is fully gone enters
     * from nothing rather than from the previous exit's tail. */
    if (c->toast_y.x <= VELUM_ANIM_SNAP) velum_spring_snap(&c->toast_y, 0.0f);
    velum_spring_set(&c->toast_y, 1.0f);
}

/* ---------------------------------------------------------------------------------------------
 * Render
 * ------------------------------------------------------------------------------------------- */

void velum_render(velum_context_t *c, int64_t now_ns, const velum_frame_t *f) {
    if (!c || !f) return;
    velum_advance(c, now_ns);
    if (c->state == VELUM_STATE_CLOSED) return;

    c->last_w = f->width;
    c->last_h = f->height;
    c->last_dpi = f->dpi;
    c->ins_l = f->safe_insets[0];
    c->ins_t = f->safe_insets[1];
    c->ins_r = f->safe_insets[2];
    c->ins_b = f->safe_insets[3];

    float scale = f->height > 0 ? (float)f->height / 720.0f : 1.0f;
    if (scale < 0.85f) scale = 0.85f;
    if (scale > 2.5f) scale = 2.5f;
    if (c->cfg.user_scale > 0.0f) scale *= c->cfg.user_scale;

    velum_layout_frame(c, f->width, f->height, f->dpi);
    (void)scale;

    if (!c->be.frame_begin || c->be.frame_begin(c->be.impl, c, f) != 0) return;
    if (c->be.draw) c->be.draw(c->be.impl, c->cmds, c->cmd_n);
    if (c->be.frame_end) c->be.frame_end(c->be.impl);
}

/* ---------------------------------------------------------------------------------------------
 * Create / destroy
 * ------------------------------------------------------------------------------------------- */

static velum_context_t *ctx_create(const velum_config_t *cfg) {
    velum_context_t *c = (velum_context_t *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->cfg = *cfg;
    c->layout = cfg->layout_preset;
    c->panel.x = 0.0f; c->panel.target = 0.0f; c->panel.v = 0.0f;
    c->item = 0; c->page = 0; c->overlay = 0;
    c->state = VELUM_STATE_CLOSED;
    pthread_mutex_init(&c->mu, NULL);

    if (cfg->theme_preset == VELUM_THEME_CUSTOM && cfg->custom_theme)
        c->theme = *cfg->custom_theme;
    else
        velum_theme_builtin(&c->theme, cfg->theme_preset);
    velum_theme_complete(&c->theme);

    /* The theme stays in dp. viewport scale and user_scale are both applied once, in the
     * layout, so a custom theme's numbers mean the same thing as the spec's tables. */
    velum_spring_init_unit(&c->panel, c->theme.omega_panel, c->theme.zeta_panel, 0.0f);
    velum_spring_init(&c->focus_y, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init(&c->focus_h, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init(&c->scroll, c->theme.omega_scroll, c->theme.zeta_scroll, 0.0f);
    velum_spring_init(&c->scroll_band_s, c->theme.omega_scroll_band,
                      c->theme.zeta_scroll_band, 0.0f);
    velum_spring_init_unit(&c->toast_y, c->theme.omega_toast, c->theme.zeta_toast, 0.0f);
    velum_spring_init_unit(&c->tab_anim, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init_unit(&c->page_anim, c->theme.omega_focus, c->theme.zeta_focus, 1.0f);
    velum_spring_init_unit(&c->overlay_anim, c->theme.omega_modal, c->theme.zeta_modal, 0.0f);
    velum_spring_init_unit(&c->overlay_sel_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           0.0f);
    velum_spring_init_unit(&c->overlay_page_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           1.0f);
    c->page_dir = 1;
    c->overlay_page_dir = 1;
    c->overlay_closing_item = -1;
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    c->cmd_n = 0;
    c->row_n = 0;
    c->tab_n = 0;

    if (cfg->backend == VELUM_BACKEND_METAL) {
        extern int velum_metal_attach(velum_context_t *c);
        if (velum_metal_attach(c) != 0) { pthread_mutex_destroy(&c->mu); free(c); return NULL; }
    } else if (cfg->backend == VELUM_BACKEND_VULKAN) {
        extern int velum_vk_attach(velum_context_t *c);
        if (velum_vk_attach(c) != 0) { pthread_mutex_destroy(&c->mu); free(c); return NULL; }
    }
    return c;
}

static void ctx_destroy(velum_context_t *c) {
    if (!c) return;
    if (c->be.destroy) c->be.destroy(c->be.impl);
    free(c->snapshot);
    free(c->item_springs);
    free(c->items);
    free(c->pages);
    free(c->title);
    free(c->subtitle);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

static void schema_free(velum_context_t *c) {
    free(c->item_springs);
    c->item_springs = NULL;
    if (c->items) {
        for (uint32_t i = 0; i < c->item_total; ++i) {
            velum_item_t *it = &c->items[i];
            free((void *)it->id);
            free((void *)it->label);
            free((void *)it->subtitle);
            free((void *)it->right_badge);
            free((void *)it->visible_if_id);
            free((void *)it->confirm_title);
            free((void *)it->confirm_body);
            if (it->options) {
                for (uint32_t k = 0; k < it->option_count; ++k) free((void *)it->options[k]);
                free((void *)it->options);
            }
        }
        free(c->items);
        c->items = NULL;
    }
    free(c->pages);
    c->pages = NULL;
    c->item_total = 0;
    c->page_count = 0;
    free(c->snapshot);
    c->snapshot = NULL;
    c->snapshot_valid = 0;
}

static void schema_replace(velum_context_t *c, const velum_schema_t *s) {
    /* Switching the schema is also how a host changes language. Values the user already changed
     * must survive that, so capture them by id before the old items are released. */
    typedef struct { char *id; velum_value_t v; } keep_t;
    keep_t *keep = NULL;
    uint32_t keep_n = 0;
    if (c->item_total && s) {
        keep = (keep_t *)calloc(c->item_total, sizeof *keep);
        if (keep) {
            for (uint32_t i = 0; i < c->item_total; ++i) {
                if (!c->items[i].id || !c->items[i].has_default) continue;
                if (memcmp(&c->items[i].value, &c->items[i].default_value,
                           sizeof(velum_value_t)) == 0) continue;
                keep[keep_n].id = dup_str(c->items[i].id);
                if (!keep[keep_n].id) continue;
                keep[keep_n].v = c->items[i].value;
                ++keep_n;
            }
        }
    }

    schema_free(c);
    if (!s) {
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    free(c->title); free(c->subtitle);
    c->title = dup_str(s->game_title);
    c->subtitle = dup_str(s->subtitle);

    uint32_t total = 0;
    for (uint32_t p = 0; p < s->page_count; ++p) total += s->pages[p].item_count;
    c->item_total = total;
    c->page_count = s->page_count;

    c->pages = (velum_page_t *)calloc(s->page_count ? s->page_count : 1, sizeof *c->pages);
    c->items = (velum_item_t *)calloc(total ? total : 1, sizeof *c->items);
    c->item_springs = (velum_spring_t *)calloc(total ? total : 1, sizeof *c->item_springs);
    if (!c->pages || !c->items || !c->item_springs) {
        schema_free(c);
        if (keep) { for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id); free(keep); }
        return;
    }

    uint32_t k = 0;
    for (uint32_t p = 0; p < s->page_count; ++p) {
        const velum_page_t *src = &s->pages[p];
        velum_page_t *dst = &c->pages[p];
        dst->struct_size = (uint32_t)sizeof *dst;
        dst->id = dup_str(src->id);
        dst->title = dup_str(src->title);
        dst->glyph = dup_str(src->glyph);
        dst->item_count = src->item_count;
        dst->items = NULL;

        for (uint32_t i = 0; i < src->item_count; ++i, ++k) {
            const velum_item_t *si = &src->items[i];
            velum_item_t *di = &c->items[k];
            *di = *si;
            di->struct_size = (uint32_t)sizeof *di;
            di->id = dup_str(si->id);
            di->label = dup_str(si->label);
            di->subtitle = dup_str(si->subtitle);
            di->right_badge = dup_str(si->right_badge);
            di->visible_if_id = dup_str(si->visible_if_id);
            di->confirm_title = dup_str(si->confirm_title);
            di->confirm_body = dup_str(si->confirm_body);
            if (si->options && si->option_count) {
                const char **opts = (const char **)calloc(si->option_count, sizeof *opts);
                if (opts) for (uint32_t o = 0; o < si->option_count; ++o) opts[o] = dup_str(si->options[o]);
                di->options = opts;
            } else {
                di->options = NULL;
                di->option_count = 0;
            }
        }
    }
    clamp_focus(c);
    if (c->state != VELUM_STATE_CLOSED) snapshot_take(c);

    /* Re-apply every edited value onto the freshly built schema, matched by id. */
    for (uint32_t i = 0; i < keep_n && keep; ++i) {
        velum_item_t *dst = NULL;
        for (uint32_t j = 0; j < c->item_total; ++j) {
            if (c->items[j].id && strcmp(c->items[j].id, keep[i].id) == 0) { dst = &c->items[j]; break; }
        }
        if (dst && dst->has_default) dst->value = keep[i].v;
    }
    if (keep) {
        for (uint32_t i = 0; i < keep_n; ++i) free(keep[i].id);
        free(keep);
    }
    /* Widgets start at their own values: a schema swap is not an animation. The pill and the
     * page indicator are placed the same way, since the rows they referred to are gone. */
    for (uint32_t i = 0; i < c->item_total; ++i)
        velum_spring_init_unit(&c->item_springs[i], c->theme.omega_widget, c->theme.zeta_widget,
                               item_spring_target(&c->items[i]));
    c->focus_valid = 0;
    sync_focus_spring(c, 1);
    velum_spring_snap(&c->tab_anim, (float)c->page);
    velum_spring_snap(&c->page_anim, 1.0f);
    velum_spring_snap(&c->overlay_anim, 0.0f);
    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
    c->overlay_closing = 0;
    c->overlay_closing_item = -1;
    /* A new schema starts a fresh dwell; a stale overlay ticker cannot survive it. */
    row_ticker_reset(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    padtest_reset(c);
    scroll_gesture_end(c);
    c->scroll_max = 0.0f;
    press_clear(c);
}

void velum_set_schema(velum_context_t *c, const velum_schema_t *schema) {
    if (!c) return;
    schema_replace(c, schema);
}

/* ---------------------------------------------------------------------------------------------
 * The exported table
 * ------------------------------------------------------------------------------------------- */

void velum_set_theme(velum_context_t *c, const velum_theme_t *theme) {
    if (!c) return;
    if (theme) {
        c->theme = *theme;
    } else if (c->cfg.theme_preset == VELUM_THEME_CUSTOM && c->cfg.custom_theme) {
        c->theme = *c->cfg.custom_theme;
    } else {
        velum_theme_builtin(&c->theme, c->cfg.theme_preset);
    }
    velum_theme_complete(&c->theme);

    /* Springs keep their current position but adopt the new constants, so a theme swap does not
     * teleport the panel or the focus ring. */
    c->panel.omega = c->theme.omega_panel;   c->panel.zeta = c->theme.zeta_panel;
    c->focus_y.omega = c->theme.omega_focus; c->focus_y.zeta = c->theme.zeta_focus;
    c->focus_h.omega = c->theme.omega_focus; c->focus_h.zeta = c->theme.zeta_focus;
    c->tab_anim.omega = c->theme.omega_focus; c->tab_anim.zeta = c->theme.zeta_focus;
    c->page_anim.omega = c->theme.omega_focus; c->page_anim.zeta = c->theme.zeta_focus;
    c->overlay_sel_anim.omega = c->theme.omega_focus;
    c->overlay_sel_anim.zeta = c->theme.zeta_focus;
    c->overlay_page_anim.omega = c->theme.omega_focus;
    c->overlay_page_anim.zeta = c->theme.zeta_focus;
    c->scroll.omega = c->theme.omega_scroll; c->scroll.zeta = c->theme.zeta_scroll;
    c->scroll_band_s.omega = c->theme.omega_scroll_band;
    c->scroll_band_s.zeta = c->theme.zeta_scroll_band;
    c->overlay_anim.omega = c->theme.omega_modal;
    c->overlay_anim.zeta = c->theme.zeta_modal;
    c->toast_y.omega = c->theme.omega_toast; c->toast_y.zeta = c->theme.zeta_toast;
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i) {
        c->item_springs[i].omega = c->theme.omega_widget;
        c->item_springs[i].zeta = c->theme.zeta_widget;
    }
}

void velum_set_gamepad_type(velum_context_t *c, velum_gamepad_type_t type) {
    if (!c) return;
    if (type != VELUM_GAMEPAD_GENERIC && type != VELUM_GAMEPAD_XBOX &&
        type != VELUM_GAMEPAD_PLAYSTATION && type != VELUM_GAMEPAD_SWITCH)
        type = VELUM_GAMEPAD_GENERIC;
    if (type == c->gamepad_type) return;
    c->gamepad_type = type;
    c->chrome_dirty = 1;
}

/* A host that identified its controller may name it. The name is a label only: it never
 * changes which family's diagram is drawn, and the string is copied so the host may free it. */
void velum_set_gamepad_name(velum_context_t *c, const char *name) {
    if (!c) return;
    char buf[VELUM_PAD_NAME_MAX];
    buf[0] = 0;
    if (name && *name) {
        size_t n = strlen(name);
        if (n > sizeof buf - 1u) {
            n = sizeof buf - 1u;
            /* Never split a codepoint in a truncated device name. */
            while (n > 0 && ((unsigned char)name[n] & 0xC0u) == 0x80u) --n;
        }
        memcpy(buf, name, n);
        buf[n] = 0;
    }
    if (strcmp(buf, c->gamepad_name) == 0) return;
    memcpy(c->gamepad_name, buf, sizeof buf);
    /* One repaint, the same as a family change: chrome_dirty already covers the open test. */
    c->chrome_dirty = 1;
}
void velum_open_gamepad_test(velum_context_t *c, int64_t now_ns) {
    if (!c) return;
    open_padtest(c, now_ns);
}

void velum_set_strings(velum_context_t *c, const velum_strings_t *strings) {
    if (!c) return;
    memset(&c->cfg.strings, 0, sizeof c->cfg.strings);
    /* An incomplete struct is an old host: treat the whole thing as "not provided" rather than
     * reading past what it actually declared. Pointers are kept, not copied. */
    if (strings && strings->struct_size >= (uint32_t)sizeof(velum_strings_t))
        c->cfg.strings = *strings;
    c->chrome_dirty = 1;
}

static const velum_api_t g_api = {
    (uint32_t)sizeof(velum_api_t),
    VELUM_API_VERSION,
    ctx_create,
    ctx_destroy,
    velum_set_schema,
    velum_submit_gamepad,
    velum_submit_pointer,
    velum_open,
    velum_request_close,
    velum_lifecycle,
    velum_is_capturing_input,
    velum_want_frame,
    velum_render,
    velum_set_value,
    velum_get_value,
    velum_is_modified,
    velum_needs_restart,
    velum_post_toast,
    velum_set_theme,
    velum_theme_builtin,
    velum_set_gamepad_type,
    velum_set_strings,
    velum_open_gamepad_test,
    velum_set_gamepad_name
};

VELUM_EXPORT const velum_api_t *velum_get_api(uint32_t version) {
    return version == VELUM_API_VERSION ? &g_api : NULL;
}