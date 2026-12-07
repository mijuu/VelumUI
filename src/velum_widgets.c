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
    velum_color_t bg = velum_color_mix(&off_col, &accent, velum_clampf(on_t, 0.0f, 1.0f));
    velum_rect_fill(c, px, py, pill_w, pill_h, pill_h * 0.5f, bg);
    /* The thumb is driven by the same spring as the track colour; the small overshoot of the
     * spring is clamped so the knob never leaves its own pill. */
    float inert = velum_clampf(on_t, -0.06f, 1.06f);
    float inset = pill_h * 0.11f;
    float knob = pill_h - inset * 2.0f;
    float travel = pill_w - knob - inset * 2.0f;
    velum_rect_fill(c, px + inset + travel * inert, py + inset, knob, knob, knob * 0.5f,
                    c->theme.text_primary);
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
void velum_paint_select_value(velum_context_t *c, const velum_layout_t *L,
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
                velum_clip_pop(c);
                velum_clip_content_push(c, L, t);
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
    velum_rect_fill(c, kx, ky, kr * 2.0f, kr * 2.0f, kr, t->text_primary);

    char buf[32];
    snprintf(buf, sizeof buf, "%d", (int)(it->value.f + 0.5f));
    velum_text(c, tx + track_w + t->button_gap * s, y + h * 0.5f - t->type_caption * s * 0.52f,
               value_w, buf, 2, t->text_secondary, 2);
}