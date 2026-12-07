/* Layout and draw-list emission. The only place that knows about geometry.
 *
 * Every number comes from the theme (already scaled by the user's factor) multiplied by this
 * frame's ui_scale. Nothing here may invent a constant: the grid and the type ramp live in
 * docs/DESIGN_SPEC.md.
 *
 * This file owns the primitives (text, rects, clips, paragraphs, panels) and the two root
 * presets. The widgets and the surfaces draw through the same primitives, so a rect and its
 * hit zone can never disagree. */
#include "velum_draw.h"

#include <stdio.h>
#include <stdlib.h>

/* ------------------------------------------------------------------------------------------ */
/* Draw list primitives                                                                        */

velum_cmd_t *velum_cmd_push(velum_context_t *c, int32_t kind) {
    if (c->cmd_n >= VELUM_MAX_CMDS) return NULL;
    velum_cmd_t *k = &c->cmds[c->cmd_n++];
    memset(k, 0, sizeof *k);
    k->kind = kind;
    return k;
}

void velum_rect_fill(velum_context_t *c, float x, float y, float w, float h, float r,
                     velum_color_t fill) {
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = x; k->y = y; k->w = w; k->h = h; k->radius = r;
    k->fill = fill; k->fill2 = fill;
}

void velum_shadow(velum_cmd_t *k, const velum_theme_t *t, float s, float strength) {
    k->shadow.r = t->bg_vignette.r;
    k->shadow.g = t->bg_vignette.g;
    k->shadow.b = t->bg_vignette.b;
    k->shadow.a = 1.0f;
    k->shadow_blur = t->shadow_blur * s;
    k->shadow_off = t->shadow_offset_y * s;
    k->shadow_alpha = t->shadow_alpha * strength;
}

void velum_border(velum_cmd_t *k, velum_color_t col, float w) {
    k->border = col;
    k->border_w = w;
}

void velum_text(velum_context_t *c, float x, float y, float max_w, const char *s,
                int32_t tier, velum_color_t col, int32_t align) {
    if (!s || !*s) return;
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_TEXT);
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

/* Text at an explicit pixel size: a diagram scales by its own factor, not by ui_scale. */
void velum_text_px(velum_context_t *c, float x, float y, float max_w, const char *str,
                   int32_t tier, velum_color_t col, int32_t align, float size_px) {
    int32_t before = c->cmd_n;
    velum_text(c, x, y, max_w, str, tier, col, align);
    for (int32_t i = before; i < c->cmd_n; ++i) c->cmds[i].size = size_px;
}

void velum_clip_push(velum_context_t *c, float x, float y, float w, float h) {
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_CLIP);
    if (!k) return;
    k->x = x; k->y = y; k->w = w; k->h = h;
}

void velum_clip_pop(velum_context_t *c) {
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_CLIP);
    if (!k) return;
    k->h = -1.0f;   /* the pop marker */
}

/* The backend has one scissor, so a pop returns to the whole target. The content viewport clip
 * is pushed once around draw_rows; a nested clip (the row ticker's value window) must restore it
 * before the next row is drawn. */
void velum_clip_content_push(velum_context_t *c, const velum_layout_t *L,
                             const velum_theme_t *t) {
    float s = L->s;
    float clip_pad = (t->focus_pad_y + t->glow_width) * s;
    velum_clip_push(c, L->content_x - 10.0f * s, L->content_y - clip_pad,
                    L->content_w + 20.0f * s, L->content_h + clip_pad * 2.0f);
}

/* Applies one animated transform to the commands emitted since `from`.
 *
 * Text keeps its measured `size` and `max_w`: only the glyph quads and the advances are scaled,
 * so an animating label never re-runs its ellipsis or churns the glyph atlas mid-flight. A clip
 * with a height is the viewport and moves only when the caller scales it too (a pop is never
 * touched). An identity transform writes nothing, so a settled frame is byte-identical to the
 * one before animation existed. */
void velum_cmds_transform(velum_context_t *c, int32_t from, float cx, float cy, float scale,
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

/* ------------------------------------------------------------------------------------------ */
/* Hit zones and shared measurement                                                            */

void velum_zone_add(velum_context_t *c, int32_t surface, int32_t part, int32_t item,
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

int32_t velum_item_index_of(const velum_context_t *c, const velum_item_t *it) {
    return (int32_t)(it - c->items);
}

float velum_measure(velum_context_t *c, const char *s, int32_t tier, float size_px) {
    if (c->be.measure) {
        float m = c->be.measure(c->be.impl, s, tier, size_px);
        if (m > 0.0f) return m;
    }
    return velum_text_estimate(s, size_px);
}

const velum_item_t *velum_visible_item(const velum_context_t *c, int32_t page, int32_t index) {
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

/* A widget's animated position: 0..1 for a switch or slider, an option index for a segmented
 * control. `fallback` is the settled value, used before the spring exists. */
float velum_item_pos(const velum_context_t *c, const velum_item_t *it, float fallback) {
    if (!c->item_springs || !it || it < c->items || it >= c->items + c->item_total)
        return fallback;
    return c->item_springs[it - c->items].x;
}

/* ------------------------------------------------------------------------------------------ */
/* Panels and paragraphs                                                                       */

void velum_paint_panel(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                       float open_t, int32_t modal_like) {
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = L->x; k->y = L->y; k->w = L->w; k->h = L->h;
    k->radius = (modal_like ? t->radius_modal : t->radius_panel) * L->s;
    k->fill = modal_like ? t->surface_raised : t->surface;
    k->fill2 = k->fill;
    k->glass = open_t;
    velum_shadow(k, t, L->s, open_t * (modal_like ? 1.4f : 1.0f));
    velum_border(k, modal_like ? t->hairline_strong : t->hairline, 1.0f * L->s);
}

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
        if (velum_measure(c, tmp, tier, size) > max_w) break;

        q += n;
        if (cp == ' ') last_break = q;              /* legal break after a space */
        else if (cp >= 0x2E80u) last_break = q;     /* CJK: every boundary is legal */
    }

    if (*q && last_break && last_break > p) return last_break;
    return q;
}

/* How many lines `s` needs in a column of `max_w`, capped at `max_lines` (0 = no cap).
 * An explicit empty line (`\n\n`) is a line of its own: a paragraph break is spacing the author
 * asked for, not something to collapse. */
int32_t velum_paragraph_lines(velum_context_t *c, const char *s, float max_w, int32_t tier,
                              float size, int32_t max_lines) {
    if (!s || !*s) return 0;
    int32_t n = 0;
    const char *p = s;
    while (*p && (max_lines <= 0 || n < max_lines)) {
        if (*p == '\n') { ++n; ++p; continue; }   /* blank line between paragraphs */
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
int32_t velum_draw_paragraph(velum_context_t *c, float x, float y, float max_w, float line_h,
                             const char *s, int32_t tier, velum_color_t col,
                             int32_t max_lines) {
    if (!s || !*s || max_lines <= 0) return 0;
    int32_t drawn = 0;
    const char *p = s;
    float size = (tier == 0 ? c->theme.type_title : tier == 1 ? c->theme.type_body
                                                              : c->theme.type_caption)
                 * c->ui_scale;

    while (*p && drawn < max_lines) {
        if (*p == '\n') { ++drawn; ++p; continue; }   /* blank line between paragraphs */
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
        velum_text(c, x, y + (float)drawn * line_h, max_w, buf, tier, col, 0);
        ++drawn;
        if (last) break;   /* anything left is already truncated by the backend */

        p = line_end;
        while (*p == ' ') ++p;
        if (*p == '\n') ++p;
    }
    return drawn;
}

/* The scrolling form: every line is measured (so the caller can size its viewport from
 * `velum_paragraph_lines`), but only the lines inside the viewport are emitted. Uncapped, so a
 * long body can be read by scrolling instead of being cut. */
int32_t velum_draw_paragraph_scrolled(velum_context_t *c, float x, float y, float max_w,
                                      float line_h, const char *s, int32_t tier,
                                      velum_color_t col, float scroll_px, float view_h) {
    if (!s || !*s || view_h <= 0.0f) return 0;
    int32_t laid = 0;
    const char *p = s;
    float size = (tier == 0 ? c->theme.type_title : tier == 1 ? c->theme.type_body
                                                              : c->theme.type_caption)
                 * c->ui_scale;

    while (*p) {
        if (*p == '\n') { ++laid; ++p; continue; }   /* blank line between paragraphs */
        const char *line_end = paragraph_line_end(c, p, max_w, tier, size);
        if (line_end == p) break;

        float line_y = (float)laid * line_h - scroll_px;
        /* Half a line of slack at each end, so a partially visible line still draws instead of
         * popping in on the frame its top crosses the edge. */
        if (line_y + line_h >= 0.0f && line_y <= view_h) {
            char buf[512];
            size_t len = (size_t)(line_end - p);
            if (len >= sizeof buf) {
                len = sizeof buf - 1;
                while (len > 0 && ((unsigned char)p[len] & 0xC0u) == 0x80u) --len;
            }
            memcpy(buf, p, len);
            buf[len] = 0;
            while (len > 0 && buf[len - 1] == ' ') buf[--len] = 0;
            velum_text(c, x, y + line_y, max_w, buf, tier, col, 0);
        }
        ++laid;
        p = line_end;
        while (*p == ' ') ++p;
        if (*p == '\n') ++p;
    }
    return laid;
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
    if (ops && ops->hint_strings) {
        hn = ops->hint_strings(c, hints);
    } else {
        hints[hn++] = velum_str(c, VELUM_STR_HINT_SELECT);
        hints[hn++] = velum_str(c, VELUM_STR_HINT_BACK);
        /* A strip's cursor is not a value, so X would have nothing to reset: the hint would
         * advertise a key that does nothing. */
        const velum_item_t *fit = velum_focused_item(c);
        int32_t strip = (fit && fit->kind == VELUM_ITEM_ACTION_BAR) ? 1 : 0;
        if (!strip) hints[hn++] = velum_str(c, VELUM_STR_HINT_RESET);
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
    if (bx + bw > L->W - L->ins_r) bw = L->W - L->ins_r - bx;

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
    for (int32_t i = 0; i < hn; ++i) {
        velum_text(c, x, ty, widths[i], hints[i], 2, t->text_secondary, 0);
        x += widths[i] + gap;
    }
    /* The hint bar belongs to the panel: it rises and fades with the same progress. */
    velum_cmds_transform(c, start, 0.0f, 0.0f, 1.0f, 0.0f,
                         (1.0f - open_t) * t->button_gap * s, open_t, 0);
}

static void paint_toast(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                        float open_t) {
    /* The string is cleared only once the exit spring has settled, so the toast is drawn while
     * it is still leaving: the gate is the spring, not the deadline. */
    if (!c->toast[0]) return;
    float tt = velum_clampf(c->toast_y.x, 0.0f, 1.0f);
    if (tt <= VELUM_ANIM_SNAP) return;
    float s = L->s;
    int32_t start = c->cmd_n;
    float size = t->type_body * s;
    float tw = velum_measure(c, c->toast, 1, size) + t->pad_x * s * 1.5f;
    float maxw = L->W - 2.0f * (L->ins_l + t->pad_x * s);
    if (tw > maxw) tw = maxw;
    float th = size * 2.1f;
    float tx = L->ins_l + (L->W - L->ins_l - L->ins_r - tw) * 0.5f;
    float ty = L->H - L->ins_b - th - t->pad_y * s * 3.4f;

    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = tx; k->y = ty; k->w = tw; k->h = th;
    k->radius = th * 0.5f;
    k->fill = t->toast_bg;
    k->fill2 = t->toast_bg;
    velum_shadow(k, t, s, 1.0f);
    velum_border(k, c->toast_error ? t->danger : t->hairline_strong, 1.0f * s);
    velum_text(c, tx + t->pad_x * s * 0.75f, ty + th * 0.5f - size * 0.52f,
               tw - t->pad_x * s * 1.5f, c->toast, 1,
               c->toast_error ? t->danger : t->text_primary, 1);
    /* It rises into place from just below its slot and fades with the same spring. */
    velum_cmds_transform(c, start, tx + tw * 0.5f, ty + th * 0.5f, 0.96f + 0.04f * tt, 0.0f,
                         (1.0f - tt) * t->pad_y * s * 0.67f, tt * open_t, 0);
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
    if (it->focusable) return velum_row_h_dp(t, it);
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
        if (it->focusable) {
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

        if (it->focusable) {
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

    /* A wheel gesture owns the scroll until the next key/pointer-down; letting focus-follow
     * pull the target back every frame makes the spring fight the wheel at the ends. */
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

static void draw_rows(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                      const rowplan_t *rows, int32_t n) {
    float s = L->s;
    float cx = L->content_x, cw = L->content_w;
    /* The layout is authoritative for the root ticker; only the focused list-backed row may
     * arm it, and never while an overlay is on top. */
    c->row_ticker_pending = 0;
    c->row_ticker_active = 0;

    /* One focus pill, drawn under every row and spring-followed in the list's own coordinates.
     * It is placed here rather than per row so a focus change glides instead of cutting, and it
     * is emitted before the first row so it never lands on top of a widget. */
    int32_t have_pill = 0;
    /* The pill is the root's, so it is not drawn while a surface is on top. The one exception is
     * the info modal opened from a row: it keeps the source row's pill visible but muted, so the
     * pair reads as one gesture and the row is not orphaned behind a dimmed frame. */
    int32_t pill_visible = (c->overlay == VELUM_OVERLAY_NONE) ||
                           (c->overlay == VELUM_OVERLAY_INFO && c->info_from_row);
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
                velum_spring_set(&c->focus_y, ty);
                velum_spring_set(&c->focus_h, th);
            }
            have_pill = 1;
        }
        /* An action strip draws its own emphasis inside its buttons; a second ring around the
         * row would say the strip is a value being selected rather than a row of verbs. */
        const velum_item_t *fit = velum_focused_item(c);
        if (fit && fit->kind == VELUM_ITEM_ACTION_BAR) have_pill = 0;
    }
    if (have_pill && pill_visible) {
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

    for (int32_t i = 0; i < n; ++i) {
        const rowplan_t *p = &rows[i];
        const velum_item_t *it = p->it;
        float y = L->content_y + p->y - L->scroll;
        float rh = p->h;
        if (y + rh < L->content_y - rh || y > L->content_y + L->content_h + rh) continue;

        /* Static presentation: a heading with a rule, a metadata line, or a tip. None of them
         * is focusable, registers a hit zone, or takes a place in the rows table. */
        if (!it->focusable) {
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
            continue;
        }

        /* A strip is its own row: the bar spans the content width and the row ring would only
         * repeat what the buttons already say. */
        if (it->kind == VELUM_ITEM_ACTION_BAR) {
            int32_t bar_focused = (p->vis_index == c->item && c->overlay == VELUM_OVERLAY_NONE);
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
            continue;
        }

        int32_t focused = (p->vis_index == c->item && c->overlay == VELUM_OVERLAY_NONE);

        velum_color_t label_col = it->disabled ? t->text_disabled : t->text_primary;
        float body = t->type_body * s;
        float two_line = (it->subtitle && *it->subtitle) ? 1 : 0;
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
                /* A row's right column is exactly as wide as its badge: a reserved 32% would
                 * leave the label short of a short badge and make the column look hollow. */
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
        int32_t modal_open = (c->overlay == VELUM_OVERLAY_INFO && c->info_from_row &&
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
                    velum_paint_select_value(c, L, it, wx, y, right_w, rh, body, t, s, focused,
                                             it->disabled, p->vis_index);
                else
                    velum_paint_segmented(c, it, p->vis_index, wx, y, right_w, rh, t, s);
                break;
            case VELUM_ITEM_SLIDER:
                velum_paint_slider(c, it, p->vis_index, wx, y, right_w, rh, t, s);
                break;
            case VELUM_ITEM_DROPDOWN:
            case VELUM_ITEM_PAGED_LIST:
                velum_paint_select_value(c, L, it, wx, y, right_w, rh, body, t, s, focused,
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

static void layout_drawer(velum_context_t *c, velum_layout_t *L, const velum_theme_t *t,
                          float open_t) {
    float s = L->s;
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
    velum_paint_panel(c, L, t, open_t, 0);

    /* Category rail along the panel's left edge. The indicator is one rect that follows the
     * page spring, and the labels cross-fade with it instead of flipping a frame ahead. */
    float ry = L->y + pad * 2.0f;
    float rh = t->rail_row_h * s;
    float rstep = rh + t->row_gap * s * 0.6f;

    if (c->page_count > 0) {
        float bar_y = ry + c->tab_anim.x * rstep;
        velum_rect_fill(c, L->x + 5.0f * s, bar_y + rh * 0.18f, 3.0f * s, rh * 0.64f,
                        1.5f * s, t->accent);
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
    int32_t title_start = c->cmd_n;
    velum_text(c, L->content_x, page_title_y, L->content_w, pt, 2, t->accent, 0);
    velum_cmds_transform(c, title_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = page_title_y + t->type_caption * s * 2.1f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    rowplan_t *rows = NULL;
    float total_h = 0.0f, focus_y = 0.0f, focus_h = 0.0f, focus_lead_y = 0.0f;
    int32_t n = plan_rows(c, L, t, &rows, &total_h, &focus_y, &focus_h, &focus_lead_y);
    scroll_to_focus(c, total_h, L->content_h, focus_y, focus_h, focus_lead_y,
                    t->row_gap * s);
    L->scroll = c->scroll.x;

    /* The viewport must clear the focus pill's own pad and ring, or the first and last row
     * lose their top/bottom edge to the scissor. */
    velum_clip_content_push(c, L, t);
    int32_t rows_start = c->cmd_n;
    draw_rows(c, L, t, rows, n);
    velum_cmds_transform(c, rows_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);
    velum_clip_pop(c);

    draw_scrollbar(c, L, t, total_h);

    /* The whole drawer enters and leaves as one: it slides in from the left edge and fades with
     * the same progress that drives the glass and the dim. */
    velum_cmds_transform(c, panel_start, 0.0f, 0.0f, 1.0f,
                         -(1.0f - open_t) * (total_w * 0.35f), 0.0f, open_t, 0);
}

static void layout_card(velum_context_t *c, velum_layout_t *L, const velum_theme_t *t,
                        float open_t) {
    float s = L->s;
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
                        t->accent);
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

    float div_x = L->x + side_w + pad * 0.45f;
    velum_rect_fill(c, div_x, sy, 1.0f * s, L->h - pad * 1.6f, 0.5f * s, t->hairline);

    L->content_x = div_x + pad * 0.85f;
    L->content_w = L->x + L->w - pad * 0.9f - L->content_x;

    const char *pt = c->page_count ? c->pages[c->page].title : "";
    float page_t = velum_clampf(c->page_anim.x, 0.0f, 1.0f);
    float page_dy = (1.0f - page_t) * (float)c->page_dir * t->button_gap * s;
    float page_a = 0.15f + 0.85f * page_t;
    int32_t title_start = c->cmd_n;
    velum_text(c, L->content_x, sy, L->content_w, pt, 0, t->text_primary, 0);
    velum_cmds_transform(c, title_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);

    L->content_y = sy + t->type_title * s * 1.9f;
    L->content_h = L->y + L->h - pad * 0.9f - L->content_y;
    if (L->content_h < 0.0f) L->content_h = 0.0f;

    rowplan_t *rows = NULL;
    float total_h = 0.0f, focus_y = 0.0f, focus_h = 0.0f, focus_lead_y = 0.0f;
    int32_t n = plan_rows(c, L, t, &rows, &total_h, &focus_y, &focus_h, &focus_lead_y);
    scroll_to_focus(c, total_h, L->content_h, focus_y, focus_h, focus_lead_y,
                    t->row_gap * s);
    L->scroll = c->scroll.x;

    velum_clip_content_push(c, L, t);
    int32_t rows_start = c->cmd_n;
    draw_rows(c, L, t, rows, n);
    velum_cmds_transform(c, rows_start, 0.0f, 0.0f, 1.0f, 0.0f, page_dy, page_a, 0);
    velum_clip_pop(c);

    draw_scrollbar(c, L, t, total_h);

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

static float scale_for(uint32_t h, const velum_config_t *cfg) {
    float s = h > 0 ? (float)h / 720.0f : 1.0f;
    if (s < 0.85f) s = 0.85f;
    if (s > 2.5f) s = 2.5f;
    if (cfg->user_scale > 0.0f) s *= cfg->user_scale;
    return s;
}

void velum_layout_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi) {
    (void)dpi;
    cmd_reset(c);

    const velum_theme_t *t = &c->theme;
    float open_t = c->panel.x;
    if (open_t < 0.0f) open_t = 0.0f;
    if (open_t > 1.0f) open_t = 1.0f;
    if (open_t <= 0.002f) return;

    velum_layout_t L;
    memset(&L, 0, sizeof L);
    L.W = (float)w;
    L.H = (float)h;
    L.s = scale_for(h, &c->cfg);
    c->ui_scale = L.s;
    L.ins_l = c->ins_l; L.ins_t = c->ins_t; L.ins_r = c->ins_r; L.ins_b = c->ins_b;

    /* The backdrop command first: dim, vignette and the blurred frame. All three ramp with the
     * panel, so the frozen frame is not dimmed a frame before the panel exists. */
    velum_cmd_t *bd = velum_cmd_push(c, VELUM_CMD_BACKDROP);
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
    if (c->overlay != VELUM_OVERLAY_NONE || c->overlay_closing != VELUM_OVERLAY_NONE)
        velum_layout_overlay(c, &L, t, open_t);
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