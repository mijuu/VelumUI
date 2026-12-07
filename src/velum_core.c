/* Lifecycle, schema, focus/value motion, the frame entry point and the exported table.
 *
 * Threading model: any thread may submit input (see velum_input.c); only the render thread
 * calls advance/render. Everything else is single-threaded by contract.
 *
 * This file owns state. It never emits a draw command and never measures text: layout does
 * that, and input reads the zones layout published. */
#define _DARWIN_C_SOURCE 1

#include "velum_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* ---------------------------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------------------------- */

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

void velum_sfx(velum_context_t *c, velum_sfx_t id) {
    if (c->cfg.on_sfx) c->cfg.on_sfx(c->cfg.user, id);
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
        if (!it->focusable) {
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
            if (!it->focusable) {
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
        if (!it->focusable || !velum_item_visible(c, it)) continue;
        if (k == c->item) return it;
        ++k;
    }
    return NULL;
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
        if (it->focusable || !velum_item_visible(c, it)) continue;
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
        case VELUM_ITEM_ACTION_BAR: return (float)it->value.i;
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
    /* An action strip is a set of verbs, not a value the game reads back. */
    if (it->kind == VELUM_ITEM_ACTION_BAR) return 0;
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
    sync_item_spring(c, it, 0);
    velum_sync_focus_spring(c, 0);
    row_ticker_reset(c);
    if (!notify || !changed || !c->on_change) return;
    if (!it->id || !*it->id) return;
    /* Copied, not borrowed: the callback may call set_page, which frees the item's own strings
     * before it returns. One allocation per user-initiated change is nothing next to a frame. */
    char *id = dup_str(it->id);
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

static int32_t action_bar_next(const velum_item_t *it, int32_t from, int32_t dir, uint32_t n) {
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
    int32_t k = action_bar_next(it, cur, dir > 0 ? 1 : -1, n);
    /* Every button may be disabled: then the strip keeps its selection and says nothing. */
    if (k < 0 || k == cur) return;
    it->value.i = k;
    sync_item_spring(c, it, 0);
    velum_sfx(c, VELUM_SFX_MOVE);
    c->chrome_dirty = 1;
}

void velum_action_bar_select(velum_context_t *c, velum_item_t *it, int32_t idx) {
    uint32_t n = 0;
    if (!action_bar_ready(it, &n) || it->disabled) return;
    if (idx < 0 || idx >= (int32_t)n) return;
    if (it->actions[idx].disabled || it->value.i == idx) return;
    it->value.i = idx;
    sync_item_spring(c, it, 0);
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
        sync_item_spring(c, it, 0);
        c->chrome_dirty = 1;
    }
    if (btn->confirm_title) {
        velum_open_action_confirm(c, it, idx);
        return;
    }
    if (!c->cfg.on_action || !btn->id || !*btn->id) return;
    /* Copied first: the host may replace the page from inside on_action, which frees the
     * button id this call is holding. */
    char *id = dup_str(btn->id);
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

void velum_open(velum_context_t *c, int64_t now_ns) {
    if (!c) return;
    if (c->state == VELUM_STATE_OPEN || c->state == VELUM_STATE_OPENING) return;
    c->state = VELUM_STATE_OPENING;
    c->page = 0;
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
    c->info_from_row = 0;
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
    velum_padtest_reset(c);
    /* No held state survives a session: the next open starts from a neutral pad. */
    memset(&c->pad_live, 0, sizeof c->pad_live);
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    velum_press_clear(c);
}

void velum_request_close(velum_context_t *c, int64_t now_ns) {
    if (!c || c->state == VELUM_STATE_CLOSED) return;
    c->state = VELUM_STATE_CLOSING_WAIT_RELEASE;
    c->overlay = VELUM_OVERLAY_NONE;
    c->overlay_closing = VELUM_OVERLAY_NONE;
    c->overlay_closing_item = -1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    c->info_from_row = 0;
    velum_scroll_gesture_end(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_row_ticker_clear(c);
    velum_padtest_reset(c);
    /* The modal cannot finish its fade once the menu is leaving, so its strings go now. */
    velum_info_free(c);
    velum_info_reset(c);
    /* A pad held during the close must not look held on the next open. */
    memset(&c->pad_live, 0, sizeof c->pad_live);
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    velum_press_clear(c);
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
    if (!velum_spring_rest(&c->overlay_anim) || !velum_spring_rest(&c->overlay_sel_anim) ||
        !velum_spring_rest(&c->overlay_page_anim)) return 1;
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        if (!velum_spring_rest(&c->item_springs[i])) return 1;
    if (!velum_spring_rest(&c->scroll)) return 1;
    if (!velum_spring_rest(&c->scroll_band_s)) return 1;
    if (c->toast[0] && (c->toast_until_ns > now_ns || !velum_spring_rest(&c->toast_y))) return 1;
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

    int32_t pad_changed = 0;
    if (have_pad) {
        uint32_t btn = pad.buttons;
        uint32_t pressed = btn & ~c->prev_btn;
        uint32_t released = c->prev_btn & ~btn;
        if (pressed) { velum_input_handle_gamepad(c, btn, pressed, now_ns); c->repeat_count = 0; c->next_repeat_ns = now_ns + 320000000ll; }
        if (released) {
            uint32_t nav = VELUM_BTN_UP | VELUM_BTN_DOWN | VELUM_BTN_LEFT | VELUM_BTN_RIGHT;
            if (released & nav) { c->repeat_count = 0; c->next_repeat_ns = 0; }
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
        if (c->pad_live.buttons != pad.buttons ||
            c->pad_live.lx != pad.lx || c->pad_live.ly != pad.ly ||
            c->pad_live.rx != pad.rx || c->pad_live.ry != pad.ry ||
            c->pad_live.lt != pad.lt || c->pad_live.rt != pad.rt) {
            c->pad_live = pad;
            c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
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
    velum_spring_step(&c->page_anim, dt);
    velum_spring_step(&c->overlay_anim, dt);
    velum_spring_step(&c->overlay_sel_anim, dt);
    velum_spring_step(&c->overlay_page_anim, dt);
    velum_spring_step(&c->info_scroll, dt);
    for (uint32_t i = 0; c->item_springs && i < c->item_total; ++i)
        velum_spring_step(&c->item_springs[i], dt);
    /* A surface that has finished fading out stops being drawn. */
    if (c->overlay == VELUM_OVERLAY_NONE && c->overlay_closing != VELUM_OVERLAY_NONE &&
        velum_spring_rest(&c->overlay_anim)) {
        velum_spring_snap(&c->overlay_anim, 0.0f);
        /* The info modal keeps its strings alive for the whole fade, so they are released
         * only here, once nothing can still be drawing them. */
        if (c->overlay_closing == VELUM_OVERLAY_INFO) velum_info_free(c);
        c->overlay_closing = VELUM_OVERLAY_NONE;
        c->overlay_closing_item = -1;
        c->overlay_closing_action_idx = -1;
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

    /* Scroll follows the focus, clamped in layout; the step itself lives with the input code,
     * because the wheel band and the touch drag share the same two springs. */
    velum_input_step_scroll(c, dt, now_ns);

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
 * Schema mutation from the host
 * ------------------------------------------------------------------------------------------- */

void velum_set_value(velum_context_t *c, const char *item_id, const velum_value_t *value) {
    if (!c || !value) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) return;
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

    if (!c->be.frame_begin || c->be.frame_begin(c->be.impl, c, &frame) != 0) return;
    if (c->be.draw) c->be.draw(c->be.impl, c->cmds, c->cmd_n);
    if (c->be.frame_end) c->be.frame_end(c->be.impl);
}

/* ---------------------------------------------------------------------------------------------
 * Create / destroy
 * ------------------------------------------------------------------------------------------- */

static velum_context_t *ctx_create(const velum_config_t *cfg) {
    if (!cfg) return NULL;

    velum_context_t *c = (velum_context_t *)calloc(1, sizeof *c);
    if (!c) return NULL;

    /* Copy only what the host declared, then normalise the nested descriptors too: a host that
     * predates a field must not have it read out of its memory. */
    size_t cfg_n = cfg->struct_size ? (size_t)cfg->struct_size : sizeof *cfg;
    if (cfg_n > sizeof *cfg) cfg_n = sizeof *cfg;
    velum_copy_struct(&c->cfg, sizeof c->cfg, cfg, (uint32_t)cfg_n);
    /* The nested chrome descriptor is normalised from the *copied* bytes, so a config that ends
     * before `strings` never has its memory read, and a partially copied descriptor reports
     * only the fields that actually fit. */
    size_t strings_off = offsetof(velum_config_t, strings);
    if (cfg_n >= strings_off + sizeof(uint32_t)) {
        velum_strings_t declared_strings = c->cfg.strings;
        velum_copy_strings(&c->cfg.strings, &declared_strings, cfg_n - strings_off);
    } else {
        velum_copy_strings(&c->cfg.strings, NULL, 0);
    }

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

    c->layout = c->cfg.layout_preset;
    c->panel.x = 0.0f; c->panel.target = 0.0f; c->panel.v = 0.0f;
    c->item = 0; c->page = 0; c->overlay = VELUM_OVERLAY_NONE;
    c->state = VELUM_STATE_CLOSED;
    pthread_mutex_init(&c->mu, NULL);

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
    velum_spring_init_unit(&c->toast_y, c->theme.omega_toast, c->theme.zeta_toast, 0.0f);
    velum_spring_init_unit(&c->tab_anim, c->theme.omega_focus, c->theme.zeta_focus, 0.0f);
    velum_spring_init_unit(&c->page_anim, c->theme.omega_focus, c->theme.zeta_focus, 1.0f);
    velum_spring_init_unit(&c->overlay_anim, c->theme.omega_modal, c->theme.zeta_modal, 0.0f);
    velum_spring_init_unit(&c->overlay_sel_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           0.0f);
    velum_spring_init_unit(&c->overlay_page_anim, c->theme.omega_focus, c->theme.zeta_focus,
                           1.0f);
    velum_spring_init(&c->info_scroll, c->theme.omega_scroll, c->theme.zeta_scroll, 0.0f);
    c->page_dir = 1;
    c->overlay_page_dir = 1;
    c->overlay_closing_item = -1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    c->pad_live.struct_size = (uint32_t)sizeof c->pad_live;
    c->cmd_n = 0;
    c->row_n = 0;
    c->tab_n = 0;

    if (c->cfg.backend == VELUM_BACKEND_METAL) {
        extern int velum_metal_attach(velum_context_t *c);
        if (velum_metal_attach(c) != 0) { pthread_mutex_destroy(&c->mu); free(c); return NULL; }
    } else if (c->cfg.backend == VELUM_BACKEND_VULKAN) {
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
    free(c->plan_buf);
    velum_info_free(c);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

/* Release everything one item owns. The item struct itself stays put: it may live inside the
 * context's flat array, which the caller resizes separately. */
static void item_free_fields(velum_item_t *it) {
    free((void *)it->id);
    free((void *)it->label);
    free((void *)it->subtitle);
    free((void *)it->right_badge);
    free((void *)it->visible_if_id);
    free((void *)it->confirm_title);
    free((void *)it->confirm_body);
    free((void *)it->detail_text);
    if (it->actions) {
        for (uint32_t k = 0; k < it->action_count; ++k) {
            free((void *)it->actions[k].id);
            free((void *)it->actions[k].label);
            free((void *)it->actions[k].confirm_title);
            free((void *)it->actions[k].confirm_body);
        }
        free((void *)it->actions);
    }
    if (it->options) {
        for (uint32_t k = 0; k < it->option_count; ++k) free((void *)it->options[k]);
        free((void *)it->options);
    }
    memset(it, 0, sizeof *it);
}

/* Deep copy one item from a host descriptor. `struct_size` is honoured, so a short descriptor
 * from an older header reads its appended fields as zero rather than past its own end. */
static int32_t item_clone(velum_item_t *di, const velum_item_t *si) {
    velum_copy_struct(di, sizeof *di, si, si->struct_size);
    di->struct_size = (uint32_t)sizeof *di;
    di->id = dup_str(di->id);
    di->label = dup_str(di->label);
    di->subtitle = dup_str(di->subtitle);
    di->right_badge = dup_str(di->right_badge);
    di->visible_if_id = dup_str(di->visible_if_id);
    di->confirm_title = dup_str(di->confirm_title);
    di->confirm_body = dup_str(di->confirm_body);
    di->detail_text = dup_str(di->detail_text);
    if (di->options && di->option_count) {
        uint32_t option_count = di->option_count;
        const char *const *option_src = di->options;
        const char **opts = (const char **)calloc(option_count, sizeof *opts);
        if (opts) {
            for (uint32_t o = 0; o < option_count; ++o) opts[o] = dup_str(option_src[o]);
        }
        di->options = opts;
    } else {
        di->options = NULL;
        di->option_count = 0;
    }
    if (di->actions && di->action_count) {
        uint32_t n = di->action_count;
        if (n > VELUM_ACTION_BAR_MAX) n = VELUM_ACTION_BAR_MAX;
        const velum_action_btn_t *src = di->actions;
        velum_action_btn_t *btns = (velum_action_btn_t *)calloc(n, sizeof *btns);
        if (btns) {
            for (uint32_t b = 0; b < n; ++b) {
                /* Each button carries its own struct_size, so a host may append fields to one
                 * button without upgrading the rest. */
                velum_copy_struct(&btns[b], sizeof btns[b], &src[b], src[b].struct_size);
                btns[b].struct_size = (uint32_t)sizeof btns[b];
                btns[b].id = dup_str(btns[b].id);
                btns[b].label = dup_str(btns[b].label);
                btns[b].confirm_title = dup_str(btns[b].confirm_title);
                btns[b].confirm_body = dup_str(btns[b].confirm_body);
            }
            di->actions = btns;
            di->action_count = n;
        } else {
            di->actions = NULL;
            di->action_count = 0;
        }
        /* The selection must start on a button that can actually fire. */
        if (di->actions && di->action_count) {
            int32_t sel = di->value.i;
            if (sel < 0) sel = 0;
            if (sel >= (int32_t)di->action_count) sel = (int32_t)di->action_count - 1;
            if (di->actions[sel].disabled) {
                for (uint32_t b = 0; b < di->action_count; ++b) {
                    if (!di->actions[b].disabled) { sel = (int32_t)b; break; }
                }
            }
            di->value.i = sel;
        }
    } else {
        di->actions = NULL;
        di->action_count = 0;
    }
    return 1;
}

static void schema_free(velum_context_t *c) {
    free(c->item_springs);
    c->item_springs = NULL;
    if (c->items) {
        for (uint32_t i = 0; i < c->item_total; ++i) item_free_fields(&c->items[i]);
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
            /* An item from an older header may end before the appended fields. Everything is
             * read back from the sanitised copy, so a short descriptor is never read past its
             * declared end. */
            item_clone(&c->items[k], &src->items[i]);
        }
    }
    velum_clamp_focus(c);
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
    velum_sync_focus_spring(c, 1);
    velum_spring_snap(&c->tab_anim, (float)c->page);
    velum_spring_snap(&c->page_anim, 1.0f);
    velum_spring_snap(&c->overlay_anim, 0.0f);
    velum_spring_snap(&c->overlay_sel_anim, 0.0f);
    velum_spring_snap(&c->overlay_page_anim, 1.0f);
    c->overlay_closing = VELUM_OVERLAY_NONE;
    c->overlay_closing_item = -1;
    /* A new schema starts a fresh dwell; a stale overlay ticker cannot survive it. */
    row_ticker_reset(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_padtest_reset(c);
    velum_info_free(c);
    velum_info_reset(c);
    velum_scroll_gesture_end(c);
    c->scroll_max = 0.0f;
    velum_press_clear(c);
}

void velum_set_schema(velum_context_t *c, const velum_schema_t *schema) {
    if (!c) return;
    schema_replace(c, schema);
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

/* The focus index of `id` among the page's visible focusable items, or -1. */
static int32_t page_focus_index_of(const velum_context_t *c, uint32_t page, const char *id) {
    if (!id) return -1;
    uint32_t first, count;
    velum_page_span(c, page, &first, &count);
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!velum_item_visible(c, it)) continue;
        if (!it->focusable) continue;
        if (it->id && strcmp(it->id, id) == 0) return k;
        ++k;
    }
    return -1;
}

/* Replaces one page's items in place, keeping every other page, the focus row (matched by id,
 * so a re-import does not throw the user back to the top) and the scroll position. */
void velum_set_page(velum_context_t *c, const char *page_id, const velum_page_t *page) {
    if (!c || !page_id || !page || c->page_count == 0) return;
    int32_t target_p = -1;
    for (uint32_t p = 0; p < c->page_count; ++p) {
        if (c->pages[p].id && strcmp(c->pages[p].id, page_id) == 0) { target_p = (int32_t)p; break; }
    }
    if (target_p < 0) return;

    uint32_t old_first = 0, old_count = 0;
    velum_page_span(c, (uint32_t)target_p, &old_first, &old_count);
    uint32_t new_count = page->items ? page->item_count : 0;
    int32_t delta = (int32_t)new_count - (int32_t)old_count;
    uint32_t new_total = c->item_total - old_count + new_count;
    int32_t on_this_page = (c->page == target_p);

    /* Captured before the old slice is released: the strings it points at die with it. */
    char *keep_id = NULL;
    if (on_this_page) {
        const velum_item_t *f = velum_focused_item(c);
        if (f && f->id) keep_id = dup_str(f->id);
    }

    velum_item_t *items = (velum_item_t *)calloc(new_total ? new_total : 1, sizeof *items);
    velum_spring_t *springs =
        (velum_spring_t *)calloc(new_total ? new_total : 1, sizeof *springs);
    velum_value_t *snap = NULL;
    if (c->snapshot_valid)
        snap = (velum_value_t *)calloc(new_total ? new_total : 1, sizeof *snap);
    if (!items || !springs || (c->snapshot_valid && !snap)) {
        free(items); free(springs); free(snap); free(keep_id);
        return;
    }

    /* Prefix: pages before this one, untouched. */
    for (uint32_t i = 0; i < old_first; ++i) {
        items[i] = c->items[i];
        springs[i] = c->item_springs[i];
        if (snap) snap[i] = c->snapshot[i];
    }
    /* The replaced page: cloned from the host's descriptors. */
    for (uint32_t i = 0; i < new_count; ++i) {
        uint32_t d = old_first + i;
        memset(&items[d], 0, sizeof items[d]);
        item_clone(&items[d], &page->items[i]);
        velum_spring_init_unit(&springs[d], c->theme.omega_widget, c->theme.zeta_widget,
                               item_spring_target(&items[d]));
        /* A page swap is not a user edit: the new rows start unmodified. */
        if (snap) snap[d] = items[d].value;
    }
    /* Suffix: pages after this one, shifted by delta. */
    for (uint32_t i = old_first + old_count; i < c->item_total; ++i) {
        uint32_t d = (uint32_t)((int32_t)i + delta);
        items[d] = c->items[i];
        springs[d] = c->item_springs[i];
        if (snap) snap[d] = c->snapshot[i];
    }

    /* Release only the slice that was actually replaced. */
    for (uint32_t i = 0; i < old_count; ++i) item_free_fields(&c->items[old_first + i]);
    free(c->items);
    free(c->item_springs);
    free(c->snapshot);
    c->items = items;
    c->item_springs = springs;
    c->snapshot = snap;
    if (!snap) c->snapshot_valid = 0;
    c->item_total = new_total;

    if (page->title) {
        free((void *)c->pages[target_p].title);
        c->pages[target_p].title = dup_str(page->title);
    }
    if (page->glyph) {
        free((void *)c->pages[target_p].glyph);
        c->pages[target_p].glyph = dup_str(page->glyph);
    }
    c->pages[target_p].item_count = new_count;

    /* A closing overlay may have been captured from an item that no longer exists. */
    if (c->overlay_closing_item >= 0) {
        if (c->overlay_closing_item >= (int32_t)old_first &&
            c->overlay_closing_item < (int32_t)(old_first + old_count)) {
            c->overlay_closing = VELUM_OVERLAY_NONE;
            c->overlay_closing_item = -1;
            c->overlay_closing_action_idx = -1;
        } else if (c->overlay_closing_item >= (int32_t)(old_first + old_count)) {
            c->overlay_closing_item += delta;
        }
    }

    if (on_this_page) {
        /* An option list or a confirm built from a replaced row is stale by construction. */
        if (c->overlay == VELUM_OVERLAY_LIST || c->overlay == VELUM_OVERLAY_CONFIRM) {
            velum_overlay_close(c);
            c->overlay_closing = VELUM_OVERLAY_NONE;
            c->overlay_closing_item = -1;
            c->overlay_action_idx = -1;
            c->overlay_closing_action_idx = -1;
            c->info_from_row = 0;
        }
        int32_t kept = page_focus_index_of(c, (uint32_t)target_p, keep_id);
        if (kept >= 0) {
            c->item = kept;
        } else {
            c->item = 0;
            velum_clamp_focus(c);
            /* The focused row is gone: start the page from the top rather than from a scroll
             * offset that now belongs to different content. */
            c->scroll_target = 0.0f;
            velum_spring_snap(&c->scroll, 0.0f);
            velum_spring_snap(&c->page_anim, 0.0f);
            c->page_dir = 1;
            velum_spring_set(&c->page_anim, 1.0f);
        }
        c->focus_valid = 0;
        velum_sync_focus_spring(c, 1);
        row_ticker_reset(c);
        velum_scroll_gesture_end(c);
        velum_press_clear(c);
    }
    free(keep_id);
    c->chrome_dirty = 1;
}

/* Cheap per-row state: a disabled flag and a short right-hand badge. Never moves focus. */
void velum_set_item_state(velum_context_t *c, const char *item_id, int32_t disabled,
                          const char *right_badge) {
    if (!c || !item_id) return;
    const velum_item_t *found = velum_find_item(c, item_id, NULL, NULL);
    if (!found) {
        /* A button id is not an item id: a strip is patched through its own buttons, so the
         * host can grey out one verb ("Disable all" with nothing enabled) without rebuilding
         * the page it is drawing. */
        if (!*item_id || disabled < 0) return;
        for (uint32_t i = 0; i < c->item_total; ++i) {
            velum_item_t *bar = &c->items[i];
            if (bar->kind != VELUM_ITEM_ACTION_BAR || !bar->actions) continue;
            uint32_t n = bar->action_count;
            if (n > VELUM_ACTION_BAR_MAX) n = VELUM_ACTION_BAR_MAX;
            for (uint32_t b = 0; b < n; ++b) {
                velum_action_btn_t *btn = (velum_action_btn_t *)&bar->actions[b];
                if (!btn->id || strcmp(btn->id, item_id) != 0) continue;
                int32_t d = disabled ? 1 : 0;
                if (btn->disabled == d) return;
                btn->disabled = d;
                /* A selection may not sit on a button that can no longer fire. */
                if (d && bar->value.i == (int32_t)b) {
                    int32_t next = action_bar_next(bar, -1, 1, n);
                    if (next >= 0) bar->value.i = next;
                    sync_item_spring(c, bar, 0);
                }
                c->chrome_dirty = 1;
                return;
            }
        }
        return;
    }
    velum_item_t *it = (velum_item_t *)found;
    int32_t changed = 0;
    if (disabled >= 0) {
        int32_t d = disabled ? 1 : 0;
        if (it->disabled != d) { it->disabled = d; changed = 1; }
    }
    if (right_badge) {
        const char *cur = it->right_badge ? it->right_badge : "";
        if (strcmp(cur, right_badge) != 0) {
            char *copy = *right_badge ? dup_str(right_badge) : NULL;
            if (copy || !*right_badge) {
                free((void *)it->right_badge);
                it->right_badge = copy;
                changed = 1;
            }
        }
    }
    if (!changed) return;
    /* Disabling the focused row does not move focus, but the pill and the ticker must agree. */
    if (it == velum_focused_item(c)) {
        velum_sync_focus_spring(c, 0);
        row_ticker_reset(c);
    }
    c->chrome_dirty = 1;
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
    c->info_scroll.omega = c->theme.omega_scroll;
    c->info_scroll.zeta = c->theme.zeta_scroll;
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

/* Per-field: an old host keeps every string it did provide and falls back per field for the
 * rest, instead of losing its whole chrome. */
void velum_set_strings(velum_context_t *c, const velum_strings_t *strings) {
    if (!c) return;
    velum_copy_strings(&c->cfg.strings, strings, 0);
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
    velum_open_info_modal
};

VELUM_EXPORT const velum_api_t *velum_get_api(uint32_t version) {
    return version == VELUM_API_VERSION ? &g_api : NULL;
}