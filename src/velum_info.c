/* The read-only info modal: a title and a long body, scrolled with the d-pad, the stick, the
 * triggers, the wheel or a touch drag.
 *
 * It belongs to no schema item, so it is a surface of its own rather than a widget — the same
 * shape as the controller test. The host decides what text belongs behind a row (`detail_text`
 * on the item, or its own `open_info_modal` call); this file only draws and scrolls it.
 *
 * Why not a seventh widget: a widget is a control that owns a value the user changes. This owns
 * nothing. The item's own value lives in the row it belongs to; the modal is a reading pane. */
#include "velum_draw.h"

#include <stdlib.h>

static char *info_dup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

void velum_info_free(velum_context_t *c) {
    free(c->info_title);
    free(c->info_body);
    c->info_title = NULL;
    c->info_body = NULL;
}

void velum_info_reset(velum_context_t *c) {
    velum_spring_snap(&c->info_scroll, 0.0f);
    c->info_scroll_target = 0.0f;
    c->info_scroll_max = 0.0f;
    c->info_view_h = 0.0f;
}

/* ---------------------------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------------------------- */

void velum_open_info_modal(velum_context_t *c, const char *title, const char *body,
                           int64_t now_ns) {
    if (!c) return;
    if (c->state == VELUM_STATE_CLOSED || c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;
    if ((!title || !*title) && (!body || !*body)) return;

    char *nt = info_dup((title && *title) ? title : velum_str(c, VELUM_STR_SETTINGS));
    char *nb = info_dup(body);
    if (!nt) { free(nb); return; }
    free(c->info_title);
    free(c->info_body);
    c->info_title = nt;
    c->info_body = nb;

    if (now_ns > c->now_ns) c->now_ns = now_ns;
    velum_info_reset(c);
    /* Host-initiated: no source row to keep lit. */
    c->info_from_row = 0;
    velum_overlay_enter(c, VELUM_OVERLAY_INFO, NULL);
    velum_scroll_gesture_end(c);
    velum_row_ticker_clear(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

int32_t velum_open_row_info(velum_context_t *c, int64_t now_ns) {
    if (!c) return 0;
    const velum_item_t *it = velum_focused_item(c);
    if (!it || !it->detail_text || !*it->detail_text) return 0;
    velum_open_info_modal(c, it->label, it->detail_text, now_ns);
    if (c->overlay != VELUM_OVERLAY_INFO) return 0;
    /* The row that opened it keeps its detail chip lit while the modal is up, so the pair
     * reads as one gesture instead of two unrelated surfaces. */
    c->info_from_row = 1;
    return 1;
}

/* ---------------------------------------------------------------------------------------------
 * Input
 * ------------------------------------------------------------------------------------------- */

static void info_scroll_to(velum_context_t *c, float target) {
    target = velum_clampf(target, 0.0f, c->info_scroll_max);
    if (target == c->info_scroll_target) return;
    c->info_scroll_target = target;
    velum_spring_set(&c->info_scroll, target);
    velum_sfx(c, VELUM_SFX_MOVE);
}

static void info_gamepad(velum_context_t *c, uint32_t btn, uint32_t pressed, int64_t now_ns) {
    (void)btn; (void)now_ns;
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;

    if (pressed & VELUM_BTN_UP)
        info_scroll_to(c, c->info_scroll_target - 3.0f * c->theme.line_caption * s);
    else if (pressed & VELUM_BTN_DOWN)
        info_scroll_to(c, c->info_scroll_target + 3.0f * c->theme.line_caption * s);
    if (pressed & VELUM_BTN_L2) info_scroll_to(c, c->info_scroll_target - 0.85f * c->info_view_h);
    if (pressed & VELUM_BTN_R2) info_scroll_to(c, c->info_scroll_target + 0.85f * c->info_view_h);

    /* Reading a detail text is not a two-step flow: any face button or Back leaves it. */
    uint32_t leave = VELUM_BTN_A | VELUM_BTN_B | VELUM_BTN_Y;
    if (pressed & leave) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    }
}

static void info_on_scroll(velum_context_t *c, float scroll_dy) {
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    info_scroll_to(c, c->info_scroll_target + scroll_dy * 40.0f * s);
}

static void info_pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    if (pr->part == VELUM_ZONE_INFO_CLOSE) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    }
}

/* ---------------------------------------------------------------------------------------------
 * Frame hints
 * ------------------------------------------------------------------------------------------- */

static int32_t info_want_frame(velum_context_t *c, int64_t now_ns) {
    (void)now_ns;
    return !velum_spring_rest(&c->info_scroll);
}

static int32_t info_hints(const velum_context_t *c, const char *out[4]) {
    out[0] = velum_str(c, VELUM_STR_HINT_BACK);
    if (c->info_scroll_max > 0.5f) {
        out[1] = velum_str(c, VELUM_STR_INFO_SCROLL);
        return 2;
    }
    return 1;
}

/* ---------------------------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------------------------- */

static void info_layout(velum_context_t *c, const velum_layout_t *L, const velum_theme_t *t,
                        float open_t, float ot, int32_t interactive) {
    float s = L->s;
    float pad = t->pad_x * s;

    velum_layout_t M = *L;
    int32_t panel_start = c->cmd_n;

    float mw = t->info_modal_w * s;
    float avail = L->W - 2.0f * (L->ins_l + pad);
    if (mw > avail) mw = avail;
    if (mw < 1.0f) return;

    float body_w = mw - pad * 2.0f;
    float line_h = t->line_caption * s;
    float header = pad * 0.85f + t->line_title * s + pad * 0.5f;
    float footer = pad * 0.6f + t->button_h * s + pad * 0.8f;

    int32_t lines = 0;
    if (c->info_body && *c->info_body)
        lines = velum_paragraph_lines(c, c->info_body, body_w, 2, t->type_caption * s, 0);

    float max_mh = L->H - L->ins_t - L->ins_b - pad * 2.0f;
    float cap = t->info_modal_max_h * s;
    if (cap < max_mh) max_mh = cap;

    float mh = header + (float)lines * line_h + footer;
    if (mh < t->modal_h * s) mh = t->modal_h * s;
    if (mh > max_mh) mh = max_mh;
    if (mh < 1.0f) return;

    float body_h = mh - header - footer;
    if (body_h < line_h) body_h = line_h;
    float total_h = (float)lines * line_h;
    c->info_view_h = body_h;
    c->info_scroll_max = total_h > body_h ? total_h - body_h : 0.0f;
    c->info_scroll_target = velum_clampf(c->info_scroll_target, 0.0f, c->info_scroll_max);
    velum_spring_set(&c->info_scroll, c->info_scroll_target);

    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - mw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - mh) * 0.5f;
    M.w = mw;
    M.h = mh;
    velum_paint_panel(c, &M, t, 1.0f, 1);

    velum_text(c, M.x + pad, M.y + pad * 0.85f, mw - pad * 2.0f,
               (c->info_title && *c->info_title) ? c->info_title
                                                 : velum_str(c, VELUM_STR_SETTINGS),
               0, t->text_primary, 0);

    float rule_y = M.y + pad * 0.85f + t->line_title * s + pad * 0.25f;
    velum_rect_fill(c, M.x + pad, rule_y, mw - pad * 2.0f, 1.0f * s, 0.0f, t->hairline);

    /* One clip, one pop: the scissor is a single rect, so this must not nest inside another.
     * Nothing else in this surface pushes a clip. */
    float body_y = M.y + header;
    if (lines > 0 && c->info_body) {
        velum_clip_push(c, M.x + pad, body_y, body_w, body_h);
        (void)velum_draw_paragraph_scrolled(c, M.x + pad, body_y, body_w, line_h, c->info_body,
                                           2, t->text_secondary, c->info_scroll.x, body_h);
        velum_clip_pop(c);
    }

    if (c->info_scroll_max > 0.5f) {
        float track_w = 2.0f * s;
        float track_x = M.x + mw - pad * 0.45f;
        float track_h = body_h;
        velum_rect_fill(c, track_x, body_y, track_w, track_h, track_w * 0.5f, t->hairline);
        float frac = body_h / (body_h + c->info_scroll_max);
        float thumb_h = track_h * frac;
        if (thumb_h < 8.0f * s) thumb_h = 8.0f * s;
        float travel = track_h - thumb_h;
        float pos = c->info_scroll_max > 0.0f ? c->info_scroll.x / c->info_scroll_max : 0.0f;
        pos = velum_clampf(pos, 0.0f, 1.0f);
        velum_rect_fill(c, track_x, body_y + travel * pos, track_w, thumb_h, track_w * 0.5f,
                        t->accent);
    }

    /* One button, centred: the only action is leaving. */
    float bh = t->button_h * s;
    float bw = pad * 6.0f;
    if (bw > M.w - pad * 2.0f) bw = M.w - pad * 2.0f;
    float bx = M.x + (M.w - bw) * 0.5f;
    float by = M.y + M.h - pad * 0.8f - bh;
    {
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = bx; k->y = by; k->w = bw; k->h = bh;
            k->radius = bh * 0.5f;
            k->fill = t->accent_soft;
            k->fill2 = t->accent_soft;
            velum_border(k, t->accent, 1.0f * s);
        }
        velum_text(c, bx, by + bh * 0.5f - t->type_body * s * 0.52f, bw,
                   velum_str(c, VELUM_STR_INFO_CLOSE), 1, t->text_primary, 1);
    }

    if (interactive) {
        velum_zone_add(c, VELUM_SURFACE_INFO, VELUM_ZONE_INFO_CLOSE, -1, -1, -1,
                       bx, by, bw, bh, VELUM_ZONE_PRIO_ROW);
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }
    velum_cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                         0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                         ot * open_t, 1);
}

/* ---------------------------------------------------------------------------------------------
 * The registered surface
 * ------------------------------------------------------------------------------------------- */

const velum_surface_ops_t velum_surface_info = {
    .hit_surface          = VELUM_SURFACE_INFO,
    .captures_menu        = 0,
    .on_close             = NULL,  /* the strings must survive the fade: freed by core */
    .on_gamepad           = info_gamepad,
    .on_pad_state         = NULL,
    .on_pointer_down      = NULL,
    .on_pointer_activate  = info_pointer_activate,
    .on_scroll            = info_on_scroll,
    .want_frame           = info_want_frame,
    .hint_strings         = info_hints,
    .layout               = info_layout
};