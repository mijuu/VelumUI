/* The controller test: a read-only surface that draws the last pad the host submitted.
 *
 * It belongs to no schema item and holds no selection, so it is a surface of its own rather
 * than a widget. The host still detects the device and calls set_gamepad_type /
 * set_gamepad_name; this file only draws what was reported, and it captures every button
 * (Menu included) because showing them is its whole job. Back is a hold, never a tap: a tap
 * would otherwise be swallowed as "leave" and the user could not test the button. */
#include "velum_draw.h"

#include <stdio.h>

void velum_padtest_reset(velum_context_t *c) {
    c->padtest.holding = 0;
    c->padtest.hold_start_ns = 0;
    c->padtest.hold_frac = 0.0f;
    c->padtest.dirty = 0;
}

/* ---------------------------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------------------------- */

static void padtest_on_close(velum_context_t *c) {
    velum_padtest_reset(c);
}

static void padtest_open(velum_context_t *c, int64_t now_ns) {
    if (!c) return;
    if (c->state == VELUM_STATE_CLOSED || c->state == VELUM_STATE_CLOSING_WAIT_RELEASE) return;
    if (now_ns > c->now_ns) c->now_ns = now_ns;
    velum_overlay_enter(c, VELUM_OVERLAY_PADTEST, NULL);
    velum_scroll_gesture_end(c);
    velum_row_ticker_clear(c);
    c->ticker_pending = 0;
    c->ticker_active = 0;
    c->padtest.holding = 0;
    c->padtest.hold_start_ns = 0;
    c->padtest.hold_frac = 0.0f;
    /* A new surface has nothing drawn yet: every reported value must be laid out once. */
    c->padtest.dirty = 1;
    velum_press_clear(c);
    velum_sfx(c, VELUM_SFX_CONFIRM);
}

void velum_open_gamepad_test(velum_context_t *c, int64_t now_ns) {
    padtest_open(c, now_ns);
}

/* ---------------------------------------------------------------------------------------------
 * Input
 * ------------------------------------------------------------------------------------------- */

/* The surface reads the pad as a value: a changed input buys one repaint, and a held back
 * button runs a clock until it fires. */
static void padtest_on_pad_state(velum_context_t *c, int32_t pad_changed, int64_t now_ns) {
    if (pad_changed) c->padtest.dirty = 1;

    if (c->padtest.live.buttons & VELUM_BTN_B) {
        if (!c->padtest.holding) {
            c->padtest.holding = 1;
            c->padtest.hold_start_ns = now_ns;
            c->padtest.hold_frac = 0.0f;
            c->padtest.dirty = 1;
        } else {
            float hold = c->theme.padtest_exit_hold > 0.0f ? c->theme.padtest_exit_hold : 1.0f;
            float elapsed = (float)(now_ns - c->padtest.hold_start_ns) / 1e9f;
            if (elapsed < 0.0f) elapsed = 0.0f;
            c->padtest.hold_frac = velum_clampf(elapsed / hold, 0.0f, 1.0f);
            if (elapsed >= hold) {
                velum_sfx(c, VELUM_SFX_BACK);
                velum_overlay_close(c);
            }
        }
    } else if (c->padtest.holding) {
        c->padtest.holding = 0;
        c->padtest.hold_start_ns = 0;
        c->padtest.hold_frac = 0.0f;
        c->padtest.dirty = 1;
    }
}

/* Every button is swallowed; only the hold above or the close/outside tap leaves. */
static void padtest_on_gamepad(velum_context_t *c, uint32_t btn, uint32_t pressed,
                               int64_t now_ns) {
    (void)c; (void)btn; (void)pressed; (void)now_ns;
}

static void padtest_pointer_activate(velum_context_t *c, const velum_press_t *pr) {
    /* The only pointer action is its close button: everything else is a read-out. */
    if (pr->part == VELUM_ZONE_PADTEST_CLOSE) {
        velum_sfx(c, VELUM_SFX_BACK);
        velum_overlay_close(c);
    }
}

/* ---------------------------------------------------------------------------------------------
 * Frame hints
 * ------------------------------------------------------------------------------------------- */

static int32_t padtest_hints(const velum_context_t *c, const char *out[4]) {
    out[0] = velum_str(c, VELUM_STR_PADTEST_HINT);
    out[1] = velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT);
    return 2;
}

/* Consuming the dirty flag is the paint itself: one change is one repaint. */
static int32_t padtest_want_frame(velum_context_t *c, int64_t now_ns) {
    (void)now_ns;
    if (c->padtest.dirty) { c->padtest.dirty = 0; return 1; }
    /* A held back button is a running timer until it fires. */
    if (c->padtest.holding) return 1;
    return 0;
}

/* ---------------------------------------------------------------------------------------------
 * Layout
 * ------------------------------------------------------------------------------------------- */

/* The diagram is authored in one fixed design box and mapped by a single factor, so the whole
 * pad shrinks together and can never overlap on a cramped viewport. */
#define PADTEST_DW 512.0f
#define PADTEST_DH 264.0f

static void circle_ring(velum_context_t *c, float cx, float cy, float r,
                        velum_color_t fill, velum_color_t edge, float edge_w) {
    velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
    if (!k) return;
    k->x = cx - r; k->y = cy - r; k->w = r * 2.0f; k->h = r * 2.0f;
    k->radius = r;
    k->fill = fill; k->fill2 = fill;
    if (edge_w > 0.0f) velum_border(k, edge, edge_w);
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
    velum_rect_fill(c, cx - r * 0.72f, cy - bw * 0.5f, r * 1.44f, bw, 0.0f, t->hairline);
    velum_rect_fill(c, cx - bw * 0.5f, cy - r * 0.72f, bw, r * 1.44f, 0.0f, t->hairline);

    float travel = r * 0.60f;
    float knob = r * 0.30f;
    circle_ring(c, cx + sx * travel, cy + sy * travel, knob,
                active ? t->accent : t->surface_raised,
                active ? t->accent : t->hairline_strong, bw);
}

static void padtest_layout(velum_context_t *c, const velum_layout_t *L,
                           const velum_theme_t *t, float open_t, float ot, int32_t interactive) {
    float s = L->s;
    float pad = t->pad_x * s;

    float mw = t->padtest_w * s;
    float mh = t->padtest_h * s;
    float avail_w = L->W - L->ins_l - L->ins_r - pad * 2.0f;
    float avail_h = L->H - L->ins_t - L->ins_b - pad * 2.0f;
    if (mw > avail_w) mw = avail_w;
    if (mh > avail_h) mh = avail_h;
    if (mw < pad * 2.0f) mw = pad * 2.0f;
    if (mh < pad * 2.0f) mh = pad * 2.0f;

    velum_layout_t M = *L;
    M.w = mw; M.h = mh;
    M.x = L->ins_l + (L->W - L->ins_l - L->ins_r - mw) * 0.5f;
    M.y = L->ins_t + (L->H - L->ins_t - L->ins_b - mh) * 0.5f;

    int32_t panel_start = c->cmd_n;
    velum_paint_panel(c, &M, t, 1.0f, 1);

    const velum_gamepad_t *p = &c->padtest.live;
    uint32_t btn = p->buttons;
    velum_color_t ink = velum_ink_on_accent(t);

    int32_t is_ps = c->gamepad_type == VELUM_GAMEPAD_PLAYSTATION;
    int32_t is_sw = c->gamepad_type == VELUM_GAMEPAD_SWITCH;
    int32_t is_xb = c->gamepad_type == VELUM_GAMEPAD_XBOX;

    /* --- header: the title, and what the host identified on the right --- */
    float cap = t->type_caption * s;
    float title_sz = t->type_title * s;
    const char *name = c->padtest.name[0] ? c->padtest.name
                       : is_ps ? "PlayStation"
                       : is_sw ? "Nintendo Switch"
                       : is_xb ? "Xbox" : "Generic";
    float pill_h = t->line_caption * s + t->row_gap * s;
    float pill_w = velum_measure(c, name, 2, cap) + t->badge_pad_x * 2.0f * s;
    float pill_max = M.w * 0.44f;
    if (pill_w > pill_max) pill_w = pill_max;
    float pill_x = M.x + M.w - pad * 0.85f - pill_w;
    float head_y = M.y + pad * 0.85f;
    float pill_y = head_y + (title_sz - pill_h) * 0.5f;

    {
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = pill_x; k->y = pill_y; k->w = pill_w; k->h = pill_h;
            k->radius = pill_h * 0.5f;
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            velum_border(k, velum_color_mul_a(&t->accent, 0.55f), 1.0f * s);
        }
        velum_text_px(c, pill_x, pill_y + pill_h * 0.5f - cap * 0.52f, pill_w, name, 2,
                      t->accent, 1, cap);
    }

    float title_x = M.x + pad * 0.85f;
    float title_w = pill_x - title_x - t->button_gap * s;
    if (title_w < 0.0f) title_w = 0.0f;
    velum_text_px(c, title_x, head_y, title_w, velum_str(c, VELUM_STR_PADTEST_TITLE), 0,
                  t->text_primary, 0, title_sz);

    float sep_y = head_y + title_sz + pad * 0.5f;
    velum_rect_fill(c, title_x, sep_y, M.w - pad * 1.7f, 1.0f * s, 0.5f * s, t->hairline);

    /* --- footer: the hold hint with its progress, and the close button --- */
    float bh = t->button_h * s;
    float by = M.y + M.h - pad * 0.8f - bh;
    const char *close_txt = velum_str(c, VELUM_STR_PADTEST_CLOSE);
    float bw = velum_measure(c, close_txt, 1, t->type_body * s) + pad * 1.6f;
    if (bw < 104.0f * s) bw = 104.0f * s;
    if (bw > M.w * 0.4f) bw = M.w * 0.4f;
    float bx = M.x + M.w - pad * 0.85f - bw;

    {
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = bx; k->y = by; k->w = bw; k->h = bh;
            k->radius = bh * 0.5f;
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            velum_border(k, t->hairline_strong, 1.0f * s);
        }
        velum_text_px(c, bx, by + bh * 0.5f - t->type_body * s * 0.52f, bw, close_txt, 1,
                      t->text_primary, 1, t->type_body * s);
        if (interactive)
            velum_zone_add(c, VELUM_SURFACE_PADTEST, VELUM_ZONE_PADTEST_CLOSE, -1, -1, 0,
                           bx, by, bw, bh, VELUM_ZONE_PRIO_ROW);
    }

    float hint_x = M.x + pad * 0.85f;
    float hint_w = bx - hint_x - pad * 0.5f;
    if (hint_w < 0.0f) hint_w = 0.0f;
    velum_text_px(c, hint_x, by + bh * 0.5f - cap * 0.52f, hint_w,
                  velum_str(c, VELUM_STR_PADTEST_HOLD_EXIT), 2,
                  c->padtest.holding ? t->text_primary : t->text_secondary, 0, cap);
    /* The bar exists only while the hold is running: state before decoration. */
    if (c->padtest.hold_frac > 0.001f) {
        float tw = hint_w * 0.55f;
        float th = t->slider_track_h * s;
        float ty = by + bh * 0.5f + cap * 0.72f;
        if (ty + th > by + bh) ty = by + bh - th;
        if (tw > 0.0f) {
            velum_rect_fill(c, hint_x, ty, tw, th, th * 0.5f, t->surface_sunken);
            velum_rect_fill(c, hint_x, ty, tw * c->padtest.hold_frac, th, th * 0.5f, t->accent);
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
            velum_text_px(c, PTX(tx), PTY(2.0f), PTS(80.0f),
                          side ? (is_xb ? "RT" : is_sw ? "ZR" : "R2")
                               : (is_xb ? "LT" : is_sw ? "ZL" : "L2"),
                          2, lc, 0, dxsz);
            velum_text_px(c, PTX(tx), PTY(2.0f), PTS(136.0f), pct[side], 2,
                          v > 0.001f ? t->accent : t->text_secondary, 2, dxsz);
            velum_rect_fill(c, PTX(tx), PTY(20.0f), PTS(136.0f), PTS(6.0f), PTS(3.0f),
                            t->surface_sunken);
            if (v > 0.001f)
                velum_rect_fill(c, PTX(tx), PTY(20.0f), PTS(136.0f * v), PTS(6.0f), PTS(3.0f),
                                t->accent);
        }
    }

    /* Bumpers. */
    for (int32_t side = 0; side < 2; ++side) {
        float tx = side ? 360.0f : 16.0f;
        int32_t on = (btn & (side ? VELUM_BTN_R1 : VELUM_BTN_L1)) != 0;
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(tx); k->y = PTY(32.0f); k->w = PTS(136.0f); k->h = PTS(20.0f);
            k->radius = PTS(10.0f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            velum_border(k, on ? t->accent : t->hairline, bwid);
        }
        velum_text_px(c, PTX(tx), PTY(42.0f) - dxsz * 0.52f, PTS(136.0f),
                      side ? (is_xb ? "RB" : is_sw ? "R" : "R1")
                           : (is_xb ? "LB" : is_sw ? "L" : "L1"),
                      2, on ? ink : t->text_secondary, 1, dxsz);
    }

    /* Body. */
    {
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(8.0f); k->y = PTY(60.0f); k->w = PTS(496.0f); k->h = PTS(170.0f);
            k->radius = PTS(t->radius_panel);
            k->fill = t->surface_sunken; k->fill2 = t->surface_sunken;
            velum_border(k, t->hairline, bwid);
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
            velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
            if (!k) continue;
            k->x = PTX(arms[i].x); k->y = PTY(arms[i].y);
            k->w = PTS(arms[i].w); k->h = PTS(arms[i].h);
            k->radius = PTS(4.0f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            velum_border(k, on ? t->accent : t->hairline, bwid);
        }
        velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
        if (k) {
            k->x = PTX(dp_x - hub * 0.5f); k->y = PTY(dp_y - hub * 0.5f);
            k->w = PTS(hub); k->h = PTS(hub);
            k->radius = PTS(5.0f);
            k->fill = t->surface_raised; k->fill2 = t->surface_raised;
            velum_border(k, t->hairline, bwid);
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
            velum_cmd_t *k = velum_cmd_push(c, VELUM_CMD_RECT);
            if (!k) continue;
            k->x = PTX(cx - pw * 0.5f); k->y = PTY(88.0f); k->w = PTS(pw); k->h = PTS(ph);
            k->radius = PTS(ph * 0.5f);
            k->fill = on ? t->accent : t->surface_raised;
            k->fill2 = k->fill;
            velum_border(k, on ? t->accent : t->hairline, bwid);
            velum_text_px(c, k->x, k->y + k->h * 0.5f - dxsz * 0.52f, k->w, lab[i], 2,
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
            velum_text_px(c, cx - r, cy - dxsz * 0.52f, r * 2.0f, lab[i], 2,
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
        velum_text_px(c, PTX(16.0f), PTY(240.0f), PTS(230.0f), left, 2, lc, 0, dxsz);
        velum_text_px(c, PTX(266.0f), PTY(240.0f), PTS(230.0f), right, 2, rc, 2, dxsz);
    }

#undef PTX
#undef PTY
#undef PTS

    if (interactive) {
        c->panel_x = M.x; c->panel_y = M.y; c->panel_w = M.w; c->panel_h = M.h;
    }

    velum_cmds_transform(c, panel_start, M.x + M.w * 0.5f, M.y + M.h * 0.5f,
                         0.94f + 0.06f * ot, 0.0f, (1.0f - ot) * t->row_gap * s,
                         ot * open_t, 1);
}

/* ---------------------------------------------------------------------------------------------
 * The registered surface
 * ------------------------------------------------------------------------------------------- */

const velum_surface_ops_t velum_surface_padtest = {
    .hit_surface          = VELUM_SURFACE_PADTEST,
    .captures_menu        = 1,    /* showing every button is the whole job */
    .on_close             = padtest_on_close,
    .on_gamepad           = padtest_on_gamepad,
    .on_pad_state         = padtest_on_pad_state,
    .on_pointer_down      = NULL, /* no DOWN-time selection: everything is a read-out */
    .on_pointer_activate  = padtest_pointer_activate,
    .on_scroll            = NULL,
    .want_frame           = padtest_want_frame,
    .hint_strings         = padtest_hints,
    .layout               = padtest_layout
};