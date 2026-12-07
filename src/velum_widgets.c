/* The closed widget set: switch, segmented control, the list-backed stepper and the slider.
 *
 * A schema item can only name one of these kinds, so this file is the whole extension surface
 * a host can reach. Every painter registers its own hit zones from the same rect it draws, so
 * pointer input and the gamepad truth table always agree about where a control is. */
#include "velum_draw.h"

#include <stdio.h>

void velum_paint_switch(velum_context_t *c, const velum_item_t *it, int32_t focus,
                        float x, float y, float w, float h, float on_t,
                        velum_color_t off_col, velum_color_t accent, float s) {
    float pill_h = h * 0.50f;
    if (pill_h > c->theme.switch_h * s) pill_h = c->theme.switch_h * s;
    float pill_w = pill_h * c->theme.switch_aspect;
    float px = x + w - pill_w, py = y + (h - pill_h) * 0.5f;
    float touch = VELUM_TOUCH_MIN_DP * s;
    float zh = pill_h > touch ? pill_h : touch;
    if (zh > h) zh = h;
    float zw = pill_w > touch ? pill_w : touch;
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, velum_item_index_of(c, it),
                   focus, 0, px + (pill_w - zw) * 0.5f, y + (h - zh) * 0.5f, zw, zh,
                   VELUM_ZONE_PRIO_PART);
    /* The track never reaches full `accent`: at the size a switch occupies, a saturated solid
     * pill outweighs the label it belongs to. 82% keeps the ON state unmistakable while letting
     * the panel show through, and the 1 dp edge gives the OFF state a silhouette on dark glass. */
    float t_on = velum_clampf(on_t, 0.0f, 1.0f);
    velum_color_t on_col = velum_color_mix(&off_col, &accent, 0.82f);
    velum_color_t bg = velum_color_mix(&off_col, &on_col, t_on);
    velum_color_t edge = velum_color_mix(&c->theme.hairline_strong, &accent, t_on);
    velum_cmd_t *tr = velum_cmd_push(c, VELUM_CMD_RECT);
    if (tr) {
        tr->x = px; tr->y = py; tr->w = pill_w; tr->h = pill_h;
        tr->radius = pill_h * 0.5f;
        tr->fill = bg;
        tr->fill2 = bg;
        velum_border(tr, edge, 1.0f * s);
    }
    /* The thumb is driven by the same spring as the track colour; the small overshoot of the
     * spring is clamped so the knob never leaves its own pill. */
    float inert = velum_clampf(on_t, -0.06f, 1.06f);
    float inset = pill_h * 0.125f;
    float knob = pill_h - inset * 2.0f;
    float travel = pill_w - knob - inset * 2.0f;
    velum_cmd_t *kb = velum_cmd_push(c, VELUM_CMD_RECT);
    if (kb) {
        kb->x = px + inset + travel * inert; kb->y = py + inset;
        kb->w = knob; kb->h = knob;
        kb->radius = knob * 0.5f;
        kb->fill = velum_control_thumb(&c->theme);
        kb->fill2 = kb->fill;
        /* A contact shadow, not a drop shadow: it only has to lift the thumb off the track. */
        kb->shadow = c->theme.bg_vignette;
        kb->shadow.a = 1.0f;
        kb->shadow_blur = 4.0f * s;
        kb->shadow_off = 1.0f * s;
        kb->shadow_alpha = c->theme.shadow_alpha * 0.75f;
    }
}

void velum_paint_segmented(velum_context_t *c, const velum_item_t *it, int32_t focus,
                           float x, float y, float w, float h, const velum_theme_t *t,
                           float s) {
    uint32_t n = it->option_count;
    if (!n) return;
    float ph = h * 0.58f;
    if (ph > t->segmented_h * s) ph = t->segmented_h * s;
    float py = y + (h - ph) * 0.5f;
    float inset = 3.0f * s;
    velum_rect_fill(c, x, py, w, ph, ph * 0.5f, t->surface_sunken);

    /* The pill glides between cells and the two labels it passes cross-fade, both driven by the
     * one spring, so a tap never teleports the selection. */
    float pos = velum_item_pos(c, it, (float)it->value.i);
    pos = velum_clampf(pos, 0.0f, (float)n - 1.0f);
    float cell = (w - inset * 2.0f) / (float)n;
    float bh = ph - inset * 2.0f;
    velum_cmd_t *pill = velum_cmd_push(c, VELUM_CMD_RECT);
    if (!pill) return;
    pill->x = x + inset + pos * cell;
    pill->y = py + inset;
    pill->w = cell;
    pill->h = bh;
    pill->radius = bh * 0.5f;
    pill->fill = t->surface_raised;
    pill->fill2 = t->surface_raised;
    velum_border(pill, t->hairline_strong, 1.0f * s);

    for (uint32_t i = 0; i < n; ++i) {
        float touch = VELUM_TOUCH_MIN_DP * s;
        float zc_h = bh > touch ? bh : touch;
        if (zc_h > h) zc_h = h;
        float zc_y = py + ph * 0.5f - zc_h * 0.5f;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL,
                       velum_item_index_of(c, it), focus, (int32_t)i,
                       x + inset + (float)i * cell, zc_y, cell, zc_h,
                       VELUM_ZONE_PRIO_PART);
        float prox = velum_clampf(1.0f - fabsf(pos - (float)i), 0.0f, 1.0f);
        velum_color_t col = velum_color_mix(&t->text_secondary, &t->text_primary, prox);
        float size = t->type_caption * s;
        velum_text(c, x + inset + (float)i * cell, py + ph * 0.5f - size * 0.52f, cell,
                   it->options[i], 2, col, 1);
    }
}

/* True when every option of a segmented control fits its equal cell with an inner pad. When it
 * is false the row renders as a select instead: options are never truncated. The 8 dp clearance
 * is a grid step; the cell math mirrors velum_paint_segmented exactly. */
int32_t velum_segmented_fits_pills(velum_context_t *c, const velum_item_t *it, float control_w,
                                   const velum_theme_t *t, float s) {
    uint32_t n = it->option_count;
    if (!n || !it->options) return 1;
    float inset = 3.0f * s;   /* the same inset velum_paint_segmented uses */
    float cell = (control_w - inset * 2.0f) / (float)n;
    if (cell <= 0.0f) return 0;
    float size = t->type_caption * s;
    for (uint32_t i = 0; i < n; ++i)
        if (velum_measure(c, it->options[i], 2, size) + 8.0f * s > cell) return 0;
    return 1;
}

/* The right column of a list-backed row: a stepper and a list entry. `‹` / `›` step to the
 * previous/next option and `▾` opens the whole list with A. Shared by DROPDOWN, PAGED_LIST and a
 * collapsed SEGMENTED row so the three read as one control.
 *
 * Focus is shown by emphasis, never by moving the value: `▾` keeps one reserved slot and is always
 * drawn, turning accent on the focused row. Step arrows appear only while focused (and only where
 * a step exists), but their slots are always reserved, so the value never shifts sideways when
 * focus or the value changes. The thin glyphs take the title tier — one whole step above the
 * body-sized value — so they read clearly in a 16 dp slot. */
void velum_paint_select_value(velum_context_t *c,
                              const velum_item_t *it, float x, float y, float w, float h,
                              float body, const velum_theme_t *t, float s, int32_t focused,
                              int32_t disabled, int32_t focus_index) {
    uint32_t n = it->option_count;
    int32_t v = it->value.i;
    const char *cur = (v >= 0 && (uint32_t)v < n) ? it->options[v] : "";
    velum_color_t value_col = disabled ? t->text_disabled : t->text_secondary;
    float ty_body = y + h * 0.5f - body * 0.52f;

    /* A single option has nothing to step through and nothing to open. */
    if (n <= 1) {
        velum_text(c, x, ty_body, w, cur, 1, value_col, 2);
        return;
    }

    float arrow_w = 16.0f * s;
    float chev_w = 16.0f * s;
    float gap = 4.0f * s;
    float value_x = x + arrow_w + gap;
    float value_w = w - (arrow_w * 2.0f + chev_w + gap * 3.0f);
    if (value_w < 0.0f) value_w = 0.0f;
    float rx = x + arrow_w + gap + value_w + gap;
    float title_px = t->type_title * s;
    float ty_mark = y + h * 0.5f - title_px * 0.52f;

    /* Same rects as the glyphs below: the value window, the list opener, and (while focused and
     * available) the two step slots. */
    int32_t item = velum_item_index_of(c, it);
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, item, focus_index, -1,
                   value_x, y, value_w, h, VELUM_ZONE_PRIO_PART);
    {
        /* The opener extends into the row's right padding so its target is also 24 dp; the
         * value window beside it is already the primary touch target. */
        float owe = chev_w > VELUM_STEP_TARGET_DP * s ? chev_w : VELUM_STEP_TARGET_DP * s;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_LIST_OPENER, item, focus_index, -1,
                       x + w - chev_w, y, owe, h, VELUM_ZONE_PRIO_PART);
    }
    if (focused && v > 0) {
        float touch = VELUM_STEP_TARGET_DP * s;
        float zw = arrow_w > touch ? arrow_w : touch;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, item, focus_index, -1,
                       x + arrow_w * 0.5f - zw * 0.5f, y, zw, h, VELUM_ZONE_PRIO_PART);
    }
    if (focused && v < (int32_t)n - 1) {
        float touch = VELUM_STEP_TARGET_DP * s;
        float zw = arrow_w > touch ? arrow_w : touch;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, item, focus_index, -1,
                       rx + arrow_w * 0.5f - zw * 0.5f, y, zw, h, VELUM_ZONE_PRIO_PART);
    }

    /* The value is centred between two permanent arrow slots; an overlong option is ellipsised
     * by velum_text() rather than shrinking the type, unless it is the focused row: that value
     * dwells and then scrolls inside the same column (the full text also lives in the overlay). */
    int32_t ticking = 0;
    if (focused && !disabled) {
        float full_w = velum_measure(c, cur, 1, body);
        if (full_w > value_w + 0.5f) {
            c->row_ticker_pending = 1;
            float elapsed = (float)(c->now_ns - c->row_ticker_start_ns) / 1e9f;
            if (elapsed < 0.0f) elapsed = 0.0f;
            if (elapsed >= t->ticker_delay) {
                float gap_px = t->ticker_gap * s;
                float span = full_w + gap_px;
                float off = span > 0.0f
                                ? fmodf((elapsed - t->ticker_delay) * t->ticker_speed * s, span)
                                : 0.0f;
                if (off < 0.0f) off = 0.0f;
                c->row_ticker_active = 1;
                velum_clip_push(c, value_x, y, value_w, h);
                velum_text(c, value_x - off, ty_body, full_w + 1.0f, cur, 1, value_col, 0);
                velum_text(c, value_x - off + span, ty_body, full_w + 1.0f, cur, 1, value_col, 0);
                /* The pop restores the content viewport on its own now that the backends keep a
                 * real clip stack; no manual re-push is needed. */
                velum_clip_pop(c);
                ticking = 1;
            } else {
                c->row_ticker_active = 0;
            }
        }
    }
    if (!ticking)
        velum_text(c, value_x, ty_body, value_w, cur, 1, value_col, 1);

    velum_color_t arrow_col = disabled ? t->text_disabled : t->accent;
    if (focused && v > 0)
        velum_text(c, x, ty_mark, arrow_w, "\xE2\x80\xB9", 0, arrow_col, 1);          /* ‹ */
    if (focused && v < (int32_t)n - 1) {
        velum_text(c, rx, ty_mark, arrow_w, "\xE2\x80\xBA", 0, arrow_col, 1);        /* › */
    }

    /* The list entry is always true, so its marker is always present: accent when focused,
     * secondary at rest, disabled when the row is unavailable. */
    velum_color_t chev_col = disabled ? t->text_disabled
                                      : (focused ? t->accent : t->text_secondary);
    velum_text(c, x + w - chev_w, ty_mark, chev_w, "\xE2\x96\xBE", 0, chev_col, 1);   /* ▾ */
}

void velum_paint_slider(velum_context_t *c, const velum_item_t *it, int32_t focus,
                        float x, float y, float w, float h, const velum_theme_t *t, float s) {
    float value_w = t->slider_value_w * s;
    float track_w = w - value_w - t->button_gap * s;
    if (track_w < 40.0f * s) track_w = 40.0f * s;
    float th = t->slider_track_h * s;
    float tx = x, ty = y + (h - th) * 0.5f;
    velum_rect_fill(c, tx, ty, track_w, th, th * 0.5f, t->surface_sunken);

    float span = it->max_f - it->min_f;
    float def = span > 0.0f ? (it->value.f - it->min_f) / span : 0.0f;
    float f = velum_clampf(velum_item_pos(c, it, def), 0.0f, 1.0f);
    if (f > 0.0f) velum_rect_fill(c, tx, ty, track_w * f, th, th * 0.5f, t->accent);

    float kr = t->slider_knob * s;
    if (kr > h * 0.19f) kr = h * 0.19f;
    float kx = tx + track_w * f - kr, ky = ty + th * 0.5f - kr;
    float touch = VELUM_TOUCH_MIN_DP * s;
    int32_t item = velum_item_index_of(c, it);
    float tzh = th > touch ? th : touch;
    if (tzh > h) tzh = h;
    float kzh = kr * 2.0f > touch ? kr * 2.0f : touch;
    if (kzh > h) kzh = h;
    float kcx = kx + kr, kcy = ky + kr;
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_TRACK, item, focus, -1,
                   tx, ty + th * 0.5f - tzh * 0.5f, track_w, tzh, VELUM_ZONE_PRIO_PART);
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_KNOB, item, focus, -1,
                   kcx - kzh * 0.5f, kcy - kzh * 0.5f, kzh, kzh, VELUM_ZONE_PRIO_PART + 1);
    {
        /* The knob is a control, not a glyph: on a light theme it needs its own ink, and a rim
         * so a porcelain knob still reads against a pale track. At the zero value these tokens
         * keep the dark presets exactly as they were: `text_primary`, no border, no shadow. */
        velum_cmd_t *kb = velum_cmd_push(c, VELUM_CMD_RECT);
        if (kb) {
            kb->x = kx; kb->y = ky; kb->w = kr * 2.0f; kb->h = kr * 2.0f; kb->radius = kr;
            kb->fill = velum_control_thumb(t);
            kb->fill2 = kb->fill;
            if (t->control_thumb.a > 0.0f) {
                velum_border(kb, t->accent, 1.5f * s);
                kb->shadow = t->bg_vignette;
                kb->shadow.a = 1.0f;
                kb->shadow_blur = 4.0f * s;
                kb->shadow_off = 1.0f * s;
                kb->shadow_alpha = t->shadow_alpha * 0.75f;
            }
        }
    }

    char buf[32];
    snprintf(buf, sizeof buf, "%d", (int)(it->value.f + 0.5f));
    velum_text(c, tx + track_w + t->button_gap * s, y + h * 0.5f - t->type_caption * s * 0.52f,
               value_w, buf, 2, t->text_secondary, 2);
}
/* A strip of 1-4 verbs on one row. The strip is a single focus stop: the item owns the focus
 * ring, and Left/Right (or a tap on a button) moves the cursor inside it, shown only by emphasis.
 *
 * A button is a control in its own right, so it keeps a real edge at rest. Its emphasis is the
 * accent (or `danger` for a destructive verb) growing from the outline inwards as the cursor
 * arrives, which is the same grammar as the segmented pill: nothing moves, only weight.
 * `label` is not drawn here: a strip is a verb row, and any heading above it is a static item. */
float velum_paint_action_bar(velum_context_t *c, const velum_item_t *it, float x, float y,
                             float w, const velum_theme_t *t, float s, int32_t focused,
                             int32_t focus_index) {
    float bh = t->button_h * s;
    uint32_t n = it->action_count;
    if (n > VELUM_ACTION_BAR_MAX) n = VELUM_ACTION_BAR_MAX;
    if (!n || !it->actions) return bh;

    float gap = t->button_gap * s;
    float bw = (w - gap * (float)(n - 1)) / (float)n;
    if (bw <= 0.0f) return bh;
    float pos = velum_clampf(velum_item_pos(c, it, (float)it->value.i), 0.0f, (float)n - 1.0f);
    /* One button can afford the body tier; three or four share the row and take the caption. */
    int32_t tier = (n == 1) ? 1 : 2;
    float tsize = (tier == 1 ? t->type_body : t->type_caption) * s;
    float inset = t->button_gap * s * 0.5f;
    int32_t item = velum_item_index_of(c, it);

    for (uint32_t i = 0; i < n; ++i) {
        const velum_action_btn_t *btn = &it->actions[i];
        float bx = x + (float)i * (bw + gap);
        /* Registered even while disabled: the zone is how a tap is refused, and a strip whose
         * buttons vanished from hit testing would look like it had a hole in it. */
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, item, focus_index,
                       (int32_t)i, bx, y, bw, bh, VELUM_ZONE_PRIO_PART);

        int32_t dis = it->disabled || btn->disabled;
        float prox = (focused && !dis)
                         ? velum_clampf(1.0f - fabsf(pos - (float)i), 0.0f, 1.0f)
                         : 0.0f;
        velum_color_t fill, edge, ink;
        if (dis) {
            fill = t->surface_sunken;
            edge = t->hairline;
            ink = t->text_disabled;
        } else if (btn->destructive) {
            fill = velum_color_mix(&t->surface_sunken, &t->danger, 0.10f + 0.14f * prox);
            edge = velum_color_mix(&t->hairline_strong, &t->danger, 0.55f + 0.45f * prox);
            ink = velum_color_mix(&t->danger, &t->text_primary, prox);
        } else {
            fill = velum_color_mix(&t->surface_raised, &t->accent_soft, prox);
            edge = velum_color_mix(&t->hairline_strong, &t->accent, prox);
            ink = t->text_primary;
        }

        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (!k) continue;
        k->x = bx; k->y = y; k->w = bw; k->h = bh;
        k->radius = t->radius_row * s;
        k->fill = fill;
        k->fill2 = fill;
        /* The border thickens with the same progress the fill uses, so a focused button reads as
         * pressed in rather than merely tinted. */
        velum_border(k, edge, (1.0f + 0.5f * prox) * s);

        velum_text(c, bx + inset, y + bh * 0.5f - tsize * 0.52f, bw - inset * 2.0f,
                   btn->label, tier, ink, 1);
    }
    return bh;
}