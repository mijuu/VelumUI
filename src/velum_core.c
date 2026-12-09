/* Lifecycle, schema, focus/value motion, the frame entry point and the exported table.
 *
 * Threading model: any thread may submit input (see velum_input.c); only the render thread
 * calls advance/render. Everything else is single-threaded by contract.
 *
 * This file owns state. It never emits a draw command and never measures text: layout does
 * that, and input reads the zones layout published. */
#define _DARWIN_C_SOURCE 1

#include "velum_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Implemented in src/vk/velum_vk.c. Declared at file scope on purpose: MSVC /W4 reads a
 * prototype inside a function as a nested function (C4210), which /WX turns into an error. */
int velum_vk_attach(velum_context_t *c);

/* ---------------------------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------------------------- */

char *velum_dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

void velum_sfx(velum_context_t *c, velum_sfx_t id) {
    if (c->cfg.on_sfx) c->cfg.on_sfx(c->cfg.user, id);
}

/* One message at a time is enough: the buffer lives on the caller's stack, so no lock and no
 * allocation. 256 bytes is longer than every diagnostic the library emits (the longest is a
 * backend entry-point name plus its sentence) and short enough to stay off the heap path. */
enum { VELUM_LOG_BUF = 256 };

void velum_log(const velum_context_t *c, velum_log_level_t level, const char *fmt, ...) {
    /* A NULL context means no callback was ever offered, so only an error is worth printing, and
     * stderr is the only place left. INFO is a request to be told, so it needs a listener. Doing
     * this before formatting keeps the common silent path free of any work. */
    int32_t to_cb = c && c->cfg.on_log;
    if (!to_cb && level != VELUM_LOG_ERROR) return;

    va_list ap;
    char buf[VELUM_LOG_BUF];
    va_start(ap, fmt);
    int32_t n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;

    if (to_cb) {
        c->cfg.on_log(c->cfg.user, level, buf);
        return;
    }
    fprintf(stderr, "velum: %s\n", buf);
}

/* ---------------------------------------------------------------------------------------------
 * Schema helpers
 * ------------------------------------------------------------------------------------------- */

int32_t velum_item_visible(const velum_context_t *c, const velum_item_t *it) {
    /* A host-hidden row is invisible to layout, to focus and to hit testing, exactly as
     * `visible_if_id` would make it. Hiding is a session state, so it is kept beside the items
     * rather than in them. */
    if (c && c->item_hidden && c->items && it >= c->items &&
        it < c->items + c->item_total && c->item_hidden[it - c->items])
        return 0;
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
        if (!it->is_static && velum_item_visible(c, it)) ++n;
    }
    return n;
}

uint32_t velum_total_visible_focusable(const velum_context_t *c) {
    uint32_t n = 0;
    for (uint32_t p = 0; p < c->page_count; ++p) n += (uint32_t)velum_page_visible_focusable(c, p);
    return n;
}

/* A page "has sections" when a visible section header is followed by a focusable item and
 * another focusable item exists before it, i.e. L2/R2 really can jump between blocks. A lone
 * heading at the top of a flat page is not a jump target. */
int32_t velum_page_has_sections(const velum_context_t *c, uint32_t page) {
    uint32_t first, count;
    velum_page_span(c, page, &first, &count);
    int32_t seen_focus = 0;
    int32_t pending_heading = 0;
    int32_t sections = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!velum_item_visible(c, it)) continue;
        if (it->is_static) {
            if (it->static_style == VELUM_STATIC_SECTION) pending_heading = 1;
            continue;
        }
        if (pending_heading && seen_focus) ++sections;
        pending_heading = 0;
        seen_focus = 1;
    }
    return sections > 0;
}

/* L2/R2 at the root: the next (dir > 0) or previous (dir < 0) section's first focusable row,
 * or, on a flat page that is taller than its viewport, one viewport of rows. Both clamp, so a
 * held shoulder key never wraps and never strands focus. */
int32_t velum_jump_section_or_page(velum_context_t *c, int32_t dir) {
    if (!c || c->page_count == 0) return 0;
    int32_t n = velum_page_visible_focusable(c, (uint32_t)c->page);
    if (n <= 0) return 0;

    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    int32_t target = -1;
    if (velum_page_has_sections(c, (uint32_t)c->page)) {
        int32_t k = 0;
        int32_t pending_heading = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const velum_item_t *it = &c->items[first + i];
            if (!velum_item_visible(c, it)) continue;
            if (it->is_static) {
                if (it->static_style == VELUM_STATIC_SECTION) pending_heading = 1;
                continue;
            }
            int32_t start = (k == 0) || pending_heading;
            pending_heading = 0;
            if (start) {
                if (dir > 0 && k > c->item) { target = k; break; }
                if (dir < 0 && k < c->item) target = k;
            }
            ++k;
        }
        if (target < 0) target = dir > 0 ? n - 1 : 0;
        /* At the very top a previous jump must stay put, not fall to row 0 of the same block. */
        if (dir < 0 && target == c->item) target = 0;
    } else {
        float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
        float stride_dp = c->theme.row_height + c->theme.row_gap;
        int32_t stride = stride_dp > 0.0f
                             ? (int32_t)(c->page_view_h / (stride_dp * s)) : n;
        if (stride < 1) stride = 1;
        target = c->item + dir * stride;
        if (target < 0) target = 0;
        if (target >= n) target = n - 1;
    }

    if (target < 0 || target >= n || target == c->item) return 0;
    c->item = target;
    velum_sync_focus_spring(c, 0);
    velum_row_ticker_reset(c);
    velum_sfx(c, VELUM_SFX_MOVE);
    return 1;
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

const velum_item_t *velum_focused_item(const velum_context_t *c) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (it->is_static || !velum_item_visible(c, it)) continue;
        if (k == c->item) return it;
        ++k;
    }
    return NULL;
}

/* The focus emphasis is the gamepad's cursor. While a pointer drives the menu - a finger acts
 * directly and a mouse carries its own pointer - the shared focus still moves but none of its
 * emphasis is drawn, and the next gamepad press takes the cursor back. */
int32_t velum_focus_visible(const velum_context_t *c) {
    return c->pointer_input ? 0 : 1;
}

velum_item_t *velum_item_at(velum_context_t *c, int32_t index) {
    if (!c || index < 0 || (uint32_t)index >= c->item_total) return NULL;
    return &c->items[index];
}

/* Keeps focus valid after visibility flips or a page change. */void velum_clamp_focus(velum_context_t *c) {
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
 *
 * The item heights and the focus rect live in layout.c, next to the text measurement they need.
 * ------------------------------------------------------------------------------------------- */

/* A focusable row's height never depends on the column width, so the pre-layout fallback is
 * exact for it. A static note wraps, so its height is only known once layout has measured the
 * real content width (card and drawer are different widths). */
static int32_t page_has_wrapped_note(const velum_context_t *c) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!it->is_static || !velum_item_visible(c, it)) continue;
        /* Only the two tip styles wrap, so only they make the height width-dependent. */
        if (it->static_style != VELUM_STATIC_NOTE &&
            it->static_style != VELUM_STATIC_NOTE_WARN)
            continue;
        if (it->label && *it->label) return 1;
    }
    return 0;
}

/* Re-derives the pill's target from the state. `snap` places it without a spring: on open, on
 * a page change, and in the first frame after a schema swap, where there is nothing to glide
 * from. Every other focus or visibility change sets the target and lets the spring run. */
void velum_sync_focus_spring(velum_context_t *c, int32_t snap) {
    float y_dp = 0.0f, h_dp = 0.0f;
    /* Before the first layout there is no measured content width, and a wrapped note would be
     * measured at the wrong height. Leave focus invalid: the first draw_rows snaps the pill to
     * the exact rect it just measured, instead of gliding in from a wrong guess. */
    if (c->last_content_w <= 0.0f && page_has_wrapped_note(c)) {
        c->focus_valid = 0;
        return;
    }
    if (!velum_focus_rect_dp(c, &y_dp, &h_dp)) {
        c->focus_valid = 0;
        velum_spring_snap(&c->focus_y, 0.0f);
        velum_spring_snap(&c->focus_h, 0.0f);
        return;
    }
    if (snap || !c->focus_valid || !velum_focus_visible(c)) {
        /* Nothing is drawn for a pointer-driven focus, so there is no glide to see: place the
         * pill at the row the next gamepad press would reveal it on. */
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
float velum_item_spring_target(const velum_item_t *it) {
    switch (it->kind) {
        case VELUM_ITEM_SWITCH: return it->value.i ? 1.0f : 0.0f;
        case VELUM_ITEM_SLIDER: {
            float span = it->max_f - it->min_f;
            return span > 0.0f ? velum_clampf((it->value.f - it->min_f) / span, 0.0f, 1.0f)
                               : 0.0f;
        }
        case VELUM_ITEM_SEGMENTED: return (float)it->value.i;
        case VELUM_ITEM_ACTION_BAR: return (float)it->value.i;
        default: return 0.0f;
    }
}

static velum_spring_t *item_spring(velum_context_t *c, const velum_item_t *it) {
    if (!c->item_springs || !it) return NULL;
    if (it < c->items || it >= c->items + c->item_total) return NULL;
    return &c->item_springs[it - c->items];
}

void velum_sync_item_spring(velum_context_t *c, const velum_item_t *it, int32_t snap) {
    velum_spring_t *s = item_spring(c, it);
    if (!s) return;
    float tgt = velum_item_spring_target(it);
    if (snap) velum_spring_snap(s, tgt);
    else velum_spring_set(s, tgt);
}

/* ---------------------------------------------------------------------------------------------
 * Value mutation
 * ------------------------------------------------------------------------------------------- */

void velum_snapshot_take(velum_context_t *c) {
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
    /* A strip's cursor and a picker's option list are verbs, not values the game reads back. */
    if (it->kind == VELUM_ITEM_ACTION_BAR || it->kind == VELUM_ITEM_PICKER) return 0;
    if (it < c->items || it >= c->items + c->item_total) return 0;
    size_t i = (size_t)(it - c->items);
    return memcmp(&it->value, &c->snapshot[i], sizeof(velum_value_t)) != 0;
}

uint32_t velum_list_count(const velum_item_t *it) {
    if (!it) return 0;
    if (it->kind == VELUM_ITEM_PICKER) return it->action_count;
    return it->option_count;
}

uint32_t velum_option_page_size(const velum_item_t *it) {
    uint32_t n = velum_list_count(it);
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

void velum_row_ticker_clear(velum_context_t *c) {
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;
}

/* One page change, in one place: the rail indicator glides to the new tab, the content enters
 * from the direction of travel, and the pill is placed on the new page's first row rather than
 * gliding from a row that no longer exists. */
void velum_switch_page(velum_context_t *c, int32_t new_page, int32_t dir) {
    c->page = new_page;
    c->item = 0;
    velum_clamp_focus(c);
    c->scroll_target = 0.0f;
    velum_spring_snap(&c->scroll, 0.0f);
    velum_scroll_gesture_end(c);
    velum_sync_focus_spring(c, 1);
    velum_spring_set(&c->tab_anim, (float)c->page);
    c->page_dir = dir >= 0 ? 1 : -1;
    velum_spring_snap(&c->page_anim, 0.0f);
    velum_spring_set(&c->page_anim, 1.0f);
    row_ticker_reset(c);
}

/* layout.c changes focus from a pointer hit and must restart the dwell too. */
void velum_row_ticker_reset(velum_context_t *c) { row_ticker_reset(c); }

/* The one value writer. `notify` is 0 for a host call (set_value) and 1 for a press, a step, a
 * drag or a reset. The id is copied before the callback runs, because a host is allowed to
 * replace the page from inside on_change and that frees the item this call is holding. */
static void value_set_ex(velum_context_t *c, velum_item_t *it, velum_value_t v, int32_t notify) {
    int32_t changed = memcmp(&it->value, &v, sizeof v) != 0;
    it->value = v;
    /* A dependency may have flipped: a now-hidden item must not keep focus. */
    velum_clamp_focus(c);
    /* A widget animates from its old value, but visibility may have moved every row below it,
     * so the pill takes a new target instead of teleporting. */
    velum_sync_item_spring(c, it, 0);
    velum_sync_focus_spring(c, 0);
    row_ticker_reset(c);
    if (!notify || !changed || !c->on_change) return;
    if (!it->id || !*it->id) return;
    /* Copied, not borrowed: the callback may call set_page, which frees the item's own strings
     * before it returns. One allocation per user-initiated change is nothing next to a frame. */
    char *id = velum_dup_str(it->id);
    if (!id) return;
    c->on_change(c->cfg.user, id, v);
    free(id);
}

void velum_value_set(velum_context_t *c, velum_item_t *it, velum_value_t v) {
    value_set_ex(c, it, v, 0);
}

void velum_value_set_user(velum_context_t *c, velum_item_t *it, velum_value_t v) {
    value_set_ex(c, it, v, 1);
}
void velum_server_set_value(velum_context_t *c, const velum_item_t *it, velum_value_t v) {
    velum_value_set(c, (velum_item_t *)it, v);
}

void velum_step_item(velum_context_t *c, velum_item_t *it, int32_t dir) {
    /* Every branch computes the *next* value and hands it to velum_value_set_user, which
     * compares it against the current one: a step that clamps to where it already is therefore
     * reports nothing, and the host's on_change sees exactly the changes the user made. */
    velum_value_t nv = it->value;
    int32_t moved = 0;
    switch (it->kind) {
        case VELUM_ITEM_SWITCH:
            nv.i = nv.i ? 0 : 1;
            moved = 1;
            break;
        case VELUM_ITEM_SEGMENTED:
        case VELUM_ITEM_DROPDOWN:
        case VELUM_ITEM_PAGED_LIST: {
            int32_t n = (int32_t)it->option_count;
            if (n <= 0) break;
            int32_t k = nv.i + dir;
            if (k < 0) k = 0;
            if (k >= n) k = n - 1;
            nv.i = k;
            moved = 1;
            break;
        }
        case VELUM_ITEM_SLIDER: {
            float step = it->step_f > 0.0f ? it->step_f : 1.0f;
            float f = it->value.f + (float)dir * step;
            if (f < it->min_f) f = it->min_f;
            if (f > it->max_f) f = it->max_f;
            nv.f = f;
            nv.i = (int32_t)f;
            moved = 1;
            break;
        }
        default:
            break;
    }
    if (!moved) return;
    if (memcmp(&nv, &it->value, sizeof nv) != 0) velum_sfx(c, VELUM_SFX_TICK);
    velum_value_set_user(c, it, nv);
}

/* ---------------------------------------------------------------------------------------------
 * Action bar (VELUM_ITEM_ACTION_BAR)
 *
 * One focus stop holding up to four verbs. Moving inside the strip and firing a button are not
 * value changes: the strip's `value.i` is a cursor, not a setting, so none of these ever call
 * on_change. The host hears only on_action, and only from a button that actually fired.
 * ------------------------------------------------------------------------------------------- */

static int32_t action_bar_ready(const velum_item_t *it, uint32_t *n) {
    if (!it || it->kind != VELUM_ITEM_ACTION_BAR || !it->actions || it->action_count == 0)
        return 0;
    uint32_t c = it->action_count;
    if (c > VELUM_ACTION_BAR_MAX) c = VELUM_ACTION_BAR_MAX;
    if (n) *n = c;
    return 1;
}

int32_t velum_action_bar_next(const velum_item_t *it, int32_t from, int32_t dir, uint32_t n) {
    for (int32_t k = from + dir; k >= 0 && k < (int32_t)n; k += dir)
        if (!it->actions[k].disabled) return k;
    return -1;
}

void velum_action_bar_step(velum_context_t *c, velum_item_t *it, int32_t dir) {
    uint32_t n = 0;
    if (!action_bar_ready(it, &n) || it->disabled) return;
    int32_t cur = it->value.i;
    if (cur < 0) cur = 0;
    if (cur >= (int32_t)n) cur = (int32_t)n - 1;
    int32_t k = velum_action_bar_next(it, cur, dir > 0 ? 1 : -1, n);
    /* Every button may be disabled: then the strip keeps its selection and says nothing. */
    if (k < 0 || k == cur) return;
    it->value.i = k;
    velum_sync_item_spring(c, it, 0);
    velum_sfx(c, VELUM_SFX_MOVE);
    c->chrome_dirty = 1;
}

void velum_action_bar_select(velum_context_t *c, velum_item_t *it, int32_t idx) {
    uint32_t n = 0;
    if (!action_bar_ready(it, &n) || it->disabled) return;
    if (idx < 0 || idx >= (int32_t)n) return;
    if (it->actions[idx].disabled || it->value.i == idx) return;
    it->value.i = idx;
    velum_sync_item_spring(c, it, 0);
    velum_sfx(c, VELUM_SFX_MOVE);
    c->chrome_dirty = 1;
}

void velum_action_bar_activate(velum_context_t *c, velum_item_t *it, int32_t idx) {
    uint32_t n = 0;
    if (!action_bar_ready(it, &n) || it->disabled) return;
    if (idx < 0 || idx >= (int32_t)n) return;
    const velum_action_btn_t *btn = &it->actions[idx];
    if (btn->disabled) return;
    /* A press always leaves the cursor on the button that fired, so a confirm or a host repaint
     * comes back to the same verb. */
    if (it->value.i != idx) {
        it->value.i = idx;
        velum_sync_item_spring(c, it, 0);
        c->chrome_dirty = 1;
    }
    if (btn->confirm_title) {
        velum_open_action_confirm(c, it, idx);
        return;
    }
    if (!c->cfg.on_action || !btn->id || !*btn->id) return;
    /* Copied first: the host may replace the page from inside on_action, which frees the
     * button id this call is holding. */
    char *id = velum_dup_str(btn->id);
    if (!id) return;
    velum_sfx(c, VELUM_SFX_CONFIRM);
    c->cfg.on_action(c->cfg.user, id);
    free(id);
}

/* The layout decides whether a SEGMENTED row shows pills or a select; input must act on the
 * form the user actually sees, so read it back from the row table instead of re-deriving the
 * measurement. Returns 0 before the first frame, which safely means "still pills". */
int32_t velum_row_select_form(const velum_context_t *c, const velum_item_t *it) {
    if (!it) return 0;
    int32_t idx = (int32_t)(it - c->items);
    for (int32_t i = 0; i < c->row_n; ++i)
        if (c->rows[i].first == idx) return c->rows[i].select_form;
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------------------------- */

/* One open path, whether the menu opened on page 0 or on a page the host named. `start_page`
 * must already be a valid index: the caller resolves an id to one. */
static void open_internal(velum_context_t *c, int32_t start_page, int64_t now_ns) {
    if (start_page < 0 || (uint32_t)start_page >= c->page_count) start_page = 0;
    c->state = VELUM_STATE_OPENING;
    c->page = start_page;
    c->item = 0;
    c->overlay = VELUM_OVERLAY_NONE;
    c->scroll_target = 0.0f;
    velum_scroll_gesture_end(c);
    velum_spring_snap(&c->scroll, 0.0f);
    velum_spring_set(&c->panel, 1.0f);
    /* The first frame of a session has no previous geometry to glide from. */
    c->focus_valid = 0;
    velum_sync_focus_spring(c, 1);
    velum_spring_snap(&c->tab_anim, (float)c->page);
    velum_spring_snap(&c->page_anim, 1.0f);
    c->page_dir = 1;
    velum_spring_snap(&c->overlay_anim, 0.0f);
    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
    c->overlay_page_dir = 1;
    c->overlay_closing = VELUM_OVERLAY_NONE;
    c->overlay_closing_item = -1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    c->overlay_closing_rail = 0;
    c->overlay_closing_host_confirm = 0;
    c->rail_confirm = 0;
    c->host_confirm = 0;
    /* A host confirmation belongs to the session that raised it; nothing of it survives a new
     * open, so a stale action id can never fire into a fresh menu. */
    velum_host_confirm_free(c);
    c->rail_focus = 0;
    velum_spring_snap(&c->rail_anim, 0.0f);
    c->info.from_row = 0;
    c->prev_btn = 0;
    c->stick_dir = 0;
    c->repeat_count = 0;
    c->next_repeat_ns = 0;
    c->close_wait_ns = 0;
    c->now_ns = now_ns;
    c->last_advance_ns = now_ns;
    c->have_advanced = 0;
    /* The baseline belongs to the schema, not to this menu session: closing and reopening the
     * menu must not silently clear "restart required". A real game restart is a new context. */
    if (!c->snapshot_valid) velum_snapshot_take(c);
    /* The open spring already drives frames; the first layout arms the row ticker if needed. */
    c->row_ticker_start_ns = c->now_ns;
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_padtest_reset(c);
    /* No held state survives a session: the next open starts from a neutral pad. */
    memset(&c->padtest.live, 0, sizeof c->padtest.live);
    c->padtest.live.struct_size = (uint32_t)sizeof c->padtest.live;
    velum_press_clear(c);

    /* Last, so a host that pushes a fresh schema or fresh values from inside it lands on a fully
     * prepared context and its work is not overwritten by the reset above. */
    if (c->cfg.on_open) c->cfg.on_open(c->cfg.user);
}

void velum_open(velum_context_t *c, int64_t now_ns) {
    if (!c) return;
    if (c->state == VELUM_STATE_OPEN || c->state == VELUM_STATE_OPENING) return;
    open_internal(c, 0, now_ns);
}

/* Opens on a page, or navigates an open menu to it. The distinction matters: an open menu is not
 * opening, so on_open fires only for the transitions a host would call "the player opened the
 * menu". */
void velum_open_page(velum_context_t *c, const char *page_id, int64_t now_ns) {
    if (!c) return;
    int32_t target = 0;
    if (page_id && *page_id) {
        int32_t found = -1;
        for (uint32_t p = 0; p < c->page_count; ++p) {
            if (c->pages[p].id && strcmp(c->pages[p].id, page_id) == 0) {
                found = (int32_t)p;
                break;
            }
        }
        if (found < 0) {
            velum_log(c, VELUM_LOG_WARN, "open_page: unknown page id '%s'", page_id);
        } else {
            target = found;
        }
    }

    if (c->state != VELUM_STATE_OPEN && c->state != VELUM_STATE_OPENING) {
        open_internal(c, target, now_ns);
        return;
    }
    if (c->page == target && c->overlay == VELUM_OVERLAY_NONE && !c->rail_focus) return;
    if (c->overlay != VELUM_OVERLAY_NONE) velum_overlay_close(c);

    c->page = target;
    c->item = 0;
    c->rail_focus = 0;
    velum_spring_set(&c->rail_anim, 0.0f);
    velum_clamp_focus(c);
    c->scroll_target = 0.0f;
    velum_spring_snap(&c->scroll, 0.0f);
    velum_spring_set(&c->tab_anim, (float)c->page);
    c->focus_valid = 0;
    velum_sync_focus_spring(c, 1);
    velum_row_ticker_reset(c);
    c->chrome_dirty = 1;
}

void velum_request_close(velum_context_t *c, int64_t now_ns) {
    if (!c || c->state == VELUM_STATE_CLOSED) return;
    c->state = VELUM_STATE_CLOSING_WAIT_RELEASE;
    c->overlay = VELUM_OVERLAY_NONE;
    c->overlay_closing = VELUM_OVERLAY_NONE;
    c->overlay_closing_item = -1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    c->overlay_closing_rail = 0;
    c->overlay_closing_host_confirm = 0;
    c->rail_confirm = 0;
    c->host_confirm = 0;
    /* A host confirmation belongs to the session that raised it; nothing of it survives a new
     * open, so a stale action id can never fire into a fresh menu. */
    velum_host_confirm_free(c);
    c->rail_focus = 0;
    velum_spring_snap(&c->rail_anim, 0.0f);
    c->info.from_row = 0;
    velum_scroll_gesture_end(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_row_ticker_clear(c);
    velum_padtest_reset(c);
    /* The modal cannot finish its fade once the menu is leaving, so its strings go now. */
    velum_info_free(c);
    velum_info_reset(c);
    /* A pad held during the close must not look held on the next open. */
    c->stick_dir = 0;
    memset(&c->padtest.live, 0, sizeof c->padtest.live);
    c->padtest.live.struct_size = (uint32_t)sizeof c->padtest.live;
    velum_press_clear(c);
    velum_spring_set(&c->panel, 0.0f);    /* The surface leaves with the menu; nothing may pop back on reopen. */
    velum_spring_snap(&c->overlay_anim, 0.0f);
    /* The toast channel is not part of the surface: a notice already on screen keeps its dwell
     * and keeps being drawn after the menu is gone. */
    c->close_wait_ns = now_ns;
}

velum_lifecycle_t velum_lifecycle(velum_context_t *c) { return c ? c->state : VELUM_STATE_CLOSED; }

int32_t velum_is_capturing_input(velum_context_t *c) {
    return c && c->state != VELUM_STATE_CLOSED;
}

int32_t velum_want_frame(velum_context_t *c, int64_t now_ns) {
    if (!c) return 0;
    velum_advance(c, now_ns);
    if (c->state == VELUM_STATE_CLOSED) {
        /* A closed menu still owes the host frames while a toast is on screen: that is the
         * whole point of a channel that does not need the menu open. */
        return velum_toast_want_frame(c);
    }
    /* A chrome swap (labels or controller family) needs exactly one repaint even when every
     * spring is already at rest. */
    if (c->chrome_dirty) { c->chrome_dirty = 0; return 1; }
    if (!velum_spring_rest(&c->panel)) return 1;
    if (c->state == VELUM_STATE_OPENING) {
        c->state = VELUM_STATE_OPEN;
        return 1;
    }
    /* The active surface says whether it still has work: the test surface repaints on a
     * changed input and runs its hold timer, a list overlay runs its ticker. */
    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
    if (ops && ops->want_frame && ops->want_frame(c, now_ns)) return 1;
    if (!velum_spring_rest(&c->focus_y) || !velum_spring_rest(&c->focus_h)) return 1;
    if (!velum_spring_rest(&c->tab_anim) || !velum_spring_rest(&c->page_anim)) return 1;
    if (!velum_spring_rest(&c->rail_anim)) return 1;
    if (!velum_spring_rest(&c->overlay_anim) || !velum_spring_rest(&c->overlay_sel_anim) ||
        !velum_spring_rest(&c->overlay_page_anim)) return 1;
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        if (!velum_spring_rest(&c->item_springs[i])) return 1;
    if (!velum_spring_rest(&c->scroll)) return 1;
    if (!velum_spring_rest(&c->scroll_band_s)) return 1;
    if (velum_toast_want_frame(c)) return 1;
    /* The root row ticker is the only ticker left at the root; the overlay's own is the
     * surface's business above. */
    if (c->overlay == VELUM_OVERLAY_NONE && (c->row_ticker_pending || c->row_ticker_active))
        return 1;
    /* An active touch drag, or a wheel band waiting out its idle delay, keeps producing frames. */
    if (c->press.scroll_drag) return 1;
    if (c->wheel_mode && c->scroll_band != 0.0f) return 1;
    if (c->next_repeat_ns > now_ns && c->prev_btn) return 1;
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Time step
 * ------------------------------------------------------------------------------------------- */

/* The left stick's two thresholds. A direction is entered past `enter` and only left below
 * `leave`, so a stick resting near the edge does not chatter between "moved" and "released". Both
 * sit well outside a worn stick's centre drift and inside a deliberate push. */
#define VELUM_STICK_ENTER 0.55f
#define VELUM_STICK_LEAVE 0.35f

/* Folds the left stick into one nav bit, with hysteresis and a dominant axis. `prev` is what the
 * stick was already standing in, so the raw axis is read against two different thresholds
 * depending on whether a direction is currently held. The dominant axis wins outright, which is
 * what makes a diagonally pushed stick feel like the direction the player meant rather than
 * whichever axis happened to cross first. y is down positive, matching velum_gamepad_t. */
static uint32_t velum_stick_to_nav(uint32_t prev, float lx, float ly) {
    float ax = lx < 0.0f ? -lx : lx;
    float ay = ly < 0.0f ? -ly : ly;

    if (ax >= ay) {
        if (ax >= VELUM_STICK_ENTER) return lx < 0.0f ? VELUM_BTN_LEFT : VELUM_BTN_RIGHT;
    } else if (ay >= VELUM_STICK_ENTER) {
        return ly < 0.0f ? VELUM_BTN_UP : VELUM_BTN_DOWN;
    }

    /* Below the enter threshold the held direction survives on its own axis, until it falls past
     * the release threshold. This is what stops a stick that is still being pushed from releasing
     * on every small wobble. */
    switch (prev) {
    case VELUM_BTN_LEFT:  if (lx <= -VELUM_STICK_LEAVE) return prev; break;
    case VELUM_BTN_RIGHT: if (lx >=  VELUM_STICK_LEAVE) return prev; break;
    case VELUM_BTN_UP:    if (ly <= -VELUM_STICK_LEAVE) return prev; break;
    case VELUM_BTN_DOWN:  if (ly >=  VELUM_STICK_LEAVE) return prev; break;
    default: break;
    }
    return 0;
}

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

    /* Drain the input queue: a full pad state snapshot plus any pointer events. Zero the snapshot
     * up front so a compiler that cannot see the have_pad guard does not read it as live. */
    velum_gamepad_t pad;
    memset(&pad, 0, sizeof pad);
    int32_t have_pad = 0;
    velum_pointer_t ptrs[VELUM_MAX_PTR_EVENTS];
    int32_t ptr_n = 0;

    velum_mutex_lock(&c->inq.mu);
    if (c->inq.pad_valid) { pad = c->inq.pad; have_pad = 1; c->inq.pad_valid = 0; }
    while (c->inq.ptr_tail != c->inq.ptr_head && ptr_n < VELUM_MAX_PTR_EVENTS) {
        ptrs[ptr_n++] = c->inq.ptr[c->inq.ptr_tail];
        c->inq.ptr_tail = (c->inq.ptr_tail + 1) % VELUM_MAX_PTR_EVENTS;
    }
    velum_mutex_unlock(&c->inq.mu);

    int32_t pad_changed = 0;
    if (have_pad) {
        /* The left stick becomes direction bits before anything reads them, so navigation,
         * repeat and the truth table are all one path: a stick held right repeats exactly like a
         * held D-pad, and a host that also sets DIR_RIGHT gains nothing and loses nothing. The
         * stick is deliberately inert on the controller test (that surface displays it raw) and
         * on a closed or closing menu, where there is nothing to navigate. */
        if ((c->state == VELUM_STATE_OPEN || c->state == VELUM_STATE_OPENING) &&
            c->overlay != VELUM_OVERLAY_PADTEST && !c->cfg.disable_stick_nav)
            c->stick_dir = velum_stick_to_nav(c->stick_dir, pad.lx, pad.ly);
        else
            c->stick_dir = 0;

        uint32_t btn = pad.buttons | c->stick_dir;
        uint32_t pressed = btn & ~c->prev_btn;
        uint32_t released = c->prev_btn & ~btn;
        if (pressed) {
            /* A gamepad press takes the cursor back from the pointer: the pill is drawn again,
             * and even an inert key owes one repaint for it. */
            if (c->pointer_input) { c->pointer_input = 0; c->chrome_dirty = 1; }
            velum_input_handle_gamepad(c, btn, pressed, now_ns);
            c->repeat_count = 0;
            c->next_repeat_ns = now_ns + 320000000ll;
        }
        if (released) {
            /* A direction only disarms the repeat clock once no direction is held at all: a
             * stick swept from Down to Up releases Down and presses Up in the same frame, and
             * that new direction must keep the timer it was just given. */
            uint32_t nav = VELUM_BTN_UP | VELUM_BTN_DOWN | VELUM_BTN_LEFT | VELUM_BTN_RIGHT;
            if ((released & nav) && !(btn & nav)) { c->repeat_count = 0; c->next_repeat_ns = 0; }
        }
        c->prev_btn = btn;

        /* Held-direction repeat, with acceleration after eight steps. */
        if (c->state == VELUM_STATE_OPEN &&
            (c->overlay == VELUM_OVERLAY_NONE || c->overlay == VELUM_OVERLAY_INFO)) {
            uint32_t nav = btn & (VELUM_BTN_UP | VELUM_BTN_DOWN);
            if (nav && c->next_repeat_ns && now_ns >= c->next_repeat_ns) {
                uint32_t one = nav;
                velum_input_handle_gamepad(c, btn, one, now_ns);
                c->repeat_count++;
                int64_t step = c->repeat_count <= 8 ? 65000000ll : 40000000ll;
                c->next_repeat_ns = now_ns + step;
            }
        }

        /* The controller test reads the pad as a value, not as actions: a trigger pull or a
         * stick nudge produces no semantic action yet must repaint, so compare the whole state. */
        if (c->padtest.live.buttons != pad.buttons ||
            c->padtest.live.lx != pad.lx || c->padtest.live.ly != pad.ly ||
            c->padtest.live.rx != pad.rx || c->padtest.live.ry != pad.ry ||
            c->padtest.live.lt != pad.lt || c->padtest.live.rt != pad.rt) {
            c->padtest.live = pad;
            c->padtest.live.struct_size = (uint32_t)sizeof c->padtest.live;
            pad_changed = 1;
        }
    }

    /* A surface may run on the clock rather than on a press (the test's hold-to-exit). It is
     * asked every advance, pad or no pad, so its timer never stalls. */
    if (c->state != VELUM_STATE_CLOSED && c->state != VELUM_STATE_CLOSING_WAIT_RELEASE) {
        const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
        if (ops && ops->on_pad_state) ops->on_pad_state(c, pad_changed, now_ns);
    }

    for (int32_t i = 0; i < ptr_n; ++i) velum_input_handle_pointer(c, &ptrs[i], now_ns);

    /* Springs. */
    velum_spring_step(&c->panel, dt);
    velum_spring_step(&c->focus_y, dt);
    velum_spring_step(&c->focus_h, dt);
    velum_spring_step(&c->tab_anim, dt);
    velum_spring_step(&c->rail_anim, dt);
    velum_spring_step(&c->page_anim, dt);
    velum_spring_step(&c->overlay_anim, dt);
    velum_spring_step(&c->overlay_sel_anim, dt);
    velum_spring_step(&c->overlay_page_anim, dt);
    velum_spring_step(&c->info.scroll, dt);
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        velum_spring_step(&c->item_springs[i], dt);
    /* A surface that has finished fading out stops being drawn. */
    if (c->overlay == VELUM_OVERLAY_NONE && c->overlay_closing != VELUM_OVERLAY_NONE &&
        velum_spring_rest(&c->overlay_anim)) {
        velum_spring_snap(&c->overlay_anim, 0.0f);
        /* The info modal keeps its strings alive for the whole fade, so they are released
         * only here, once nothing can still be drawing them. */
        if (c->overlay_closing == VELUM_OVERLAY_INFO) velum_info_free(c);
        if (c->overlay_closing == VELUM_OVERLAY_CONFIRM && !c->host_confirm)
            velum_host_confirm_free(c);
        c->overlay_closing = VELUM_OVERLAY_NONE;
        c->overlay_closing_item = -1;
        c->overlay_closing_action_idx = -1;
        c->overlay_closing_rail = 0;
        c->overlay_closing_host_confirm = 0;
    }

    /* Toast: it enters on its spring, lives for the caller's duration, then leaves on the same
     * spring. The string is only cleared once the exit has settled, so no glyph vanishes
     * mid-fade. The channel owns its own queue and is deliberately independent of the menu's
     * lifecycle. */
    velum_toast_step(c, dt);

    /* Scroll follows the focus, clamped in layout; the step itself lives with the input code,
     * because the wheel band and the touch drag share the same two springs. */
    velum_input_step_scroll(c, dt, now_ns);

    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) {
        int32_t held = (c->prev_btn & ~VELUM_BTN_MENU) != 0;
        if (velum_spring_rest(&c->panel) && !held) {
            c->state = VELUM_STATE_CLOSED;
            if (c->cfg.on_closed) c->cfg.on_closed(c->cfg.user);
        } else if (!c->close_wait_ns) {
            c->close_wait_ns = now_ns;
        } else if (now_ns - c->close_wait_ns > 500000000ll && velum_spring_rest(&c->panel)) {
            c->state = VELUM_STATE_CLOSED;
            if (c->cfg.on_closed) c->cfg.on_closed(c->cfg.user);
        }
    }
}

/* ---------------------------------------------------------------------------------------------
 * Schema mutation from the host
 * ------------------------------------------------------------------------------------------- */

void velum_set_value(velum_context_t *c, const char *item_id, const velum_value_t *value) {
    if (!c || !value) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) {
        velum_log(c, VELUM_LOG_WARN, "set_value: unknown item id '%s'", item_id ? item_id : "");
        return;
    }
    velum_value_set(c, (velum_item_t *)found, *value);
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

/* ---------------------------------------------------------------------------------------------
 * Render
 * ------------------------------------------------------------------------------------------- */

void velum_render(velum_context_t *c, int64_t now_ns, const velum_frame_t *f) {
    if (!c || !f) return;
    velum_advance(c, now_ns);
    if (c->state == VELUM_STATE_CLOSED && !velum_toast_has_visible(c)) return;

    /* A host built against an older header declares a shorter frame: read what it has and let
     * the appended fields read as "not provided" instead of as garbage past its end. */
    velum_frame_t frame;
    velum_copy_struct(&frame, sizeof frame, f, f->struct_size);
    frame.struct_size = (uint32_t)sizeof frame;

    c->last_w = frame.width;
    c->last_h = frame.height;
    c->last_dpi = frame.dpi;
    c->ins_l = frame.safe_insets[0];
    c->ins_t = frame.safe_insets[1];
    c->ins_r = frame.safe_insets[2];
    c->ins_b = frame.safe_insets[3];

    velum_layout_frame(c, frame.width, frame.height, frame.dpi);

    if (c->be.render) c->be.render(c->be.impl, c, &frame);
}

/* ---------------------------------------------------------------------------------------------
 * Create / destroy
 * ------------------------------------------------------------------------------------------- */

/* Out-of-range is a host mistake, not a feature: fall back to the historical rule rather than
 * guessing at a class the library does not have. */
static velum_display_class_t clamp_display_class(velum_display_class_t cls) {
    if ((int)cls < (int)VELUM_DISPLAY_AUTO || (int)cls > (int)VELUM_DISPLAY_TV)
        return VELUM_DISPLAY_AUTO;
    return cls;
}

static velum_context_t *ctx_create(const velum_config_t *cfg) {
    if (!cfg) return NULL;

    velum_context_t *c = (velum_context_t *)calloc(1, sizeof *c);
    if (!c) return NULL;

    /* Copy only what the host declared, then normalise the nested descriptors too: a host that
     * predates a field must not have it read out of its memory. */
    size_t cfg_n = cfg->struct_size ? (size_t)cfg->struct_size : sizeof *cfg;
    if (cfg_n > sizeof *cfg) cfg_n = sizeof *cfg;
    velum_copy_struct(&c->cfg, sizeof c->cfg, cfg, (uint32_t)cfg_n);
    c->cfg.display_class = clamp_display_class(c->cfg.display_class);

    /* The chrome descriptor is a pointer now, so there are two questions: was the pointer field
     * itself declared, and does the struct it points at declare each string? The host's copy is
     * deep-copied and the pointer cleared, so nothing outlives the call. */
    const velum_strings_t *declared_strings = NULL;
    size_t strings_off = offsetof(velum_config_t, strings);
    if (cfg_n >= strings_off + sizeof(declared_strings)) declared_strings = c->cfg.strings;
    c->cfg.strings = NULL;
    velum_strings_dup(&c->owned_strings, declared_strings);

    /* The locale is a glyph-cascade hint and a chrome hint: copied for the same reason. */
    if (c->cfg.locale && *c->cfg.locale) {
        c->locale = velum_dup_str(c->cfg.locale);
        c->cfg.locale = c->locale;
    } else {
        c->cfg.locale = NULL;
    }
    /* One decision from one string: the built-in chrome preset used under the host's own strings. */
    c->lang = velum_parse_lang(c->locale);

    /* The callbacks then live on the context, so set_on_change can replace one at runtime. */
    c->on_change = c->cfg.on_change;

    /* A custom theme is copied into the context so the host may release or reuse its own copy;
     * a short descriptor is completed from the preset it names. */
    int32_t have_custom = 0;
    if (c->cfg.theme_preset == VELUM_THEME_CUSTOM && c->cfg.custom_theme) {
        velum_copy_struct(&c->custom_theme, sizeof c->custom_theme, c->cfg.custom_theme,
                          c->cfg.custom_theme->struct_size);
        /* The stored copy is complete from here on: the tokens the host did not declare were
         * zeroed by the copy and are now filled from the built-in tables. */
        c->custom_theme.struct_size = (uint32_t)sizeof c->custom_theme;
        velum_theme_complete(&c->custom_theme);
        have_custom = 1;
    }
    c->has_custom_theme = have_custom;
    c->cfg.custom_theme = have_custom ? &c->custom_theme : NULL;

    /* The optional primary face is copied for the same reason: the backend may open it long
     * after the host's config went out of scope. A path that cannot be opened is a host mistake
     * that would otherwise surface as "my font is ignored", so it is reported. */
    if (c->cfg.font_path && *c->cfg.font_path) {
        c->font_path = velum_dup_str(c->cfg.font_path);
        c->cfg.font_path = c->font_path;
        FILE *probe = fopen(c->font_path, "rb");
        if (probe) {
            fclose(probe);
        } else {
            velum_log(c, VELUM_LOG_WARN, "font_path is not readable: %s", c->font_path);
        }
    }

    c->layout = c->cfg.layout_preset;
    c->panel.x = 0.0f; c->panel.target = 0.0f; c->panel.v = 0.0f;
    c->item = 0; c->page = 0; c->overlay = VELUM_OVERLAY_NONE;
    c->active_lang = -1;
    c->state = VELUM_STATE_CLOSED;
    velum_mutex_init(&c->inq.mu);

    if (have_custom) c->theme = c->custom_theme;
    else velum_theme_builtin(&c->theme, c->cfg.theme_preset);
    velum_theme_complete(&c->theme);

    /* The theme stays in dp. viewport scale and user_scale are both applied once, in the
     * layout, so a custom theme's numbers mean the same thing as the spec's tables. */
    velum_spring_init_unit(&c->panel, c->theme.omega_panel, c->theme.zeta_panel, 0.0f);
    velum_spring_init(&c->focus_y, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init(&c->focus_h, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init(&c->scroll, c->theme.omega_scroll, c->theme.zeta_scroll, 0.0f);
    velum_spring_init(&c->scroll_band_s, c->theme.omega_scroll_band,
                      c->theme.zeta_scroll_band, 0.0f);
    velum_spring_init(&c->info.scroll, c->theme.omega_scroll, c->theme.zeta_scroll, 0.0f);
    velum_toast_init(c);
    velum_spring_init_unit(&c->tab_anim, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init_unit(&c->rail_anim, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init_unit(&c->page_anim, c->theme.omega_focus, c->theme.zeta_focus, 1.0f);
    velum_spring_init_unit(&c->overlay_anim, c->theme.omega_modal, c->theme.zeta_modal, 0.0f);
    velum_spring_init_unit(&c->overlay_sel_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           0.0f);
    velum_spring_init_unit(&c->overlay_page_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           1.0f);
    c->page_dir = 1;
    c->overlay_page_dir = 1;
    c->overlay_closing_item = -1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    c->padtest.live.struct_size = (uint32_t)sizeof c->padtest.live;
    c->cmd_n = 0;
    c->row_n = 0;
    c->tab_n = 0;

    if (c->cfg.backend == VELUM_BACKEND_METAL) {
#if defined(__APPLE__)
        extern int velum_metal_attach(velum_context_t *c);
        int attached = velum_metal_attach(c) == 0;
#else
        /* Metal exists only on Apple platforms. Referencing its attach point on Android or
         * Windows would make every non-Apple link fail on an undefined symbol. */
        int attached = 0;
#endif
        if (!attached) {
            velum_log(c, VELUM_LOG_ERROR, "the Metal backend could not attach to the host's device");
            free(c->locale);
            free(c->font_path);
            velum_strings_free(&c->owned_strings);
            velum_mutex_destroy(&c->inq.mu);
            free(c);
            return NULL;
        }
    } else if (c->cfg.backend == VELUM_BACKEND_VULKAN) {
        if (velum_vk_attach(c) != 0) {
            free(c->locale);
            free(c->font_path);
            velum_strings_free(&c->owned_strings);
            velum_mutex_destroy(&c->inq.mu);
            free(c);
            return NULL;
        }
    }
    return c;
}

static void ctx_destroy(velum_context_t *c) {
    if (!c) return;
    if (c->be.destroy) c->be.destroy(c->be.impl);
    /* Releases every owned string: item fields, options, actions and page headers. */
    velum_schema_free(c);
    free(c->title);
    free(c->subtitle);
    free(c->rail_id); free(c->rail_label); free(c->rail_confirm_title); free(c->rail_confirm_body);
    free(c->rail_src_label); free(c->rail_src_confirm_title); free(c->rail_src_confirm_body);
    velum_host_confirm_free(c);
    velum_languages_free(c);
    free(c->font_path);
    free(c->locale);
    velum_strings_free(&c->owned_strings);
    free(c->plan_buf);
    velum_info_free(c);
    velum_mutex_destroy(&c->inq.mu);
    free(c);
}

/* ---------------------------------------------------------------------------------------------
 * Incremental host updates
 *
 * A cheat file can be re-imported while the menu is open, which would otherwise mean a whole
 * set_schema: every other page's items would be re-cloned, focus would jump to row 0, and any
 * overlay would be torn down. These three calls edit the live schema in place instead.
 * ------------------------------------------------------------------------------------------- */

void velum_set_on_change(velum_context_t *c, velum_change_fn fn) {
    if (!c) return;
    c->on_change = fn;
}

/* ---------------------------------------------------------------------------------------------
 * Runtime symmetry: the config fields, settable on a live context
 *
 * Each one changes only what the field controls and leaves the page, focus, values and restart
 * baseline alone, so a host can offer "layout: drawer / card" or a language picker without
 * rebuilding the schema or losing where the player was.
 * ------------------------------------------------------------------------------------------- */

void velum_set_layout_preset(velum_context_t *c, velum_layout_preset_t preset) {
    if (!c) return;
    if (preset != VELUM_LAYOUT_DRAWER_LEFT && preset != VELUM_LAYOUT_CARD_CENTER)
        preset = VELUM_LAYOUT_DRAWER_LEFT;
    if (preset == c->layout) return;
    c->layout = preset;
    c->cfg.layout_preset = preset;
    /* The panel rect moves, so the focus pill has no meaningful previous position to glide from. */
    c->focus_valid = 0;
    c->chrome_dirty = 1;
}

void velum_set_user_scale(velum_context_t *c, float user_scale) {
    if (!c) return;
    float s = (isfinite(user_scale) && user_scale > 0.0f) ? user_scale : 0.0f;
    if (fabsf(s - c->cfg.user_scale) < 1e-6f) return;
    c->cfg.user_scale = s;
    /* Every row's geometry changed scale: the pill is recomputed on the next layout. */
    c->focus_valid = 0;
    c->chrome_dirty = 1;
}

/* Out-of-range is a host mistake, not a feature: fall back to the historical rule rather than
 * guessing at a class the library does not have. */
void velum_set_display_class(velum_context_t *c, velum_display_class_t display_class) {
    if (!c) return;
    velum_display_class_t next = clamp_display_class(display_class);
    if (next == clamp_display_class(c->cfg.display_class)) return;
    c->cfg.display_class = next;
    /* Same contract as set_user_scale: the geometry changed, nothing else did. The scroll
     * offsets are in pixels, so velum_layout_frame rescales them when it sees the new scale. */
    c->focus_valid = 0;
    c->chrome_dirty = 1;
}

void velum_set_locale(velum_context_t *c, const char *locale) {
    if (!c) return;
    const char *next = (locale && *locale) ? locale : NULL;
    if (!next && !c->locale) return;
    if (next && c->locale && strcmp(next, c->locale) == 0) return;

    /* Copied first: the backend reload happens below and must not leave the context pointing at
     * a string the host frees on return. */
    char *copy = next ? velum_dup_str(next) : NULL;
    if (next && !copy) return;
    free(c->locale);
    c->locale = copy;
    c->cfg.locale = c->locale;
    /* One string, two consumers: the chrome words and the glyph cascade. */
    c->lang = velum_parse_lang(c->locale);
    if (c->be.set_locale) c->be.set_locale(c->be.impl, c->locale, c->font_path);
    /* And the content: the pack that matches the new tag is applied in place. */
    velum_language_select(c);
    /* Every advance changed with the face, and the pill moved with the words. */
    c->focus_valid = 0;
    c->chrome_dirty = 1;
}

/* ---------------------------------------------------------------------------------------------
 * Values as a set
 * ------------------------------------------------------------------------------------------- */

uint32_t velum_reset_all_defaults(velum_context_t *c) {
    if (!c) return 0;
    uint32_t changed = 0;
    for (uint32_t i = 0; i < c->item_total; ++i) {
        velum_item_t *it = &c->items[i];
        if (it->is_static || !it->has_default) continue;
        if (memcmp(&it->value, &it->default_value, sizeof(velum_value_t)) == 0) continue;
        it->value = it->default_value;
        velum_sync_item_spring(c, it, 0);
        ++changed;
    }
    if (changed) {
        velum_clamp_focus(c);
        velum_row_ticker_reset(c);
        c->chrome_dirty = 1;
    }
    /* Deliberately silent: this is the host's call, not a user edit, so on_change stays quiet and
     * the restart baseline is untouched -- needs_restart still answers honestly afterwards. */
    return changed;
}

void velum_for_each_value(velum_context_t *c, velum_visit_value_fn visit, void *user) {
    if (!c || !visit) return;
    for (uint32_t i = 0; i < c->item_total; ++i) {
        const velum_item_t *it = &c->items[i];
        /* Only what a value round-trip can restore: a ROW carries a value it never uses, an
         * ACTION_BAR's value is the cursor inside the strip, a PICKER holds no value at all, and
         * a static item has none. */
        if (it->is_static || !it->id || !*it->id) continue;
        if (it->kind == VELUM_ITEM_ROW || it->kind == VELUM_ITEM_ACTION_BAR ||
            it->kind == VELUM_ITEM_PICKER)
            continue;
        visit(user, it->id, it->kind, &it->value);
    }
}

/* ---------------------------------------------------------------------------------------------
 * The exported table
 * ------------------------------------------------------------------------------------------- */

void velum_set_theme(velum_context_t *c, const velum_theme_t *theme) {
    if (!c) return;
    if (theme) {
        velum_copy_struct(&c->theme, sizeof c->theme, theme, theme->struct_size);
    } else if (c->has_custom_theme) {
        c->theme = c->custom_theme;
    } else {
        velum_theme_builtin(&c->theme, c->cfg.theme_preset);
    }
    velum_theme_complete(&c->theme);

    /* A palette swap can change the type family, which changes every advance in the frame. */
    c->chrome_dirty = 1;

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
    c->info.scroll.omega = c->theme.omega_scroll;
    c->info.scroll.zeta = c->theme.zeta_scroll;
    c->scroll.omega = c->theme.omega_scroll; c->scroll.zeta = c->theme.zeta_scroll;
    c->scroll_band_s.omega = c->theme.omega_scroll_band;
    c->scroll_band_s.zeta = c->theme.zeta_scroll_band;
    c->overlay_anim.omega = c->theme.omega_modal;
    c->overlay_anim.zeta = c->theme.zeta_modal;
    velum_toast_apply_theme(c);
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
    if (strcmp(buf, c->padtest.name) == 0) return;
    memcpy(c->padtest.name, buf, sizeof buf);
    /* One repaint, the same as a family change: chrome_dirty already covers the open test. */
    c->chrome_dirty = 1;
}

/* Per-field: an old host keeps every string it did provide and falls back per field for the
 * rest, instead of losing its whole chrome. */
void velum_set_rail_action(velum_context_t *c, const velum_rail_action_t *a) {
    if (!c) return;
    free(c->rail_id); free(c->rail_label); free(c->rail_confirm_title); free(c->rail_confirm_body);
    free(c->rail_src_label); free(c->rail_src_confirm_title); free(c->rail_src_confirm_body);
    c->rail_id = c->rail_label = c->rail_confirm_title = c->rail_confirm_body = NULL;
    c->rail_src_label = c->rail_src_confirm_title = c->rail_src_confirm_body = NULL;
    c->rail_set = c->rail_destructive = c->rail_icon = 0;
    if (a && a->id && *a->id) {
        velum_rail_action_t d;
        velum_copy_struct(&d, sizeof d, a, a->struct_size);
        c->rail_id = velum_dup_str(d.id);
        c->rail_src_label = velum_dup_str(d.label);
        c->rail_src_confirm_title = velum_dup_str(d.confirm_title);
        c->rail_src_confirm_body = velum_dup_str(d.confirm_body);
        c->rail_label = velum_tr_dup(c, c->rail_src_label);
        c->rail_confirm_title = velum_tr_dup(c, c->rail_src_confirm_title);
        c->rail_confirm_body = velum_tr_dup(c, c->rail_src_confirm_body);
        c->rail_destructive = d.destructive != 0;
        c->rail_icon = (int32_t)d.icon;
        c->rail_set = c->rail_id != NULL;
    }
    if (!c->rail_set && c->rail_focus) {
        c->rail_focus = 0;
        velum_spring_set(&c->rail_anim, 0.0f);
    }
    c->chrome_dirty = 1;
}

void velum_set_strings(velum_context_t *c, const velum_strings_t *strings) {
    if (!c) return;
    velum_strings_dup(&c->owned_strings, strings);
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
    velum_set_gamepad_name,
    velum_set_on_change,
    velum_set_page,
    velum_set_item_state,
    velum_open_info_modal,
    velum_post_toast_ex,
    velum_set_toast_anchor,
    velum_set_rail_action,
    velum_set_layout_preset,
    velum_set_user_scale,
    velum_set_locale,
    velum_open_page,
    velum_open_host_confirm,
    velum_set_item_hidden,
    velum_reset_all_defaults,
    velum_for_each_value,
    velum_set_display_class,
    velum_languages_set
};

VELUM_EXPORT const velum_api_t *velum_get_api(uint32_t version) {
    return version == VELUM_API_VERSION ? &g_api : NULL;
}