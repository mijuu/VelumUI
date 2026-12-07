/* Layout and draw-list emission. The only place that knows about geometry.
 *
 * Every number comes from the theme (already scaled by the user's factor) multiplied by this
 * frame's ui_scale. Nothing here may invent a constant: the grid and the type ramp live in
 * docs/DESIGN_SPEC.md. */
#include "velum_internal.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct layout_t {
    float W, H;          /* display pixels */
    float s;             /* ui_scale: dp -> px */
    float ins_l, ins_t, ins_r, ins_b;
    float x, y, w, h;    /* panel rect */
    float content_x, content_y, content_w, content_h;
    float scroll;        /* realized scroll offset, px */
} layout_t;

/* ------------------------------------------------------------------------------------------ */
/* Draw list primitives                                                                        */

static void cmd_reset(velum_context_t *c) {
    c->cmd_n = 0;
    c->row_n = 0;
    c->tab_n = 0;
    c->zone_n = 0;
    c->text_arena_used = 0;
}

static velum_cmd_t *cmd_push(velum_context_t *c, int32_t kind) {
    if (c->cmd_n >= VELUM_MAX_CMDS) return NULL;
    velum_cmd_t *k = &c->cmds[c->cmd_n++];
    memset(k, 0, sizeof *k);
    k->kind = kind;
    return k;
}

static void rect_fill(velum_context_t *c, float x, float y, float w, float h, float r,
                      velum_color_t fill) {
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = x; k->y = y; k->w = w; k->h = h; k->radius = r;
    k->fill = fill; k->fill2 = fill;
}

static void shadow(velum_cmd_t *k, const velum_theme_t *t, float s, float strength) {
    k->shadow.r = t->bg_vignette.r;
    k->shadow.g = t->bg_vignette.g;
    k->shadow.b = t->bg_vignette.b;
    k->shadow.a = 1.0f;
    k->shadow_blur = t->shadow_blur * s;
    k->shadow_off = t->shadow_offset_y * s;
    k->shadow_alpha = t->shadow_alpha * strength;
}

static void border(velum_cmd_t *k, velum_color_t col, float w) {
    k->border = col;
    k->border_w = w;
}

static void text(velum_context_t *c, float x, float y, float max_w, const char *s,
                 int32_t tier, velum_color_t col, int32_t align) {
    if (!s || !*s) return;
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_TEXT);
    if (!k) return;
    k->x = x; k->y = y; k->max_w = max_w;
    /* A value or a page counter is formatted on this stack frame, so keep short strings here. */
    size_t n = strlen(s);
    if (n < sizeof k->text_inline) {
        memcpy(k->text_inline, s, n + 1);
        k->text = k->text_inline;
    } else if (c->text_arena_used + n + 1u <= sizeof c->text_arena) {
        char *dst = c->text_arena + c->text_arena_used;
        memcpy(dst, s, n + 1);
        c->text_arena_used += (uint32_t)(n + 1u);
        k->text = dst;
    } else {
        /* The arena is exhausted: truncate into the inline slot instead of keeping a pointer to
         * a caller's stack buffer that dies before the backend walks the list. A shorter line on
         * an already-overflowing frame beats a dangling pointer. */
        size_t keep = sizeof k->text_inline - 1u;
        while (keep > 0 && ((unsigned char)s[keep] & 0xC0u) == 0x80u) --keep;
        memcpy(k->text_inline, s, keep);
        k->text_inline[keep] = 0;
        k->text = k->text_inline;
    }
    k->tier = tier;
    k->fill = col;
    k->align = align;
    k->size = (tier == 0 ? c->theme.type_title : tier == 1 ? c->theme.type_body
                                                          : c->theme.type_caption) * c->ui_scale;
}

static void clip_push(velum_context_t *c, float x, float y, float w, float h) {
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_CLIP);
    if (!k) return;
    k->x = x; k->y = y; k->w = w; k->h = h;
}

static void clip_pop(velum_context_t *c) {
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_CLIP);
    if (!k) return;
    k->h = -1.0f;   /* the pop marker */
}

/* The backend has one scissor, so a pop returns to the whole target. The content viewport clip
 * is pushed once around draw_rows; a nested clip (the row ticker's value window) must restore it
 * before the next row is drawn. */
static void clip_content_push(velum_context_t *c, const layout_t *L, const velum_theme_t *t) {
    float s = L->s;
    float clip_pad = (t->focus_pad_y + t->glow_width) * s;
    clip_push(c, L->content_x - 10.0f * s, L->content_y - clip_pad,
              L->content_w + 20.0f * s, L->content_h + clip_pad * 2.0f);
}

/* Applies one animated transform to the commands emitted since `from`.
 *
 * Text keeps its measured `size` and `max_w`: only the glyph quads and the advances are scaled,
 * so an animating label never re-runs its ellipsis or churns the glyph atlas mid-flight. A clip
 * with a height is the viewport and moves only when the caller scales it too (a pop is never
 * touched). An identity transform writes nothing, so a settled frame is byte-identical to the
 * one before animation existed. */
static void cmds_transform(velum_context_t *c, int32_t from, float cx, float cy, float scale,
                           float dx, float dy, float alpha, int32_t scale_clips) {
    if (from < 0) from = 0;
    if (scale <= 0.0f) scale = 1.0f;
    if (alpha < 0.0f) alpha = 0.0f;
    if (scale == 1.0f && dx == 0.0f && dy == 0.0f && alpha >= 1.0f) return;

    for (int32_t i = from; i < c->cmd_n; ++i) {
        velum_cmd_t *k = &c->cmds[i];
        switch (k->kind) {
            case VELUM_CMD_RECT:
                k->x = cx + (k->x - cx) * scale + dx;
                k->y = cy + (k->y - cy) * scale + dy;
                k->w *= scale;
                k->h *= scale;
                k->radius *= scale;
                k->border_w *= scale;
                k->shadow_blur *= scale;
                k->shadow_off *= scale;
                k->fill.a *= alpha;
                k->fill2.a *= alpha;
                k->border.a *= alpha;
                k->shadow_alpha *= alpha;
                break;
            case VELUM_CMD_TEXT:
                k->x = cx + (k->x - cx) * scale + dx;
                k->y = cy + (k->y - cy) * scale + dy;
                k->scale = (k->scale > 0.0f ? k->scale : 1.0f) * scale;
                k->fill.a *= alpha;
                break;
            case VELUM_CMD_CLIP:
                if (k->h >= 0.0f && scale_clips) {
                    k->x = cx + (k->x - cx) * scale + dx;
                    k->y = cy + (k->y - cy) * scale + dy;
                    k->w *= scale;
                    k->h *= scale;
                }
                break;
            default:
                break;
        }
    }
}

/* Hit zones are built from the same rectangles the draw list uses. A row-level rect has a low
 * priority; a sub-control inside it wins. */
#define VELUM_ZONE_PRIO_ROW  10
#define VELUM_ZONE_PRIO_PART 20
/* Platform touch minima (spec §10). Not theme tokens: every theme gets a usable target. */
#define VELUM_TOUCH_MIN_DP    44.0f
#define VELUM_STEP_TARGET_DP  24.0f

static void zone_add(velum_context_t *c, int32_t surface, int32_t part, int32_t item,
                     int32_t focus, int32_t index, float x, float y, float w, float h,
                     int32_t priority) {
    if (c->zone_n >= VELUM_MAX_ZONES) return;
    velum_zone_t *z = &c->zones[c->zone_n++];
    z->surface = surface;
    z->part = part;
    z->item = item;
    z->focus = focus;
    z->index = index;
    z->x = x; z->y = y; z->w = w; z->h = h;
    z->priority = priority;
}

static int32_t item_index_of(const velum_context_t *c, const velum_item_t *it) {
    return (int32_t)(it - c->items);
}

/* ------------------------------------------------------------------------------------------ */
/* Helpers                                                                                     */

static float scale_for(uint32_t h, const velum_config_t *cfg) {
    float s = h > 0 ? (float)h / 720.0f : 1.0f;
    if (s < 0.85f) s = 0.85f;
    if (s > 2.5f) s = 2.5f;
    if (cfg->user_scale > 0.0f) s *= cfg->user_scale;
    return s;
}

static float dp(const layout_t *L) { return L->s; }

static const velum_item_t *visible_item(const velum_context_t *c, int32_t page, int32_t index) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)page, &first, &count);
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!it->focusable || !velum_item_visible(c, it)) continue;
        if (k == index) return it;
        ++k;
    }
    return NULL;
}

static float measure(velum_context_t *c, const char *s, int32_t tier, float size_px) {
    if (c->be.measure) {
        float m = c->be.measure(c->be.impl, s, tier, size_px);
        if (m > 0.0f) return m;
    }
    return velum_text_estimate(s, size_px);
}

/* A widget's animated position: 0..1 for a switch or slider, an option index for a segmented
 * control. `fallback` is the settled value, used before the spring exists. */
static float item_pos(const velum_context_t *c, const velum_item_t *it, float fallback) {
    if (!c->item_springs || !it || it < c->items || it >= c->items + c->item_total)
        return fallback;
    return c->item_springs[it - c->items].x;
}

/* Tab text and sidebar labels carry focus by colour, so they cross-fade with the indicator
 * instead of flipping a frame ahead of it. */
static float near_t(const velum_spring_t *s, int32_t index) {
    float d = fabsf(s->x - (float)index);
    return velum_clampf(1.0f - d, 0.0f, 1.0f);
}

/* ------------------------------------------------------------------------------------------ */
/* Widgets                                                                                     */

static void paint_switch(velum_context_t *c, const velum_item_t *it, int32_t focus,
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
    zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, item_index_of(c, it), focus, 0,
             px + (pill_w - zw) * 0.5f, y + (h - zh) * 0.5f, zw, zh,
             VELUM_ZONE_PRIO_PART);
    velum_color_t bg = velum_color_mix(&off_col, &accent, velum_clampf(on_t, 0.0f, 1.0f));
    rect_fill(c, px, py, pill_w, pill_h, pill_h * 0.5f, bg);
    /* The thumb is driven by the same spring as the track colour; the small overshoot of the
     * spring is clamped so the knob never leaves its own pill. */
    float inert = velum_clampf(on_t, -0.06f, 1.06f);
    float inset = pill_h * 0.11f;
    float knob = pill_h - inset * 2.0f;
    float travel = pill_w - knob - inset * 2.0f;
    rect_fill(c, px + inset + travel * inert, py + inset, knob, knob, knob * 0.5f,
              c->theme.text_primary);
}

static void paint_segmented(velum_context_t *c, const velum_item_t *it, int32_t focus,
                            float x, float y, float w, float h, const velum_theme_t *t,
                            float s) {
    uint32_t n = it->option_count;
    if (!n) return;
    float ph = h * 0.58f;
    if (ph > t->segmented_h * s) ph = t->segmented_h * s;
    float py = y + (h - ph) * 0.5f;
    float inset = 3.0f * s;
    rect_fill(c, x, py, w, ph, ph * 0.5f, t->surface_sunken);

    /* The pill glides between cells and the two labels it passes cross-fade, both driven by the
     * one spring, so a tap never teleports the selection. */
    float pos = item_pos(c, it, (float)it->value.i);
    pos = velum_clampf(pos, 0.0f, (float)n - 1.0f);
    float cell = (w - inset * 2.0f) / (float)n;
    float bh = ph - inset * 2.0f;
    velum_cmd_t *pill = cmd_push(c, VELUM_CMD_RECT);
    if (!pill) return;
    pill->x = x + inset + pos * cell;
    pill->y = py + inset;
    pill->w = cell;
    pill->h = bh;
    pill->radius = bh * 0.5f;
    pill->fill = t->surface_raised;
    pill->fill2 = t->surface_raised;
    border(pill, t->hairline_strong, 1.0f * s);

    for (uint32_t i = 0; i < n; ++i) {
        float touch = VELUM_TOUCH_MIN_DP * s;
        float zc_h = bh > touch ? bh : touch;
        if (zc_h > h) zc_h = h;
        float zc_y = py + ph * 0.5f - zc_h * 0.5f;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL, item_index_of(c, it), focus,
                 (int32_t)i, x + inset + (float)i * cell, zc_y, cell, zc_h,
                 VELUM_ZONE_PRIO_PART);
        float prox = velum_clampf(1.0f - fabsf(pos - (float)i), 0.0f, 1.0f);
        velum_color_t col = velum_color_mix(&t->text_secondary, &t->text_primary, prox);
        float size = t->type_caption * s;
        text(c, x + inset + (float)i * cell, py + ph * 0.5f - size * 0.52f, cell,
             it->options[i], 2, col, 1);
    }
}

/* True when every option of a segmented control fits its equal cell with an inner pad. When it
 * is false the row renders as a select instead: options are never truncated. The 8 dp clearance
 * is a grid step; the cell math mirrors paint_segmented exactly. */
static int32_t segmented_fits_pills(velum_context_t *c, const velum_item_t *it, float control_w,
                                    const velum_theme_t *t, float s) {
    uint32_t n = it->option_count;
    if (!n || !it->options) return 1;
    float inset = 3.0f * s;   /* the same inset paint_segmented uses */
    float cell = (control_w - inset * 2.0f) / (float)n;
    if (cell <= 0.0f) return 0;
    float size = t->type_caption * s;
    for (uint32_t i = 0; i < n; ++i)
        if (measure(c, it->options[i], 2, size) + 8.0f * s > cell) return 0;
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
static void paint_select_value(velum_context_t *c, const layout_t *L, const velum_item_t *it,
                               float x, float y, float w, float h, float body,
                               const velum_theme_t *t, float s, int32_t focused,
                               int32_t disabled, int32_t focus_index) {
    uint32_t n = it->option_count;
    int32_t v = it->value.i;
    const char *cur = (v >= 0 && (uint32_t)v < n) ? it->options[v] : "";
    velum_color_t value_col = disabled ? t->text_disabled : t->text_secondary;
    float ty_body = y + h * 0.5f - body * 0.52f;

    /* A single option has nothing to step through and nothing to open. */
    if (n <= 1) {
        text(c, x, ty_body, w, cur, 1, value_col, 2);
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
    int32_t item = item_index_of(c, it);
    zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, item, focus_index, -1,
             value_x, y, value_w, h, VELUM_ZONE_PRIO_PART);
    {
        /* The opener extends into the row's right padding so its target is also 24 dp; the
         * value window beside it is already the primary touch target. */
        float owe = chev_w > VELUM_STEP_TARGET_DP * s ? chev_w : VELUM_STEP_TARGET_DP * s;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_LIST_OPENER, item, focus_index, -1,
                 x + w - chev_w, y, owe, h, VELUM_ZONE_PRIO_PART);
    }
    if (focused && v > 0) {
        float touch = VELUM_STEP_TARGET_DP * s;
        float zw = arrow_w > touch ? arrow_w : touch;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, item, focus_index, -1,
                 x + arrow_w * 0.5f - zw * 0.5f, y, zw, h, VELUM_ZONE_PRIO_PART);
    }
    if (focused && v < (int32_t)n - 1) {
        float touch = VELUM_STEP_TARGET_DP * s;
        float zw = arrow_w > touch ? arrow_w : touch;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, item, focus_index, -1,
                 rx + arrow_w * 0.5f - zw * 0.5f, y, zw, h, VELUM_ZONE_PRIO_PART);
    }

    /* The value is centred between two permanent arrow slots; an overlong option is ellipsised
     * by text() rather than shrinking the type, unless it is the focused row: that value dwells
     * and then scrolls inside the same column (the full text also lives in the overlay). */
    int32_t ticking = 0;
    if (focused && !disabled) {
        float full_w = measure(c, cur, 1, body);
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
                clip_push(c, value_x, y, value_w, h);
                text(c, value_x - off, ty_body, full_w + 1.0f, cur, 1, value_col, 0);
                text(c, value_x - off + span, ty_body, full_w + 1.0f, cur, 1, value_col, 0);
                clip_pop(c);
                clip_content_push(c, L, t);
                ticking = 1;
            } else {
                c->row_ticker_active = 0;
            }
        }
    }
    if (!ticking)
        text(c, value_x, ty_body, value_w, cur, 1, value_col, 1);

    velum_color_t arrow_col = disabled ? t->text_disabled : t->accent;
    if (focused && v > 0)
        text(c, x, ty_mark, arrow_w, "\xE2\x80\xB9", 0, arrow_col, 1);          /* ‹ */
    if (focused && v < (int32_t)n - 1) {
        text(c, rx, ty_mark, arrow_w, "\xE2\x80\xBA", 0, arrow_col, 1);        /* › */
    }

    /* The list entry is always true, so its marker is always present: accent when focused,
     * secondary at rest, disabled when the row is unavailable. */
    velum_color_t chev_col = disabled ? t->text_disabled
                                      : (focused ? t->accent : t->text_secondary);
    text(c, x + w - chev_w, ty_mark, chev_w, "\xE2\x96\xBE", 0, chev_col, 1);   /* ▾ */
}

static void paint_slider(velum_context_t *c, const velum_item_t *it, int32_t focus,
                         float x, float y, float w, float h, const velum_theme_t *t, float s) {
    float value_w = t->slider_value_w * s;
    float track_w = w - value_w - t->button_gap * s;
    if (track_w < 40.0f * s) track_w = 40.0f * s;
    float th = t->slider_track_h * s;
    float tx = x, ty = y + (h - th) * 0.5f;
    rect_fill(c, tx, ty, track_w, th, th * 0.5f, t->surface_sunken);

    float span = it->max_f - it->min_f;
    float def = span > 0.0f ? (it->value.f - it->min_f) / span : 0.0f;
    float f = velum_clampf(item_pos(c, it, def), 0.0f, 1.0f);
    if (f > 0.0f) rect_fill(c, tx, ty, track_w * f, th, th * 0.5f, t->accent);

    float kr = t->slider_knob * s;
    if (kr > h * 0.19f) kr = h * 0.19f;
    float kx = tx + track_w * f - kr, ky = ty + th * 0.5f - kr;
    float touch = VELUM_TOUCH_MIN_DP * s;
    int32_t item = item_index_of(c, it);
    float tzh = th > touch ? th : touch;
    if (tzh > h) tzh = h;
    float kzh = kr * 2.0f > touch ? kr * 2.0f : touch;
    if (kzh > h) kzh = h;
    float kcx = kx + kr, kcy = ky + kr;
    zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_TRACK, item, focus, -1,
             tx, ty + th * 0.5f - tzh * 0.5f, track_w, tzh, VELUM_ZONE_PRIO_PART);
    zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_KNOB, item, focus, -1,
             kcx - kzh * 0.5f, kcy - kzh * 0.5f, kzh, kzh, VELUM_ZONE_PRIO_PART + 1);
    rect_fill(c, kx, ky, kr * 2.0f, kr * 2.0f, kr, t->text_primary);

    char buf[32];
    snprintf(buf, sizeof buf, "%d", (int)(it->value.f + 0.5f));
    text(c, tx + track_w + t->button_gap * s, y + h * 0.5f - t->type_caption * s * 0.52f,
         value_w, buf, 2, t->text_secondary, 2);
}

/* ------------------------------------------------------------------------------------------ */
/* Chrome                                                                                      */

/* Returns the end of the line that starts at `p`, breaking on a space or a CJK boundary. It
 * never returns `p`, so the caller always advances. Does not draw. */
static const char *paragraph_line_end(velum_context_t *c, const char *p, float max_w,
                                      int32_t tier, float size) {
    const char *last_break = NULL;
    const char *q = p;

    while (*q && *q != '\n') {
        const unsigned char *u = (const unsigned char *)q;
        uint32_t cp;
        int n = 1;
        if (u[0] < 0x80u) cp = u[0];
        else if ((u[0] & 0xE0u) == 0xC0u) { cp = ((uint32_t)(u[0] & 0x1Fu) << 6) | (u[1] & 0x3Fu); n = 2; }
        else if ((u[0] & 0xF0u) == 0xE0u) {
            cp = ((uint32_t)(u[0] & 0x0Fu) << 12) | ((uint32_t)(u[1] & 0x3Fu) << 6) | (u[2] & 0x3Fu); n = 3;
        } else {
            cp = ((uint32_t)(u[0] & 0x07u) << 18) | ((uint32_t)(u[1] & 0x3Fu) << 12) |
                 ((uint32_t)(u[2] & 0x3Fu) << 6) | (u[3] & 0x3Fu); n = 4;
        }

        /* Measure the candidate line *including* this codepoint before committing to it, so a
         * break never leaves an overflowing glyph on the line. */
        char tmp[512];
        size_t len = (size_t)(q + n - p);
        if (len >= sizeof tmp) break;
        memcpy(tmp, p, len);
        tmp[len] = 0;
        if (measure(c, tmp, tier, size) > max_w) break;

        q += n;
        if (cp == ' ') last_break = q;              /* legal break after a space */
        else if (cp >= 0x2E80u) last_break = q;     /* CJK: every boundary is legal */
    }

    if (*q && last_break && last_break > p) return last_break;
    return q;
}

/* How many lines `s` needs in a column of `max_w`, capped at `max_lines` (0 = no cap). */
static int32_t paragraph_lines(velum_context_t *c, const char *s, float max_w, int32_t tier,
                               float size, int32_t max_lines) {
    if (!s || !*s) return 0;
    int32_t n = 0;
    const char *p = s;
    while (*p && (max_lines <= 0 || n < max_lines)) {
        const char *end = paragraph_line_end(c, p, max_w, tier, size);
        if (end == p) break;
        ++n;
        p = end;
        while (*p == ' ') ++p;
        if (*p == '\n') ++p;
    }
    return n;
}

/* Draws a paragraph into a column of `max_w`, breaking on spaces or CJK boundaries and on
 * explicit newlines, up to `max_lines`. When the body is longer than that, the last line is
 * handed to text() whole, which fills the column and marks the cut with an ellipsis. */
static int32_t draw_paragraph(velum_context_t *c, float x, float y, float max_w, float line_h,
                              const char *s, int32_t tier, velum_color_t col, int32_t max_lines) {
    if (!s || !*s || max_lines <= 0) return 0;
    int32_t drawn = 0;
    const char *p = s;
    float size = (tier == 0 ? c->theme.type_title : tier == 1 ? c->theme.type_body
                                                              : c->theme.type_caption)
                 * c->ui_scale;

    while (*p && drawn < max_lines) {
        const char *line_end = paragraph_line_end(c, p, max_w, tier, size);
        int32_t last = (drawn == max_lines - 1);

        /* The remainder the caller knows about may contain further explicit newlines; a single
         * line run must not, or the backend would try to draw them as glyphs. */
        const char *span_end = line_end;
        if (last) {
            while (*span_end && *span_end != '\n') ++span_end;
        }

        char buf[512];
        size_t len = (size_t)(span_end - p);
        if (len >= sizeof buf) {
            len = sizeof buf - 1;
            /* Never split a codepoint: back off over trailing continuation bytes. */
            while (len > 0 && ((unsigned char)p[len] & 0xC0u) == 0x80u) --len;
        }
        memcpy(buf, p, len);
        buf[len] = 0;
        while (len > 0 && buf[len - 1] == ' ') buf[--len] = 0;

        /* The last permitted line is drawn whole: when it overflows the column the backend
         * truncates it and closes it with an ellipsis, which is the signal that more follows. */
        text(c, x, y + (float)drawn * line_h, max_w, buf, tier, col, 0);
        ++drawn;
        if (last) break;   /* anything left is already truncated by the backend */

        p = line_end;
        while (*p == ' ') ++p;
        if (*p == '\n') ++p;
    }
    return drawn;
}

static void paint_panel(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                        float open_t, int32_t modal_like) {
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = L->x; k->y = L->y; k->w = L->w; k->h = L->h;
    k->radius = (modal_like ? t->radius_modal : t->radius_panel) * L->s;
    k->fill = modal_like ? t->surface_raised : t->surface;
    k->fill2 = k->fill;
    k->glass = open_t;
    shadow(k, t, L->s, open_t * (modal_like ? 1.4f : 1.0f));
    border(k, modal_like ? t->hairline_strong : t->hairline, 1.0f * L->s);
}

/* Only actions that currently do something are advertised: the root shows the four navigation
 * hints, an option overlay shows select/back (plus paging when it has more than one page), and a
 * modal shows select/back. */
static void paint_hint_bar(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                          float open_t) {
    float s = dp(L);
    int32_t start = c->cmd_n;
    const char *hints[4];
    int32_t hn = 0;

    if (c->overlay == 3) {
        /* The test advertises only what leaves it: the hold, and the live read-out. */
        hints[hn++] = velum_str(c, VELUM_STR_PADTEST_HINT);
        hints[hn++] = velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT);
    } else if (c->overlay == 1) {
        const velum_item_t *it = visible_item(c, c->page, c->item);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
        if (it && it->option_count) {
            uint32_t ps = velum_option_page_size(it);
            uint32_t pages = (it->option_count + ps - 1u) / ps;
            if (pages > 1u) hints[hn++] = velum_str(c, VELUM_STR_HINT_PAGE);
        }
    } else if (c->overlay == 2) {
        hints[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
    } else {
        hints[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_RESET);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_CATEGORY);
    }

    float size = t->type_caption * s;
    float gap = t->pad_x * s * 0.55f;

    float widths[4];
    float total = 0.0f;
    for (int32_t i = 0; i < hn; ++i) {
        widths[i] = measure(c, hints[i], 2, size);
        total += widths[i] + (i ? gap : 0.0f);
    }

    float bar_h = size * 2.4f;
    float inner = gap;
    float bw = total + inner * 2.0f;
    float bx = L->ins_l + t->pad_x * s;
    float by = L->H - L->ins_b - bar_h - t->pad_y * s * 0.5f;
    if (bx + bw > L->W - L->ins_r) bw = L->W - L->ins_r - bx;

    velum_cmd_t *pill = cmd_push(c, VELUM_CMD_RECT);
    if (pill) {
        pill->x = bx; pill->y = by; pill->w = bw; pill->h = bar_h;
        pill->radius = bar_h * 0.5f;
        pill->fill = velum_color_mul_a(&t->toast_bg, 0.72f);
        pill->fill2 = pill->fill;
        border(pill, t->hairline, 1.0f * s);
    }

    float x = bx + inner;
    float ty = by + bar_h * 0.5f - size * 0.52f;
    for (int32_t i = 0; i < hn; ++i) {
        text(c, x, ty, widths[i], hints[i], 2, t->text_secondary, 0);
        x += widths[i] + gap;
    }
    /* The hint bar belongs to the panel: it rises and fades with the same progress. */
    cmds_transform(c, start, 0.0f, 0.0f, 1.0f, 0.0f, (1.0f - open_t) * t->button_gap * s,
                   open_t, 0);
}

static void paint_toast(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                        float open_t) {
    /* The string is cleared only once the exit spring has settled, so the toast is drawn while
     * it is still leaving: the gate is the spring, not the deadline. */
    if (!c->toast[0]) return;
    float tt = velum_clampf(c->toast_y.x, 0.0f, 1.0f);
    if (tt <= VELUM_ANIM_SNAP) return;
    float s = dp(L);
    int32_t start = c->cmd_n;
    float size = t->type_body * s;
    float tw = measure(c, c->toast, 1, size) + t->pad_x * s * 1.5f;
    float maxw = L->W - 2.0f * (L->ins_l + t->pad_x * s);
    if (tw > maxw) tw = maxw;
    float th = size * 2.1f;
    float tx = L->ins_l + (L->W - L->ins_l - L->ins_r - tw) * 0.5f;
    float ty = L->H - L->ins_b - th - t->pad_y * s * 3.4f;

    velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = tx; k->y = ty; k->w = tw; k->h = th;
    k->radius = th * 0.5f;
    k->fill = t->toast_bg;
    k->fill2 = t->toast_bg;
    shadow(k, t, s, 1.0f);
    border(k, c->toast_error ? t->danger : t->hairline_strong, 1.0f * s);
    text(c, tx + t->pad_x * s * 0.75f, ty + th * 0.5f - size * 0.52f,
         tw - t->pad_x * s * 1.5f, c->toast, 1,
         c->toast_error ? t->danger : t->text_primary, 1);
    /* It rises into place from just below its slot and fades with the same spring. */
    cmds_transform(c, start, tx + tw * 0.5f, ty + th * 0.5f, 0.96f + 0.04f * tt, 0.0f,
                   (1.0f - tt) * t->pad_y * s * 0.67f, tt * open_t, 0);
}

/* ------------------------------------------------------------------------------------------ */
/* Rows                                                                                        */

typedef struct rowplan_t {
    int32_t vis_index;
    const velum_item_t *it;
    float y, h;
} rowplan_t;

static int32_t plan_rows(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                         rowplan_t *out, int32_t cap, float *total_h,
                         float *focus_y, float *focus_h) {
    float s = dp(L);
    int32_t n = 0;
    float y = 0.0f;
    *focus_y = 0.0f;
    *focus_h = 0.0f;

    for (int32_t i = 0; i < 128; ++i) {
        const velum_item_t *it = visible_item(c, c->page, i);
        if (!it) break;
        float rh = velum_row_h_dp(t, it) * s;
        if (i == c->item) { *focus_y = y; *focus_h = rh; }
        if (n < cap) {
            out[n].vis_index = i;
            out[n].it = it;
            out[n].y = y;
            out[n].h = rh;
            ++n;
        }
        y += rh + t->row_gap * s;
    }
    *total_h = y;
    return n;
}

static void scroll_to_focus(velum_context_t *c, float total_h, float view_h,
                            float focus_y, float focus_h, float gap) {
    float max_scroll = total_h - view_h;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    c->scroll_max = max_scroll;
    float target = c->scroll_target;
    if (target > max_scroll) target = max_scroll;
    if (target < 0.0f) target = 0.0f;

    /* A wheel gesture owns the scroll until the next key/pointer-down; letting focus-follow
     * pull the target back every frame makes the spring fight the wheel at the ends. */
    if (!c->wheel_mode) {
        float top = focus_y - target;
        if (top < gap) target = focus_y - gap;
        else if (top + focus_h > view_h - gap) target = focus_y + focus_h - view_h + gap;
    }

    if (target < 0.0f) target = 0.0f;
    if (target > max_scroll) target = max_scroll;
    c->scroll_target = target;
}

static void draw_rows(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                      const rowplan_t *rows, int32_t n) {
    float s = dp(L);
    float cx = L->content_x, cw = L->content_w;
    /* The layout is authoritative for the root ticker; only the focused list-backed row may
     * arm it, and never while an overlay is on top. */
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;

    /* One focus pill, drawn under every row and spring-followed in the list's own coordinates.
     * It is placed here rather than per row so a focus change glides instead of cutting, and it
     * is emitted before the first row so it never lands on top of a widget. */
    int32_t have_pill = 0;
    if (c->overlay == 0 && n > 0) {
        /* A page, schema or visibility change moves the rows under the pill; keep the target in
         * sync so the spring follows the row it should be on. The first frame after such a swap
         * has no rect to glide from, so it is placed rather than animated. */
        float ty = 0.0f, th = 0.0f;
        if (velum_focus_rect_dp(c, &ty, &th)) {
            if (!c->focus_valid) {
                velum_spring_snap(&c->focus_y, ty);
                velum_spring_snap(&c->focus_h, th);
                c->focus_valid = 1;
            } else if (fabsf(ty - c->focus_y.target) > 0.01f ||
                       fabsf(th - c->focus_h.target) > 0.01f) {
                velum_spring_set(&c->focus_y, ty);
                velum_spring_set(&c->focus_h, th);
            }
            have_pill = 1;
        }
        if (have_pill) {
            float pill_y = L->content_y + c->focus_y.x * s - L->scroll - t->focus_pad_y * s;
            float pill_h = c->focus_h.x * s + t->focus_pad_y * 2.0f * s;
            velum_cmd_t *pill = cmd_push(c, VELUM_CMD_RECT);
            if (pill) {
                pill->x = cx - t->focus_pad_x * s;
                pill->y = pill_y;
                pill->w = cw + t->focus_pad_x * 2.0f * s;
                pill->h = pill_h;
                pill->radius = t->radius_row * s;
                pill->fill = t->accent_soft;
                pill->fill2 = t->accent_soft;
                border(pill, t->accent, t->glow_width * s * 0.55f);
            }
        }
    }

    for (int32_t i = 0; i < n; ++i) {
        const rowplan_t *p = &rows[i];
        const velum_item_t *it = p->it;
        float y = L->content_y + p->y - L->scroll;
        float rh = p->h;
        if (y + rh < L->content_y - rh || y > L->content_y + L->content_h + rh) continue;

        int32_t focused = (p->vis_index == c->item && c->overlay == 0);

        velum_color_t label_col = it->disabled ? t->text_disabled : t->text_primary;
        float body = t->type_body * s;
        float two_line = (it->subtitle && *it->subtitle) ? 1 : 0;
        float ly = two_line ? y + rh * 0.14f : y + rh * 0.5f - body * 0.52f;

        float right_w;
        switch (it->kind) {
            case VELUM_ITEM_SWITCH: right_w = 60.0f * s; break;
            case VELUM_ITEM_SLIDER: right_w = cw * 0.42f; break;
            case VELUM_ITEM_SEGMENTED: right_w = cw * 0.50f; break;
            case VELUM_ITEM_DROPDOWN:
            case VELUM_ITEM_PAGED_LIST: right_w = cw * 0.42f; break;
            default: right_w = cw * 0.32f; break;
        }
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        if (right_w < 0.0f) right_w = 0.0f;

        /* A segmented row whose options do not fit as pills becomes a stepper and hands the space
         * back to the label. The decision is stored on the row so input acts on the same form. */
        int32_t select_form = 0;
        if (it->kind == VELUM_ITEM_SEGMENTED &&
            !segmented_fits_pills(c, it, right_w, t, s)) {
            select_form = 1;
            right_w = cw * 0.42f;
            if (right_w > cw * 0.58f) right_w = cw * 0.58f;
            if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
            if (right_w < 0.0f) right_w = 0.0f;
        }

        float label_w = cw - right_w - t->pad_x * s * 0.7f;
        if (label_w < 20.0f * s) label_w = 20.0f * s;

        /* The restart badge owns a fixed slot at the right edge of the label column. Only its
         * presence follows state: it never drifts with the label and never disappears. */
        int32_t show_badge = velum_item_pending_restart(c, it);
        const char *badge = NULL;
        float bs = 0.0f, bw = 0.0f, bh = 0.0f, badge_x = 0.0f;
        float gap = t->button_gap * s;
        if (show_badge) {
            badge = velum_str(c, VELUM_STR_RESTART_BADGE);
            bs = t->type_caption * s;
            bw = measure(c, badge, 2, bs) + t->badge_pad_x * s;
            bh = t->line_caption * s + 8.0f * s;
            badge_x = cx + label_w - bw;
        }

        float label_max = label_w;
        if (show_badge) {
            label_max = label_w - bw - gap;
            if (label_max < 12.0f * s) label_max = 12.0f * s;
        }

        float wx = cx + cw - right_w;

        text(c, cx, ly, label_max, it->label, 1, label_col, 0);
        if (two_line)
            text(c, cx, ly + body * 1.14f, label_w, it->subtitle, 2,
                 it->disabled ? t->text_disabled : t->text_secondary, 0);

        /* A restart badge belongs to the row, not to its widget: any kind can need one. */
        if (show_badge) {
            float by = ly + body * 0.52f - bh * 0.5f;
            velum_cmd_t *chip = cmd_push(c, VELUM_CMD_RECT);
            if (chip) {
                chip->x = badge_x; chip->y = by; chip->w = bw; chip->h = bh;
                chip->radius = bh * 0.5f;
                chip->fill = velum_color_mul_a(&t->warn, 0.0f);   /* outline only */
                chip->fill2 = chip->fill;
                border(chip, velum_color_mul_a(&t->warn, 0.6f), 1.0f * s);
            }
            text(c, badge_x, by + bh * 0.5f - bs * 0.52f, bw, badge, 2, t->warn, 1);
        }

        switch (it->kind) {
            case VELUM_ITEM_SWITCH: {
                float on_t = item_pos(c, it, it->value.i ? 1.0f : 0.0f);
                paint_switch(c, it, p->vis_index, wx, y, right_w, rh, on_t, t->surface_sunken,
                             it->disabled ? t->text_disabled : t->accent, s);
                break;
            }
            case VELUM_ITEM_SEGMENTED:
                if (select_form)
                    paint_select_value(c, L, it, wx, y, right_w, rh, body, t, s, focused,
                                       it->disabled, p->vis_index);
                else
                    paint_segmented(c, it, p->vis_index, wx, y, right_w, rh, t, s);
                break;
            case VELUM_ITEM_SLIDER:
                paint_slider(c, it, p->vis_index, wx, y, right_w, rh, t, s);
                break;
            case VELUM_ITEM_DROPDOWN:
            case VELUM_ITEM_PAGED_LIST:
                paint_select_value(c, L, it, wx, y, right_w, rh, body, t, s, focused,
                                   it->disabled, p->vis_index);
                break;
            case VELUM_ITEM_ROW:
            default: {
                if (it->right_badge && *it->right_badge) {
                    text(c, wx, y + rh * 0.5f - body * 0.52f, right_w, it->right_badge, 1,
                         t->text_secondary, 2);
                }
                break;
            }
        }

        /* The row itself is a low-priority zone; the sub-controls above win inside it. */
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, (int32_t)(it - c->items),
                 p->vis_index, 0, cx - 8.0f * s, y, cw + 16.0f * s, rh,
                 VELUM_ZONE_PRIO_ROW);

        if (c->row_n < VELUM_MAX_ROWS) {
            c->rows[c->row_n].x = cx - 8.0f * s;
            c->rows[c->row_n].y = y;
            c->rows[c->row_n].w = cw + 16.0f * s;
            c->rows[c->row_n].h = rh;
            c->rows[c->row_n].focusable = 1;
            c->rows[c->row_n].first = (int32_t)(it - c->items);
            c->rows[c->row_n].count = 1;
            c->rows[c->row_n].page = c->page;
            c->rows[c->row_n].vis_index = p->vis_index;
            c->rows[c->row_n].select_form = select_form;
            c->row_n++;
        }
    }
}

static void draw_scrollbar(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                           float total_h) {
    float s = dp(L);
    if (total_h <= L->content_h || L->content_h <= 0.0f) return;
    float frac = L->content_h / total_h;
    float bar_h = L->content_h * frac;
    float max_scroll = total_h - L->content_h;
    float at = max_scroll > 0.0f ? L->scroll / max_scroll : 0.0f;
    if (at < 0.0f) at = 0.0f;
    if (at > 1.0f) at = 1.0f;
    float bar_y = L->content_y + (L->content_h - bar_h) * at;
    rect_fill(c, L->x + L->w - 4.0f * s, bar_y, 2.0f * s, bar_h, 1.0f * s,
              velum_color_mul_a(&t->text_secondary, 0.35f));
}

/* ------------------------------------------------------------------------------------------ */
/* Presets                                                                                     */

static void layout_drawer(velum_context_t *c, layout_t *L, const velum_theme_t *t, float open_t) {
    float s = dp(L);
    float rail = t->rail_width * s;
    float pad = t->pad_x * s;
    float body_w = t->drawer_w * s;
    float total_w = rail + body_w;
    float avail = L->W - L->ins_l - L->ins_r - pad * 1.2f;
    if (total_w > avail) {
        total_w = avail;
        body_w = total_w - rail;
        if (body_w < rail) { rail = total_w * 0.15f; body_w = total_w - rail; }
    }

    L->w = total_w;
    L->h = L->H - L->ins_t - L->ins_b - pad * 1.2f;
    if (L->h > t->drawer_max_h * s) L->h = t->drawer_max_h * s;
    /* The panel is laid out where it belongs and slid into place by the final transform, so hit
     * zones and the hit-test rect never move with the animation. */
    L->x = L->ins_l + pad * 0.6f;
    L->y = L->ins_t + pad * 0.6f;

    c->panel_x = L->x; c->panel_y = L->y; c->panel_w = L->w; c->panel_h = L->h;

    int32_t panel_start = c->cmd_n;
    paint_panel(c, L, t, open_t, 0);

    /* Category rail along the panel's left edge. The indicator is one rect that follows the
     * page spring, and the labels cross-fade with it instead of flipping a frame ahead. */
    float ry = L->y + pad * 2.0f;
    float rh = t->rail_row_h * s;
    float rstep = rh + t->row_gap * s * 0.6f;

    if (c->page_count > 0) {
        float bar_y = ry + c->tab_anim.x * rstep;
        rect_fill(c, L->x + 5.0f * s, bar_y + rh * 0.18f, 3.0f * s, rh * 0.64f, 1.5f * s,
                  t->accent);
    }
    for (uint32_t p = 0; p < c->page_count && p < 16; ++p) {
        const char *g = (c->pages[p].glyph && *c->pages[p].glyph) ? c->pages[p].glyph
                                                                 : c->pages[p].title;
        velum_color_t col = velum_color_mix(&t->text_disabled, &t->text_primary,
                                            near_t(&c->tab_anim, (int32_t)p));
        float size = t->type_body * s;
        float tab_y = ry + (float)p * rstep;
        text(c, L->x, tab_y + rh * 0.5f - size * 0.52f, rail, g, 1, col, 1);
        c->tabs[c->tab_n].x = L->x + 2.0f * s;
        c->tabs[c->tab_n].y = tab_y;
        c->tabs[c->tab_n].w = rail - 4.0f * s;
        c->tabs[c->tab_n].h = rh;
        c->tabs[c->tab_n].index = (int32_t)p;
        float tab_zh = rh > VELUM_TOUCH_MIN_DP * s ? rh : VELUM_TOUCH_MIN_DP * s;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0, (int32_t)p,
                 c->tabs[c->tab_n].x, c->tabs[c->tab_n].y + (rh - tab_zh) * 0.5f,
                 c->tabs[c->tab_n].w, tab_zh, VELUM_ZONE_PRIO_ROW);
        c->tab_n++;
    }

    L->content_x = L->x + rail;
    L->content_w = L->x + L->w - pad * 0.7f - L->content_x;

    /* Header. */
    float hy = L->y + pad * 0.85f;
    text(c, L->content_x, hy, L->content_w,
         c->title ? c->title : velum_str(c, VELUM_STR_SETTINGS), 0, t->text_primary, 0);
    float head_h = t->type_title * s * 1.45f;
    if (c->subtitle && *c->subtitle) {
        text(c, L->content_x, hy + head_h, L->content_w, c->subtitle, 2, t->text_secondary, 0);
        head_h += t->type_caption * s * 1.7f;
    }

    rect_fill(c, L->content_x, hy + head_h + pad * 0.5f, L->content_w, 1.0f * s, 0.5f * s,
              t->hairline);

    float page_title_y = hy + head_h + pad * 0.72f;
    const char *pt = c->page_count ? c->pages[c->page].title : "";
    /* The page title and its rows enter from the direction of travel; the rows are transformed
     * inside their own clip, so the viewport itself does not move. */
    float page_t = velum_clampf(c->page_anim.x, 0.0f, 1.0f);
    float page_dy = (1.0f - page_t) * (float)c->page_dir * t->button_gap * s;
    float page_a = 0.15f + 0.85f * page_t;
    int32_t title_start = c->cmd_n;
    text(c, L->content_x, page_title_y, L->content_w, pt, 2, t->accent, 0);
    cmds_transform(c, title_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = page_title_y + t->type_caption * s * 2.1f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    rowplan_t rows[128];
    float total_h = 0.0f, focus_y = 0.0f, focus_h = 0.0f;
    int32_t n = plan_rows(c, L, t, rows, 128, &total_h, &focus_y, &focus_h);
    scroll_to_focus(c, total_h, L->content_h, focus_y, focus_h, t->row_gap * s);
    L->scroll = c->scroll.x;

    /* The viewport must clear the focus pill's own pad and ring, or the first and last row
     * lose their top/bottom edge to the scissor. */
    clip_content_push(c, L, t);
    int32_t rows_start = c->cmd_n;
    draw_rows(c, L, t, rows, n);
    cmds_transform(c, rows_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);
    clip_pop(c);

    draw_scrollbar(c, L, t, total_h);

    /* The whole drawer enters and leaves as one: it slides in from the left edge and fades with
     * the same progress that drives the glass and the dim. */
    cmds_transform(c, panel_start, 0.0f, 0.0f, 1.0f,
                   -(1.0f - open_t) * (total_w * 0.35f), 0.0f, open_t, 0);
}

static void layout_card(velum_context_t *c, layout_t *L, const velum_theme_t *t, float open_t) {
    float s = dp(L);
    float pad = t->pad_x * s;

    float cw = t->max_card_w * s, chh = t->max_card_h * s;
    float avail_w = L->W - L->ins_l - L->ins_r - pad * 1.4f;
    float avail_h = L->H - L->ins_t - L->ins_b - pad * 1.4f;
    if (cw > avail_w) cw = avail_w;
    if (chh > avail_h) chh = avail_h;

    L->w = cw;
    L->h = chh;
    L->x = L->ins_l + (L->W - L->ins_l - L->ins_r - cw) * 0.5f;
    /* Laid out settled and placed by the final transform: hit zones and the hit-test rect stay
     * where the card ends up, never where it currently is mid-animation. */
    L->y = L->ins_t + (L->H - L->ins_t - L->ins_b - chh) * 0.5f;

    c->panel_x = L->x; c->panel_y = L->y; c->panel_w = L->w; c->panel_h = L->h;

    int32_t panel_start = c->cmd_n;
    paint_panel(c, L, t, open_t, 0);

    float side_w = t->card_side_w * s;
    if (side_w > cw * 0.40f) side_w = cw * 0.40f;

    float sx = L->x + pad * 0.8f;
    float sy = L->y + pad * 0.8f;
    text(c, sx, sy, side_w - pad * 0.4f,
         c->title ? c->title : velum_str(c, VELUM_STR_SETTINGS), 2,
         t->text_secondary, 0);

    float ry0 = sy + t->type_caption * s * 2.1f;
    float rh = t->card_side_row_h * s;
    float rstep = rh + t->row_gap * s * 0.5f;

    /* One active pill and one accent bar, following the page spring, so a category change
     * glides instead of cutting. The labels cross-fade with it. */
    if (c->page_count > 0) {
        float ry = ry0 + c->tab_anim.x * rstep;
        rect_fill(c, sx - pad * 0.3f, ry, side_w - pad * 0.2f, rh, t->radius_row * s,
                  t->surface_raised);
        rect_fill(c, sx - pad * 0.3f, ry + rh * 0.18f, 3.0f * s, rh * 0.64f, 1.5f * s,
                  t->accent);
    }

    for (uint32_t p = 0; p < c->page_count && p < 16; ++p) {
        float ry = ry0 + (float)p * rstep;
        velum_color_t col = velum_color_mix(&t->text_secondary, &t->text_primary,
                                            near_t(&c->tab_anim, (int32_t)p));
        float size = t->type_body * s;
        text(c, sx + pad * 0.32f, ry + rh * 0.5f - size * 0.52f, side_w - pad * 0.8f,
             c->pages[p].title, 1, col, 0);
        c->tabs[c->tab_n].x = sx - pad * 0.3f;
        c->tabs[c->tab_n].y = ry;
        c->tabs[c->tab_n].w = side_w - pad * 0.2f;
        c->tabs[c->tab_n].h = rh;
        c->tabs[c->tab_n].index = (int32_t)p;
        float tab_zh = rh > VELUM_TOUCH_MIN_DP * s ? rh : VELUM_TOUCH_MIN_DP * s;
        zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0, (int32_t)p,
                 c->tabs[c->tab_n].x, c->tabs[c->tab_n].y + (rh - tab_zh) * 0.5f,
                 c->tabs[c->tab_n].w, tab_zh, VELUM_ZONE_PRIO_ROW);
        c->tab_n++;
    }

    float div_x = L->x + side_w + pad * 0.45f;
    rect_fill(c, div_x, sy, 1.0f * s, L->h - pad * 1.6f, 0.5f * s, t->hairline);

    L->content_x = div_x + pad * 0.85f;
    L->content_w = L->x + L->w - pad * 0.9f - L->content_x;

    const char *pt = c->page_count ? c->pages[c->page].title : "";
    float page_t = velum_clampf(c->page_anim.x, 0.0f, 1.0f);
    float page_dy = (1.0f - page_t) * (float)c->page_dir * t->button_gap * s;
    float page_a = 0.15f + 0.85f * page_t;
    int32_t title_start = c->cmd_n;
    text(c, L->content_x, sy, L->content_w, pt, 0, t->text_primary, 0);
    cmds_transform(c, title_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = sy + t->type_title * s * 1.9f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    rowplan_t rows[128];
    float total_h = 0.0f, focus_y = 0.0f, focus_h = 0.0f;
    int32_t n = plan_rows(c, L, t, rows, 128, &total_h, &focus_y, &focus_h);
    scroll_to_focus(c, total_h, L->content_h, focus_y, focus_h, t->row_gap * s);
    L->scroll = c->scroll.x;

    clip_content_push(c, L, t);
    int32_t rows_start = c->cmd_n;
    draw_rows(c, L, t, rows, n);
    cmds_transform(c, rows_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);
    clip_pop(c);

    draw_scrollbar(c, L, t, total_h);

    /* The card rises a little and scales up from 0.96 about its own centre while it fades in.
     * The content clip is scaled with it, so nothing is cut at the edges. */
    cmds_transform(c, panel_start, L->x + L->w * 0.5f, L->y + L->h * 0.5f,
                   0.96f + 0.04f * open_t, 0.0f, (1.0f - open_t) * pad * 0.75f,
                   open_t, 1);
}

/* ------------------------------------------------------------------------------------------ */
/* Controller test                                                                             */

/* The diagram is authored in one fixed design box and mapped by a single factor, so the whole
 * pad shrinks together and can never overlap on a cramped viewport. */
#define PADTEST_DW 512.0f
#define PADTEST_DH 264.0f

/* Text at an explicit pixel size: the diagram scales by its own factor, not by ui_scale. */
static void text_px(velum_context_t *c, float x, float y, float max_w, const char *str,
                    int32_t tier, velum_color_t col, int32_t align, float size_px) {
    int32_t before = c->cmd_n;
    text(c, x, y, max_w, str, tier, col, align);
    for (int32_t i = before; i < c->cmd_n; ++i) c->cmds[i].size = size_px;
}

static void circle_ring(velum_context_t *c, float cx, float cy, float r,
                        velum_color_t fill, velum_color_t edge, float edge_w) {
    velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = cx - r; k->y = cy - r; k->w = r * 2.0f; k->h = r * 2.0f;
    k->radius = r;
    k->fill = fill; k->fill2 = fill;
    if (edge_w > 0.0f) border(k, edge, edge_w);
}

/* One stick: a recessed well, a rest crosshair, and a thumb that follows the reported axis
 * (radially clamped to its travel). Accent means "moved or clicked"; nothing else moves. */
static void padtest_stick(velum_context_t *c, const velum_theme_t *t, float u,
                          float cx, float cy, float r, float sx, float sy, int32_t clicked) {
    float bw = u < 1.0f ? 1.0f : u;
    float len = sqrtf(sx * sx + sy * sy);
    if (len > 1.0f) { sx /= len; sy /= len; }
    int32_t active = clicked || (sx * sx + sy * sy) > 0.0064f;

    circle_ring(c, cx, cy, r, clicked ? t->accent_soft : t->surface_sunken,
                active ? t->accent : t->hairline_strong, bw * 1.5f);
    rect_fill(c, cx - r * 0.72f, cy - bw * 0.5f, r * 1.44f, bw, 0.0f, t->hairline);
    rect_fill(c, cx - bw * 0.5f, cy - r * 0.72f, bw, r * 1.44f, 0.0f, t->hairline);

    float travel = r * 0.60f;
    float knob = r * 0.30f;
    circle_ring(c, cx + sx * travel, cy + sy * travel, knob,
                active ? t->accent : t->surface_raised,
                active ? t->accent : t->hairline_strong, bw);
}

static void layout_padtest(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                           float open_t, float ot, int32_t interactive) {
    float s = dp(L);
    float pad = t->pad_x * s;

    float mw = t->padtest_w * s;
    float mh = t->padtest_h * s;
    float avail_w = L->W - L->ins_l - L->ins_r - pad * 2.0f;
    float avail_h = L->H - L->ins_t - L->ins_b - pad * 2.0f;
    if (mw > avail_w) mw = avail_w;
    if (mh > avail_h) mh = avail_h;
    if (mw < pad * 2.0f) mw = pad * 2.0f;
    if (mh < pad * 2.0f) mh = pad * 2.0f;

    layout_t M = *L;
    M.w = mw; M.h = mh;
    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - mw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - mh) * 0.5f;

    int32_t panel_start = c->cmd_n;
    paint_panel(c, &M, t, 1.0f, 1);

    const velum_gamepad_t *p = &c->pad_live;
    uint32_t btn = p->buttons;
    velum_color_t ink = t->toast_bg;
    ink.a = 1.0f;

    int32_t is_ps = c->gamepad_type == VELUM_GAMEPAD_PLAYSTATION;
    int32_t is_sw = c->gamepad_type == VELUM_GAMEPAD_SWITCH;
    int32_t is_xb = c->gamepad_type == VELUM_GAMEPAD_XBOX;

    /* --- header: the title, and what the host identified on the right --- */
    float cap = t->type_caption * s;
    float title_sz = t->type_title * s;
    const char *name = c->gamepad_name[0] ? c->gamepad_name
                       : is_ps ? "PlayStation"
                       : is_sw ? "Nintendo Switch"
                       : is_xb ? "Xbox" : "Generic";
    float pill_h = t->line_caption * s + t->row_gap * s;
    float pill_w = measure(c, name, 2, cap) + t->badge_pad_x * 2.0f * s;
    float pill_max = M.w * 0.44f;
    if (pill_w > pill_max) pill_w = pill_max;
    float pill_x = M.x + M.w - pad * 0.85f - pill_w;
    float head_y = M.y + pad * 0.85f;
    float pill_y = head_y + (title_sz - pill_h) * 0.5f;

    {
        velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = pill_x; k->y = pill_y; k->w = pill_w; k->h = pill_h;
            k->radius = pill_h * 0.5f;
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            border(k, velum_color_mul_a(&t->accent, 0.55f), 1.0f * s);
        }
        text_px(c, pill_x, pill_y + pill_h * 0.5f - cap * 0.52f, pill_w, name, 2, t->accent,
                1, cap);
    }

    float title_x = M.x + pad * 0.85f;
    float title_w = pill_x - title_x - t->button_gap * s;
    if (title_w < 0.0f) title_w = 0.0f;
    text_px(c, title_x, head_y, title_w, velum_str(c, VELUM_STR_PADTEST_TITLE), 0,
            t->text_primary, 0, title_sz);

    float sep_y = head_y + title_sz + pad * 0.5f;
    rect_fill(c, title_x, sep_y, M.w - pad * 1.7f, 1.0f * s, 0.5f * s, t->hairline);

    /* --- footer: the hold hint with its progress, and the close button --- */
    float bh = t->button_h * s;
    float by = M.y + M.h - pad * 0.8f - bh;
    const char *close_txt = velum_str(c, VELUM_STR_PADTEST_CLOSE);
    float bw = measure(c, close_txt, 1, t->type_body * s) + pad * 1.6f;
    if (bw < 104.0f * s) bw = 104.0f * s;
    if (bw > M.w * 0.4f) bw = M.w * 0.4f;
    float bx = M.x + M.w - pad * 0.85f - bw;

    {
        velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = bx; k->y = by; k->w = bw; k->h = bh;
            k->radius = bh * 0.5f;
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            border(k, t->hairline_strong, 1.0f * s);
        }
        text_px(c, bx, by + bh * 0.5f - t->type_body * s * 0.52f, bw, close_txt, 1,
                t->text_primary, 1, t->type_body * s);
        if (interactive)
            zone_add(c, VELUM_SURFACE_PADTEST, VELUM_ZONE_PADTEST_CLOSE, -1, -1, 0,
                     bx, by, bw, bh, VELUM_ZONE_PRIO_ROW);
    }

    float hint_x = M.x + pad * 0.85f;
    float hint_w = bx - hint_x - pad * 0.5f;
    if (hint_w < 0.0f) hint_w = 0.0f;
    text_px(c, hint_x, by + bh * 0.5f - cap * 0.52f, hint_w,
            velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT), 2,
            c->padtest_holding ? t->text_primary : t->text_secondary, 0, cap);
    /* The bar exists only while the hold is running: state before decoration. */
    if (c->padtest_hold_frac > 0.001f) {
        float tw = hint_w * 0.55f;
        float th = t->slider_track_h * s;
        float ty = by + bh * 0.5f + cap * 0.72f;
        if (ty + th > by + bh) ty = by + bh - th;
        if (tw > 0.0f) {
            rect_fill(c, hint_x, ty, tw, th, th * 0.5f, t->surface_sunken);
            rect_fill(c, hint_x, ty, tw * c->padtest_hold_frac, th, th * 0.5f, t->accent);
        }
    }

    /* --- the diagram, authored in its 512 x 264 design box --- */
    float stage_x = M.x + pad * 0.55f;
    float stage_w = M.w - pad * 1.1f;
    float stage_y = sep_y + pad * 0.5f;
    float stage_h = by - pad * 0.5f - stage_y;
    if (stage_h < 1.0f) stage_h = 1.0f;
    if (stage_w < 1.0f) stage_w = 1.0f;
    float u = stage_w / PADTEST_DW;
    float uh = stage_h / PADTEST_DH;
    if (uh < u) u = uh;
    if (!(u > 0.0f)) u = 1.0f;
    if (u > s) u = s;
    float ox = stage_x + (stage_w - PADTEST_DW * u) * 0.5f;
    float oy = stage_y + (stage_h - PADTEST_DH * u) * 0.5f;

#define PTX(v) (ox + (v) * u)
#define PTY(v) (oy + (v) * u)
#define PTS(v) ((v) * u)

    float dxsz = t->type_caption * u;
    float bwid = u < 1.0f ? 1.0f : u;

    /* Triggers: an analog read-out, not a switch. A host that only reports L2/R2 as buttons
     * still gets a full bar rather than a dead one. */
    float lt_v = velum_clampf(p->lt, 0.0f, 1.0f);
    float rt_v = velum_clampf(p->rt, 0.0f, 1.0f);
    if (lt_v <= 0.001f && (btn & VELUM_BTN_L2)) lt_v = 1.0f;
    if (rt_v <= 0.001f && (btn & VELUM_BTN_R2)) rt_v = 1.0f;
    {
        char pct[2][8];
        snprintf(pct[0], sizeof pct[0], "%d%%", (int)(lt_v * 100.0f + 0.5f));
        snprintf(pct[1], sizeof pct[1], "%d%%", (int)(rt_v * 100.0f + 0.5f));
        for (int32_t side = 0; side < 2; ++side) {
            float tx = side ? 360.0f : 16.0f;
            float v = side ? rt_v : lt_v;
            velum_color_t lc = v > 0.001f ? t->text_primary : t->text_secondary;
            text_px(c, PTX(tx), PTY(2.0f), PTS(80.0f),
                    side ? (is_xb ? "RT" : is_sw ? "ZR" : "R2")
                         : (is_xb ? "LT" : is_sw ? "ZL" : "L2"),
                    2, lc, 0, dxsz);
            text_px(c, PTX(tx), PTY(2.0f), PTS(136.0f), pct[side], 2,
                    v > 0.001f ? t->accent : t->text_secondary, 2, dxsz);
            rect_fill(c, PTX(tx), PTY(20.0f), PTS(136.0f), PTS(6.0f), PTS(3.0f),
                      t->surface_sunken);
            if (v > 0.001f)
                rect_fill(c, PTX(tx), PTY(20.0f), PTS(136.0f * v), PTS(6.0f), PTS(3.0f),
                          t->accent);
        }
    }

    /* Bumpers. */
    for (int32_t side = 0; side < 2; ++side) {
        float tx = side ? 360.0f : 16.0f;
        int32_t on = (btn & (side ? VELUM_BTN_R1 : VELUM_BTN_L1)) != 0;
        velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(tx); k->y = PTY(32.0f); k->w = PTS(136.0f); k->h = PTS(20.0f);
            k->radius = PTS(10.0f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            border(k, on ? t->accent : t->hairline, bwid);
        }
        text_px(c, PTX(tx), PTY(42.0f) - dxsz * 0.52f, PTS(136.0f),
                side ? (is_xb ? "RB" : is_sw ? "R" : "R1")
                     : (is_xb ? "LB" : is_sw ? "L" : "L1"),
                2, on ? ink : t->text_secondary, 1, dxsz);
    }

    /* Body. */
    {
        velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(8.0f); k->y = PTY(60.0f); k->w = PTS(496.0f); k->h = PTS(170.0f);
            k->radius = PTS(t->radius_panel);
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            border(k, t->hairline, bwid);
        }
    }

    /* The stick and D-pad swap sides for PlayStation's symmetric layout; the face cluster and
     * the right stick never move. */
    float ls_x = is_ps ? 188.0f : 104.0f, ls_y = is_ps ? 180.0f : 112.0f;
    float dp_x = is_ps ? 104.0f : 188.0f, dp_y = is_ps ? 112.0f : 180.0f;

    /* D-pad: four arms around a hub, each turning accent while held. */
    {
        const float aw = 18.0f, ah = 20.0f, hub = 22.0f;
        struct { float x, y, w, h; uint32_t bit; } arms[4] = {
            { dp_x - aw * 0.5f, dp_y - hub * 0.5f - ah, aw, ah, VELUM_BTN_UP },
            { dp_x - aw * 0.5f, dp_y + hub * 0.5f, aw, ah, VELUM_BTN_DOWN },
            { dp_x - hub * 0.5f - ah, dp_y - aw * 0.5f, ah, aw, VELUM_BTN_LEFT },
            { dp_x + hub * 0.5f, dp_y - aw * 0.5f, ah, aw, VELUM_BTN_RIGHT },
        };
        for (int32_t i = 0; i < 4; ++i) {
            int32_t on = (btn & arms[i].bit) != 0;
            velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
            if (!k) continue;
            k->x = PTX(arms[i].x); k->y = PTY(arms[i].y);
            k->w = PTS(arms[i].w); k->h = PTS(arms[i].h);
            k->radius = PTS(4.0f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            border(k, on ? t->accent : t->hairline, bwid);
        }
        velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(dp_x - hub * 0.5f); k->y = PTY(dp_y - hub * 0.5f);
            k->w = PTS(hub); k->h = PTS(hub);
            k->radius = PTS(5.0f);
            k->fill = t->surface_raised; k->fill2 = t->surface_raised;
            border(k, t->hairline, bwid);
        }
    }

    padtest_stick(c, t, u, PTX(ls_x), PTY(ls_y), PTS(34.0f), p->lx, p->ly,
                  (btn & VELUM_BTN_L3) != 0);
    padtest_stick(c, t, u, PTX(324.0f), PTY(180.0f), PTS(34.0f), p->rx, p->ry,
                  (btn & VELUM_BTN_R3) != 0);

    /* Center buttons: the printed legend follows the family. */
    {
        const char *lab[2];
        lab[0] = is_xb ? "VIEW" : is_ps ? "SHARE" : is_sw ? "\xE2\x88\x92" : "SEL";
        lab[1] = is_xb ? "MENU" : is_ps ? "OPT" : is_sw ? "+" : "MENU";
        for (int32_t i = 0; i < 2; ++i) {
            int32_t on = i == 0 ? (btn & VELUM_BTN_SELECT) != 0 : (btn & VELUM_BTN_MENU) != 0;
            float cx = i == 0 ? 230.0f : 282.0f;
            float pw = 46.0f, ph = 18.0f;
            velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
            if (!k) continue;
            k->x = PTX(cx - pw * 0.5f); k->y = PTY(88.0f); k->w = PTS(pw); k->h = PTS(ph);
            k->radius = PTS(ph * 0.5f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            border(k, on ? t->accent : t->hairline, bwid);
            text_px(c, k->x, k->y + k->h * 0.5f - dxsz * 0.52f, k->w, lab[i], 2,
                    on ? ink : t->text_secondary, 1, dxsz);
        }
    }

    /* Face buttons: position semantics, printed glyphs follow the family. */
    {
        const char *lab[4];
        if (is_ps) { lab[0] = "\xE2\x9C\x95"; lab[1] = "\xE2\x97\x8B";
                     lab[2] = "\xE2\x96\xA1"; lab[3] = "\xE2\x96\xB3"; }
        else if (is_sw) { lab[0] = "B"; lab[1] = "A"; lab[2] = "Y"; lab[3] = "X"; }
        else { lab[0] = "A"; lab[1] = "B"; lab[2] = "X"; lab[3] = "Y"; }
        const uint32_t bit[4] = { VELUM_BTN_A, VELUM_BTN_B, VELUM_BTN_X, VELUM_BTN_Y };
        const float px[4] = { 408.0f, 436.0f, 380.0f, 408.0f };
        const float py[4] = { 140.0f, 112.0f, 112.0f, 84.0f };
        for (int32_t i = 0; i < 4; ++i) {
            int32_t on = (btn & bit[i]) != 0;
            float r = PTS(15.0f);
            float cx = PTX(px[i]), cy = PTY(py[i]);
            circle_ring(c, cx, cy, r, on ? t->accent : t->surface_raised,
                        on ? t->accent : t->hairline_strong, bwid);
            text_px(c, cx - r, cy - dxsz * 0.52f, r * 2.0f, lab[i], 2,
                    on ? ink : t->text_primary, 1, dxsz);
        }
    }

    /* Live read-out: the numbers are the whole point of a stick test. */
    {
        char left[48], right[48];
        const char *ltag = (is_xb || is_sw) ? "LS" : "L3";
        const char *rtag = (is_xb || is_sw) ? "RS" : "R3";
        snprintf(left, sizeof left, "%s  %+.2f  %+.2f", ltag, p->lx, p->ly);
        snprintf(right, sizeof right, "%+.2f  %+.2f  %s", p->rx, p->ry, rtag);
        float lm = sqrtf(p->lx * p->lx + p->ly * p->ly);
        float rm = sqrtf(p->rx * p->rx + p->ry * p->ry);
        velum_color_t lc = (btn & VELUM_BTN_L3) || lm > 0.08f ? t->accent
                          : lm > 0.0f ? t->text_primary : t->text_secondary;
        velum_color_t rc = (btn & VELUM_BTN_R3) || rm > 0.08f ? t->accent
                          : rm > 0.0f ? t->text_primary : t->text_secondary;
        text_px(c, PTX(16.0f), PTY(240.0f), PTS(230.0f), left, 2, lc, 0, dxsz);
        text_px(c, PTX(266.0f), PTY(240.0f), PTS(230.0f), right, 2, rc, 2, dxsz);
    }

#undef PTX
#undef PTY
#undef PTS

    if (interactive) {
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }

    cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                   0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s, ot * open_t, 1);
}

/* ------------------------------------------------------------------------------------------ */
/* Overlays                                                                                    */

static void layout_overlay(velum_context_t *c, const layout_t *L, const velum_theme_t *t,
                           float open_t) {
    float s = dp(L);
    float pad = t->pad_x * s;
    /* A closing surface is drawn from its own snapshot and is visual only: it registers no hit
     * zones and never moves the hit-test rect, so the root list underneath is interactive from
     * the frame the state returned. */
    int32_t interactive = (c->overlay != 0);
    int32_t kind = interactive ? c->overlay : c->overlay_closing;
    float ot = velum_clampf(c->overlay_anim.x, 0.0f, 1.0f);
    if (kind == 0) return;
    if (!interactive && ot <= VELUM_ANIM_SNAP) return;

    rect_fill(c, 0, 0, L->W, L->H, 0.0f, velum_color_mul_a(&t->bg_dim, ot * open_t));

    /* The controller test belongs to no schema item, so it is dispatched before the item is
     * looked up: it re-draws whatever the live pad reported, not a row's value. */
    if (kind == 3) {
        layout_padtest(c, L, t, open_t, ot, interactive);
        return;
    }

    const velum_item_t *it = NULL;
    if (interactive) {
        it = visible_item(c, c->page, c->item);
    } else if (c->overlay_closing_item >= 0 &&
               (uint32_t)c->overlay_closing_item < c->item_total) {
        it = &c->items[c->overlay_closing_item];
    }
    if (!it) return;

    int32_t cur_sel = interactive ? c->overlay_sel : c->overlay_closing_sel;
    int32_t cur_page = interactive ? c->overlay_page : c->overlay_closing_page;

    layout_t M = *L;
    int32_t panel_start = c->cmd_n;

    if (kind == 2) {
        float mw = t->modal_w * s;
        float avail = L->W - 2.0f * (L->ins_l + pad);
        if (mw > avail) mw = avail;

        /* The modal is `modal_h` tall unless the wrapped body needs more: the title block, the
         * body lines and the button row must never overlap, whatever the theme's type ramp. */
        float body_x = pad;
        float body_w = mw - pad * 2.0f;
        float title_block = pad * 0.9f + t->line_title * s;
        float line_h = t->line_caption * s;
        float tail = pad * 0.6f + t->button_h * s + pad * 0.8f;
        int32_t lines = 0;
        if (it->confirm_body && *it->confirm_body)
            lines = paragraph_lines(c, it->confirm_body, body_w, 2, t->type_caption * s,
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
        paint_panel(c, &M, t, 1.0f, 1);

        text(c, M.x + pad, M.y + pad * 0.9f, M.w - pad * 2.0f,
             it->confirm_title ? it->confirm_title : velum_str(c, VELUM_STR_CONFIRM_TITLE),
             0, t->text_primary, 0);
        if (lines > 0)
            (void)draw_paragraph(c, M.x + body_x, M.y + title_block, body_w, line_h,
                                 it->confirm_body, 2, t->text_secondary, lines);

        const char *labels[2] = { velum_str(c, VELUM_STR_CANCEL), velum_str(c, VELUM_STR_CONFIRM) };
        float bh = t->button_h * s;
        float gap = t->button_gap * s;
        float bw = (M.w - pad * 1.6f - gap) * 0.5f;
        float by = M.y + M.h - pad * 0.8f - bh;
        velum_color_t dark_ink = t->toast_bg;
        dark_ink.a = 1.0f;
        /* The selection is one spring, so the two buttons cross-fade towards and away from it
         * instead of swapping colour in a single frame. At rest each endpoint is exact. */
        float sel_t = velum_clampf(c->overlay_sel_anim.x, 0.0f, 1.0f);

        for (int32_t i = 0; i < 2; ++i) {
            float bx = M.x + pad * 0.8f + (float)i * (bw + gap);
            if (interactive)
                zone_add(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON,
                         item_index_of(c, it), -1, i, bx, by, bw, bh, VELUM_ZONE_PRIO_ROW);
            velum_color_t fill, edge, tc;
            if (i == 0) {
                float k = 1.0f - sel_t;
                fill = velum_color_mix(&t->surface_sunken, &t->accent_soft, k);
                edge = velum_color_mix(&t->hairline, &t->accent, k);
                tc = velum_color_mix(&t->text_secondary, &t->text_primary, k);
            } else {
                velum_color_t ccol = it->confirm_destructive ? t->danger : t->accent;
                velum_color_t outline = velum_color_mul_a(&ccol, 0.45f);
                fill = velum_color_mix(&t->surface_sunken, &ccol, sel_t);
                edge = velum_color_mix(&outline, &t->hairline_strong, sel_t);
                tc = velum_color_mix(&ccol, &dark_ink, sel_t);
            }

            velum_cmd_t *k = cmd_push(c, VELUM_CMD_RECT);
            if (!k) continue;
            k->x = bx; k->y = by; k->w = bw; k->h = bh;
            k->radius = bh * 0.5f;
            k->fill = fill;
            k->fill2 = fill;
            border(k, edge, 1.0f * s);
            float size = t->type_body * s;
            text(c, bx, by + bh * 0.5f - size * 0.52f, bw, labels[i], 1, tc, 1);
        }
        if (interactive) {
            c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
        }
        cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                       0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                       ot * open_t, 1);
        return;
    }

    uint32_t n = it->option_count;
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
    uint32_t shown = page_size < n ? page_size : n;
    float lh = (float)shown * row_h + pad * 1.5f;
    float pager_h = show_pager ? t->line_caption * s + 16.0f * s : 0.0f;
    float max_h = L->H - L->ins_t - L->ins_b - pad * 2.0f;
    float panel_h = lh + pager_h;
    if (panel_h > max_h) panel_h = max_h;

    float lw = t->overlay_w * s;
    float avail_w = L->W - 2.0f * (L->ins_l + pad);
    if (lw > avail_w) lw = avail_w;

    M.w = lw; M.h = panel_h;
    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - lw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - panel_h) * 0.5f;
    paint_panel(c, &M, t, ot, 1);

    uint32_t first = (uint32_t)cur_page * page_size;
    if (first >= n) first = 0;

    /* The selection highlight is one rect that follows the selection spring, so moving the
     * selection glides instead of cutting. It stays inside the page being drawn. */
    uint32_t page_rows = 0;
    for (uint32_t i = 0; i < page_size && first + i < n; ++i) ++page_rows;
    {
        float sel_row = velum_clampf(c->overlay_sel_anim.x, 0.0f,
                                     page_rows > 0u ? (float)page_rows - 1.0f : 0.0f);
        float hy = M.y + pad * 0.75f + sel_row * row_h;
        rect_fill(c, M.x + pad * 0.5f, hy, M.w - pad, row_h, t->radius_row * s,
                  t->accent_soft);
    }

    /* The check owns a gutter inside the right border; the label column stops short of it. */
    float check_size = t->type_body * s;
    float check_w = measure(c, "\xE2\x9C\x93", 1, check_size);
    float gutter = t->pad_x * s;
    float check_x = M.x + M.w - gutter - check_w;
    float text_x = M.x + pad * 0.7f;
    float text_w = check_x - text_x - 8.0f * s;
    if (text_w < 20.0f * s) text_w = 20.0f * s;
    int32_t list_start = c->cmd_n;

    for (uint32_t i = 0; i < page_size && first + i < n; ++i) {
        uint32_t idx = first + i;
        float ry = M.y + pad * 0.75f + (float)i * row_h;
        int32_t sel = ((int32_t)idx == cur_sel);
        int32_t current = (it->value.i == (int32_t)idx);
        if (interactive)
            zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, item_index_of(c, it),
                     -1, (int32_t)idx, M.x + pad * 0.5f, ry, M.w - pad, row_h,
                     VELUM_ZONE_PRIO_ROW);

        float size = t->type_body * s;
        velum_color_t col = current ? t->text_primary : t->text_secondary;
        float ty = ry + row_h * 0.5f - size * 0.52f;
        const char *option = it->options[idx];
        int32_t ticking = 0;

        if (sel && interactive) {
            float full_w = measure(c, option, 1, size);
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
                    clip_push(c, text_x, ry, text_w, row_h);
                    text(c, text_x - off, ty, full_w + 1.0f, option, 1, col, 0);
                    text(c, text_x - off + span, ty, full_w + 1.0f, option, 1, col, 0);
                    clip_pop(c);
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
            text(c, text_x, ty, text_w, option, 1, col, 0);
        if (current)
            text(c, check_x, ry + row_h * 0.5f - check_size * 0.52f, check_w,
                 "\xE2\x9C\x93", 1, t->accent, 0);
    }

    /* A page change slides the rows in from the direction of travel and fades them up. The
     * highlight is left out: the selection was already placed on the entering page's first row,
     * so letting it slide as well would show it crossing rows it is not on. */
    {
        float op_t = velum_clampf(c->overlay_page_anim.x, 0.0f, 1.0f);
        float dx = (1.0f - op_t) * (float)c->overlay_page_dir * t->pad_x * s * 0.6f;
        cmds_transform(c, list_start, 0.0f, 0.0f, 1.0f, dx, 0.0f, 0.15f + 0.85f * op_t, 0);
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
        float wl = measure(c, larr, 2, cap);
        float wn = measure(c, buf, 2, cap);
        float wr = measure(c, rarr, 2, cap);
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
            zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, item_index_of(c, it),
                     -1, 0, prev_x, pzy, pw, pzh, VELUM_ZONE_PRIO_PART);
            zone_add(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, item_index_of(c, it),
                     -1, 1, next_x, pzy, nw, pzh, VELUM_ZONE_PRIO_PART);
        }
        text(c, fx, fy, wl, larr, 2, lc, 0);
        text(c, fx + wl + agap, fy, wn, buf, 2, t->text_secondary, 1);
        text(c, fx + wl + agap + wn + agap, fy, wr, rarr, 2, rc, 0);
    }

    if (interactive) {
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }

    /* The surface scales up from 0.94 and fades in, and the same progress runs it back out on
     * close. The clip is scaled with it so nothing is cut at the panel edge. */
    cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                   0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                   ot * open_t, 1);
}

/* ------------------------------------------------------------------------------------------ */

void velum_layout_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi) {
    (void)dpi;
    cmd_reset(c);

    const velum_theme_t *t = &c->theme;
    float open_t = c->panel.x;
    if (open_t < 0.0f) open_t = 0.0f;
    if (open_t > 1.0f) open_t = 1.0f;
    if (open_t <= 0.002f) return;

    layout_t L;
    memset(&L, 0, sizeof L);
    L.W = (float)w;
    L.H = (float)h;
    L.s = scale_for(h, &c->cfg);
    c->ui_scale = L.s;
    L.ins_l = c->ins_l; L.ins_t = c->ins_t; L.ins_r = c->ins_r; L.ins_b = c->ins_b;

    /* The backdrop command first: dim, vignette and the blurred frame. All three ramp with the
     * panel, so the frozen frame is not dimmed a frame before the panel exists. */
    velum_cmd_t *bd = cmd_push(c, VELUM_CMD_BACKDROP);
    if (bd) {
        bd->x = 0; bd->y = 0; bd->w = L.W; bd->h = L.H;
        bd->fill = velum_color_mul_a(&t->bg_dim, open_t);
        bd->border = velum_color_mul_a(&t->bg_vignette, open_t);
        bd->glass = open_t;
    }

    if (c->layout == VELUM_LAYOUT_CARD_CENTER) layout_card(c, &L, t, open_t);
    else layout_drawer(c, &L, t, open_t);

    /* The overlay scrim covers the panel, so the overlay, the hint bar and the toast are all
     * drawn above it. The hint bar adapts to the surface that is actually active. A surface that
     * is already closed keeps drawing while it fades out: it is visual only, so the root list
     * underneath is interactive from the frame the state returned. */
    if (c->overlay != 0 || c->overlay_closing != 0) layout_overlay(c, &L, t, open_t);
    paint_hint_bar(c, &L, t, open_t);
    paint_toast(c, &L, t, open_t);
}

/* ------------------------------------------------------------------------------------------ */

/* Pure query: it reads the zones the last layout produced and never changes page, focus or
 * selection. The active surface decides which zones are eligible: an overlay or modal hides the
 * root zones completely, so a background row can never leak through the scrim. */
velum_hit_t velum_hit_test(const velum_context_t *c, float x, float y) {
    velum_hit_t h;
    memset(&h, 0, sizeof h);
    h.part = VELUM_ZONE_NONE;
    h.surface = VELUM_SURFACE_NONE;
    h.item = -1;
    h.focus = -1;
    h.index = -1;
    if (!c) { h.outside = 1; return h; }

    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    int32_t surface = c->overlay == 3 ? VELUM_SURFACE_PADTEST
                    : c->overlay == 2 ? VELUM_SURFACE_MODAL
                    : c->overlay == 1 ? VELUM_SURFACE_OVERLAY
                                      : VELUM_SURFACE_ROOT;
    h.surface = surface;

    if (x < c->panel_x - 2.0f * s || y < c->panel_y - 2.0f * s ||
        x > c->panel_x + c->panel_w + 2.0f * s ||
        y > c->panel_y + c->panel_h + 2.0f * s) {
        h.outside = 1;
        return h;
    }

    const velum_zone_t *best = NULL;
    for (int32_t i = 0; i < c->zone_n; ++i) {
        const velum_zone_t *z = &c->zones[i];
        if (z->surface != surface) continue;
        if (x < z->x || y < z->y || x > z->x + z->w || y > z->y + z->h) continue;
        if (!best || z->priority > best->priority) best = z;
    }
    if (best) {
        h.part = best->part;
        h.item = best->item;
        h.focus = best->focus;
        h.index = best->index;
        h.x = best->x; h.y = best->y; h.w = best->w; h.h = best->h;
    }
    return h;
}