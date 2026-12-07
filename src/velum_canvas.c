/* Canvas primitives: the draw list, clips, text emission, hit zones, panels and paragraphs.
 *
 * This is the only file that writes a velum_cmd_t or a velum_zone_t. Layout and every surface go
 * through it, so a rect and its hit zone are built from the same numbers and cannot disagree.
 *
 * Nothing here invents a constant: every size, radius, inset and duration arrives from the theme
 * already scaled, or from the caller's own geometry. The primitives never read focus, page or
 * selection; they only append to this frame's list.
 */
#include "velum_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* The content viewport clip around the root rows. Pushed once around draw_rows; a nested clip
 * (the row ticker's value window) pops back to it through the backend's clip stack. */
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
                k->effect[2] *= scale;
                k->effect[3] *= scale;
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
    /* A theme may give the panel a vertical gradient, a paper grain, an inner edge vignette and
     * a concentric inner rule. All four are inert at their zero value, so the dark presets keep
     * a flat fill and every existing frame stays byte-identical. */
    if (t->surface_bottom.a > 0.0f) {
        k->fill2 = modal_like ? velum_color_mix(&t->surface_raised, &t->surface_bottom, 0.55f)
                              : t->surface_bottom;
    }
    k->effect[0] = t->panel_grain;
    k->effect[1] = t->panel_vignette;
    k->effect[2] = t->panel_inner_border * L->s;
    k->effect[3] = L->s;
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
