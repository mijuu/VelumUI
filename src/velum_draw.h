/* Layout-private declarations: the draw list, the hit zones and the widget set.
 *
 * Only velum_canvas.c, velum_layout.c, velum_widgets.c, velum_overlay.c, velum_toast.c,
 * velum_padtest.c and velum_info.c include this. Core and input never see geometry: they call
 * velum_hit_test() and read the rows table, so "what is drawn" and "what is clickable" cannot
 * drift apart. */
#ifndef VELUM_DRAW_H
#define VELUM_DRAW_H

#include "velum_internal.h"

/* The one frame geometry: display pixels, the dp -> px factor and the panel rect. */
struct velum_layout_t {
    float W, H;          /* display pixels */
    float s;             /* ui_scale: dp -> px */
    float ins_l, ins_t, ins_r, ins_b;
    float x, y, w, h;    /* panel rect */
    float content_x, content_y, content_w, content_h;
    float scroll;        /* realized scroll offset, px */
};

/* Hit zones are built from the same rectangles the draw list uses. A row-level rect has a low
 * priority; a sub-control inside it wins. */
#define VELUM_ZONE_PRIO_ROW  10
#define VELUM_ZONE_PRIO_PART 20
/* Platform touch minima (spec §10). Not theme tokens: every theme gets a usable target. */
#define VELUM_TOUCH_MIN_DP    44.0f
#define VELUM_STEP_TARGET_DP  24.0f

/* ------------------------------------------------------------------------------------------ */
/* Draw list primitives (velum_canvas.c)                                                       */

velum_cmd_t *velum_cmd_push(velum_context_t *c, int32_t kind);
void velum_rect_fill(velum_context_t *c, float x, float y, float w, float h, float r,
                     velum_color_t fill);
void velum_shadow(velum_cmd_t *k, const velum_theme_t *t, float s, float strength);
void velum_border(velum_cmd_t *k, velum_color_t col, float w);
/* One line of text. The string is copied into the command (short) or the context arena. */
void velum_text(velum_context_t *c, float x, float y, float max_w, const char *s,
                int32_t tier, velum_color_t col, int32_t align);
/* The same, at an explicit pixel size: a diagram scales by its own factor, not by ui_scale. */
void velum_text_px(velum_context_t *c, float x, float y, float max_w, const char *s,
                   int32_t tier, velum_color_t col, int32_t align, float size_px);
void velum_clip_push(velum_context_t *c, float x, float y, float w, float h);
/* Pops the innermost clip. Both backends keep an 8-deep intersection stack, so a pop restores
 * the previous clip rather than the whole target: every push has a matching pop. */
void velum_clip_pop(velum_context_t *c);
void velum_cmds_transform(velum_context_t *c, int32_t from, float cx, float cy, float scale,
                          float dx, float dy, float alpha, int32_t scale_clips);

/* ------------------------------------------------------------------------------------------ */
/* Hit zones and shared measurement (velum_canvas.c)                                           */

void velum_zone_add(velum_context_t *c, int32_t surface, int32_t part, int32_t item,
                    int32_t focus, int32_t index, float x, float y, float w, float h,
                    int32_t priority);
int32_t velum_item_index_of(const velum_context_t *c, const velum_item_t *it);
const velum_item_t *velum_visible_item(const velum_context_t *c, int32_t page, int32_t index);
float velum_measure(velum_context_t *c, const char *s, int32_t tier, float size_px);
/* A widget's animated position: 0..1 for a switch or slider, an option index for a segmented
 * control. `fallback` is the settled value, used before the spring exists. */
float velum_item_pos(const velum_context_t *c, const velum_item_t *it, float fallback);

/* ------------------------------------------------------------------------------------------ */
/* Panels and paragraphs (velum_canvas.c)                                                      */

void velum_paint_panel(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                       float open_t, int32_t modal_like);
/* How many lines `s` needs in a column of `max_w`, capped at `max_lines` (0 = no cap). */
int32_t velum_paragraph_lines(velum_context_t *c, const char *s, float max_w, int32_t tier,
                              float size, int32_t max_lines);
/* Draws a paragraph into a column, breaking on spaces or CJK boundaries and explicit
 * newlines, up to `max_lines`; the last line ellipsises when it overflows. */
int32_t velum_draw_paragraph(velum_context_t *c, float x, float y, float max_w, float line_h,
                             const char *s, int32_t tier, velum_color_t col,
                             int32_t max_lines);
/* Same, for a scrolling viewport: every line is laid out but only the ones intersecting
 * [0, view_h) after `- scroll_px` are emitted. Uncapped, so a long body scrolls. */
int32_t velum_draw_paragraph_scrolled(velum_context_t *c, float x, float y, float max_w,
                                      float line_h, const char *s, int32_t tier,
                                      velum_color_t col, float scroll_px, float view_h);

/* ------------------------------------------------------------------------------------------ */
/* Widgets (velum_widgets.c): the closed set the schema can name                                */

void velum_paint_switch(velum_context_t *c, const velum_item_t *it, int32_t focus,
                        float x, float y, float w, float h, float on_t,
                        velum_color_t off_col, velum_color_t accent, float s);
void velum_paint_segmented(velum_context_t *c, const velum_item_t *it, int32_t focus,
                           float x, float y, float w, float h, const velum_theme_t *t, float s);
/* True when every option fits its equal cell; false renders the row as a select instead, so
 * an option is never truncated. */
int32_t velum_segmented_fits_pills(velum_context_t *c, const velum_item_t *it, float control_w,
                                   const velum_theme_t *t, float s);
/* The stepper value window, the two step slots and the list opener, shared by DROPDOWN,
 * PAGED_LIST and a collapsed SEGMENTED row. */
void velum_paint_select_value(velum_context_t *c,
                              const velum_item_t *it, float x, float y, float w, float h,
                              float body, const velum_theme_t *t, float s, int32_t focused,
                              int32_t disabled, int32_t focus_index);
void velum_paint_slider(velum_context_t *c, const velum_item_t *it, int32_t focus,
                        float x, float y, float w, float h, const velum_theme_t *t, float s);
/* A picker row's right column: the localized "Choose" verb and its `▾`. It has no value, no step
 * arrows and no state marker; the whole window and the marker open the option list. */
void velum_paint_picker(velum_context_t *c, const velum_item_t *it, float x, float y, float w,
                        float h, float body, const velum_theme_t *t, float s, int32_t focused,
                        int32_t disabled, int32_t focus_index);
/* A horizontal strip of 1-4 buttons. The strip is one focus stop: `value.i` picks the button and
 * `velum_item_pos` glides the emphasis between them. Returns the height it painted. */
float velum_paint_action_bar(velum_context_t *c, const velum_item_t *it, float x, float y,
                             float w, const velum_theme_t *t, float s, int32_t focused,
                             int32_t focus_index);

/* ------------------------------------------------------------------------------------------ */
/* Toasts (velum_toast.c): the non-blocking channel, drawn above everything else                */

/* Paints at most VELUM_TOAST_MAX_VISIBLE pills at `ctx`'s anchor (top centre by default), the
 * newest nearest the anchor edge. It adds no hit zones: a toast is never clickable and never
 * takes focus. */
void velum_toast_layout(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t);

#endif /* VELUM_DRAW_H */