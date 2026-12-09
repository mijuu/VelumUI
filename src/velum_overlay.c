/* The surfaces: the option list and the confirm modal, plus the registry that maps an overlay
 * kind to its behavior.
 *
 * Each surface answers the same questions (gamepad, pointer, want_frame, hints, layout) through
 * velum_surface_ops_t. Nothing else in the library switches on the overlay kind, so a surface
 * is one file and one row in velum_overlay_ops(). */
#include "velum_draw.h"

#include <stdio.h>
#include <stdlib.h>

/* ---------------------------------------------------------------------------------------------
 * Shared enter/close
 * ------------------------------------------------------------------------------------------- */

void velum_overlay_enter(velum_context_t *c, int32_t kind, const velum_item_t *it) {
    /* A surface that is still fading out is reused when it reopens on the same item, so an
     * accidental double press does not blink the panel back to nothing. */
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

void velum_overlay_close(velum_context_t *c) {
    /* The root list becomes interactive immediately, but the closing surface keeps its own
     * content so it can fade out where it stood. Re-deriving it from the focused row would make
     * the panel jump to whatever the root now shows. */
    if (c->overlay != VELUM_OVERLAY_NONE) {
        const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
        if (ops && ops->on_close) ops->on_close(c);
        c->overlay_closing = c->overlay;
        c->overlay_closing_item = -1;
        /* The info modal is not backed by a row: the closing surface draws from its own copy
         * of the strings, so there is no item to re-derive and nothing may point into the list. */
        if (c->overlay != VELUM_OVERLAY_INFO) {
            const velum_item_t *fit = velum_focused_item(c);
            if (fit) c->overlay_closing_item = (int32_t)(fit - c->items);
        }
        c->overlay_closing_sel = c->overlay_sel;
        c->overlay_closing_page = c->overlay_page;
        /* The button a strip's confirmation belonged to outlives the state, so the fading panel
         * still draws that button's title and body. */
        c->overlay_closing_action_idx = c->overlay_action_idx;
        c->overlay_closing_rail = c->rail_confirm;
        c->overlay_closing_host_confirm = c->host_confirm;
        velum_spring_set(&c->overlay_anim, 0.0f);
    }
    c->overlay = VELUM_OVERLAY_NONE;
    c->rail_confirm = 0;
    c->host_confirm = 0;
    c->overlay_sel = 0;
    c->overlay_page = 0;
    c->overlay_action_idx = -1;
    c->info.from_row = 0;
    velum_scroll_gesture_end(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_press_clear(c);
    velum_clamp_focus(c);
    /* The root row is focused again: start a fresh dwell for its current value. */
    velum_row_ticker_reset(c);
}

/* Resolves what a confirmation is about. A strip button carries its own title, body and
 * destructive flag; an ordinary ROW keeps its own on the item. Everything that reads or fires a
 * confirmation goes through this, so a strip button and a row behave identically. */
static void confirm_props(const velum_item_t *it, int32_t action_idx, const char **id,
                          const char **title, const char **body, int32_t *destructive) {
    const velum_action_btn_t *btn = NULL;
    int32_t is_list = it && (it->kind == VELUM_ITEM_ACTION_BAR ||
                             it->kind == VELUM_ITEM_PICKER);
    if (is_list && it->actions && action_idx >= 0 &&
        (uint32_t)action_idx < it->action_count &&
        (it->kind != VELUM_ITEM_ACTION_BAR || (uint32_t)action_idx < VELUM_ACTION_BAR_MAX))
        btn = &it->actions[action_idx];
    if (id) *id = btn ? btn->id : (it ? it->id : NULL);
    if (title) *title = btn ? btn->confirm_title : (it ? it->confirm_title : NULL);
    if (body) *body = btn ? btn->confirm_body : (it ? it->confirm_body : NULL);
    if (destructive)
        *destructive = btn ? btn->destructive : (it ? it->confirm_destructive : 0);
}

void velum_confirm_fire(velum_context_t *c, const velum_item_t *it, int32_t confirmed) {
    if (confirmed && c->cfg.on_action) {
        const char *id = NULL;
        if (c->rail_confirm) id = c->rail_id;
        else if (c->host_confirm) id = c->host_confirm_id;
        else confirm_props(it, c->overlay_action_idx, &id, NULL, NULL, NULL);
        if (id && *id) {
            velum_sfx(c, VELUM_SFX_CONFIRM);
            /* Copied: on_action is allowed to replace the page, which frees this string. */
            size_t n = strlen(id) + 1u;
            char *copy = (char *)malloc(n);
            if (copy) memcpy(copy, id, n);
            c->cfg.on_action(c->cfg.user, copy ? copy : id);
            free(copy);
        }
    }
    /* A host that already tore the surface down (set_page) must not be closed twice. */
    if (c->overlay == VELUM_OVERLAY_CONFIRM) velum_overlay_close(c);
}

/* The rail action's confirmation: the same modal, with its strings on the context instead of an
 * item (chrome, not a row). */
void velum_open_rail_confirm(velum_context_t *c) {
    if (!c || !c->rail_set) return;
    c->rail_confirm = 1;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    velum_overlay_enter(c, VELUM_OVERLAY_CONFIRM, NULL);
    c->overlay_closing_sel = c->rail_destructive ? 0 : 1;
    c->overlay_sel = c->overlay_closing_sel;
    velum_spring_snap(&c->overlay_sel_anim, (float)c->overlay_sel);
    velum_row_ticker_clear(c);
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

/* Releases the host confirmation's strings. Called when the surface closes for good, when the
 * menu leaves, and from destroy: the strings outlive the state so a fading modal still draws. */
void velum_host_confirm_free(velum_context_t *c) {
    if (!c) return;
    free(c->host_confirm_id);
    free(c->host_confirm_title);
    free(c->host_confirm_body);
    c->host_confirm_id = c->host_confirm_title = c->host_confirm_body = NULL;
    c->host_confirm_destructive = 0;
}

/* A verb the host owns: a purchase, a wipe, anything with no schema row behind it. Everything
 * else is the rail button's path, so the modal, the gamepad truth table and the pointer zones
 * are all the same code. */
void velum_open_host_confirm(velum_context_t *c, const char *action_id, const char *title,
                             const char *body, int32_t destructive, int64_t now_ns) {
    (void)now_ns;
    if (!c || !action_id || !*action_id) return;
    if (c->state == VELUM_STATE_CLOSED || c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;

    /* Duplicated before the old strings are released: a host is allowed to pass back a pointer it
     * got from this same surface, and a failed allocation must leave the old state intact. */
    char *nid = velum_dup_str(action_id);
    if (!nid) return;
    char *nt = velum_dup_str(title);
    char *nb = velum_dup_str(body);
    if ((title && *title && !nt) || (body && *body && !nb)) {
        free(nid); free(nt); free(nb);
        return;
    }
    free(c->host_confirm_id);
    free(c->host_confirm_title);
    free(c->host_confirm_body);
    c->host_confirm_id = nid;
    c->host_confirm_title = nt;
    c->host_confirm_body = nb;

    c->host_confirm = 1;
    c->rail_confirm = 0;
    c->host_confirm_destructive = destructive != 0;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    velum_overlay_enter(c, VELUM_OVERLAY_CONFIRM, NULL);
    /* Cancel is the safe landing, so it is the cursor for a destructive verb. */
    c->overlay_closing_sel = c->host_confirm_destructive ? 0 : 1;
    c->overlay_sel = c->overlay_closing_sel;
    velum_spring_snap(&c->overlay_sel_anim, (float)c->overlay_sel);
    velum_row_ticker_clear(c);
    velum_press_clear(c);
    c->chrome_dirty = 1;
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

void velum_open_confirm_modal(velum_context_t *c, const velum_item_t *it) {
    if (!it) return;
    c->overlay_action_idx = -1;
    c->overlay_closing_action_idx = -1;
    velum_overlay_enter(c, VELUM_OVERLAY_CONFIRM, it);
    /* A destructive action opens on Cancel, so the default press is the safe one. */
    c->overlay_closing_sel = it->confirm_destructive ? 0 : 1;
    c->overlay_sel = c->overlay_closing_sel;
    velum_spring_snap(&c->overlay_sel_anim, (float)c->overlay_sel);
    velum_row_ticker_clear(c);
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

/* The same surface, opened for one verb of an ACTION_BAR strip or one option of a PICKER. */
void velum_open_action_confirm(velum_context_t *c, const velum_item_t *it, int32_t btn_idx) {
    int32_t is_list = it && (it->kind == VELUM_ITEM_ACTION_BAR ||
                             it->kind == VELUM_ITEM_PICKER);
    if (!is_list || !it->actions || btn_idx < 0 ||
        (uint32_t)btn_idx >= it->action_count ||
        (it->kind == VELUM_ITEM_ACTION_BAR && (uint32_t)btn_idx >= VELUM_ACTION_BAR_MAX))
        return;
    c->overlay_closing_action_idx = -1;
    velum_overlay_enter(c, VELUM_OVERLAY_CONFIRM, it);
    c->overlay_action_idx = btn_idx;
    c->overlay_closing_action_idx = btn_idx;
    c->overlay_closing_sel = it->actions[btn_idx].destructive ? 0 : 1;
    c->overlay_sel = c->overlay_closing_sel;
    velum_spring_snap(&c->overlay_sel_anim, (float)c->overlay_sel);
    velum_row_ticker_clear(c);
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

/* One entry of a pushed option list: a value's option text, or a picker's verb. */
static int32_t list_picker(const velum_item_t *it) { return it->kind == VELUM_ITEM_PICKER; }

static const char *list_label(const velum_item_t *it, int32_t idx) {
    return list_picker(it) ? it->actions[idx].label : it->options[idx];
}

/* The optional second line under an option. Only the two value lists that are opened as a list
 * have it: a SEGMENTED row is a pill strip, so a subtitle there would be data the row could
 * never show when the pills fit. A picker carries it on the verb itself. */
static const char *list_subtitle(const velum_item_t *it, int32_t idx) {
    const char *s = NULL;
    if (list_picker(it)) {
        s = it->actions[idx].subtitle;
    } else if (it->kind == VELUM_ITEM_DROPDOWN || it->kind == VELUM_ITEM_PAGED_LIST) {
        if (it->option_subtitles) s = it->option_subtitles[idx];
    }
    return (s && *s) ? s : NULL;
}

/* Rows are uniform: one entry with a subtitle gives every row the second line, so the list
 * never reads as ragged and the pager math stays a row count. */
static int32_t list_has_subtitle(const velum_item_t *it) {
    uint32_t n = velum_list_count(it);
    for (uint32_t i = 0; i < n; ++i)
        if (list_subtitle(it, (int32_t)i)) return 1;
    return 0;
}

static int32_t list_disabled(const velum_item_t *it, int32_t idx) {
    return list_picker(it) && it->actions[idx].disabled;
}

static int32_t list_destructive(const velum_item_t *it, int32_t idx) {
    return list_picker(it) && it->actions[idx].destructive;
}

/* A picker opens on its first enabled option and never rests on a disabled one; a value list
 * has no disabled entries, so every option is reachable. */
static int32_t list_first_enabled(const velum_item_t *it, int32_t n) {
    if (list_picker(it)) {
        for (int32_t k = 0; k < n; ++k)
            if (!it->actions[k].disabled) return k;
    }
    return 0;
}

static int32_t list_next_enabled(const velum_item_t *it, int32_t from, int32_t dir, int32_t n) {
    if (!list_picker(it)) {
        int32_t v = from + dir;
        if (v < 0) v = 0;
        if (v >= n) v = n - 1;
        return v;
    }
    for (int32_t k = from + dir; k >= 0 && k < n; k += dir)
        if (!it->actions[k].disabled) return k;
    return from;
}

/* Opens the option overlay for any list-backed widget, positioned on the current value's page
 * so the selected row is on screen immediately. A picker has no current value: it opens on its
 * first enabled option. */
void velum_open_option_overlay(velum_context_t *c, const velum_item_t *it) {
    if (!it) return;
    int32_t n = (int32_t)velum_list_count(it);
    if (n <= 0) return;
    uint32_t ps = velum_option_page_size(it);
    int32_t pages = (n + (int32_t)ps - 1) / (int32_t)ps;
    if (pages < 1) pages = 1;

    int32_t sel;
    if (list_picker(it)) {
        sel = list_first_enabled(it, n);
    } else {
        sel = it->value.i;
        if (sel < 0) sel = 0;
        if (sel >= n) sel = n - 1;
    }

    c->overlay = VELUM_OVERLAY_LIST;
    velum_scroll_gesture_end(c);
    c->overlay_sel = sel;
    c->overlay_page = sel / (int32_t)ps;
    if (c->overlay_page >= pages) c->overlay_page = pages - 1;
    if (c->overlay_page < 0) c->overlay_page = 0;
    /* The row that was just tapped is the one that opens: reusing a fading panel on the same
     * item keeps a double press from blinking. */
    velum_overlay_enter(c, VELUM_OVERLAY_LIST, it);
    velum_spring_snap(&c->overlay_sel_anim,
                      (float)(c->overlay_sel - c->overlay_page * (int32_t)ps));
    c->overlay_closing_sel = c->overlay_sel;
    c->overlay_closing_page = c->overlay_page;
    c->ticker_start_ns = c->now_ns;
    /* Provisional: the layout clears this if the selected text fits, but the first frame must
     * still be requested so the layout gets a chance to decide. */
    c->ticker_pending = 1;
    c->ticker_active = 0;
    velum_row_ticker_clear(c);
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

/* ---------------------------------------------------------------------------------------------
 * The option list
 * ------------------------------------------------------------------------------------------- */

/* Moves the selection inside the page being drawn. If the move crosses a page boundary the
 * rows enter from the direction of travel and the highlight is placed on its new row instead
 * of sliding off the panel. */
static void list_move_sel(velum_context_t *c, const velum_item_t *fit, int32_t v, int64_t now) {
    int32_t ps = (int32_t)velum_option_page_size(fit);
    int32_t new_page = v / ps;
    c->overlay_sel = v;
    if (new_page != c->overlay_page) {
        c->overlay_page_dir = new_page > c->overlay_page ? 1 : -1;
        velum_spring_snap(&c->overlay_page_anim, 0.0f);
        velum_spring_set(&c->overlay_page_anim, 1.0f);
        velum_spring_snap(&c->overlay_sel_anim, (float)(v - new_page * ps));
    } else {
        velum_spring_set(&c->overlay_sel_anim, (float)(v - new_page * ps));
    }
    c->overlay_page = new_page;
    c->ticker_start_ns = now;
    c->ticker_pending = 1;
    c->ticker_active = 0;
}

/* Left/Right and L2/R2 page exactly alike; the selection lands on the page's first row. */
static void list_page(velum_context_t *c, const velum_item_t *fit, int32_t dir, int64_t now) {
    int32_t n = (int32_t)velum_list_count(fit);
    int32_t ps = (int32_t)velum_option_page_size(fit);
    int32_t pages = (n + ps - 1) / ps;
    if (pages < 1) pages = 1;
    if (pages <= 1) return;
    int32_t was = c->overlay_page;
    c->overlay_page += dir;
    if (c->overlay_page < 0) c->overlay_page = 0;
    if (c->overlay_page >= pages) c->overlay_page = pages - 1;
    c->overlay_sel = c->overlay_page * ps;
    if (c->overlay_sel >= n) c->overlay_sel = n - 1;
    if (c->overlay_page != was) {
        c->overlay_page_dir = dir;
        velum_spring_snap(&c->overlay_sel_anim, 0.0f);
        velum_spring_snap(&c->overlay_page_anim, 0.0f);
        velum_spring_set(&c->overlay_page_anim, 1.0f);
        velum_sfx(c, VELUM_SFX_MOVE);
    }
    c->ticker_start_ns = now;
    c->ticker_pending = 1;
    c->ticker_active = 0;
}

/* A picker commits by firing the option's own verb, never by writing a value. A verb that
 * declares a confirm_title opens the same confirmation a strip button uses; cancelling it leaves
 * the menu open with the list closed, because the picker is one surface, not a stack. */
static void list_picker_activate(velum_context_t *c, velum_item_t *it, int32_t idx) {
    if (!it->actions || idx < 0 || (uint32_t)idx >= it->action_count) return;
    const velum_action_btn_t *btn = &it->actions[idx];
    if (it->disabled || btn->disabled) return;
    if (btn->confirm_title && *btn->confirm_title) {
        velum_open_action_confirm(c, it, idx);
        return;
    }
    if (!c->cfg.on_action || !btn->id || !*btn->id) return;
    /* Copied first: the host may replace the page from inside on_action, which frees the id. */
    char *id = velum_dup_str(btn->id);
    if (!id) return;
    velum_sfx(c, VELUM_SFX_CONFIRM);
    c->cfg.on_action(c->cfg.user, id);
    free(id);
    if (c->overlay == VELUM_OVERLAY_LIST) velum_overlay_close(c);
}

static void list_gamepad(velum_context_t *c, uint32_t btn, uint32_t pressed, int64_t now) {
    (void)btn;
    const velum_item_t *fit = velum_focused_item(c);
    if (!fit) { velum_overlay_close(c); return; }
    int32_t n = (int32_t)velum_list_count(fit);

    int32_t up = (pressed & VELUM_BTN_UP) != 0;
    int32_t down = (pressed & VELUM_BTN_DOWN) != 0;
    int32_t left = (pressed & VELUM_BTN_LEFT) != 0;
    int32_t right = (pressed & VELUM_BTN_RIGHT) != 0;
    int32_t l2 = (pressed & VELUM_BTN_L2) != 0;
    int32_t r2 = (pressed & VELUM_BTN_R2) != 0;

    if (up || down) {
        int32_t v = list_next_enabled(fit, c->overlay_sel, down ? 1 : -1, n);
        if (v != c->overlay_sel) {
            list_move_sel(c, fit, v, now);
            velum_sfx(c, VELUM_SFX_MOVE);
        }
    } else if (l2 || r2 || left || right) {
        list_page(c, fit, (r2 || right) ? 1 : -1, now);
    } else if (pressed & VELUM_BTN_A) {
        velum_item_t *mit = (velum_item_t *)fit;
        if (list_picker(fit)) {
            list_picker_activate(c, mit, c->overlay_sel);
            return;
        }
        velum_value_t nv = mit->value;
        nv.i = c->overlay_sel;
        velum_sfx(c, VELUM_SFX_CONFIRM);
        velum_value_set_user(c, mit, nv);
        velum_overlay_close(c);
    } else if (pressed & VELUM_BTN_B) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    }
}

static void list_pointer_down(velum_context_t *c, const velum_hit_t *hit) {
    if (hit->part == VELUM_ZONE_OVERLAY_ROW && hit->index >= 0) {
        const velum_item_t *it = velum_item_at(c, hit->item);
        /* A disabled verb is visible but cannot take the highlight, exactly like a strip. */
        if (it && list_disabled(it, hit->index)) return;
        c->overlay_sel = hit->index;
        /* The highlight slides to the tapped row instead of teleporting. */
        uint32_t ps = velum_option_page_size(it);
        int32_t row_in_page = ps ? hit->index % (int32_t)ps : 0;
        velum_spring_set(&c->overlay_sel_anim, (float)row_in_page);
    }
}

static void list_pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    velum_item_t *it = velum_item_at(c, pr->item);
    if (!it) return;
    int32_t n = (int32_t)velum_list_count(it);
    if (pr->part == VELUM_ZONE_OVERLAY_ROW) {
        if (pr->index < 0 || pr->index >= n) return;
        if (list_disabled(it, pr->index)) return;
        if (list_picker(it)) {
            list_picker_activate(c, it, pr->index);
            return;
        }
        velum_value_t nv = it->value;
        nv.i = pr->index;
        velum_sfx(c, VELUM_SFX_CONFIRM);
        velum_value_set_user(c, it, nv);
        velum_overlay_close(c);
    } else if (pr->part == VELUM_ZONE_PAGER_PREV || pr->part == VELUM_ZONE_PAGER_NEXT) {
        list_page(c, it, pr->part == VELUM_ZONE_PAGER_NEXT ? 1 : -1, c->now_ns);
    }
}

static int32_t list_want_frame(velum_context_t *c, int64_t now) {
    (void)now;
    return c->ticker_pending || c->ticker_active;
}

static int32_t list_hints(const velum_context_t *c, const char *out[4]) {
    int32_t hn = 0;
    out[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
    out[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
    const velum_item_t *fit = velum_focused_item(c);
    if (fit && velum_list_count(fit)) {
        uint32_t ps = velum_option_page_size(fit);
        uint32_t pages = (velum_list_count(fit) + ps - 1u) / ps;
        if (pages > 1u) out[hn++] = velum_str(c, VELUM_STR_HINT_PAGE);
    }
    return hn;
}

static void list_layout(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                        float open_t, float ot, int32_t interactive) {
    float s = L->s;
    float pad = t->pad_x * s;

    int32_t rail = interactive ? c->rail_confirm : c->overlay_closing_rail;
    const velum_item_t *it = NULL;
    if (!rail) {
        if (interactive) {
            it = velum_visible_item(c, c->page, c->item);
        } else if (c->overlay_closing_item >= 0 &&
                   (uint32_t)c->overlay_closing_item < c->item_total) {
            it = &c->items[c->overlay_closing_item];
        }
        if (!it) return;
    }

    /* Every form of confirmation draws from the same four fields, resolved the same way. */
    int32_t action_idx = interactive ? c->overlay_action_idx : c->overlay_closing_action_idx;
    const char *c_title = NULL, *c_body = NULL;
    int32_t c_destructive = 0;
    if (rail) {
        c_title = c->rail_confirm_title;
        c_body = c->rail_confirm_body;
        c_destructive = c->rail_destructive;
    } else {
        confirm_props(it, action_idx, NULL, &c_title, &c_body, &c_destructive);
    }

    int32_t cur_sel = interactive ? c->overlay_sel : c->overlay_closing_sel;
    int32_t cur_page = interactive ? c->overlay_page : c->overlay_closing_page;

    velum_layout_t M = *L;
    int32_t panel_start = c->cmd_n;

    int32_t picker = list_picker(it);
    uint32_t n = velum_list_count(it);
    if (n == 0) return;
    /* The layout is authoritative for the ticker: a selected row that fits clears it, an
     * overflowing one keeps it pending (dwell) or active (scrolling). A closing surface owns no
     * ticker, so it can never keep a frame alive after the state returned. */
    if (interactive) {
        c->ticker_pending = 0;
        c->ticker_active = 0;
    }
    uint32_t page_size = velum_option_page_size(it);
    uint32_t pages = (n + page_size - 1u) / page_size;
    int32_t show_pager = pages > 1u;

    float row_h = t->overlay_row_h * s;
    int32_t two_line = list_has_subtitle(it);
    float cap_s = t->type_caption * s;
    float sub_off = t->type_body * s * 1.18f;
    float block_h = sub_off + cap_s;
    if (two_line) row_h += cap_s * 1.5f;
    uint32_t shown = page_size < n ? page_size : n;
    float lh = (float)shown * row_h + pad * 1.5f;
    float pager_h = show_pager ? t->line_caption * s + 16.0f * s : 0.0f;
    float max_h = L->H - L->ins_t - L->ins_b - pad * 2.0f;

    /* A surface whose rows and pager cannot fit the safe area tightens its rows instead of
     * drawing the last one past its own border. The panel height is capped just below, so an
     * unshrunk list would silently overflow the panel it is drawn into. Never triggers at a
     * 560 dp-tall safe area, which is what the viewport-fit cap in scale_for guarantees for any
     * class other than AUTO. */
    if (shown > 0u && lh + pager_h > max_h) {
        float floor_h = two_line ? block_h : t->type_body * s * 1.35f;
        float tight = (max_h - pad * 1.5f - pager_h) / (float)shown;
        row_h = tight > floor_h ? tight : floor_h;
        lh = (float)shown * row_h + pad * 1.5f;
    }
    float panel_h = lh + pager_h;
    if (panel_h > max_h) panel_h = max_h;

    float lw = t->overlay_w * s;
    float avail_w = L->W - L->ins_l - L->ins_r - 2.0f * pad;
    if (lw > avail_w) lw = avail_w;

    M.w = lw; M.h = panel_h;
    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - lw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - panel_h) * 0.5f;
    velum_paint_panel(c, &M, t, ot, 1);

    uint32_t first = (uint32_t)cur_page * page_size;
    if (first >= n) first = 0;

    /* The selection highlight is one rect that follows the selection spring, so moving the
     * selection glides instead of cutting. It stays inside the page being drawn. */
    uint32_t page_rows = 0;
    for (uint32_t i = 0; i < page_size && first + i < n; ++i) ++page_rows;

    /* Only reachable on a safe area shorter than the pager plus the type-body row floor: the rows
     * would otherwise paint past the panel's own bottom border. One balanced pair, and only in
     * this case, so an ordinary surface still emits no clip command. */
    float rows_top = M.y + pad * 0.75f;
    float rows_limit = M.y + M.h - pager_h;
    int32_t rows_clipped = (shown > 0u && rows_top + (float)shown * row_h > rows_limit + 0.5f);
    float clip_h = rows_limit - rows_top + pad * 0.25f;
    if (clip_h < 0.0f) clip_h = 0.0f;
    if (rows_clipped)
        velum_clip_push(c, M.x + pad * 0.5f, rows_top - pad * 0.25f, M.w - pad, clip_h);

    {
        float sel_row = velum_clampf(c->overlay_sel_anim.x, 0.0f,
                                     page_rows > 0u ? (float)page_rows - 1.0f : 0.0f);
        float hy = M.y + pad * 0.75f + sel_row * row_h;
        velum_rect_fill(c, M.x + pad * 0.5f, hy, M.w - pad, row_h, t->radius_row * s,
                        t->accent_soft);
    }

    /* The check owns a gutter inside the right border; the label column stops short of it. A
     * picker has no current value, so its verb list owns the full width. */
    float check_size = t->type_body * s;
    float check_w = velum_measure(c, "\xE2\x9C\x93", 1, check_size);
    float gutter = t->pad_x * s;
    float check_x = M.x + M.w - gutter - check_w;
    float text_x = M.x + pad * 0.7f;
    float text_w = picker ? (M.x + M.w - pad * 0.7f) - text_x
                          : check_x - text_x - 8.0f * s;
    if (text_w < 20.0f * s) text_w = 20.0f * s;
    int32_t list_start = c->cmd_n;

    for (uint32_t i = 0; i < page_size && first + i < n; ++i) {
        uint32_t idx = first + i;
        float ry = M.y + pad * 0.75f + (float)i * row_h;
        int32_t sel = ((int32_t)idx == cur_sel);
        int32_t current = !picker && (it->value.i == (int32_t)idx);
        int32_t dis = it->disabled || list_disabled(it, idx);
        if (interactive)
            velum_zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW,
                           velum_item_index_of(c, it), -1, (int32_t)idx,
                           M.x + pad * 0.5f, ry, M.w - pad, row_h, VELUM_ZONE_PRIO_ROW);

        float size = t->type_body * s;
        velum_color_t col = dis ? t->text_disabled
                                : (list_destructive(it, idx)
                                       ? t->danger
                                       : (current ? t->text_primary : t->text_secondary));
        float ty = two_line ? ry + (row_h - block_h) * 0.5f
                            : ry + row_h * 0.5f - size * 0.52f;
        const char *option = list_label(it, idx);
        const char *option_sub = two_line ? list_subtitle(it, (int32_t)idx) : NULL;
        int32_t ticking = 0;

        if (sel && interactive) {
            float full_w = velum_measure(c, option, 1, size);
            if (full_w > text_w + 0.5f) {
                c->ticker_pending = 1;
                float elapsed = (float)(c->now_ns - c->ticker_start_ns) / 1e9f;
                if (elapsed < 0.0f) elapsed = 0.0f;
                if (elapsed >= t->ticker_delay) {
                    float gap_px = t->ticker_gap * s;
                    float span = full_w + gap_px;
                    float off = span > 0.0f
                                    ? fmodf((elapsed - t->ticker_delay) * t->ticker_speed * s, span)
                                    : 0.0f;
                    if (off < 0.0f) off = 0.0f;
                    c->ticker_active = 1;
                    /* Two copies (text → gap → text), clipped to the value column. max_w is the
                     * full run width + 1 so the backend never turns on its own ellipsis. */
                    velum_clip_push(c, text_x, ry, text_w, row_h);
                    velum_text(c, text_x - off, ty, full_w + 1.0f, option, 1, col, 0);
                    velum_text(c, text_x - off + span, ty, full_w + 1.0f, option, 1, col, 0);
                    velum_clip_pop(c);
                    ticking = 1;
                } else {
                    c->ticker_active = 0;
                }
            } else {
                c->ticker_pending = 0;
                c->ticker_active = 0;
            }
        }
        if (!ticking)
            velum_text(c, text_x, ty, text_w, option, 1, col, 0);
        if (option_sub)
            velum_text(c, text_x, ty + sub_off, text_w, option_sub, 2,
                       dis ? t->text_disabled : t->text_secondary, 0);
        if (!picker && current)
            velum_text(c, check_x, ry + row_h * 0.5f - check_size * 0.52f, check_w,
                       "\xE2\x9C\x93", 1, t->accent, 0);
    }

    /* Popped before the page-change transform, so the pair is closed on every path. */
    if (rows_clipped) velum_clip_pop(c);

    /* A page change slides the rows in from the direction of travel and fades them up. The
     * highlight is left out: the selection was already placed on the entering page's first row,
     * so letting it slide as well would show it crossing rows it is not on. */
    {
        float op_t = velum_clampf(c->overlay_page_anim.x, 0.0f, 1.0f);
        float dx = (1.0f - op_t) * (float)c->overlay_page_dir * t->pad_x * s * 0.6f;
        velum_cmds_transform(c, list_start, 0.0f, 0.0f, 1.0f, dx, 0.0f, 0.15f + 0.85f * op_t, 0);
    }

    /* A multi-page list always explains itself: ‹ n / m ›, with L2/R2 named in the hint bar.
     * DROPDOWN auto-pages above eight options, so it gets the same footer as PAGED_LIST. */
    if (show_pager) {
        char buf[32];
        snprintf(buf, sizeof buf, velum_str(c, VELUM_STR_COUNTER_FMT),
                 cur_page + 1, (int32_t)pages);
        const char *larr = "\xE2\x80\xB9";   /* ‹ */
        const char *rarr = "\xE2\x80\xBA";   /* › */
        float cap = t->type_caption * s;
        float wl = velum_measure(c, larr, 2, cap);
        float wn = velum_measure(c, buf, 2, cap);
        float wr = velum_measure(c, rarr, 2, cap);
        float agap = 8.0f * s;
        float total = wl + agap + wn + agap + wr;
        float fx = M.x + (M.w - total) * 0.5f;
        float fy = M.y + M.h - pager_h + pager_h * 0.5f - cap * 0.52f;
        velum_color_t lc = cur_page > 0 ? t->accent : t->text_disabled;
        velum_color_t rc = (uint32_t)(cur_page + 1) < pages ? t->accent : t->text_disabled;
        float touch = VELUM_TOUCH_MIN_DP * s;
        float pzh = pager_h > touch ? pager_h : touch;
        float pzy = M.y + M.h - pzh;
        float pw = wl > touch ? wl : touch;
        float nw = wr > touch ? wr : touch;
        /* Extend each arrow outward from the counter so the two targets never overlap. */
        float prev_x = fx + wl - pw;
        float next_x = fx + wl + agap + wn + agap;
        if (interactive) {
            velum_zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV,
                           velum_item_index_of(c, it), -1, 0, prev_x, pzy, pw, pzh,
                           VELUM_ZONE_PRIO_PART);
            velum_zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT,
                           velum_item_index_of(c, it), -1, 1, next_x, pzy, nw, pzh,
                           VELUM_ZONE_PRIO_PART);
        }
        velum_text(c, fx, fy, wl, larr, 2, lc, 0);
        velum_text(c, fx + wl + agap, fy, wn, buf, 2, t->text_secondary, 1);
        velum_text(c, fx + wl + agap + wn + agap, fy, wr, rarr, 2, rc, 0);
    }

    if (interactive) {
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }

    /* The surface scales up from 0.94 and fades in, and the same progress runs it back out on
     * close. The clip is scaled with it so nothing is cut at the panel edge. */
    velum_cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                         0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                         ot * open_t, 1);
}

/* ---------------------------------------------------------------------------------------------
 * The confirm modal
 * ------------------------------------------------------------------------------------------- */

static void confirm_gamepad(velum_context_t *c, uint32_t btn, uint32_t pressed, int64_t now) {
    (void)btn; (void)now;
    const velum_item_t *fit = velum_focused_item(c);
    uint32_t move = VELUM_BTN_L1 | VELUM_BTN_R1 | VELUM_BTN_LEFT | VELUM_BTN_RIGHT |
                    VELUM_BTN_UP | VELUM_BTN_DOWN;
    if (pressed & move) {
        c->overlay_sel = !c->overlay_sel;
        velum_spring_set(&c->overlay_sel_anim, (float)c->overlay_sel);
        velum_sfx(c, VELUM_SFX_MOVE);
    } else if (pressed & VELUM_BTN_A) {
        velum_confirm_fire(c, fit, c->overlay_sel == 1);
    } else if (pressed & VELUM_BTN_B) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    }
}

static void confirm_pointer_down(velum_context_t *c, const velum_hit_t *hit) {
    if (hit->part == VELUM_ZONE_MODAL_BUTTON && hit->index >= 0) {
        c->overlay_sel = hit->index;
        velum_spring_set(&c->overlay_sel_anim, (float)c->overlay_sel);
    }
}

static void confirm_pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    if (pr->part != VELUM_ZONE_MODAL_BUTTON) return;
    const velum_item_t *it = velum_item_at(c, pr->item);
    if (!it) it = velum_focused_item(c);
    velum_confirm_fire(c, it, pr->index == 1);
}

static int32_t confirm_hints(const velum_context_t *c, const char *out[4]) {
    out[0] = velum_str(c, VELUM_STR_HINT_SELECT);
    out[1] = velum_str(c, VELUM_STR_HINT_BACK);
    return 2;
}

static void confirm_layout(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                           float open_t, float ot, int32_t interactive) {
    float s = L->s;
    float pad = t->pad_x * s;

    int32_t rail = interactive ? c->rail_confirm : c->overlay_closing_rail;
    /* The host's own verb: no item and no rail button, its strings live on the context. */
    int32_t host = interactive ? c->host_confirm : c->overlay_closing_host_confirm;
    const velum_item_t *it = NULL;
    if (!rail && !host) {
        if (interactive) {
            it = velum_visible_item(c, c->page, c->item);
        } else if (c->overlay_closing_item >= 0 &&
                   (uint32_t)c->overlay_closing_item < c->item_total) {
            it = &c->items[c->overlay_closing_item];
        }
        if (!it) return;
    }

    /* Every form of confirmation draws from the same four fields, resolved the same way. */
    int32_t action_idx = interactive ? c->overlay_action_idx : c->overlay_closing_action_idx;
    const char *c_title = NULL, *c_body = NULL;
    int32_t c_destructive = 0;
    if (rail) {
        c_title = c->rail_confirm_title;
        c_body = c->rail_confirm_body;
        c_destructive = c->rail_destructive;
    } else if (host) {
        c_title = c->host_confirm_title;
        c_body = c->host_confirm_body;
        c_destructive = c->host_confirm_destructive;
    } else {
        confirm_props(it, action_idx, NULL, &c_title, &c_body, &c_destructive);
    }

    velum_layout_t M = *L;
    int32_t panel_start = c->cmd_n;

    float mw = t->modal_w * s;
    float avail = L->W - L->ins_l - L->ins_r - 2.0f * pad;
    if (mw > avail) mw = avail;

    /* The modal is `modal_h` tall unless the wrapped body needs more: the title block, the
     * body lines and the button row must never overlap, whatever the theme's type ramp. */
    float body_x = pad;
    float body_w = mw - pad * 2.0f;
    float title_block = pad * 0.9f + t->line_title * s;
    float line_h = t->line_caption * s;
    float tail = pad * 0.6f + t->button_h * s + pad * 0.8f;
    int32_t lines = 0;
    if (c_body && *c_body)
        lines = velum_paragraph_lines(c, c_body, body_w, 2, t->type_caption * s,
                                      VELUM_PARAGRAPH_MAX_LINES);

    float mh = t->modal_h * s;
    float need = title_block + (float)lines * line_h + tail;
    if (need > mh) mh = need;
    float max_mh = L->H - L->ins_t - L->ins_b - pad * 2.0f;
    if (mh > max_mh) mh = max_mh;
    if (lines > 0) {
        float room = mh - title_block - tail;
        int32_t fit = room > 0.0f ? (int32_t)(room / line_h) : 0;
        if (fit < 1) fit = 1;
        if (fit < lines) lines = fit;
    }

    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - mw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - mh) * 0.5f;
    M.w = mw; M.h = mh;
    velum_paint_panel(c, &M, t, 1.0f, 1);

    velum_text(c, M.x + pad, M.y + pad * 0.9f, M.w - pad * 2.0f,
               c_title ? c_title : velum_str(c, VELUM_STR_CONFIRM_TITLE),
               0, t->text_primary, 0);
    if (lines > 0)
        (void)velum_draw_paragraph(c, M.x + body_x, M.y + title_block, body_w, line_h,
                                   c_body, 2, t->text_secondary, lines);

    const char *labels[2] = { velum_str(c, VELUM_STR_CANCEL), velum_str(c, VELUM_STR_CONFIRM) };
    float bh = t->button_h * s;
    float gap = t->button_gap * s;
    float bw = (M.w - pad * 1.6f - gap) * 0.5f;
    float by = M.y + M.h - pad * 0.8f - bh;
    velum_color_t dark_ink = velum_ink_on_accent(t);
    /* The selection is one spring, so the two buttons cross-fade towards and away from it
     * instead of swapping colour in a single frame. At rest each endpoint is exact. */
    float sel_t = velum_clampf(c->overlay_sel_anim.x, 0.0f, 1.0f);

    for (int32_t i = 0; i < 2; ++i) {
        float bx = M.x + pad * 0.8f + (float)i * (bw + gap);
        if (interactive)
            velum_zone_add(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON,
                           (rail || host) ? -1 : velum_item_index_of(c, it), -1, i, bx, by, bw, bh,
                           VELUM_ZONE_PRIO_ROW);
        velum_color_t fill, edge, tc;
        if (i == 0) {
            float k = 1.0f - sel_t;
            fill = velum_color_mix(&t->surface_sunken, &t->accent_soft, k);
            edge = velum_color_mix(&t->hairline, &t->accent, k);
            tc = velum_color_mix(&t->text_secondary, &t->text_primary, k);
        } else {
            velum_color_t ccol = c_destructive ? t->danger : t->accent;
            velum_color_t outline = velum_color_mul_a(&ccol, 0.45f);
            fill = velum_color_mix(&t->surface_sunken, &ccol, sel_t);
            edge = velum_color_mix(&outline, &t->hairline_strong, sel_t);
            tc = velum_color_mix(&ccol, &dark_ink, sel_t);
        }

        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (!k) continue;
        k->x = bx; k->y = by; k->w = bw; k->h = bh;
        k->radius = bh * 0.5f;
        k->fill = fill;
        k->fill2 = fill;
        velum_border(k, edge, 1.0f * s);
        float size = t->type_body * s;
        velum_text(c, bx, by + bh * 0.5f - size * 0.52f, bw, labels[i], 1, tc, 1);
    }
    if (interactive) {
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }
    velum_cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                         0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                         ot * open_t, 1);
}

/* ---------------------------------------------------------------------------------------------
 * Registry
 * ------------------------------------------------------------------------------------------- */

static const velum_surface_ops_t g_surface_list = {
    .hit_surface          = VELUM_SURFACE_OVERLAY,
    .captures_menu        = 0,
    .on_close             = NULL,
    .on_gamepad           = list_gamepad,
    .on_pad_state         = NULL,
    .on_pointer_down      = list_pointer_down,
    .on_pointer_activate  = list_pointer_activate,
    .on_scroll            = NULL,
    .want_frame           = list_want_frame,
    .hint_strings         = list_hints,
    .layout               = list_layout
};

static const velum_surface_ops_t g_surface_confirm = {
    .hit_surface          = VELUM_SURFACE_MODAL,
    .captures_menu        = 0,
    .on_close             = NULL,
    .on_gamepad           = confirm_gamepad,
    .on_pad_state         = NULL,
    .on_pointer_down      = confirm_pointer_down,
    .on_pointer_activate  = confirm_pointer_activate,
    .on_scroll            = NULL,
    .want_frame           = NULL,
    .hint_strings         = confirm_hints,
    .layout               = confirm_layout
};

const velum_surface_ops_t *velum_overlay_ops(velum_overlay_kind_t kind) {
    switch (kind) {
        case VELUM_OVERLAY_LIST:    return &g_surface_list;
        case VELUM_OVERLAY_CONFIRM: return &g_surface_confirm;
        case VELUM_OVERLAY_PADTEST: return &velum_surface_padtest;
        case VELUM_OVERLAY_INFO:    return &velum_surface_info;
        case VELUM_OVERLAY_NONE:
        default:                    return NULL;
    }
}

/* ---------------------------------------------------------------------------------------------
 * Frame entry: the scrim, then whichever surface is on top
 * ------------------------------------------------------------------------------------------- */

void velum_layout_overlay(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                          float open_t) {
    /* A closing surface is drawn from its own snapshot and is visual only: it registers no hit
     * zones and never moves the hit-test rect, so the root list underneath is interactive from
     * the frame the state returned. */
    int32_t interactive = (c->overlay != VELUM_OVERLAY_NONE);
    int32_t kind = interactive ? c->overlay : c->overlay_closing;
    float ot = velum_clampf(c->overlay_anim.x, 0.0f, 1.0f);
    if (kind == VELUM_OVERLAY_NONE) return;
    if (!interactive && ot <= VELUM_ANIM_SNAP) return;

    velum_rect_fill(c, 0, 0, L->W, L->H, 0.0f,
                    velum_color_mul_a(&t->bg_dim, ot * open_t));

    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)kind);
    if (ops && ops->layout) ops->layout(c, L, t, open_t, ot, interactive);
}