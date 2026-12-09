/* Layout and draw-list emission. The only place that knows about geometry beyond the primitives.
 *
 * Every number comes from the theme (already scaled by the user's factor) multiplied by this
 * frame's ui_scale. Nothing here may invent a constant: the grid and the type ramp live in
 * docs/DESIGN_SPEC.md.
 *
 * The primitives themselves (text, rects, clips, paragraphs, panels) live in velum_canvas.c.
 * This file plans the rows, scrolls to focus, and draws the two root presets. */
#include "velum_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void clip_content_push(velum_context_t *c, const velum_layout_t *L,
                              const velum_theme_t *t) {
    float s = L->s;
    float clip_pad = (t->focus_pad_y + t->glow_width) * s;
    velum_clip_push(c, L->content_x - 10.0f * s, L->content_y - clip_pad,
                    L->content_w + 20.0f * s, L->content_h + clip_pad * 2.0f);
}

/* The hint bar is painted last and owns the bottom edge of the safe area, so the panel must stop
 * above it. 2.4x the caption is the pill height below, 0.9x pad_y is its margin. */
static float hint_bar_reserve(const velum_theme_t *t, float s) {
    return t->type_caption * s * 2.4f + t->pad_y * s * 0.9f;
}

/* Only actions that currently do something are advertised. The root shows its four navigation
 * hints; a surface supplies its own set through hint_strings, so the bar never names a control
 * the surface does not have. */
static void paint_hint_bar(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                          float open_t) {
    float s = L->s;
    int32_t start = c->cmd_n;
    const char *hints[6];
    int32_t hn = 0;

    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
    char rail_hint[256];
    const char *rail_label = (c->rail_focus && c->rail_set && c->rail_label && *c->rail_label)
                             ? c->rail_label : NULL;
    if (rail_label) {
        /* The rail action owns focus: name it in the A hint and drop the X/category hints,
         * which are inert while the action holds focus. The key token (A, B, ✕...) is the
         * prefix of the localized select hint. */
        const char *sel = velum_str(c, VELUM_STR_HINT_SELECT);
        const char *sp = strrchr(sel, ' ');
        int prefix = sp ? (int)(sp - sel + 1) : 0;
        snprintf(rail_hint, sizeof rail_hint, "%.*s%s", prefix, sel, rail_label);
        hints[hn++] = rail_hint;
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
    } else if (ops && ops->hint_strings) {
        hn = ops->hint_strings(c, hints);
    } else {
        hints[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
        /* A strip's cursor is not a value, and a picker holds no value at all, so X would have
         * nothing to reset: the hint would advertise a key that does nothing. */
        const velum_item_t *fit = velum_focused_item(c);
        int32_t no_reset = (fit && (fit->kind == VELUM_ITEM_ACTION_BAR ||
                                    fit->kind == VELUM_ITEM_PICKER)) ? 1 : 0;
        if (!no_reset) hints[hn++] = velum_str(c, VELUM_STR_HINT_RESET);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_CATEGORY);
        /* Two extra actions appear only when they would do something: a focused row with a
         * detail text, and a page with sections or more rows than fit. */
        if (fit && fit->detail_text && *fit->detail_text)
            hints[hn++] = velum_str(c, VELUM_STR_HINT_DETAIL);
        if (c->page_has_sections || c->page_total_h > c->page_view_h + 1.0f)
            hints[hn++] = velum_str(c, VELUM_STR_HINT_SECTION);
    }
    if (hn < 0) hn = 0;
    if (hn > 6) hn = 6;

    float size = t->type_caption * s;
    float gap = t->pad_x * s * 0.55f;

    float widths[6];
    float total = 0.0f;
    for (int32_t i = 0; i < hn; ++i) {
        widths[i] = velum_measure(c, hints[i], 2, size);
        total += widths[i] + (i ? gap : 0.0f);
    }

    float bar_h = size * 2.4f;
    float inner = gap;
    float bw = total + inner * 2.0f;
    float bx = L->ins_l + t->pad_x * s;
    float by = L->H - L->ins_b - bar_h - t->pad_y * s * 0.5f;

    /* The bar is the last thing drawn on the bottom edge, so it may not leave the safe area. Drop
     * trailing hints first: a hint the player cannot read is worse than a hint not shown, and the
     * first ones are the ones that actually work everywhere (select, back). Only if a single hint
     * alone still overflows is it clipped, and then with a balanced push/pop so a normal frame
     * still adds no clip command at all. */
    float max_bw = L->W - L->ins_r - bx - t->pad_x * s;
    if (max_bw < inner * 2.0f) max_bw = inner * 2.0f;
    while (hn > 1 && total + inner * 2.0f > max_bw) {
        --hn;
        total -= widths[hn] + gap;
    }
    bw = total + inner * 2.0f;
    int32_t clipped = 0;
    if (bw > max_bw) { bw = max_bw; clipped = 1; }

    velum_cmd_t *pill = velum_cmd_push(c, VELUM_CMD_RECT);
    if (pill) {
        pill->x = bx; pill->y = by; pill->w = bw; pill->h = bar_h;
        pill->radius = bar_h * 0.5f;
        pill->fill = velum_color_mul_a(&t->toast_bg, 0.72f);
        pill->fill2 = pill->fill;
        velum_border(pill, t->hairline, 1.0f * s);
    }

    float x = bx + inner;
    float ty = by + bar_h * 0.5f - size * 0.52f;
    if (clipped) velum_clip_push(c, bx + inner * 0.5f, by, bw - inner, bar_h);
    for (int32_t i = 0; i < hn; ++i) {
        velum_text(c, x, ty, widths[i], hints[i], 2, t->text_secondary, 0);
        x += widths[i] + gap;
    }
    if (clipped) velum_clip_pop(c);
    /* The hint bar belongs to the panel: it rises and fades with the same progress. */
    velum_cmds_transform(c, start, 0.0f, 0.0f, 1.0f, 0.0f,
                         (1.0f - open_t) * t->button_gap * s, open_t, 0);
}

/* ------------------------------------------------------------------------------------------ */
/* Rows                                                                                        */

/* A row is one line tall, or two when it carries a subtitle. A section header is a fixed
 * heading band; a note grows with its wrapped body but stops at VELUM_NOTE_MAX_LINES. */
float velum_row_h_dp(const velum_theme_t *t, const velum_item_t *it) {
    /* A strip is exactly one button tall: it is a control, not a row with a value beside it. */
    if (it->kind == VELUM_ITEM_ACTION_BAR) return t->button_h;
    if (it->subtitle && *it->subtitle) return t->row_height + t->type_caption * 1.5f;
    return t->row_height;
}

float velum_item_h_dp(velum_context_t *c, const velum_item_t *it, float col_w_px, float s) {
    const velum_theme_t *t = &c->theme;
    if (!it->is_static) return velum_row_h_dp(t, it);
    /* A heading and the metadata summary are both one fixed band. */
    if (it->static_style == VELUM_STATIC_SECTION ||
        it->static_style == VELUM_STATIC_SUMMARY)
        return t->section_h;

    /* A tip: a left bar, the inset, and the wrapped body. The bar and the text share the same
     * left inset, so the body never sits under the rule. */
    float pad_x = t->button_gap;
    float pad_y = t->row_gap;
    float inner_w = col_w_px - (pad_x + t->row_gap) * s;
    if (inner_w < 20.0f * s) inner_w = 20.0f * s;
    int32_t has_heading = (it->label && *it->label && it->subtitle && *it->subtitle);
    const char *body = has_heading ? it->subtitle
                     : (it->subtitle && *it->subtitle) ? it->subtitle : it->label;
    int32_t lines = body ? velum_paragraph_lines(c, body, inner_w, 2, t->type_caption * s,
                                                 VELUM_NOTE_MAX_LINES) : 0;
    float h = pad_y * 2.0f + (has_heading ? t->line_caption + 4.0f : 0.0f)
              + (float)lines * t->line_caption;
    return h > t->section_h ? h : t->section_h;
}

/* The focused row's rect in dp above the content origin. Walks every visible item, so a
 * non-focusable heading or note above the focused row takes its space as it is drawn. */
int32_t velum_focus_rect_dp(const velum_context_t *c, float *y_dp, float *h_dp) {
    if (!c || c->page_count == 0) return 0;
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    float col_w = c->last_content_w > 0.0f ? c->last_content_w : c->theme.drawer_w * s;
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    float y = 0.0f;
    int32_t k = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!velum_item_visible(c, it)) continue;
        float rh = velum_item_h_dp((velum_context_t *)c, it, col_w, s);
        if (!it->is_static) {
            if (k == c->item) {
                if (y_dp) *y_dp = y;
                if (h_dp) *h_dp = rh;
                return 1;
            }
            ++k;
        }
        y += rh + c->theme.row_gap;
    }
    return 0;
}

typedef struct rowplan_t {
    int32_t vis_index;          /* focus index among focusable items; -1 for a static item */
    const velum_item_t *it;
    float y, h;
} rowplan_t;

/* Plans one page in a single linear pass. Static items take part: they are drawn, they take
 * vertical space, and a run of them above the focused row is revealed together with it. */
static int32_t plan_rows(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                         rowplan_t **out, float *total_h, float *focus_y, float *focus_h,
                         float *focus_lead_y) {
    uint32_t first, count;
    velum_page_span(c, (uint32_t)c->page, &first, &count);
    if (count > c->plan_cap) {
        void *p = realloc(c->plan_buf, (size_t)count * sizeof(rowplan_t));
        if (!p) return 0;
        c->plan_buf = p;
        c->plan_cap = count;
    }

    float s = L->s;
    float gap = t->row_gap * s;
    int32_t n = 0, vis = 0;
    float y = 0.0f;
    int32_t in_lead = 0;
    float lead_y = 0.0f;
    *focus_y = 0.0f;
    *focus_h = 0.0f;
    *focus_lead_y = 0.0f;

    rowplan_t *rows = (rowplan_t *)c->plan_buf;
    for (uint32_t i = 0; i < count; ++i) {
        const velum_item_t *it = &c->items[first + i];
        if (!velum_item_visible(c, it)) continue;
        float rh = velum_item_h_dp(c, it, L->content_w, s) * s;

        if (!it->is_static) {
            if (vis == c->item) {
                *focus_y = y;
                *focus_h = rh;
                /* A heading block right above the focused row travels with it, so it cannot be
                 * scrolled half out of view. */
                *focus_lead_y = in_lead ? lead_y : y;
            }
            in_lead = 0;
            if (rows) {
                rows[n].vis_index = vis;
                rows[n].it = it;
                rows[n].y = y;
                rows[n].h = rh;
            }
            ++vis;
        } else {
            if (!in_lead) { in_lead = 1; lead_y = y; }
            if (rows) {
                rows[n].vis_index = -1;
                rows[n].it = it;
                rows[n].y = y;
                rows[n].h = rh;
            }
        }
        ++n;
        y += rh + gap;
    }
    *total_h = y;
    /* Cached for input, which answers "is there anything to jump to" without measuring text. */
    c->last_content_w = L->content_w;
    c->page_total_h = y;
    c->page_view_h = L->content_h;
    c->page_has_sections = velum_page_has_sections(c, (uint32_t)c->page);
    *out = rows;
    return n;
}

static void scroll_to_focus(velum_context_t *c, float total_h, float view_h,
                            float focus_y, float focus_h, float focus_lead_y, float gap) {
    float max_scroll = total_h - view_h;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    c->scroll_max = max_scroll;
    float target = c->scroll_target;
    if (target > max_scroll) target = max_scroll;
    if (target < 0.0f) target = 0.0f;

    /* A wheel gesture owns the scroll until the next gamepad press or the tap that lands focus;
     * letting focus-follow pull the target back every frame makes the spring fight the wheel at
     * the ends, and a press alone must not re-centre the list before the release moves focus. */
    if (!c->wheel_mode) {
        /* A lead-in block is revealed whole when it and the focused row fit the viewport;
         * otherwise the row alone is kept in view. */
        float reveal_top = (focus_y + focus_h - focus_lead_y <= view_h - gap * 2.0f)
                               ? focus_lead_y : focus_y;
        float top = reveal_top - target;
        if (top < gap) target = reveal_top - gap;
        if (focus_y + focus_h - target > view_h - gap)
            target = focus_y + focus_h - view_h + gap;
    }

    if (target < 0.0f) target = 0.0f;
    if (target > max_scroll) target = max_scroll;
    c->scroll_target = target;
}

/* A hint string is "key  verb" ("Y  Details"). The row draws the key as its own keycap and the
 * verb as plain text beside it, which is the grammar of a keyboard shortcut rather than a pill.
 * Splitting happens on the first run of whitespace so a localized verb keeps its own spacing. */
static void split_detail_hint(const char *str, char *key_out, size_t key_cap,
                              const char **verb_out) {
    *verb_out = NULL;
    if (!str) { key_out[0] = '\0'; return; }
    const char *p = str;
    size_t n = 0;
    while (*p && *p != ' ' && *p != '\t') {
        if (n + 1 < key_cap) key_out[n++] = *p;
        ++p;
    }
    key_out[n] = '\0';
    while (*p == ' ' || *p == '\t') ++p;
    if (*p) *verb_out = p;
}

/* One focus pill, drawn under every row and spring-followed in the list's own coordinates,
 * before the first row so it never lands on top of a widget. */
static void draw_focus_pill(velum_context_t *c, const velum_layout_t *L,
                            const velum_theme_t *t, int32_t n) {
    float s = L->s;
    float cx = L->content_x, cw = L->content_w;
    int32_t have_pill = 0;
    /* The pill is the root's, so it is not drawn while a surface is on top. The one exception is
     * the info modal opened from a row: it keeps the source row's pill visible but muted, so the
     * pair reads as one gesture and the row is not orphaned behind a dimmed frame. A touch-driven
     * focus draws no pill at all: the finger is direct manipulation, so the cursor belongs to the
     * gamepad (and to a mouse). The spring target is still kept in sync below, snapped while
     * hidden, so the next gamepad press puts the pill on the row it would act on. */
    int32_t pill_visible = (c->overlay == VELUM_OVERLAY_NONE || (c->overlay == VELUM_OVERLAY_INFO && c->info.from_row))
                           && !c->rail_focus;
    if (pill_visible && n > 0) {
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
                /* Nothing is drawn for a touch-driven focus, so there is no glide to see: it
                 * must be in place when a gamepad press reveals it. */
                if (velum_focus_visible(c)) {
                    velum_spring_set(&c->focus_y, ty);
                    velum_spring_set(&c->focus_h, th);
                } else {
                    velum_spring_snap(&c->focus_y, ty);
                    velum_spring_snap(&c->focus_h, th);
                }
            }
            have_pill = 1;
        }
        /* An action strip draws its own emphasis inside its buttons; a second ring around the
         * row would say the strip is a value being selected rather than a row of verbs. */
        const velum_item_t *fit = velum_focused_item(c);
        if (fit && fit->kind == VELUM_ITEM_ACTION_BAR) have_pill = 0;
    }
    if (have_pill && pill_visible && velum_focus_visible(c)) {
        float pill_y = L->content_y + c->focus_y.x * s - L->scroll - t->focus_pad_y * s;
        float pill_h = c->focus_h.x * s + t->focus_pad_y * 2.0f * s;
        int32_t muted = (c->overlay == VELUM_OVERLAY_INFO);
        velum_cmd_t *pill = velum_cmd_push(c, VELUM_CMD_RECT);
        if (pill) {
            pill->x = cx - t->focus_pad_x * s;
            pill->y = pill_y;
            pill->w = cw + t->focus_pad_x * 2.0f * s;
            pill->h = pill_h;
            pill->radius = t->radius_row * s;
            /* Focus is emphasis through elevation, not a wash of colour: the row lifts onto
             * `surface_raised` and keeps a calm accent rim. A filled `accent_soft` block reads
             * as a second, brighter panel wedged into the list. */
            pill->fill = muted ? velum_color_mul_a(&t->surface_raised, 0.55f)
                               : t->surface_raised;
            pill->fill2 = pill->fill;
            velum_border(pill, velum_color_mul_a(&t->accent, muted ? 0.30f : 0.60f),
                         t->glow_width * s * 0.55f);
        }
    }
}

/* Static presentation: a heading with a rule, a metadata line, or a tip. None of them is
 * focusable, registers a hit zone, or takes a place in the rows table. */
static void draw_static_row(velum_context_t *c, const velum_layout_t *L,
                            const velum_theme_t *t, const velum_item_t *it,
                            float y, float rh) {
    float s = L->s;
    float cx = L->content_x, cw = L->content_w;
    float cap = t->type_caption * s;
    if (it->static_style == VELUM_STATIC_SECTION) {
        float lc = t->line_caption * s;
        velum_text(c, cx, y + rh - lc - 6.0f * s, cw, it->label, 2,
                   t->text_secondary, 0);
        velum_rect_fill(c, cx, y + rh - 2.0f * s, cw, 1.0f * s, 0.0f, t->hairline);
    } else if (it->static_style == VELUM_STATIC_SUMMARY) {
        /* One metadata line: what is loaded on the left, how much of it is live on the
         * right. The pill is state, so it is only drawn while the state is true. */
        float lc = t->line_caption * s;
        float label_w = cw;
        int32_t has_pill = (it->right_badge && *it->right_badge) ? 1 : 0;
        float pw = 0.0f, ph = 0.0f, px = 0.0f;
        if (has_pill) {
            pw = velum_measure(c, it->right_badge, 2, cap) + t->badge_pad_x * s;
            ph = lc + 6.0f * s;
            px = cx + cw - pw;
            label_w = cw - pw - t->button_gap * s;
            if (label_w < 20.0f * s) label_w = 20.0f * s;
        }
        velum_text(c, cx, y + rh * 0.5f - lc * 0.5f - cap * 0.06f, label_w, it->label,
                   2, t->text_secondary, 0);
        if (has_pill) {
            velum_cmd_t *pill = velum_cmd_push(c, VELUM_CMD_RECT);
            if (pill) {
                pill->x = px; pill->y = y + (rh - ph) * 0.5f;
                pill->w = pw; pill->h = ph;
                pill->radius = ph * 0.5f;
                pill->fill = t->accent_soft;
                pill->fill2 = t->accent_soft;
                velum_border(pill, velum_color_mul_a(&t->accent, 0.5f), 1.0f * s);
            }
            velum_text(c, px, y + rh * 0.5f - cap * 0.52f, pw, it->right_badge, 2,
                       t->accent, 1);
        }
    } else {
        /* A tip is a left bar and text, not a box: a bordered panel reads as a control,
         * and a full-width tint reads as a selected row. Both forms sit directly on the
         * page surface; the warning form is told apart by its thicker `warn` bar and its
         * `warn` heading, not by a wash of colour behind the whole band. */
        int32_t warn = it->static_style == VELUM_STATIC_NOTE_WARN;
        float pad_x = t->button_gap * s;
        float pad_y = t->row_gap * s;
        float bar_w = (warn ? 2.5f : 2.0f) * s;
        velum_rect_fill(c, cx, y + pad_y * 0.5f, bar_w, rh - pad_y, bar_w * 0.5f,
                        warn ? t->warn : velum_color_mul_a(&t->accent, 0.55f));
        int32_t has_heading = (it->label && *it->label && it->subtitle &&
                               *it->subtitle);
        const char *body_s = has_heading ? it->subtitle
                           : (it->subtitle && *it->subtitle) ? it->subtitle
                                                             : it->label;
        float tx = cx + pad_x;
        float tw = cw - (pad_x + t->row_gap * s);
        float ty = y + pad_y;
        if (has_heading) {
            velum_text(c, tx, ty, tw, it->label, 2,
                       warn ? t->warn : t->text_primary, 0);
            ty += t->line_caption * s + 4.0f * s;
        }
        if (body_s && *body_s)
            (void)velum_draw_paragraph(c, tx, ty, tw, t->line_caption * s, body_s, 2,
                                       t->text_secondary, VELUM_NOTE_MAX_LINES);
    }
}

/* A strip is its own row: the bar spans the content width and the row ring would only
 * repeat what the buttons already say. */
static void draw_action_bar_row(velum_context_t *c, const velum_layout_t *L,
                               const velum_theme_t *t, const rowplan_t *p,
                               float y, float rh) {
    float s = L->s;
    float cx = L->content_x, cw = L->content_w;
    const velum_item_t *it = p->it;
    int32_t bar_focused = (p->vis_index == c->item && c->overlay == VELUM_OVERLAY_NONE &&
                           velum_focus_visible(c));
    velum_paint_action_bar(c, it, cx, y, cw, t, s, bar_focused, p->vis_index);
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, (int32_t)(it - c->items),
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
        c->rows[c->row_n].page = 0;
        c->rows[c->row_n].vis_index = p->vis_index;
        c->rows[c->row_n].select_form = 0;
        c->row_n++;
    }
}

/* A focusable row: its label column, the restart badge, the detail cue and the widget in
 * the right-hand column, then the row's own hit zone and rows-table entry. */
static void draw_focusable_row(velum_context_t *c, const velum_layout_t *L,
                               const velum_theme_t *t, const rowplan_t *p,
                               float y, float rh) {
    float s = L->s;
    float cx = L->content_x, cw = L->content_w;
    const velum_item_t *it = p->it;
    int32_t focused = (p->vis_index == c->item && c->overlay == VELUM_OVERLAY_NONE &&
                       velum_focus_visible(c));

    velum_color_t label_col = it->disabled ? t->text_disabled : t->text_primary;
    float body = t->type_body * s;
    float two_line = (it->subtitle && *it->subtitle) ? 1.0f : 0.0f;
    /* Two lines are centred as one block, not as a line plus a stray offset: the label and
     * its subtitle share a single optical centre, which is what makes a two-line row read
     * level with the switch opposite it. */
    float cap = t->type_caption * s;
    float sub_off = body * 1.18f;
    float block_h = sub_off + cap;
    float ly = two_line ? y + (rh - block_h) * 0.5f : y + rh * 0.5f - body * 0.52f;

    float right_w;
    switch (it->kind) {
        case VELUM_ITEM_SWITCH: right_w = 60.0f * s; break;
        case VELUM_ITEM_SLIDER: right_w = cw * 0.42f; break;
        case VELUM_ITEM_SEGMENTED: right_w = cw * 0.50f; break;
        case VELUM_ITEM_DROPDOWN:
        case VELUM_ITEM_PAGED_LIST: right_w = cw * 0.42f; break;
        case VELUM_ITEM_ROW:
        case VELUM_ITEM_PICKER:
            /* A row's right column is exactly as wide as its badge: a reserved 32% would
             * leave the label short of a short badge and make the column look hollow. A picker
             * is the same button row and normally carries no badge, so it draws nothing there. */
            right_w = (it->right_badge && *it->right_badge)
                          ? velum_measure(c, it->right_badge, 1, body) + t->pad_x * s
                          : 0.0f;
            if (right_w > 0.0f && right_w < 60.0f * s) right_w = 60.0f * s;
            if (right_w > cw * 0.32f) right_w = cw * 0.32f;
            break;
        default: right_w = cw * 0.32f; break;
    }
    if (right_w > cw * 0.58f) right_w = cw * 0.58f;
    if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
    if (right_w < 0.0f) right_w = 0.0f;

    /* A segmented row whose options do not fit as pills becomes a stepper and hands the space
     * back to the label. The decision is stored on the row so input acts on the same form. */
    int32_t select_form = 0;
    if (it->kind == VELUM_ITEM_SEGMENTED &&
        !velum_segmented_fits_pills(c, it, right_w, t, s)) {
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
        bw = velum_measure(c, badge, 2, bs) + t->badge_pad_x * s;
        bh = t->line_caption * s + 8.0f * s;
        badge_x = cx + label_w - bw;
    }

    float label_max = label_w;
    if (show_badge) {
        label_max = label_w - bw - gap;
        if (label_max < 12.0f * s) label_max = 12.0f * s;
    }

    /* The detail cue sits on the label's own line, immediately after the title: it is a
     * shortcut legend for the row, not a control. It is drawn as a rounded-square keycap
     * holding only the key, with the verb as plain text beside it, so it can never be
     * mistaken for the pill-shaped switch in the control column. At rest it is a quiet `i`
     * in the same square, so an unfocused page is not peppered with fake controls.
     *
     * The focused cue's width is reserved even at rest: the title's truncation point must
     * not move when focus arrives or departs. */
    int32_t show_info = (it->detail_text && *it->detail_text) ? 1 : 0;
    int32_t modal_open = (c->overlay == VELUM_OVERLAY_INFO && c->info.from_row &&
                          p->vis_index == c->item);
    int32_t row_active = focused || modal_open;
    float chip_h = t->line_caption * s;
    float chip_r = 4.0f * s;
    float kv_gap = 4.0f * s;
    float title_gap = 8.0f * s;
    char key_buf[32];
    const char *verb = NULL;
    float key_w = chip_h, verb_w = 0.0f, cue_w = chip_h, chip_x = cx;
    float slot_r = show_badge ? badge_x - gap : cx + label_w;
    if (show_info) {
        split_detail_hint(velum_str(c, VELUM_STR_HINT_DETAIL), key_buf, sizeof key_buf,
                          &verb);
        float key_pad = verb ? 8.0f * s : 12.0f * s;
        key_w = velum_measure(c, key_buf, 2, cap) + key_pad;
        if (key_w < chip_h) key_w = chip_h;
        /* The cue may never eat the title: 45% of the label column is its whole budget. */
        float cue_budget = label_w * 0.45f;
        if (key_w > cue_budget) key_w = cue_budget;
        if (verb) {
            float avail = cue_budget - key_w - kv_gap;
            float raw_w = velum_measure(c, verb, 2, cap);
            if (avail >= 12.0f * s) {
                verb_w = raw_w < avail ? raw_w : avail;
            } else {
                verb = NULL;   /* The key alone still says there is a key to press. */
            }
        }
        float active_w = key_w + (verb ? kv_gap + verb_w : 0.0f);
        cue_w = row_active ? active_w : chip_h;
        float room = (slot_r - cx) - active_w - gap;
        if (room < 12.0f * s) room = 12.0f * s;
        label_max = room;
    }

    float wx = cx + cw - right_w;

    velum_text(c, cx, ly, label_max, it->label, 1, label_col, 0);
    if (two_line)
        velum_text(c, cx, ly + sub_off, label_w, it->subtitle, 2,
                   it->disabled ? t->text_disabled : t->text_secondary, 0);

    if (show_info) {
        float vis_lw = (it->label && *it->label) ? velum_measure(c, it->label, 1, body) : 0.0f;
        if (vis_lw > label_max) vis_lw = label_max;
        chip_x = vis_lw > 0.0f ? cx + vis_lw + title_gap : cx;
        if (chip_x + cue_w > slot_r) chip_x = slot_r - cue_w;
        if (chip_x < cx) chip_x = cx;
        float chip_y = ly + body * 0.52f - chip_h * 0.5f;

        if (row_active) {
            /* A keycap, not a pill: surface_sunken well, a square corner, and no capsule. */
            velum_cmd_t *key = velum_cmd_push(c, VELUM_CMD_RECT);
            if (key) {
                key->x = chip_x; key->y = chip_y; key->w = key_w; key->h = chip_h;
                key->radius = chip_r;
                key->fill = t->surface_sunken;
                key->fill2 = key->fill;
                velum_border(key, modal_open ? t->accent
                                  : (it->disabled ? t->hairline : t->hairline_strong),
                             1.0f * s);
            }
            velum_text(c, chip_x, chip_y + chip_h * 0.5f - cap * 0.52f, key_w, key_buf, 2,
                       modal_open ? t->accent
                                  : (it->disabled ? t->text_secondary : t->text_primary),
                       1);
            if (verb && verb_w > 0.0f)
                velum_text(c, chip_x + key_w + kv_gap,
                           chip_y + chip_h * 0.5f - cap * 0.52f, verb_w, verb, 2,
                           modal_open ? t->accent : t->text_secondary, 0);
        } else {
            /* Quiet at rest: the same square with a bare `i` and no fill. */
            velum_cmd_t *dot = velum_cmd_push(c, VELUM_CMD_RECT);
            if (dot) {
                dot->x = chip_x; dot->y = chip_y; dot->w = chip_h; dot->h = chip_h;
                dot->radius = chip_r;
                dot->fill = velum_color_mul_a(&t->hairline_strong, 0.0f);
                dot->fill2 = dot->fill;
                velum_border(dot, it->disabled ? t->hairline : t->hairline_strong, 1.0f * s);
            }
            velum_text(c, chip_x, chip_y + chip_h * 0.5f - cap * 0.52f, chip_h, "i", 2,
                       it->disabled ? t->text_disabled : t->text_secondary, 1);
        }

        /* The touch target is the platform minimum, anchored at the cue's left edge so a tap
         * just after the title still opens the detail, and stopped at the control column. */
        float zw = cue_w + 8.0f * s;
        if (zw < VELUM_TOUCH_MIN_DP * s) zw = VELUM_TOUCH_MIN_DP * s;
        float zh = rh > VELUM_TOUCH_MIN_DP * s ? rh : VELUM_TOUCH_MIN_DP * s;
        float zx = chip_x - 4.0f * s;
        float zlim = wx - zw;
        if (zx > zlim) zx = zlim;
        if (zx < cx) zx = cx;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN,
                       (int32_t)(it - c->items), p->vis_index, 0, zx,
                       y + rh * 0.5f - zh * 0.5f, zw, zh, VELUM_ZONE_PRIO_PART);
    }

    /* A restart badge belongs to the row, not to its widget: any kind can need one. */
    if (show_badge) {
        float by = ly + body * 0.52f - bh * 0.5f;
        velum_cmd_t *chip = velum_cmd_push(c, VELUM_CMD_RECT);
        if (chip) {
            chip->x = badge_x; chip->y = by; chip->w = bw; chip->h = bh;
            chip->radius = bh * 0.5f;
            chip->fill = velum_color_mul_a(&t->warn, 0.0f);   /* outline only */
            chip->fill2 = chip->fill;
            velum_border(chip, velum_color_mul_a(&t->warn, 0.6f), 1.0f * s);
        }
        velum_text(c, badge_x, by + bh * 0.5f - bs * 0.52f, bw, badge, 2, t->warn, 1);
    }

    switch (it->kind) {
        case VELUM_ITEM_SWITCH: {
            float on_t = velum_item_pos(c, it, it->value.i ? 1.0f : 0.0f);
            velum_paint_switch(c, it, p->vis_index, wx, y, right_w, rh, on_t,
                               t->surface_sunken,
                               it->disabled ? t->text_disabled : t->accent, s);
            break;
        }
        case VELUM_ITEM_SEGMENTED:
            if (select_form)
                velum_paint_select_value(c, it, wx, y, right_w, rh, body, t, s, focused,
                                         it->disabled, p->vis_index);
            else
                velum_paint_segmented(c, it, p->vis_index, wx, y, right_w, rh, t, s);
            break;
        case VELUM_ITEM_SLIDER:
            velum_paint_slider(c, it, p->vis_index, wx, y, right_w, rh, t, s);
            break;
        case VELUM_ITEM_DROPDOWN:
        case VELUM_ITEM_PAGED_LIST:
            velum_paint_select_value(c, it, wx, y, right_w, rh, body, t, s, focused,
                                     it->disabled, p->vis_index);
            break;
        case VELUM_ITEM_ROW:
        default: {
            if (it->right_badge && *it->right_badge) {
                velum_text(c, wx, y + rh * 0.5f - body * 0.52f, right_w, it->right_badge, 1,
                           t->text_secondary, 2);
            }
            break;
        }
    }

    /* The row itself is a low-priority zone; the sub-controls above win inside it. */
    velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, (int32_t)(it - c->items),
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

static void draw_rows(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                      const rowplan_t *rows, int32_t n) {
    /* The layout is authoritative for the root ticker; only the focused list-backed row may
     * arm it, and never while an overlay is on top. */
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;

    draw_focus_pill(c, L, t, n);

    for (int32_t i = 0; i < n; ++i) {
        const rowplan_t *p = &rows[i];
        const velum_item_t *it = p->it;
        float y = L->content_y + p->y - L->scroll;
        float rh = p->h;
        if (y + rh < L->content_y - rh || y > L->content_y + L->content_h + rh) continue;

        if (it->is_static) draw_static_row(c, L, t, it, y, rh);
        else if (it->kind == VELUM_ITEM_ACTION_BAR) draw_action_bar_row(c, L, t, p, y, rh);
        else draw_focusable_row(c, L, t, p, y, rh);
    }
}

static void draw_scrollbar(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                           float total_h) {
    float s = L->s;
    if (total_h <= L->content_h || L->content_h <= 0.0f) return;
    float frac = L->content_h / total_h;
    float bar_h = L->content_h * frac;
    float max_scroll = total_h - L->content_h;
    float at = max_scroll > 0.0f ? L->scroll / max_scroll : 0.0f;
    if (at < 0.0f) at = 0.0f;
    if (at > 1.0f) at = 1.0f;
    float bar_y = L->content_y + (L->content_h - bar_h) * at;
    velum_rect_fill(c, L->x + L->w - 4.0f * s, bar_y, 2.0f * s, bar_h, 1.0f * s,
                    velum_color_mul_a(&t->text_secondary, 0.35f));
}

/* ------------------------------------------------------------------------------------------ */
/* Presets                                                                                     */

/* Plans the page's rows, scrolls focus into view, and draws them inside the content clip with
 * the page-transition transform applied to the rows only, so the viewport itself never moves.
 * Both panel presets share this tail; only the frame around it differs. */
static void layout_page_body(velum_context_t *c, velum_layout_t *L, const velum_theme_t *t,
                             float page_dy, float page_a) {
    rowplan_t *rows = NULL;
    float total_h = 0.0f, focus_y = 0.0f, focus_h = 0.0f, focus_lead_y = 0.0f;
    int32_t n = plan_rows(c, L, t, &rows, &total_h, &focus_y, &focus_h, &focus_lead_y);
    scroll_to_focus(c, total_h, L->content_h, focus_y, focus_h, focus_lead_y,
                    t->row_gap * L->s);
    L->scroll = c->scroll.x;

    /* The viewport must clear the focus pill's own pad and ring, or the first and last row
     * lose their top/bottom edge to the scissor. */
    clip_content_push(c, L, t);
    int32_t rows_start = c->cmd_n;
    draw_rows(c, L, t, rows, n);
    velum_cmds_transform(c, rows_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);
    velum_clip_pop(c);

    draw_scrollbar(c, L, t, total_h);
}

/* The rail action's icons. A door with an outward arrow or a power ring, built from rects so no
 * font glyph or image asset is needed. Chrome, not a row: the action is drawn here, registers
 * its own hit zone, and takes no place in a page. */
static void rail_icon_power(velum_context_t *c, float icx, float icy, float is, float sw,
                            velum_color_t ink) {
    float rx = icx - is * 0.5f, ry = icy - is * 0.5f;
    velum_clip_push(c, rx - sw, ry + is * 0.17f, is + sw * 2.0f, is * 0.83f + sw * 2.0f);
    velum_cmd_t *r = velum_cmd_push(c, VELUM_CMD_RECT);
    if (r) {
        r->x = rx; r->y = ry; r->w = is; r->h = is;
        r->radius = is * 0.5f;
        r->fill = (velum_color_t){ 0.0f, 0.0f, 0.0f, 0.0f };
        r->fill2 = r->fill;
        velum_border(r, ink, sw);
    }
    velum_clip_pop(c);
    velum_rect_fill(c, icx - sw * 0.5f, icy - is * 0.66f, sw, is * 0.66f, sw * 0.5f, ink);
}

static void rail_icon_exit(velum_context_t *c, float icx, float icy, float is, float sw,
                           velum_color_t ink) {
    float dh = is * 0.88f, dw = is * 0.56f;
    float dx = icx - is * 0.5f, dy = icy - dh * 0.5f;
    velum_cmd_t *d = velum_cmd_push(c, VELUM_CMD_RECT);
    if (d) {
        d->x = dx; d->y = dy; d->w = dw; d->h = dh;
        d->radius = is * 0.10f;
        d->fill = (velum_color_t){ 0.0f, 0.0f, 0.0f, 0.0f };
        d->fill2 = d->fill;
        velum_border(d, ink, sw * 0.8f);
    }
    /* Handle, then the arrow leaving through the door. */
    velum_rect_fill(c, dx + dw - sw * 1.7f, icy - sw * 0.5f, sw * 0.9f, sw * 0.9f,
                    sw * 0.45f, ink);
    float ax0 = dx + dw * 0.55f;
    float ax1 = icx + is * 0.48f;
    velum_rect_fill(c, ax0, icy - sw * 0.5f, ax1 - ax0, sw, sw * 0.5f, ink);
    float head = is * 0.26f, hx = ax1 - head, step = head / 3.0f;
    for (int k = 0; k < 3; ++k) {
        float h = is * 0.34f * (1.0f - 0.30f * (float)k);
        velum_rect_fill(c, hx + step * (float)k, icy - h * 0.5f, step + 0.5f, h, 0.5f, ink);
    }
}

static void draw_rail_icon(velum_context_t *c, int32_t icon, float icx, float icy,
                           float is, float sw, velum_color_t ink) {
    if (icon == VELUM_RAIL_ICON_EXIT) rail_icon_exit(c, icx, icy, is, sw, ink);
    else rail_icon_power(c, icx, icy, is, sw, ink);
}

/* The rail action is a top-level action, not a round button and not a second focus style.
 * The card sidebar reuses the categories' selected-row treatment: a faint `surface_raised` row
 * with no border, plus the same left focus bar at the row's leading edge. The drawer rail has no
 * fill at all: only the icon brightens and the bar appears at the page indicator's X. The
 * destructive colour lives in the icon, the label and the bar, never in a tinted slab, so it
 * cannot mix into an opaque "liver" red over a cool panel or fight an accent-green theme. */
static void draw_rail_action(velum_context_t *c, const velum_theme_t *t, float s,
                             float x, float w, float bottom, float row_h, int wide) {
    if (!c->rail_set) return;
    float pad = t->pad_x * s, gap = t->row_gap * s;
    float f = velum_clampf(c->rail_anim.x, 0.0f, 1.0f);
    float is = t->type_body * s, sw = t->glow_width * s;
    float touch = VELUM_TOUCH_MIN_DP * s;
    velum_color_t focus = c->rail_destructive ? t->danger : t->accent;
    velum_color_t rest_ink = velum_color_mix(&t->text_secondary, &t->text_disabled, 0.30f);
    velum_color_t ink = velum_color_mix(&rest_ink, &focus, f);
    float radius = t->radius_row * s;

    if (wide) {
        float rh = row_h;
        if (rh < touch) rh = touch;
        float ry = bottom - rh;
        velum_rect_fill(c, x, ry - gap, w, 1.0f * s, 0.5f * s, t->hairline);
        if (f > 0.01f) {
            /* Exactly the selected category's fill: state is a faint raised row, not a red
             * button. The spring fades it in from the panel colour. */
            velum_color_t fill = t->surface_raised;
            fill.a *= f;
            velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
            if (k) {
                k->x = x; k->y = ry; k->w = w; k->h = rh;
                k->radius = radius;
                k->fill = fill;
                k->fill2 = fill;
            }
            velum_rect_fill(c, x, ry + rh * 0.18f, 3.0f * s, rh * 0.64f, 1.5f * s,
                            velum_color_mul_a(&focus, f));
        }
        float icon_x = x + pad * 0.62f;
        float icx = icon_x + is * 0.5f, icy = ry + rh * 0.5f;
        draw_rail_icon(c, c->rail_icon, icx, icy, is, sw, ink);
        if (c->rail_label && *c->rail_label) {
            float lx = icon_x + is + gap * 0.5f;
            float lw = x + w - lx;
            if (lw > 0.0f)
                velum_text(c, lx, ry + rh * 0.5f - t->type_body * s * 0.52f, lw,
                           c->rail_label, 1, ink, 0);
        }
        float zh = rh > touch ? rh : touch;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, -1, 0,
                       x, ry + (rh - zh) * 0.5f, w, zh, VELUM_ZONE_PRIO_ROW);
    } else {
        float tile = row_h;
        if (tile > w - pad * 0.4f) tile = w - pad * 0.4f;
        if (tile <= 0.0f) return;
        float tx = x + (w - tile) * 0.5f;
        float ty = bottom - tile;
        velum_rect_fill(c, x + pad * 0.35f, ty - gap, w - pad * 0.7f, 1.0f * s, 0.5f * s,
                        t->hairline);
        if (f > 0.01f) {
            /* No tile: the drawer's selected icons have no fill either. The bar is the whole
             * focus marker, at the page indicator's exact X. */
            velum_rect_fill(c, x + 3.0f * s, ty + tile * 0.18f, 3.0f * s, tile * 0.64f,
                            1.5f * s, velum_color_mul_a(&focus, f));
        }
        draw_rail_icon(c, c->rail_icon, tx + tile * 0.5f, ty + tile * 0.5f, is, sw, ink);
        float zw = tile > touch ? tile : touch;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_RAIL_ACTION, -1, -1, 0,
                       tx + (tile - zw) * 0.5f, ty + (tile - zw) * 0.5f, zw, zw,
                       VELUM_ZONE_PRIO_ROW);
    }
}

static void layout_drawer(velum_context_t *c, velum_layout_t *L, const velum_theme_t *t,
                          float open_t) {
    float s = L->s;
    float rail = t->rail_width * s;
    float pad = t->pad_x * s;
    float rail_f = velum_clampf(c->rail_anim.x, 0.0f, 1.0f);
    float tab_a = 1.0f - (1.0f - t->rail_tab_dim) * rail_f;
    float body_w = t->drawer_w * s;
    float total_w = rail + body_w;
    float avail = L->W - L->ins_l - L->ins_r - pad * 1.2f;
    if (total_w > avail) {
        total_w = avail;
        body_w = total_w - rail;
        if (body_w < rail) { rail = total_w * 0.15f; body_w = total_w - rail; }
    }

    L->w = total_w;
    /* Stop the panel above the hint bar: the bar is painted last and owns the bottom of the safe
     * area, so a panel that ran under it would be covered rather than shortened. */
    float max_h = L->H - L->ins_t - L->ins_b - pad * 0.6f - hint_bar_reserve(t, s);
    if (max_h < 0.0f) max_h = 0.0f;
    L->h = max_h;
    if (L->h > t->drawer_max_h * s) L->h = t->drawer_max_h * s;
    /* The panel is laid out where it belongs and slid into place by the final transform, so hit
     * zones and the hit-test rect never move with the animation. */
    L->x = L->ins_l + pad * 0.6f;
    L->y = L->ins_t + pad * 0.6f;

    c->panel_x = L->x; c->panel_y = L->y; c->panel_w = L->w; c->panel_h = L->h;

    int32_t panel_start = c->cmd_n;
    velum_paint_panel(c, L, t, open_t, 0);

    /* Category rail along the panel's left edge. The indicator is one rect that follows the
     * page spring, and the labels cross-fade with it instead of flipping a frame ahead. */
    float ry = L->y + pad * 2.0f;
    float rh = t->rail_row_h * s;
    float rstep = rh + t->row_gap * s * 0.6f;

    if (c->page_count > 0) {
        float bar_y = ry + c->tab_anim.x * rstep;
        velum_rect_fill(c, L->x + 5.0f * s, bar_y + rh * 0.18f, 3.0f * s, rh * 0.64f,
                        1.5f * s, velum_color_mul_a(&t->accent, tab_a));
    }
    for (uint32_t p = 0; p < c->page_count && p < 16; ++p) {
        const char *g = (c->pages[p].glyph && *c->pages[p].glyph) ? c->pages[p].glyph
                                                                 : c->pages[p].title;
        velum_color_t col = velum_color_mix(&t->text_disabled, &t->text_primary,
                                            velum_clampf(1.0f - fabsf(c->tab_anim.x - (float)p),
                                                         0.0f, 1.0f));
        float size = t->type_body * s;
        float tab_y = ry + (float)p * rstep;
        velum_text(c, L->x, tab_y + rh * 0.5f - size * 0.52f, rail, g, 1, col, 1);
        c->tabs[c->tab_n].x = L->x + 2.0f * s;
        c->tabs[c->tab_n].y = tab_y;
        c->tabs[c->tab_n].w = rail - 4.0f * s;
        c->tabs[c->tab_n].h = rh;
        c->tabs[c->tab_n].index = (int32_t)p;
        float tab_zh = rh > VELUM_TOUCH_MIN_DP * s ? rh : VELUM_TOUCH_MIN_DP * s;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0, (int32_t)p,
                       c->tabs[c->tab_n].x, c->tabs[c->tab_n].y + (rh - tab_zh) * 0.5f,
                       c->tabs[c->tab_n].w, tab_zh, VELUM_ZONE_PRIO_ROW);
        c->tab_n++;
    }
    draw_rail_action(c, t, s, L->x + 2.0f * s, rail - 4.0f * s,
                     L->y + L->h - pad * 0.9f, t->rail_row_h * s, 0);

    L->content_x = L->x + rail;
    L->content_w = L->x + L->w - pad * 0.7f - L->content_x;

    /* Header. */
    float hy = L->y + pad * 0.85f;
    velum_text(c, L->content_x, hy, L->content_w,
               c->title ? c->title : velum_str(c, VELUM_STR_SETTINGS), 0, t->text_primary, 0);
    float head_h = t->type_title * s * 1.45f;
    if (c->subtitle && *c->subtitle) {
        velum_text(c, L->content_x, hy + head_h, L->content_w, c->subtitle, 2,
                   t->text_secondary, 0);
        head_h += t->type_caption * s * 1.7f;
    }

    velum_rect_fill(c, L->content_x, hy + head_h + pad * 0.5f, L->content_w, 1.0f * s,
                    0.5f * s, t->hairline);

    float page_title_y = hy + head_h + pad * 0.72f;
    const char *pt = c->page_count ? c->pages[c->page].title : "";
    /* The page title and its rows enter from the direction of travel; the rows are transformed
     * inside their own clip, so the viewport itself does not move. */
    float page_t = velum_clampf(c->page_anim.x, 0.0f, 1.0f);
    float page_dy = (1.0f - page_t) * (float)c->page_dir * t->button_gap * s;
    float page_a = 0.15f + 0.85f * page_t;
    int32_t content_start = c->cmd_n;
    velum_text(c, L->content_x, page_title_y, L->content_w, pt, 2, t->accent, 0);
    velum_cmds_transform(c, content_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = page_title_y + t->type_caption * s * 2.1f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    layout_page_body(c, L, t, page_dy, page_a);
    /* While the rail action holds focus the page title and rows recede; the product header and
     * the category column stay put, so the eye keeps the panel's frame and the action gains the
     * only full-strength focus. */
    if (rail_f > 0.0f)
        velum_cmds_transform(c, content_start, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                             1.0f - (1.0f - t->rail_dim) * rail_f, 0);

    /* The whole drawer enters and leaves as one: it slides in from the left edge and fades with
     * the same progress that drives the glass and the dim. */
    velum_cmds_transform(c, panel_start, 0.0f, 0.0f, 1.0f,
                         -(1.0f - open_t) * (total_w * 0.35f), 0.0f, open_t, 1);
}

static void layout_card(velum_context_t *c, velum_layout_t *L, const velum_theme_t *t,
                        float open_t) {
    float s = L->s;
    float pad = t->pad_x * s;
    float rail_f = velum_clampf(c->rail_anim.x, 0.0f, 1.0f);
    float tab_a = 1.0f - (1.0f - t->rail_tab_dim) * rail_f;

    float cw = t->max_card_w * s, chh = t->max_card_h * s;
    float avail_w = L->W - L->ins_l - L->ins_r - pad * 1.4f;
    /* The hint bar owns the bottom of the safe area, so the card's budget ends above it. Doing
     * this before the clamp (rather than nudging the placed card later) is what makes the fit
     * guaranteed on a viewport so short that the nudge would hit the top edge. */
    float top_edge = L->ins_t + pad * 0.7f;
    float hint_top = L->H - L->ins_b - hint_bar_reserve(t, s);
    float avail_h = hint_top - top_edge;
    if (avail_h < 0.0f) avail_h = 0.0f;
    if (cw > avail_w) cw = avail_w;
    if (chh > avail_h) chh = avail_h;

    L->w = cw;
    L->h = chh;
    L->x = L->ins_l + (L->W - L->ins_l - L->ins_r - cw) * 0.5f;
    /* Laid out settled and placed by the final transform: hit zones and the hit-test rect stay
     * where the card ends up, never where it currently is mid-animation. */
    L->y = L->ins_t + (L->H - L->ins_t - L->ins_b - chh) * 0.5f;

    /* Centring in the full height can still put the card under the bar on an odd viewport; the
     * shift keeps it above, and the clamp above already guarantees the shift has room. */
    if (L->y + L->h > hint_top) {
        L->y = hint_top - L->h;
        if (L->y < top_edge) L->y = top_edge;
    }

    c->panel_x = L->x; c->panel_y = L->y; c->panel_w = L->w; c->panel_h = L->h;

    int32_t panel_start = c->cmd_n;
    velum_paint_panel(c, L, t, open_t, 0);

    float side_w = t->card_side_w * s;
    if (side_w > cw * 0.40f) side_w = cw * 0.40f;

    float sx = L->x + pad * 0.8f;
    float sy = L->y + pad * 0.8f;
    velum_text(c, sx, sy, side_w - pad * 0.4f,
               c->title ? c->title : velum_str(c, VELUM_STR_SETTINGS), 2,
               t->text_secondary, 0);

    float ry0 = sy + t->type_caption * s * 2.1f;
    float rh = t->card_side_row_h * s;
    float rstep = rh + t->row_gap * s * 0.5f;

    /* One active pill and one accent bar, following the page spring, so a category change
     * glides instead of cutting. The labels cross-fade with it. */
    if (c->page_count > 0) {
        float ry = ry0 + c->tab_anim.x * rstep;
        velum_rect_fill(c, sx - pad * 0.3f, ry, side_w - pad * 0.2f, rh, t->radius_row * s,
                        t->surface_raised);
        velum_rect_fill(c, sx - pad * 0.3f, ry + rh * 0.18f, 3.0f * s, rh * 0.64f, 1.5f * s,
                        velum_color_mul_a(&t->accent, tab_a));
    }

    for (uint32_t p = 0; p < c->page_count && p < 16; ++p) {
        float ry = ry0 + (float)p * rstep;
        velum_color_t col = velum_color_mix(&t->text_secondary, &t->text_primary,
                                            velum_clampf(1.0f - fabsf(c->tab_anim.x - (float)p),
                                                         0.0f, 1.0f));
        float size = t->type_body * s;
        velum_text(c, sx + pad * 0.32f, ry + rh * 0.5f - size * 0.52f, side_w - pad * 0.8f,
                   c->pages[p].title, 1, col, 0);
        c->tabs[c->tab_n].x = sx - pad * 0.3f;
        c->tabs[c->tab_n].y = ry;
        c->tabs[c->tab_n].w = side_w - pad * 0.2f;
        c->tabs[c->tab_n].h = rh;
        c->tabs[c->tab_n].index = (int32_t)p;
        float tab_zh = rh > VELUM_TOUCH_MIN_DP * s ? rh : VELUM_TOUCH_MIN_DP * s;
        velum_zone_add(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0, (int32_t)p,
                       c->tabs[c->tab_n].x, c->tabs[c->tab_n].y + (rh - tab_zh) * 0.5f,
                       c->tabs[c->tab_n].w, tab_zh, VELUM_ZONE_PRIO_ROW);
        c->tab_n++;
    }
    float action_x = sx - pad * 0.3f, action_w = side_w - pad * 0.2f;
    draw_rail_action(c, t, s, action_x, action_w, L->y + L->h - pad * 0.9f, rh, 1);

    float div_x = L->x + side_w + pad * 0.45f;
    velum_rect_fill(c, div_x, sy, 1.0f * s, L->h - pad * 1.6f, 0.5f * s, t->hairline);

    L->content_x = div_x + pad * 0.85f;
    L->content_w = L->x + L->w - pad * 0.9f - L->content_x;

    const char *pt = c->page_count ? c->pages[c->page].title : "";
    float page_t = velum_clampf(c->page_anim.x, 0.0f, 1.0f);
    float page_dy = (1.0f - page_t) * (float)c->page_dir * t->button_gap * s;
    float page_a = 0.15f + 0.85f * page_t;
    int32_t content_start = c->cmd_n;
    velum_text(c, L->content_x, sy, L->content_w, pt, 0, t->text_primary, 0);
    velum_cmds_transform(c, content_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = sy + t->type_title * s * 1.9f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    layout_page_body(c, L, t, page_dy, page_a);
    /* The rail action owns the only full-strength focus: the page title and rows recede while
     * the category column and its dimmed active bar stay as the page anchor. */
    if (rail_f > 0.0f)
        velum_cmds_transform(c, content_start, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                             1.0f - (1.0f - t->rail_dim) * rail_f, 0);

    /* The card rises a little and scales up from 0.96 about its own centre while it fades in.
     * The content clip is scaled with it, so nothing is cut at the edges. */
    velum_cmds_transform(c, panel_start, L->x + L->w * 0.5f, L->y + L->h * 0.5f,
                         0.96f + 0.04f * open_t, 0.0f, (1.0f - open_t) * pad * 0.75f,
                         open_t, 1);
}

/* ------------------------------------------------------------------------------------------ */

static void cmd_reset(velum_context_t *c) {
    c->cmd_n = 0;
    c->row_n = 0;
    c->tab_n = 0;
    c->zone_n = 0;
    c->text_arena_used = 0;
}

/* dp -> px for this frame. One design, four viewing conditions: the theme stays in dp and this
 * is the only place a dp becomes a pixel, so the same 400 dp drawer is physically constant on a
 * handheld and perceptually constant on a television.
 *
 * AUTO is the historical rule and is deliberately left uncapped by the viewport-fit rule, so a
 * host that never sets velum_config_t::display_class is byte-identical to the pre-field library.
 * Every other class adds a fit cap: a panel that cannot fit its own slimmest layout reads as a
 * bug, not as a design decision, so the scale gives way to the safe area. The survival cap after
 * user_scale is class-independent: even a host that asks for 2x cannot push the drawer off the
 * screen, because nothing else in the library may size the panel. */
static float scale_for(uint32_t w, uint32_t h, float dpi, float ins_l, float ins_t,
                       float ins_r, float ins_b, const velum_config_t *cfg) {
    float fw = w > 0 ? (float)w : 1280.0f;
    float fh = h > 0 ? (float)h : 720.0f;
    float short_px = fw < fh ? fw : fh;

    /* The design's slimmest honest layout is about 460 x 560 dp: the two-column card plus its
     * hint bar. Compute the cap from the safe area, not the viewport, so a notch or a TV overscan
     * inset reduces the budget instead of being overrun. */
    float safe_w = fw - ins_l - ins_r;
    if (safe_w < 1.0f) safe_w = fw;
    float safe_h = fh - ins_t - ins_b;
    if (safe_h < 1.0f) safe_h = fh;

    float density = (isfinite(dpi) && dpi > 0.0f) ? dpi / 160.0f : 0.0f;
    float user = (isfinite(cfg->user_scale) && cfg->user_scale > 0.0f) ? cfg->user_scale : 1.0f;

    float base;
    switch (cfg->display_class) {
        case VELUM_DISPLAY_HANDHELD:
            /* Physical consistency: 160 dpi is the design baseline, and 0.70 places a 420 dpi
             * phone at ~1.84 rather than the 2.6 that a literal dpi/160 would give, which would
             * leave a 360 dp virtual screen where the design assumes 720. */
            base = density > 0.0f ? density * 0.70f : (short_px / 720.0f) * 1.12f;
            base = velum_clampf(base, 0.85f, 3.0f);
            break;
        case VELUM_DISPLAY_TABLET:
            /* Same physical type as a handheld, a little larger for the longer viewing distance. */
            base = density > 0.0f ? density * 0.85f : (short_px / 720.0f) * 0.80f;
            base = velum_clampf(base, 0.85f, 3.0f);
            break;
        case VELUM_DISPLAY_DESKTOP:
            /* dpi is the platform's logical density here, so a Retina panel reports 320 and lands
             * at 2.0, not at the 3.0 its physical ppi would suggest. */
            base = density > 0.0f ? density : (short_px / 1080.0f);
            base = velum_clampf(base, 0.85f, 3.5f);
            break;
        case VELUM_DISPLAY_TV:
            /* Viewport-driven on purpose: a TV's dpi is meaningless from three metres, and the
             * 1.20 factor puts body type at ~3% of screen height, inside the 10-foot range. */
            base = (short_px / 720.0f) * 1.20f;
            base = velum_clampf(base, 0.85f, 4.0f);
            break;
        case VELUM_DISPLAY_AUTO:
        default:
            base = velum_clampf(short_px / 720.0f, 0.85f, 2.5f);
            break;
    }

    /* Only a class that promises a fit gets the fit cap: AUTO must stay exactly historical. */
    if (cfg->display_class != VELUM_DISPLAY_AUTO) {
        float fit_h = safe_h / 560.0f;
        float fit_w = safe_w / 460.0f;
        float fit_cap = fit_h < fit_w ? fit_h : fit_w;
        if (fit_cap < 0.5f) fit_cap = 0.5f;
        if (base > fit_cap) base = fit_cap;
    }

    float s = base * user;

    /* Last line of defence, for every class including AUTO: the panel and the hint bar must
     * still fit the safe area even when the host asks for a large user_scale on a small screen. */
    float surv_h = safe_h / 400.0f;
    float surv_w = safe_w / 320.0f;
    float surv_cap = surv_h < surv_w ? surv_h : surv_w;
    if (surv_cap < 0.5f) surv_cap = 0.5f;
    if (s > surv_cap) s = surv_cap;
    if (s < 0.5f) s = 0.5f;
    return s;
}

void velum_layout_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi) {
    cmd_reset(c);

    const velum_theme_t *t = &c->theme;
    float open_t = velum_clampf(c->panel.x, 0.0f, 1.0f);
    /* Two independent layers. The menu layer needs the panel to exist; the toast layer does not,
     * so a host can confirm something to a player who never opened the menu. */
    int32_t show_menu = open_t > VELUM_ANIM_SNAP;
    int32_t show_toast = velum_toast_has_visible(c);
    if (!show_menu && !show_toast) return;

    velum_layout_t L;
    memset(&L, 0, sizeof L);
    L.W = (float)w;
    L.H = (float)h;
    L.ins_l = c->ins_l; L.ins_t = c->ins_t; L.ins_r = c->ins_r; L.ins_b = c->ins_b;
    L.s = scale_for(w, h, dpi, L.ins_l, L.ins_t, L.ins_r, L.ins_b, &c->cfg);

    /* Scroll offsets are stored in pixels, so a scale change (a docked phone, a rotated tablet, a
     * new user_scale) would otherwise jump the list. Rescale them, and let the pill be placed
     * rather than glided, exactly as a preset change does. */
    if (c->ui_scale > 0.0f && fabsf(L.s - c->ui_scale) > 1e-4f) {
        float ratio = L.s / c->ui_scale;
        c->scroll.x *= ratio; c->scroll.v *= ratio; c->scroll.target *= ratio;
        c->scroll_target *= ratio;
        c->scroll_band *= ratio;
        c->scroll_band_s.x *= ratio; c->scroll_band_s.v *= ratio;
        c->scroll_band_s.target *= ratio;
        c->info.scroll.x *= ratio; c->info.scroll.v *= ratio;
        c->info.scroll.target *= ratio;
        c->info.scroll_target *= ratio;
        c->focus_valid = 0;
    }
    c->ui_scale = L.s;

    if (show_menu) {
        /* The backdrop command first: dim, vignette and the blurred frame. All three ramp with the
         * panel, so the frozen frame is not dimmed a frame before the panel exists. `glass` ramps
         * the mix between the sharp frozen frame and its cached blur; the theme scales that mix,
         * so 1.0 (the default) is the historical look and 0 is a sharp frame on request. */
        velum_cmd_t *bd = velum_cmd_push(c, VELUM_CMD_BACKDROP);
        if (bd) {
            bd->x = 0; bd->y = 0; bd->w = L.W; bd->h = L.H;
            bd->fill = velum_color_mul_a(&t->bg_dim, open_t);
            bd->border = velum_color_mul_a(&t->bg_vignette, open_t);
            bd->glass = open_t * t->backdrop_blur;
        }

        if (c->layout == VELUM_LAYOUT_CARD_CENTER) layout_card(c, &L, t, open_t);
        else layout_drawer(c, &L, t, open_t);

        /* The overlay scrim covers the panel, so the overlay and the hint bar are drawn above it.
         * The hint bar adapts to the surface that is actually active. A surface that is already
         * closed keeps drawing while it fades out: it is visual only, so the root list
         * underneath is interactive from the frame the state returned. */
        if (c->overlay != VELUM_OVERLAY_NONE || c->overlay_closing != VELUM_OVERLAY_NONE)
            velum_layout_overlay(c, &L, t, open_t);
        paint_hint_bar(c, &L, t, open_t);
    }

    /* The toast channel is the highest Z-order layer: it is drawn last, above the panel, every
     * overlay and the hint bar, and it adds no hit zones. */
    if (show_toast) velum_toast_layout(c, &L, t);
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
    const velum_surface_ops_t *ops = velum_overlay_ops((velum_overlay_kind_t)c->overlay);
    int32_t surface = ops ? (int32_t)ops->hit_surface : VELUM_SURFACE_ROOT;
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