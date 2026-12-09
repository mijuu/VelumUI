/* Input: the thread-safe queues, the root truth table, pointer/touch and scrolling.
 *
 * The library receives semantic bits, never a physical layout: the host maps its buttons to
 * VELUM_BTN_* and this file only acts on those. Overlay input is not hard-coded here: the
 * active surface answers through its velum_surface_ops_t, so adding one never means editing
 * a chain of `overlay == n` branches. */
#include "velum_internal.h"

#include <stdio.h>

/* ---------------------------------------------------------------------------------------------
 * Gesture bookkeeping
 * ------------------------------------------------------------------------------------------- */

void velum_press_clear(velum_context_t *c) {
    memset(&c->press, 0, sizeof c->press);
}

/* Forgets the current scroll gesture: focus-follow may resume and any held band is dropped.
 * The spring target itself is left alone, so an in-flight return can finish. */
void velum_scroll_gesture_end(velum_context_t *c) {
    c->wheel_mode = 0;
    c->scroll_band = 0.0f;
    c->wheel_end = 0;
    c->wheel_live = 0;
    c->wheel_last_ns = 0;
    velum_spring_snap(&c->scroll_band_s, 0.0f);
}

/* ---------------------------------------------------------------------------------------------
 * Gamepad
 * ------------------------------------------------------------------------------------------- */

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
    const int32_t y = (pressed & VELUM_BTN_Y) != 0;
    const int32_t menu = (pressed & VELUM_BTN_MENU) != 0;

    /* Any gamepad action ends a wheel gesture; focus-follow may re-centre the list. */
    if (pressed) velum_scroll_gesture_end(c);

    if (c->state == VELUM_STATE_CLOSED) {
        if (menu) velum_open(c, now);
        return;
    }

    /* CLOSING_WAIT_RELEASE and OPENING swallow everything: this is the anti-leak window. */
    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;

    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);

    /* A surface that captures everything (the controller test) owns Menu too: it is the
     * surface whose whole job is to show the buttons, so Menu must not close the menu behind
     * it. This check has to come before the Menu branch below. */
    if (ops && ops->captures_menu) {
        if (ops->on_gamepad) ops->on_gamepad(c, now_btn, pressed, now);
        return;
    }

    if (menu) { velum_request_close(c, now); return; }

    if (ops) {
        if (ops->on_gamepad) ops->on_gamepad(c, now_btn, pressed, now);
        return;
    }

    /* Root list. */
    if (l1 || r1) {
        if (c->page_count > 1) {
            int32_t new_page = c->page + (r1 ? 1 : -1);
            if (new_page < 0) new_page = (int32_t)c->page_count - 1;
            if ((uint32_t)new_page >= c->page_count) new_page = 0;
            if (new_page != c->page) {
                /* The active page and the focus are separate: a category key leaves the rail
                 * action and pulls focus back into the new page's first row. */
                if (c->rail_focus) {
                    c->rail_focus = 0;
                    velum_spring_set(&c->rail_anim, 0.0f);
                }
                velum_switch_page(c, new_page, r1 ? 1 : -1);
                velum_sfx(c, VELUM_SFX_MOVE);
            }
        }
        return;
    }

    if (up || down) {
        int32_t n = velum_page_visible_focusable(c, (uint32_t)c->page);
        /* The rail action is the root focus order's last stop: Down past the last row reaches
         * it, Up returns to that row, and Down from it wraps to the first. */
        if (c->rail_set) {
            if (!c->rail_focus && down && (n <= 0 || c->item >= n - 1)) {
                c->rail_focus = 1;
                velum_spring_set(&c->rail_anim, 1.0f);
                velum_sfx(c, VELUM_SFX_MOVE);
                return;
            }
            if (c->rail_focus) {
                c->rail_focus = 0;
                velum_spring_set(&c->rail_anim, 0.0f);
                c->item = up ? (n > 0 ? n - 1 : 0) : 0;
                velum_sync_focus_spring(c, 0);
                velum_row_ticker_reset(c);
                velum_sfx(c, VELUM_SFX_MOVE);
                return;
            }
        }
        int32_t v = c->item + (down ? 1 : -1);
        if (v < 0) v = 0;
        if (v >= n) v = n - 1;
        if (v != c->item) {
            c->item = v;
            velum_sync_focus_spring(c, 0);
            velum_row_ticker_reset(c);
            velum_sfx(c, VELUM_SFX_MOVE);
        }
        return;
    }

    /* With the rail action focused, A opens its confirmation and every other control but Back
     * (which keeps its root meaning further below) is swallowed: the rows behind are not live.
     * Left/Right in particular are a no-op: a top-level action has no second-level page. */
    if (c->rail_focus) {
        if (a) {
            velum_open_rail_confirm(c);
            return;
        }
        if (!b) return;
    }

    velum_item_t *it = (velum_item_t *)velum_focused_item(c);

    /* Details are read-only, so a disabled row still shows them. Y comes before every value
     * action, but after the navigation branches above. */
    if (y) {
        velum_open_row_info(c, now);
        return;
    }
    if (!it) return;

    /* Shoulders at the root: section jump when the page has sections, one viewport otherwise.
     * A flat page that fits on screen keeps the old meaning for a PAGED_LIST row. */
    if (l2 || r2) {
        if (velum_page_has_sections(c, (uint32_t)c->page) ||
            c->page_total_h > c->page_view_h + 1.0f) {
            velum_jump_section_or_page(c, r2 ? 1 : -1);
        } else if (it->kind == VELUM_ITEM_PAGED_LIST && !it->disabled) {
            velum_step_item(c, it, r2 ? 1 : -1);
        }
        return;
    }

    if (left || right) {
        if (it->disabled) return;
        if (it->kind == VELUM_ITEM_ACTION_BAR) velum_action_bar_step(c, it, right ? 1 : -1);
        else if (it->kind != VELUM_ITEM_PICKER) velum_step_item(c, it, right ? 1 : -1);
        return;
    }

    if (x) {
        /* A strip's selection is a cursor, and a picker holds no value: X has nothing to reset. */
        if (it->kind != VELUM_ITEM_ACTION_BAR && it->kind != VELUM_ITEM_PICKER &&
            it->has_default && !it->disabled) {
            velum_value_set_user(c, it, it->default_value);
            velum_post_toast(c, velum_str(c, VELUM_STR_RESET_TOAST), 0, 1200);
            velum_sfx(c, VELUM_SFX_TICK);
        }
        return;
    }

    if (b) {
        if (c->page > 0) {
            velum_switch_page(c, 0, -1);
            velum_sfx(c, VELUM_SFX_BACK);
        }
        else velum_request_close(c, now);
        return;
    }

    if (a) {
        if (it->disabled) return;
        if (it->kind == VELUM_ITEM_DROPDOWN || it->kind == VELUM_ITEM_PAGED_LIST ||
            it->kind == VELUM_ITEM_PICKER) {
            velum_open_option_overlay(c, it);
        } else if (it->kind == VELUM_ITEM_SEGMENTED) {
            /* Only the collapsed form has something to open; a full pill strip is edited with
             * Left/Right per the truth table. */
            if (velum_row_select_form(c, it)) velum_open_option_overlay(c, it);
        } else if (it->kind == VELUM_ITEM_ROW) {
            if (it->confirm_title) {
                velum_open_confirm_modal(c, it);
            }
            else if (c->cfg.on_action && it->id) { velum_sfx(c, VELUM_SFX_CONFIRM); c->cfg.on_action(c->cfg.user, it->id); }
        } else if (it->kind == VELUM_ITEM_ACTION_BAR) {
            velum_action_bar_activate(c, it, it->value.i);
        } else {
            velum_step_item(c, it, 1);
        }
        return;
    }
    (void)now_btn;
}

void velum_input_handle_gamepad(velum_context_t *c, uint32_t now_btn, uint32_t pressed,
                                int64_t now_ns) {
    handle_input(c, now_btn, pressed, now_ns);
}

/* ---------------------------------------------------------------------------------------------
 * Pointer (DOWN locates, UP on the same target activates)
 * ------------------------------------------------------------------------------------------- */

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
        velum_value_set_user(c, it, nv);
        velum_sfx(c, VELUM_SFX_TICK);
    }
}

/* Outside a surface: overlay/modal behave like B (pop, keep the menu open); root closes. */
static void close_top_surface(velum_context_t *c, int64_t now) {
    if (c->overlay != VELUM_OVERLAY_NONE) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    } else {
        velum_request_close(c, now);
    }
}

/* A tap in the label area of a root row only focuses it. Every widget that carries a value
 * (switch, segmented, slider, dropdown/paged list) has its own control column, and activating
 * from the label too would turn a tap meant to focus or scroll into a value change. A plain ROW
 * has no control column, so the row itself is the button and its label keeps the A semantics;
 * a PICKER is the same button, and its tap opens the verb list. */
static void pointer_activate_row(velum_context_t *c, velum_item_t *it) {
    if (!it) return;
    if (!it->disabled && it->kind == VELUM_ITEM_PICKER) {   /* whole row: the command's button */
        velum_open_option_overlay(c, it);
        return;
    }
    if (it->disabled || it->kind != VELUM_ITEM_ROW) return;
    if (it->confirm_title) {
        velum_open_confirm_modal(c, it);
    } else if (c->cfg.on_action && it->id) {
        velum_sfx(c, VELUM_SFX_CONFIRM);
        c->cfg.on_action(c->cfg.user, it->id);
    }
}

static void pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    if (pr->surface == VELUM_SURFACE_ROOT) {
        if (pr->part == VELUM_ZONE_TAB) {
            if (pr->index >= 0 && pr->index < (int32_t)c->page_count && pr->index != c->page) {
                velum_switch_page(c, pr->index, pr->index > c->page ? 1 : -1);
                velum_sfx(c, VELUM_SFX_MOVE);
            }
            return;
        }
        if (pr->part == VELUM_ZONE_RAIL_ACTION) {
            velum_open_rail_confirm(c);
            return;
        }
        velum_item_t *it = velum_item_at(c, pr->item);
        /* Details open even on a disabled row: nothing here changes a value. The row focus
         * already landed on release, before this runs. */
        if (pr->part == VELUM_ZONE_INFO_BTN) {
            velum_open_row_info(c, c->now_ns);
            return;
        }
        if (!it || it->disabled) return;
        switch (pr->part) {
            case VELUM_ZONE_ACTION_BTN:
                velum_action_bar_activate(c, it, pr->index);
                break;
            case VELUM_ZONE_STEP_LEFT:
                velum_step_item(c, it, -1);
                break;
            case VELUM_ZONE_STEP_RIGHT:
                velum_step_item(c, it, 1);
                break;
            case VELUM_ZONE_STEP_VALUE:
            case VELUM_ZONE_LIST_OPENER:
                velum_open_option_overlay(c, it);
                break;
            case VELUM_ZONE_SWITCH:
                velum_step_item(c, it, 1);
                break;
            case VELUM_ZONE_SEG_CELL: {
                int32_t n = (int32_t)it->option_count;
                int32_t v = pr->index;
                if (v >= 0 && v < n && v != it->value.i) {
                    velum_value_t nv = it->value;
                    nv.i = v;
                    velum_value_set_user(c, it, nv);
                    velum_sfx(c, VELUM_SFX_TICK);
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

    /* Anything else belongs to the active surface, and only that surface may act on it. */
    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
    if (ops && ops->on_pointer_activate && (int32_t)ops->hit_surface == pr->surface)
        ops->on_pointer_activate(c, pr);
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

/* A tap applies the row focus on release, not on press: every press starts out ambiguous, and
 * when the gesture turns out to be a scroll the pill must stay where it was. A slider is the
 * one exception - its press is the drag, so it focuses at DOWN. */
static void pointer_focus_root_row(velum_context_t *c, int32_t focus) {
    if (focus < 0) return;
    /* The tap confirms a row, so the scroll gesture ends here, next to the focus it was
     * holding off. Ending it on the press instead would let focus-follow pull the list back
     * to the old focused row before the release ever moved focus. */
    velum_scroll_gesture_end(c);
    if (c->rail_focus) {
        c->rail_focus = 0;
        velum_spring_set(&c->rail_anim, 0.0f);
    }
    if (c->item != focus) {
        c->item = focus;
        velum_sync_focus_spring(c, 0);
        velum_row_ticker_reset(c);
    }
}

static void pointer_down(velum_context_t *c, const velum_pointer_t *p) {
    velum_hit_t hit = velum_hit_test(c, p->x, p->y);
    velum_press_clear(c);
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

    if (hit.surface != VELUM_SURFACE_ROOT) {
        const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
        if (ops && ops->on_pointer_down && (int32_t)ops->hit_surface == hit.surface)
            ops->on_pointer_down(c, &hit);
        return;
    }

    if (hit.part == VELUM_ZONE_TAB) return;   /* page changes on UP */
    /* A press inside a strip moves its cursor immediately, so the button under the finger is the
     * one that lights up and the one a release fires. */
    if (hit.part == VELUM_ZONE_ACTION_BTN)
        velum_action_bar_select(c, velum_item_at(c, hit.item), hit.index);
    if (hit.part == VELUM_ZONE_SLIDER_TRACK || hit.part == VELUM_ZONE_SLIDER_KNOB) {
        velum_item_t *it = velum_item_at(c, hit.item);
        const velum_zone_t *track = zone_find_track(c, hit.item);
        if (it && track) {
            /* The row focus is part of taking hold of the slider, so it lands here. */
            pointer_focus_root_row(c, hit.focus);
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
        velum_item_t *it = velum_item_at(c, c->press.drag_item);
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
    velum_press_clear(c);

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
    /* The release confirms a tap, so focus lands now. A press that became a scroll returned
     * above and leaves the pill on the row it had before the gesture. A tab carries a
     * placeholder focus, and switching pages places focus itself. */
    if (press.surface == VELUM_SURFACE_ROOT && press.part != VELUM_ZONE_TAB)
        pointer_focus_root_row(c, press.focus);
    pointer_activate(c, &press);
}

/* The wheel and the touch drag are the same overscroll behavior with different input: the
 * logical target is clamped first, then further travel accumulates into the same bounded band.
 * Wheel events keep arriving while momentum decays, so the band is held while they continue,
 * released once the stream idles, and same-direction momentum after the release stays
 * hard-clamped. A longer pause is a new gesture. */
static void handle_scroll(velum_context_t *c, const velum_pointer_t *p, int64_t now) {
    /* An active surface owns the wheel: a list ticker ignores it, the info modal scrolls. */
    if (c->overlay != VELUM_OVERLAY_NONE) {
        if (p->scroll_dy != 0.0f) {
            const velum_surface_ops_t *ops =
                velum_overlay_ops((velum_overlay_kind_t)c->overlay);
            if (ops && ops->on_scroll) ops->on_scroll(c, p->scroll_dy);
        }
        return;
    }
    if (p->scroll_dy == 0.0f) return;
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
}

void velum_input_handle_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now) {
    if (c->state == VELUM_STATE_CLOSING_WAIT_RELEASE || c->state == VELUM_STATE_CLOSED) return;
    /* The pill is the gamepad's cursor: a finger acts directly and a mouse carries its own
     * pointer, so neither draws the emphasis. The flip is chrome, not motion, so it needs one
     * repaint. */
    if (!c->pointer_input) { c->pointer_input = 1; c->chrome_dirty = 1; }
    if (p->kind == VELUM_POINTER_SCROLL) { handle_scroll(c, p, now); return; }
    if (p->kind == VELUM_POINTER_DOWN) pointer_down(c, p);
    else if (p->kind == VELUM_POINTER_MOVE) pointer_move(c, p);
    else if (p->kind == VELUM_POINTER_UP) pointer_up(c, p, now);
}

/* The band has its own slower spring: the wheel releases it after the idle delay, and a touch
 * release leaves the finger's last offset for the same spring to carry back. Ordinary
 * following keeps the responsive scroll spring. */
void velum_input_step_scroll(velum_context_t *c, float dt, int64_t now_ns) {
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
}

/* ---------------------------------------------------------------------------------------------
 * Public input entry points
 * ------------------------------------------------------------------------------------------- */

void velum_submit_gamepad(velum_context_t *c, const velum_gamepad_t *pad, int64_t now_ns) {
    if (!c || !pad) return;
    /* An older host declares a shorter struct: copy what it actually has and leave the rest at
     * zero, so the appended trigger fields read as "released" instead of as garbage. */
    velum_gamepad_t copy;
    velum_copy_struct(&copy, sizeof copy, pad, pad->struct_size);
    copy.struct_size = (uint32_t)sizeof copy;
    copy.lx = velum_clampf(copy.lx, -1.0f, 1.0f);
    copy.ly = velum_clampf(copy.ly, -1.0f, 1.0f);
    copy.rx = velum_clampf(copy.rx, -1.0f, 1.0f);
    copy.ry = velum_clampf(copy.ry, -1.0f, 1.0f);
    copy.lt = velum_clampf(copy.lt, 0.0f, 1.0f);
    copy.rt = velum_clampf(copy.rt, 0.0f, 1.0f);
    velum_mutex_lock(&c->inq.mu);
    c->inq.pad = copy;
    c->inq.pad_ns = now_ns;
    c->inq.pad_valid = 1;
    velum_mutex_unlock(&c->inq.mu);
}

void velum_submit_pointer(velum_context_t *c, const velum_pointer_t *p, int64_t now_ns) {
    if (!c || !p) return;
    /* Appended pointer fields read as zero for a host built against an older header. */
    velum_pointer_t copy;
    velum_copy_struct(&copy, sizeof copy, p, p->struct_size);
    copy.struct_size = (uint32_t)sizeof copy;
    velum_mutex_lock(&c->inq.mu);
    int32_t next = (c->inq.ptr_head + 1) % VELUM_MAX_PTR_EVENTS;
    if (next != c->inq.ptr_tail) {
        c->inq.ptr[c->inq.ptr_head] = copy;
        c->inq.ptr_head = next;
    }
    velum_mutex_unlock(&c->inq.mu);
    (void)now_ns;
}