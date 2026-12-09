/* Layout: geometry, hit zones, clipping and the theme tokens.
 *
 * Shared fixtures live in test_harness.h; anything used only here is static below. */

#include "test_harness.h"
#include "../src/velum_atlas.h"

/* Restart chips are the only rects with a zero-alpha fill and a border. */
static int32_t collect_badges(velum_context_t *c, const velum_cmd_t *out[], int32_t cap) {
    int32_t n = 0;
    for (int32_t i = 0; i < c->cmd_n && n < cap; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_RECT && k->border_w > 0.0f && k->fill.a == 0.0f)
            out[n++] = k;
    }
    return n;
}

/* ------------------------------------------------------------------------------------------ */
/* Restart badge: state-driven, fixed slot, aligned, never hidden.                            */

static velum_item_t badge_items[4];

static velum_page_t badge_page[1];

static velum_schema_t badge_schema;

/* A SEGMENTED control whose options do not fit as pills degrades to a select. */
static const char *const k_seg_short[] = { "30", "40", "60", "90", "120" };

static const char *const k_seg_long_zh[] = { "均衡（40 帧）", "性能优先（解锁帧率）", "省电" };

/* Every clip push in the recorded frame must have a matching pop: the backends keep a real
 * intersection stack, so an unbalanced list would leave the next frame's first draw clipped to
 * whatever was last pushed. `max_depth` reports the deepest nesting seen. */
static void check_clip_balance(velum_context_t *c, const char *where, int32_t expect_depth,
                               int32_t expect_max) {
    int32_t depth = 0, max_depth = 0, pushes = 0, pops = 0, underflow = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_CLIP) continue;
        if (k->h < 0.0f) {
            ++pops;
            if (depth == 0) ++underflow;
            else --depth;
        } else {
            ++pushes;
            if (++depth > max_depth) max_depth = depth;
        }
    }
    CHECK(underflow == 0, "%s: a clip pop must never underflow the stack (%d)", where, underflow);
    CHECK(pushes == pops, "%s: clip pushes and pops must match (%d vs %d)", where, pushes, pops);
    CHECK(depth == expect_depth, "%s: the clip stack must end at depth %d (got %d)", where,
          expect_depth, depth);
    if (expect_max >= 0)
        CHECK(max_depth == expect_max, "%s: the deepest clip nesting must be %d (got %d)", where,
              expect_max, max_depth);
}

/* The 7:1 floor has to hold on the *composited* panel, not on the raw token: the shader dims the
 * frame, blends the panel's translucent fill over it, then draws text on top, all in linear space.
 * A pure-white game frame is the worst case for a dark panel and a pure-black one for a light
 * panel, so both are checked. The blend is per channel -- a warm parchment panel must be judged on
 * its actual hue, not on the red channel alone. */
static float channel_lin(const velum_color_t *c, int i) {
    return velum_srgb_to_linear1(i == 0 ? c->r : i == 1 ? c->g : c->b);
}

static float composite_luminance(const velum_theme_t *t, int white_frame, int raised) {
    const velum_color_t *s = raised ? &t->surface_raised : &t->surface;
    float out = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float g = white_frame ? 1.0f : 0.0f;              /* the frozen frame, linear */
        float dim = channel_lin(&t->bg_dim, i);
        float bg = g + (dim - g) * t->bg_dim.a;            /* backdrop dim */
        float sr = channel_lin(s, i);
        float mixed = sr * s->a + bg * (1.0f - s->a);      /* src-over, premultiplied */
        out += (i == 0 ? 0.2126f : i == 1 ? 0.7152f : 0.0722f) * mixed;
    }
    return out;
}

static float relative_luminance(const velum_color_t *c) {
    return 0.2126f * channel_lin(c, 0) + 0.7152f * channel_lin(c, 1) +
           0.0722f * channel_lin(c, 2);
}

/* The Parchment preset is the first theme that is not just a different palette: it also asks for
 * a vertical surface gradient, a paper grain, an inner vignette, a concentric inner rule and a
 * serif face. Every one of those is a new optional token, so this test pins both halves of the
 * contract -- the preset fills them in, and a zero value still means "off" for every host theme
 * that predates them. */
static const velum_cmd_t *panel_cmd(const velum_context_t *c) {
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        /* The panel is the large rounded rect that carries the glass factor; nothing else
         * in a drawer frame is both that big and that glassy. */
        if (k->kind == VELUM_CMD_RECT && k->glass > 0.5f && k->w > 200.0f && k->h > 400.0f)
            return k;
    }
    return NULL;
}

static const velum_cmd_t *backdrop_cmd(const velum_context_t *c) {
    for (int32_t i = 0; i < c->cmd_n; ++i)
        if (c->cmds[i].kind == VELUM_CMD_BACKDROP) return &c->cmds[i];
    return NULL;
}

static void test_layout_and_hit(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_CARD_CENTER);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the layout must have produced commands");
    CHECK(c->row_n > 0, "the layout must have produced hit-testable rows");
    CHECK(c->tab_n == 2, "the card must have one tab per page, got %d", c->tab_n);
    CHECK(c->zone_n > 0, "the layout must have produced hit zones");

    CHECK(c->panel_x >= 95.0f, "the panel must clear the left inset (x=%.1f)", c->panel_x);
    CHECK(c->panel_x + c->panel_w <= 1920.0f - 95.0f,
          "the panel must clear the right inset (right=%.1f)", c->panel_x + c->panel_w);
    CHECK(c->panel_y >= 23.0f, "the panel must clear the top inset (y=%.1f)", c->panel_y);

    int32_t page0 = c->page, item0 = c->item, overlay0 = c->overlay;
    int32_t sel0 = c->overlay_sel;

    /* The label part of the first row is a ROW zone (sub-controls sit further right). */
    float lx = c->rows[0].x + 20.0f * c->ui_scale;
    float ly = c->rows[0].y + c->rows[0].h * 0.5f;
    velum_hit_t h = velum_hit_test(c, lx, ly);
    CHECK(h.surface == VELUM_SURFACE_ROOT && h.part == VELUM_ZONE_ROW,
          "a point in the row label must hit its ROW zone (surface=%d part=%d)",
          h.surface, h.part);
    CHECK(h.item == 0 && h.focus == 0, "the row zone must name item 0/focus 0 (item=%d focus=%d)",
          h.item, h.focus);
    CHECK(h.outside == 0, "an inside hit must not report outside");

    h = velum_hit_test(c, 4.0f, 4.0f);
    CHECK(h.outside == 1 && h.part == VELUM_ZONE_NONE,
          "a point outside the panel must report outside (outside=%d part=%d)",
          h.outside, h.part);

    CHECK(c->page == page0 && c->item == item0 && c->overlay == overlay0 &&
          c->overlay_sel == sel0,
          "hit_test must be pure (page=%d item=%d overlay=%d sel=%d)",
          c->page, c->item, c->overlay, c->overlay_sel);

    /* A pointer release on a root row focuses it; the press alone must not move the pill. */
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 1, "gamepad focus must move before the pointer check (item=%d)", c->item);
    p.kind = VELUM_POINTER_DOWN;
    p.x = lx; p.y = ly;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->page == page0 && c->item == 1,
          "a pointer DOWN alone must not move focus (page=%d item=%d)", c->page, c->item);
    p.kind = VELUM_POINTER_UP;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->page == page0 && c->item == 0,
          "a pointer UP on the row must focus it (page=%d item=%d)", c->page, c->item);

    int32_t tabx = (int32_t)(c->tabs[1].x + c->tabs[1].w * 0.5f);
    int32_t taby = (int32_t)(c->tabs[1].y + c->tabs[1].h * 0.5f);
    h = velum_hit_test(c, (float)tabx, (float)taby);
    CHECK(h.surface == VELUM_SURFACE_ROOT && h.part == VELUM_ZONE_TAB && h.index == 1,
          "a point on the second tab must hit TAB index 1 (part=%d index=%d)", h.part, h.index);
    CHECK(c->page == page0 && c->item == item0 && c->overlay_sel == sel0,
          "the tab hit must not change state by itself");

    /* The pointer path activates on UP at the same target, not on DOWN. */
    p.kind = VELUM_POINTER_DOWN;
    p.x = (float)tabx; p.y = (float)taby;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->page == page0, "a tab DOWN alone must not switch pages (page=%d)", c->page);
    p.kind = VELUM_POINTER_UP;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->page == 1 && c->item == 0,
          "a tab UP on the same target must select that page (page=%d item=%d)",
          c->page, c->item);

    p.kind = VELUM_POINTER_UP;
    p.x = 4.0f; p.y = 4.0f;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE,
          "a pointer UP outside the panel must still request close");

    API()->destroy(c);
}

/* Every interactive part the layout draws is also a hit zone, built from the same rect. */
static void test_hit_zones(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);

    /* Show the slider (sr on), then focus the dropdown stepper. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 3, "focus must be on the dropdown row (item=%d)", c->item);

    float s = c->ui_scale;
    int32_t r0 = row_of_item(c, 0), r1 = row_of_item(c, 1);
    int32_t r2 = row_of_item(c, 2), r3 = row_of_item(c, 3);
    CHECK(r0 >= 0 && r1 >= 0 && r2 >= 0 && r3 >= 0, "all four rows must be laid out");
    if (r0 < 0 || r1 < 0 || r2 < 0 || r3 < 0) { API()->destroy(c); return; }

    CHECK(count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB) == 2,
          "the drawer must expose two tab zones");
    if (find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0))
        CHECK(find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0)->h >= 44.0f * s,
              "tab targets must reach 44 dp");
    CHECK(count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW) >= 4,
          "each visible row must expose a ROW zone");
    CHECK(count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL) == 5,
          "the five-option segmented row must expose five cells");

    float cx = c->rows[r0].x + 8.0f * s;
    float cw = c->rows[r0].w - 16.0f * s;

    /* Row zone matches the row table. */
    const velum_zone_t *zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zr != NULL, "item 0 must expose a ROW zone");
    if (zr) {
        CHECK(fabsf(zr->x - c->rows[r0].x) < 0.01f &&
              fabsf(zr->y - c->rows[r0].y) < 0.01f &&
              fabsf(zr->w - c->rows[r0].w) < 0.01f &&
              fabsf(zr->h - c->rows[r0].h) < 0.01f,
              "the ROW zone must use the row rect");
        CHECK(zr->focus == 0, "the ROW zone must carry the visible focus index");
    }

    /* Switch pill. */
    const velum_zone_t *zs = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    CHECK(zs != NULL, "the switch must expose a SWITCH zone");
    if (zs) {
        float rh = c->rows[r0].h;
        float right_w = 60.0f * s;
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        float wx = cx + cw - right_w;
        float pill_h = rh * 0.5f;
        if (pill_h > c->theme.switch_h * s) pill_h = c->theme.switch_h * s;
        float pill_w = pill_h * c->theme.switch_aspect;
        float px = wx + right_w - pill_w;
        float touch = 44.0f * s;
        float zh = pill_h > touch ? pill_h : touch;
        if (zh > rh) zh = rh;
        float zw = pill_w > touch ? pill_w : touch;
        float zx = px + (pill_w - zw) * 0.5f;
        float zy = c->rows[r0].y + (rh - zh) * 0.5f;
        CHECK(fabsf(zs->x - zx) < 0.5f && fabsf(zs->y - zy) < 0.5f &&
              fabsf(zs->w - zw) < 0.5f && fabsf(zs->h - zh) < 0.5f,
              "the SWITCH zone must match the touch-expanded pill");
        CHECK(zs->h >= touch && zs->w >= touch, "the switch target must reach 44 dp");
    }

    /* The pill itself is a fixed 42 x 24 dp on any row, and its track carries an edge and a
     * lifted thumb: a saturated borderless blob at this scale outweighs the label beside it. */
    {
        float want_h = c->theme.switch_h * s;
        float want_w = want_h * c->theme.switch_aspect;
        float want_knob = want_h * 0.75f;   /* inset = height * 0.125 on each side */
        const velum_cmd_t *track = NULL;
        const velum_cmd_t *thumb = NULL;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (fabsf(k->h - want_h) < 0.5f && fabsf(k->w - want_w) < 0.5f) track = k;
            if (fabsf(k->h - want_knob) < 0.5f && fabsf(k->w - want_knob) < 0.5f) thumb = k;
        }
        CHECK(track != NULL, "the switch track must be %.0f x %.0f dp",
              (double)want_w, (double)want_h);
        if (track) {
            CHECK(track->border_w > 0.0f, "the switch track must carry a 1 dp edge");
            CHECK(fabsf(track->radius - want_h * 0.5f) < 0.5f, "the track must stay a capsule");
        }
        CHECK(thumb != NULL, "the switch must draw a thumb");
        if (thumb)
            CHECK(thumb->shadow_blur > 0.0f && thumb->shadow_alpha > 0.0f,
                  "the thumb must carry a contact shadow");
        CHECK(fabsf(c->theme.switch_h - 24.0f) < 0.01f,
              "switch_h must stay 24 dp, got %.1f", (double)c->theme.switch_h);
    }

    /* Slider track and knob. */
    const velum_zone_t *zt = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_TRACK, 1, -1);
    const velum_zone_t *zk = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_KNOB, 1, -1);
    CHECK(zt != NULL && zk != NULL, "the slider must expose track and knob zones");
    if (zt && zk) {
        float rh = c->rows[r1].h, y0 = c->rows[r1].y;
        float right_w = cw * 0.42f;
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        float wx = cx + cw - right_w;
        float value_w = c->theme.slider_value_w * s;
        float track_w = right_w - value_w - c->theme.button_gap * s;
        if (track_w < 40.0f * s) track_w = 40.0f * s;
        float th = c->theme.slider_track_h * s;
        float tx = wx, ty = y0 + (rh - th) * 0.5f;
        float touch = 44.0f * s;
        float tzh = th > touch ? th : touch;
        if (tzh > rh) tzh = rh;
        CHECK(fabsf(zt->x - tx) < 0.5f &&
              fabsf(zt->y - (ty + th * 0.5f - tzh * 0.5f)) < 0.5f &&
              fabsf(zt->w - track_w) < 0.5f && fabsf(zt->h - tzh) < 0.5f,
              "the TRACK zone must match the touch-expanded track");
        CHECK(zt->h >= touch, "the track target must reach 44 dp");
        float kr = c->theme.slider_knob * s;
        if (kr > rh * 0.19f) kr = rh * 0.19f;
        float f = 0.6f;   /* 60 of 0..100 */
        float kx = tx + track_w * f - kr;
        float ky = ty + th * 0.5f - kr;
        float kzh = kr * 2.0f > touch ? kr * 2.0f : touch;
        if (kzh > rh) kzh = rh;
        float kcx = kx + kr, kcy = ky + kr;
        CHECK(fabsf(zk->x - (kcx - kzh * 0.5f)) < 0.5f &&
              fabsf(zk->y - (kcy - kzh * 0.5f)) < 0.5f &&
              fabsf(zk->w - kzh) < 0.5f && fabsf(zk->h - kzh) < 0.5f,
              "the KNOB zone must match the touch-expanded knob");
        CHECK(zk->w >= touch && zk->h >= touch, "the knob target must reach 44 dp");
        CHECK(zk->priority > zt->priority, "the knob must win over its track");
    }

    /* Segmented cell rect (index 0). */
    const velum_zone_t *zc = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL, 2, 0);
    CHECK(zc != NULL, "the segmented row must expose a cell zone");
    if (zc) {
        float rh = c->rows[r2].h, y0 = c->rows[r2].y;
        float right_w = cw * 0.50f;
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        float wx = cx + cw - right_w;
        float ph = rh * 0.58f;
        if (ph > c->theme.segmented_h * s) ph = c->theme.segmented_h * s;
        float py = y0 + (rh - ph) * 0.5f;
        float inset = 3.0f * s;
        float cell = (right_w - inset * 2.0f) / 5.0f;
        float bh = ph - inset * 2.0f;
        float touch = 44.0f * s;
        float zc_h = bh > touch ? bh : touch;
        if (zc_h > rh) zc_h = rh;
        float zc_y = py + ph * 0.5f - zc_h * 0.5f;
        CHECK(fabsf(zc->x - (wx + inset)) < 0.5f &&
              fabsf(zc->y - zc_y) < 0.5f &&
              fabsf(zc->w - cell) < 0.5f && fabsf(zc->h - zc_h) < 0.5f,
              "the SEG_CELL zone must match the touch-expanded cell");
        CHECK(zc->h >= 44.0f * s, "the segmented cell target must reach 44 dp");
    }

    /* Stepper slots on the focused dropdown (value 1 of 5: both arrows). */
    const velum_zone_t *zl = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1);
    const velum_zone_t *zv = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, 3, -1);
    const velum_zone_t *zrr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1);
    const velum_zone_t *zo = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_LIST_OPENER, 3, -1);
    CHECK(zl && zv && zrr && zo, "the focused dropdown must expose both arrows, value and ▾");
    if (zl && zv && zrr && zo) {
        float vx = 0.0f, vw = 0.0f;
        stepper_geometry(c, 3, s, &vx, &vw);
        float right_w = cw * 0.42f;
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        float wx = cx + cw - right_w;
        float arrow_w = 16.0f * s, gap = 4.0f * s;
        float zw = arrow_w > 24.0f * s ? arrow_w : 24.0f * s;
        CHECK(fabsf(zl->x - (wx + arrow_w * 0.5f - zw * 0.5f)) < 0.5f &&
              fabsf(zl->w - zw) < 0.5f,
              "STEP_LEFT must use the expanded left arrow slot");
        CHECK(zl->w >= 24.0f * s, "the step arrow target must reach 24 dp");
        CHECK(fabsf(zv->x - vx) < 0.5f && fabsf(zv->w - vw) < 0.5f,
              "STEP_VALUE must use the value window");
        CHECK(fabsf(zrr->x - (vx + vw + gap + arrow_w * 0.5f - zw * 0.5f)) < 0.5f,
              "STEP_RIGHT must use the expanded right arrow slot");
        CHECK(fabsf(zo->x - (wx + right_w - arrow_w)) < 0.5f,
              "LIST_OPENER must use the ▾ slot");
        CHECK(zo->w >= 24.0f * s, "the list opener target must reach 24 dp");
    }

    /* Hit purity around a sub-control, and specificity beats the row. */
    int32_t page0 = c->page, item0 = c->item, sel0 = c->overlay_sel;
    if (zs) {
        velum_hit_t h = velum_hit_test(c, zs->x + zs->w * 0.5f, zs->y + zs->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_ROOT && h.part == VELUM_ZONE_SWITCH &&
              h.item == 0, "the switch pill must win over its row (part=%d)", h.part);
    }
    if (zc) {
        float cxx = zc->x + zc->w * 2.5f;   /* cell index 2 */
        velum_hit_t h = velum_hit_test(c, cxx, zc->y + zc->h * 0.5f);
        CHECK(h.part == VELUM_ZONE_SEG_CELL && h.index == 2,
              "a point in the third cell must hit SEG_CELL index 2 (part=%d index=%d)",
              h.part, h.index);
    }
    CHECK(c->page == page0 && c->item == item0 && c->overlay_sel == sel0,
          "hit queries must not change state");

    /* Overlay: rows exist, root zones never leak through the scrim. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A must open the dropdown overlay");
    render_null(c, 1920, 1080);
    CHECK(count_zones(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW) == 5,
          "the five-option overlay must expose five row zones");
    const velum_zone_t *zrow = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW,
                                         3, 0);
    CHECK(zrow != NULL, "the overlay must expose its first row");
    if (zrow) {
        CHECK(zrow->h >= 44.0f * s, "overlay row targets must reach 44 dp");
        velum_hit_t h = velum_hit_test(c, zrow->x + zrow->w * 0.5f,
                                       zrow->y + zrow->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_OVERLAY && h.part == VELUM_ZONE_OVERLAY_ROW &&
              h.index == 0, "the overlay row must hit OVERLAY_ROW (part=%d idx=%d)",
              h.part, h.index);
    }
    for (int32_t gx = 1; gx <= 4; ++gx) {
        for (int32_t gy = 1; gy <= 4; ++gy) {
            float px = c->panel_x + c->panel_w * (float)gx / 5.0f;
            float py = c->panel_y + c->panel_h * (float)gy / 5.0f;
            velum_hit_t h = velum_hit_test(c, px, py);
            CHECK(h.surface != VELUM_SURFACE_ROOT,
                  "the scrim must not leak a ROOT hit (gx=%d gy=%d part=%d)",
                  gx, gy, h.part);
            if (!h.outside && h.part != VELUM_ZONE_NONE)
                CHECK(h.surface == VELUM_SURFACE_OVERLAY,
                      "an inside overlay hit must stay on the overlay surface");
        }
    }

    API()->destroy(c);
}

static void test_focus_pill_not_clipped(velum_layout_preset_t preset) {
    velum_context_t *c = make_ctx(preset);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);

    int32_t clip_i = -1;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        if (c->cmds[i].kind == VELUM_CMD_CLIP && c->cmds[i].h >= 0.0f) { clip_i = i; break; }
    }
    CHECK(clip_i >= 0, "the rows must be emitted inside a viewport clip");
    if (clip_i >= 0) {
        const velum_cmd_t *clip = &c->cmds[clip_i];
        const velum_cmd_t *pill = NULL;
        for (int32_t i = clip_i + 1; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind == VELUM_CMD_CLIP && k->h < 0.0f) break;
            if (k->kind == VELUM_CMD_RECT && k->border_w > 0.0f) { pill = k; break; }
        }
        CHECK(pill != NULL, "the focused row must draw a bordered focus pill");
        if (pill) {
            CHECK(pill->y >= clip->y - 0.01f,
                  "the focus pill top %.1f must not be cut by the viewport top %.1f",
                  pill->y, clip->y);
            CHECK(pill->y + pill->h <= clip->y + clip->h + 0.01f,
                  "the focus pill bottom %.1f must not be cut by the viewport bottom %.1f",
                  pill->y + pill->h, clip->y + clip->h);
        }
    }
    API()->destroy(c);
}

static void test_restart_badge(void) {
    memset(badge_items, 0, sizeof badge_items);
    item(&badge_items[0], "short", "A", VELUM_ITEM_SWITCH);
    badge_items[0].apply_mode = VELUM_APPLY_RESTART_REQUIRED;
    item(&badge_items[1], "long", "A considerably longer label", VELUM_ITEM_SWITCH);
    badge_items[1].apply_mode = VELUM_APPLY_RESTART_REQUIRED;
    item(&badge_items[2], "live", "Live", VELUM_ITEM_SWITCH);
    badge_items[2].apply_mode = VELUM_APPLY_LIVE;
    item(&badge_items[3], "sub", "Sub", VELUM_ITEM_SWITCH);
    badge_items[3].subtitle = "second line";
    badge_items[3].apply_mode = VELUM_APPLY_RESTART_REQUIRED;

    memset(badge_page, 0, sizeof badge_page);
    badge_page[0].struct_size = (uint32_t)sizeof badge_page[0];
    badge_page[0].id = "p";
    badge_page[0].title = "Page";
    badge_page[0].items = badge_items;
    badge_page[0].item_count = 4;
    memset(&badge_schema, 0, sizeof badge_schema);
    badge_schema.struct_size = (uint32_t)sizeof badge_schema;
    badge_schema.game_title = "G";
    badge_schema.pages = badge_page;
    badge_schema.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &badge_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 2400, 1080);

    const velum_cmd_t *b[8];
    CHECK(collect_badges(c, b, 8) == 0, "an unmodified row must not show a badge");

    set_i(c, "short", 1);
    set_i(c, "long", 1);
    set_i(c, "live", 1);
    set_i(c, "sub", 1);
    render_null(c, 2400, 1080);
    CHECK(collect_badges(c, b, 8) == 3, "three restart rows must show three badges, got %d",
          collect_badges(c, b, 8));
    CHECK(API()->needs_restart(c), "the edited restart rows must report a pending restart");

    /* Fixed slot: the badge x depends on the label column, not on the label length. */
    CHECK(fabsf(b[0]->x - b[1]->x) < 0.01f,
          "badges must not drift with label length (%.2f vs %.2f)", b[0]->x, b[1]->x);
    CHECK(fabsf(b[0]->x - b[2]->x) < 0.01f,
          "a two-line row must share the same badge column (%.2f vs %.2f)", b[0]->x, b[2]->x);

    int32_t r0 = row_of_item(c, 0);
    CHECK(r0 >= 0, "the row table must contain the badge row");
    if (r0 >= 0) {
        float s = c->ui_scale;
        float cx = c->rows[r0].x + 8.0f * s;
        float cw = c->rows[r0].w - 16.0f * s;
        float right_w = 60.0f * s;
        if (right_w > cw * 0.58f) right_w = cw * 0.58f;
        if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
        float label_w = cw - right_w - c->theme.pad_x * s * 0.7f;
        if (label_w < 20.0f * s) label_w = 20.0f * s;
        float bs = c->theme.type_caption * s;
        float bw = velum_text_estimate("RESTART", bs) + c->theme.badge_pad_x * s;
        float bh = c->theme.line_caption * s + 8.0f * s;
        float wx = cx + cw - right_w;

        CHECK(fabsf(b[0]->x - (cx + label_w - bw)) < 0.5f,
              "the badge must right-align to the label column (%.2f, want %.2f)",
              b[0]->x, cx + label_w - bw);
        CHECK(b[0]->x + b[0]->w <= wx + 0.01f,
              "the badge (right %.2f) must stay left of the control column (%.2f)",
              b[0]->x + b[0]->w, wx);
        CHECK(fabsf(b[0]->h - bh) < 0.01f, "badge height must be line_caption + 8dp (%.2f)",
              b[0]->h);
        CHECK(b[0]->fill.a == 0.0f, "the badge must be an outline, not a filled chip");
        CHECK(fabsf(b[0]->border.a - 0.6f) < 0.01f, "the badge border is warn at 60%%");

        const velum_cmd_t *lab = find_text_cmd(c, "A", 1);
        CHECK(lab != NULL, "the label must be drawn");
        if (lab) {
            float gap = c->theme.button_gap * s;
            CHECK(fabsf(lab->x + lab->max_w + gap - b[0]->x) < 0.5f,
                  "the label column must stop one gap before the badge (%.2f vs %.2f)",
                  lab->x + lab->max_w + gap, b[0]->x);
        }

        /* Vertical: centred on the first line, single-line and two-line rows alike. */
        float body = c->theme.type_body * s;
        CHECK(fabsf((b[0]->y + b[0]->h * 0.5f) - (c->rows[r0].y + c->rows[r0].h * 0.5f)) < 0.5f,
              "a single-line badge must centre on the row");
        const velum_cmd_t *sub_label = find_text_cmd(c, "Sub", 1);
        CHECK(sub_label != NULL, "the two-line label must be drawn");
        if (sub_label)
            CHECK(fabsf((b[2]->y + b[2]->h * 0.5f) - (sub_label->y + body * 0.52f)) < 0.5f,
                  "a two-line badge must centre on the first line");
    }

    /* Clearing one value removes only that badge; a live row never grows one. */
    set_i(c, "short", 0);
    set_i(c, "live", 0);
    render_null(c, 2400, 1080);
    CHECK(collect_badges(c, b, 8) == 2, "only the two still-changed rows keep a badge, got %d",
          collect_badges(c, b, 8));

    /* Closing and reopening the menu is not a game restart: the badge must survive. */
    API()->request_close(c, g_now);
    pad(c, 0);
    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "the menu must close");
    API()->open(c, g_now);
    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu must reopen");
    render_null(c, 2400, 1080);
    CHECK(collect_badges(c, b, 8) == 2,
          "a pending restart must survive a close/reopen, got %d badges",
          collect_badges(c, b, 8));
    CHECK(API()->needs_restart(c), "needs_restart must still be true after a reopen");

    API()->destroy(c);
}

/* The baseline is taken at first open, not on every open, and re-based on a schema swap. */
static void test_restart_baseline(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);

    set_i(c, "fps", 0);   /* default is 2, apply_mode is restart-required */
    CHECK(API()->needs_restart(c), "a changed restart row must be pending");

    API()->request_close(c, g_now);
    pad(c, 0);
    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "the menu must close");

    API()->open(c, g_now);
    advance_ms(c, 600);
    CHECK(API()->needs_restart(c),
          "reopening the menu must not re-baseline and clear the pending restart");

    /* A schema swap while open rebuilds the baseline; the edited value survives, so the row
     * still reads as pending. */
    API()->set_schema(c, &g_schema);
    CHECK(API()->needs_restart(c), "a schema swap must keep the edited value pending");

    API()->destroy(c);
}

static void test_segmented_collapse(void) {
    static velum_item_t it[3];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "short", "Short", VELUM_ITEM_SEGMENTED);
    it[0].options = k_seg_short; it[0].option_count = 5; it[0].value.i = 2;
    item(&it[1], "long", "Long", VELUM_ITEM_SEGMENTED);
    it[1].options = k_seg_long; it[1].option_count = 3; it[1].value.i = 0;
    item(&it[2], "cjk", "CJK", VELUM_ITEM_SEGMENTED);
    it[2].options = k_seg_long_zh; it[2].option_count = 3; it[2].value.i = 1;

    velum_context_t *c = make_single_item_ctx(it, 3, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 2400, 1080);

    int32_t rs = row_of_item(c, 0), rl = row_of_item(c, 1), rc = row_of_item(c, 2);
    CHECK(rs >= 0 && rl >= 0 && rc >= 0, "all three segmented rows must be laid out");
    if (rs >= 0 && rl >= 0 && rc >= 0) {
        CHECK(c->rows[rs].select_form == 0, "short options must stay pills");
        CHECK(c->rows[rl].select_form == 1, "long latin options must collapse to a select");
        CHECK(c->rows[rc].select_form == 1, "long CJK options must collapse to a select");

        const velum_cmd_t *short_label = find_text_cmd(c, "Short", 1);
        const velum_cmd_t *long_label = find_text_cmd(c, "Long", 1);
        CHECK(short_label && long_label, "the labels must be drawn");
        if (long_label) {
            float cw = c->rows[rl].w - 16.0f * c->ui_scale;
            float expect = cw - cw * 0.42f - c->theme.pad_x * c->ui_scale * 0.7f;
            if (expect < 20.0f * c->ui_scale) expect = 20.0f * c->ui_scale;
            CHECK(fabsf(long_label->max_w - expect) < 0.5f,
                  "a collapsed row must use the 42%% stepper column (%.1f vs %.1f)",
                  long_label->max_w, expect);
            CHECK(long_label->max_w >= 20.0f * c->ui_scale,
                  "the collapsed label column must stay readable (%.1f)", long_label->max_w);
        }
    }

    /* A on a pill strip is a no-op; A on the collapsed form opens its list. */
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A on a full pill strip must not open anything");
    CHECK(c->items[0].value.i == 2, "A on a full pill strip must not change the value");

    c->item = 1;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A on a collapsed segmented row must open the option overlay");
    CHECK(c->overlay_sel == 0 && c->overlay_page == 0, "the overlay must open on the current value");

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 1, "down must move inside the overlay, sel=%d", c->overlay_sel);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A must commit and pop the overlay");
    CHECK(c->items[1].value.i == 1, "the selected segmented option must be written back, got %d",
          c->items[1].value.i);

    /* Left/Right still step in both forms. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[1].value.i == 2, "right must step a collapsed segmented row");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[1].value.i == 2, "a segmented value must clamp at the last option");
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[1].value.i == 1, "left must step back");

    c->item = 0;
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 3, "right must step a pill strip");

    API()->destroy(c);
}

/* The clip stack must be balanced for every surface a frame can exercise, in both presets. A
 * nested clip (the row ticker's value window, the info modal's body) pops back to its parent
 * instead of resetting to the whole target. */
static void test_clip_stack_balance(void) {
    static const char *const k_long_balance[] = {
        "A considerably longer option label than the value column can hold",
        "Short", "Also short" };
    static velum_item_t it[2];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "lbal", "Value", VELUM_ITEM_DROPDOWN);
    it[0].options = k_long_balance; it[0].option_count = 3; it[0].value.i = 0;
    it[0].detail_text = "A body long enough to need the scrolling info modal viewport, "
                        "with several lines so the clip is real.";
    item(&it[1], "sbal", "Toggle", VELUM_ITEM_SWITCH);

    for (int32_t preset = 0; preset < 2; ++preset) {
        const char *where = preset == 0 ? "drawer" : "card";
        velum_context_t *c = make_single_item_ctx(it, 2, pg, &sc,
                                                 preset == 0 ? VELUM_LAYOUT_DRAWER_LEFT
                                                             : VELUM_LAYOUT_CARD_CENTER);
        render_null(c, 1920, 1080);
        /* A settled root list: the content viewport is the only clip. */
        check_clip_balance(c, where, 0, 1);

        /* A ticking row nests its value window inside that viewport. */
        advance_ms(c, 900);
        render_null(c, 1920, 1080);
        CHECK(c->row_ticker_active == 1, "%s: the long value must tick for the clip check", where);
        check_clip_balance(c, where, 0, 2);

        /* The option list overlay's ticker may arm a value window; only the balance matters. */
        pad(c, VELUM_BTN_A); pad(c, 0);
        CHECK(c->overlay == (int32_t)VELUM_OVERLAY_LIST, "%s: A must open the list", where);
        render_null(c, 1920, 1080);
        check_clip_balance(c, where, 0, -1);
        pad(c, VELUM_BTN_B); pad(c, 0);
        render_null(c, 1920, 1080);

        /* The read-only info modal wraps its body in one clip. */
        CHECK(velum_open_row_info(c, g_now), "%s: the focused row must open its info modal",
              where);
        render_null(c, 1920, 1080);
        CHECK(c->overlay == (int32_t)VELUM_OVERLAY_INFO, "%s: the info modal must be up", where);
        check_clip_balance(c, where, 0, 1);
        pad(c, VELUM_BTN_B); pad(c, 0);

        API()->destroy(c);
    }
}

static void test_theme_contrast(void) {
    velum_theme_t t;
    velum_theme_builtin(&t, VELUM_THEME_CONSOLE_OBSIDIAN);
    velum_theme_builtin(&t, VELUM_THEME_HORIZON_SLATE);
    velum_theme_builtin(&t, VELUM_THEME_CONSOLE_OBSIDIAN);

    /* WCAG relative luminance, computed on the sRGB tokens. */
    velum_color_t fg = t.text_primary, bg = t.surface;
    float lum[2];
    velum_color_t cs[2] = { fg, bg };
    for (int i = 0; i < 2; ++i) {
        lum[i] = 0.2126f * velum_srgb_to_linear1(cs[i].r) +
                 0.7152f * velum_srgb_to_linear1(cs[i].g) +
                 0.0722f * velum_srgb_to_linear1(cs[i].b);
    }
    float hi = lum[0] > lum[1] ? lum[0] : lum[1];
    float lo = lum[0] > lum[1] ? lum[1] : lum[0];
    float ratio = (hi + 0.05f) / (lo + 0.05f);
    CHECK(ratio >= 7.0f, "text_primary on surface must reach 7:1, got %.2f", ratio);
}

static void test_contrast_on_composited_panel(void) {
    const velum_theme_preset_t presets[6] = { VELUM_THEME_CONSOLE_OBSIDIAN,
                                              VELUM_THEME_HORIZON_SLATE,
                                              VELUM_THEME_PARCHMENT,
                                              VELUM_THEME_BLACKOUT,
                                              VELUM_THEME_GUNMETAL,
                                              VELUM_THEME_PHOSPHOR };
    const char *names[6] = { "obsidian", "slate", "parchment",
                             "blackout", "gunmetal", "phosphor" };

    for (int i = 0; i < 6; ++i) {
        velum_theme_t t;
        velum_theme_builtin(&t, presets[i]);
        float ink = relative_luminance(&t.text_primary);

        for (int white = 0; white <= 1; ++white) {
            float bg = composite_luminance(&t, white, 0);
            float hi = ink > bg ? ink : bg, lo = ink > bg ? bg : ink;
            float r = (hi + 0.05f) / (lo + 0.05f);
            CHECK(r >= 7.0f, "%s: text on panel over a %s frame must reach 7:1, got %.2f",
                  names[i], white ? "white" : "black", r);
        }
    }
}

/* user_scale used to be applied twice: once onto the theme in ctx_create and once more in the
 * layout. The theme must stay in dp, and the layout must apply viewport scale * user_scale once. */
static void test_user_scale(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.user_scale = 1.5f;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with user_scale must succeed");
    if (!c) return;

    velum_theme_t dp;
    velum_theme_builtin(&dp, VELUM_THEME_CONSOLE_OBSIDIAN);
    CHECK(c->theme.type_body == dp.type_body, "the theme must stay in dp, type_body=%.2f", c->theme.type_body);
    CHECK(c->theme.pad_x == dp.pad_x, "the theme must stay in dp, pad_x=%.2f", c->theme.pad_x);
    CHECK(c->theme.omega_panel == dp.omega_panel, "springs are not scaled, omega=%.2f", c->theme.omega_panel);

    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);   /* viewport scale 1.5 */

    /* ui_scale is the one place both factors meet: 1.5 (viewport) * 1.5 (user). */
    CHECK(fabsf(c->ui_scale - 2.25f) < 0.01f, "ui_scale must be 2.25, got %.3f", c->ui_scale);

    float expected = dp.type_body * 1.5f * 1.5f;   /* 34.875 px */
    CHECK(fabsf(dp.type_body * c->ui_scale - expected) < 0.01f, "body px must be %.2f, got %.2f",
          expected, dp.type_body * c->ui_scale);

    /* Find a body-tier text command and check its size was derived from the dp token. */
    int32_t seen = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != 1) continue;
        ++seen;
        CHECK(fabsf(k->size - expected) < 0.05f, "a body-tier label must be %.2f px, got %.2f", expected, k->size);
    }
    CHECK(seen > 0, "the layout must have emitted body text");

    API()->destroy(c);
}

/* A custom theme that leaves geometry at 0 must be completed, not rendered at size 0. */
static void test_theme_completion(void) {
    velum_theme_t zero;
    memset(&zero, 0, sizeof zero);
    zero.accent = velum_color_srgb(255, 120, 0, 1.0f);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &zero;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with a zero-valued custom theme must succeed");
    if (!c) return;

    velum_theme_t d;
    velum_theme_builtin(&d, VELUM_THEME_CONSOLE_OBSIDIAN);
    CHECK(c->theme.type_body > 0.0f, "type_body must be filled in, got %.2f", c->theme.type_body);
    CHECK(c->theme.pad_x > 0.0f, "pad_x must be filled in, got %.2f", c->theme.pad_x);
    CHECK(c->theme.switch_h > 0.0f, "switch_h must be filled in");
    CHECK(c->theme.modal_w > 0.0f, "modal_w must be filled in");
    CHECK(c->theme.drawer_w == d.drawer_w, "geometry falls back to the default preset");
    CHECK(c->theme.omega_panel > 0.0f, "springs must be filled in");
    CHECK(fabsf(c->theme.ticker_delay - 0.7f) < 1e-6f, "ticker_delay must be filled in");
    CHECK(fabsf(c->theme.ticker_speed - 32.0f) < 1e-6f, "ticker_speed must be filled in");
    CHECK(fabsf(c->theme.ticker_gap - 24.0f) < 1e-6f, "ticker_gap must be filled in");
    CHECK(fabsf(c->theme.scroll_over - 48.0f) < 1e-6f, "scroll_over must be filled in");
    CHECK(fabsf(c->theme.scroll_resist - 0.25f) < 1e-6f, "scroll_resist must be filled in");
    CHECK(fabsf(c->theme.scroll_over_delay - 0.15f) < 1e-6f, "scroll_over_delay must be filled in");
    CHECK(fabsf(c->theme.omega_scroll_band - 14.0f) < 1e-6f, "omega_scroll_band must be filled in");
    CHECK(fabsf(c->theme.zeta_scroll_band - 0.90f) < 1e-6f, "zeta_scroll_band must be filled in");
    /* Colors are never invented: what the host supplied is used verbatim. */
    CHECK(c->theme.accent.r == zero.accent.r && c->theme.accent.g == zero.accent.g,
          "a supplied color must be kept as-is");

    API()->destroy(c);
}

/* Literal-zero opt-ins: only the flagged group accepts 0; every other token still completes. */
static void test_theme_literal_zero(void) {
    velum_theme_t all;
    memset(&all, 0, sizeof all);
    all.flags = VELUM_THEME_LITERAL_RADIUS | VELUM_THEME_LITERAL_SHADOW | VELUM_THEME_LITERAL_GLOW;
    velum_theme_complete(&all);
    CHECK(all.radius_panel == 0.0f && all.radius_row == 0.0f && all.radius_modal == 0.0f,
          "flagged radii stay at 0: %.1f/%.1f/%.1f",
          all.radius_panel, all.radius_row, all.radius_modal);
    CHECK(all.shadow_blur == 0.0f, "the flagged shadow stays 0, got %.1f", all.shadow_blur);
    CHECK(all.glow_width == 0.0f, "the flagged glow stays 0, got %.1f", all.glow_width);
    CHECK(all.type_body > 0.0f && all.pad_x > 0.0f && all.omega_panel > 0.0f,
          "ungrouped tokens still complete");

    /* One bit at a time: asking for hard corners must not blank the shadow or the focus rim. */
    velum_theme_t radius_only;
    memset(&radius_only, 0, sizeof radius_only);
    radius_only.flags = VELUM_THEME_LITERAL_RADIUS;
    velum_theme_complete(&radius_only);
    CHECK(radius_only.radius_panel == 0.0f, "the radius group is literal");
    CHECK(radius_only.shadow_blur > 0.0f && radius_only.glow_width > 0.0f,
          "the unflagged groups still take defaults, shadow=%.1f glow=%.1f",
          radius_only.shadow_blur, radius_only.glow_width);

    /* flags == 0 is the old contract, byte for byte. */
    velum_theme_t legacy;
    memset(&legacy, 0, sizeof legacy);
    velum_theme_complete(&legacy);
    CHECK(legacy.radius_panel > 0.0f && legacy.shadow_blur > 0.0f && legacy.glow_width > 0.0f,
          "flags == 0 keeps the historical zero-is-unset rule");

    /* And the zero reaches the draw list: a square panel carries radius 0. */
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    velum_theme_t t;
    velum_theme_builtin(&t, VELUM_THEME_CONSOLE_OBSIDIAN);
    t.flags = VELUM_THEME_LITERAL_RADIUS;
    t.radius_panel = 0.0f;
    API()->set_theme(c, &t);
    render_null(c, 1920, 1080);
    const velum_cmd_t *k = panel_cmd(c);
    CHECK(k != NULL, "the drawer must emit a panel rect");
    if (k) CHECK(k->radius == 0.0f, "a square panel must reach the draw list, got %.2f", k->radius);
    API()->destroy(c);
}

/* The theme scales the backdrop's sharp/blur mix. 1.0 is the historical fully softened frame,
 * and 0 is a sharp frozen frame only when the theme opts into a literal zero. */
static void test_backdrop_blur_token(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);

    render_null(c, 1920, 1080);
    const velum_cmd_t *bd = backdrop_cmd(c);
    CHECK(bd != NULL, "the open menu must emit a backdrop command");
    if (bd)
        CHECK(fabsf(bd->glass - 1.0f) < 1e-6f,
              "the default backdrop is fully soft, got %.3f", bd->glass);

    velum_theme_t t;
    velum_theme_builtin(&t, VELUM_THEME_CONSOLE_OBSIDIAN);
    t.backdrop_blur = 0.5f;
    API()->set_theme(c, &t);
    render_null(c, 1920, 1080);
    bd = backdrop_cmd(c);
    if (bd)
        CHECK(fabsf(bd->glass - 0.5f) < 1e-6f,
              "half softness must reach the backdrop, got %.3f", bd->glass);

    /* 0 is a real value only on request; otherwise it completes to the historical 1.0. */
    t.backdrop_blur = 0.0f;
    API()->set_theme(c, &t);
    CHECK(fabsf(c->theme.backdrop_blur - 1.0f) < 1e-6f,
          "an unflagged 0 must complete to 1.0, got %.3f", c->theme.backdrop_blur);
    render_null(c, 1920, 1080);
    bd = backdrop_cmd(c);
    if (bd) CHECK(fabsf(bd->glass - 1.0f) < 1e-6f, "the completed default stays fully soft");

    t.flags = VELUM_THEME_LITERAL_BACKDROP;
    API()->set_theme(c, &t);
    CHECK(c->theme.backdrop_blur == 0.0f,
          "the flagged 0 must survive completion, got %.3f", c->theme.backdrop_blur);
    render_null(c, 1920, 1080);
    bd = backdrop_cmd(c);
    if (bd) CHECK(bd->glass == 0.0f, "a sharp backdrop must reach the draw list, got %.3f", bd->glass);

    /* Out of range: a host that passes 2.0 gets the historical maximum, not a double mix. */
    t.flags = 0;
    t.backdrop_blur = 2.0f;
    velum_theme_complete(&t);
    CHECK(t.backdrop_blur == 1.0f,
          "backdrop softness is clamped to 1.0, got %.3f", t.backdrop_blur);

    API()->destroy(c);
}

/* Mono is a third family with two runs: a title takes the bold mono face, body and caption the
 * regular one. Unknown values still complete to sans, never to a dead style key. */
static void test_mono_font_style(void) {
    velum_theme_t t;
    memset(&t, 0, sizeof t);
    t.font_style = VELUM_FONT_MONO;
    velum_theme_complete(&t);
    CHECK(t.font_style == VELUM_FONT_MONO, "mono must survive completion, got %d", t.font_style);

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    velum_theme_t m;
    velum_theme_builtin(&m, VELUM_THEME_CONSOLE_OBSIDIAN);
    m.font_style = VELUM_FONT_MONO;
    API()->set_theme(c, &m);
    CHECK(velum_text_style_key(c, 0) == 4,
          "a mono title must use the bold mono run, got %d", velum_text_style_key(c, 0));
    CHECK(velum_text_style_key(c, 1) == 3,
          "mono body must use the regular mono run, got %d", velum_text_style_key(c, 1));
    CHECK(velum_text_style_key(c, 2) == 3,
          "mono caption must use the regular mono run, got %d", velum_text_style_key(c, 2));

    velum_theme_t serif;
    velum_theme_builtin(&serif, VELUM_THEME_PARCHMENT);
    API()->set_theme(c, &serif);
    CHECK(velum_text_style_key(c, 0) == 2 && velum_text_style_key(c, 1) == 1,
          "serif keeps its own runs");

    velum_theme_t u;
    memset(&u, 0, sizeof u);
    u.font_style = 99;
    velum_theme_complete(&u);
    CHECK(u.font_style == VELUM_FONT_SANS, "an unknown family must complete to sans, got %d",
          u.font_style);
    API()->destroy(c);
}

/* The three opaque presets are the consumers of the appended capabilities: Blackout and
 * Phosphor carry literal zeros, Gunmetal carries the finished surface, Phosphor carries mono. */
static void test_opaque_and_terminal_presets(void) {
    velum_theme_t b;
    velum_theme_builtin(&b, VELUM_THEME_BLACKOUT);
    CHECK((b.flags & VELUM_THEME_LITERAL_RADIUS) && (b.flags & VELUM_THEME_LITERAL_SHADOW) &&
          (b.flags & VELUM_THEME_LITERAL_BACKDROP), "blackout must opt into its literal zeros");
    CHECK(b.radius_panel == 0.0f && b.radius_row == 0.0f && b.radius_modal == 0.0f,
          "blackout corners are square, %.1f/%.1f/%.1f",
          b.radius_panel, b.radius_row, b.radius_modal);
    CHECK(b.shadow_blur == 0.0f, "blackout has no shadow");
    CHECK(b.backdrop_blur > 0.0f && b.backdrop_blur < 1.0f,
          "blackout keeps a mostly sharp frame, got %.2f", b.backdrop_blur);
    CHECK(b.surface.a > 0.95f, "blackout is opaque, alpha=%.2f", b.surface.a);

    velum_theme_t g;
    velum_theme_builtin(&g, VELUM_THEME_GUNMETAL);
    CHECK(g.surface_bottom.a > 0.0f && g.surface_bottom.r < g.surface.r,
          "gunmetal needs a top-lit gradient");
    CHECK(g.panel_grain > 0.0f && g.panel_vignette > 0.0f,
          "gunmetal is a finished surface");
    CHECK(g.radius_panel > 0.0f && g.shadow_blur > 0.0f,
          "gunmetal keeps rounded, shadowed chrome");

    velum_theme_t p;
    velum_theme_builtin(&p, VELUM_THEME_PHOSPHOR);
    CHECK(p.font_style == VELUM_FONT_MONO, "phosphor is the mono preset, got %d", p.font_style);
    CHECK(p.radius_panel == 0.0f && p.shadow_blur == 0.0f, "phosphor is square and unlit");
    CHECK(p.glow_width > b.glow_width, "phosphor keeps a thicker rim than blackout");
    CHECK(p.backdrop_blur > 0.0f && p.backdrop_blur < 1.0f,
          "phosphor softens partially, got %.2f", p.backdrop_blur);

    /* The flags must survive the live set_theme path, not only the builtin filler. */
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_theme(c, &b);
    CHECK(c->theme.radius_panel == 0.0f, "the live context must keep the square corners");
    API()->set_theme(c, &p);
    CHECK(c->theme.font_style == VELUM_FONT_MONO && c->theme.radius_row == 0.0f,
          "the live context must keep the mono family and square rows");
    API()->destroy(c);
}

/* The page-body viewport: the first content-sized clip inside the panel. */
static const velum_cmd_t *panel_clip(const velum_context_t *c, const velum_cmd_t *panel) {
    if (!panel) return NULL;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_CLIP && k->h > 0.0f &&
            k->w > panel->w * 0.3f && k->h > panel->h * 0.3f)
            return k;
    }
    return NULL;
}

static void test_drawer_slide_moves_clip(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    const velum_cmd_t *p1 = panel_cmd(c);
    const velum_cmd_t *k1 = panel_clip(c, p1);
    CHECK(p1 != NULL && k1 != NULL, "the open drawer must emit a panel and its content clip");
    if (!p1 || !k1) { API()->destroy(c); return; }
    float px1 = p1->x, cx1 = k1->x;

    /* Half-way through the slide the panel and the viewport that clips its rows must move
     * together; otherwise the rows are cut at the old box and the strip reads as a dark bar. */
    velum_spring_snap(&c->panel, 0.6f);
    render_null(c, 1920, 1080);
    const velum_cmd_t *p2 = panel_cmd(c);
    const velum_cmd_t *k2 = panel_clip(c, p2);
    CHECK(p2 != NULL && k2 != NULL, "the sliding drawer must still emit a panel and a clip");
    if (p2 && k2) {
        float dpanel = p2->x - px1;
        float dclip = k2->x - cx1;
        CHECK(fabsf(dpanel) > 1.0f, "the half-closed drawer must slide, got %.2f", dpanel);
        CHECK(fabsf(dpanel - dclip) < 0.5f,
              "the content clip must slide with the panel, panel %.2f clip %.2f", dpanel, dclip);
    }
    API()->destroy(c);
}

/* set_theme swaps the palette live without resetting the session. */
static void test_set_theme_preserves_state(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    c->item = 2;
    c->page = 0;

    velum_theme_t slate;
    velum_theme_builtin(&slate, VELUM_THEME_HORIZON_SLATE);
    API()->set_theme(c, &slate);

    CHECK(c->theme.accent.g > c->theme.accent.r, "the slate accent is mint, so green must dominate");
    CHECK(c->item == 2, "focus must survive a theme swap, item=%d", c->item);
    CHECK(c->page == 0, "the page must survive a theme swap, page=%d", c->page);
    CHECK(c->panel.omega == slate.omega_panel, "springs adopt the new constants");

    /* NULL restores the configured preset, not an empty theme. */
    API()->set_theme(c, NULL);
    velum_theme_t obs;
    velum_theme_builtin(&obs, VELUM_THEME_CONSOLE_OBSIDIAN);
    CHECK(c->theme.accent.b > c->theme.accent.g, "NULL must restore the cyan obsidian preset");

    API()->destroy(c);
}

static void test_parchment_theme_and_surface_tokens(void) {
    velum_theme_t p;
    velum_theme_builtin(&p, VELUM_THEME_PARCHMENT);

    CHECK(p.surface_bottom.a > 0.0f, "parchment must give the panel a bottom stop");
    CHECK(p.text_on_accent.a > 0.0f, "parchment must name the ink for accent-filled chrome");
    CHECK(p.control_thumb.a > 0.0f, "parchment must name the switch and slider thumb");
    CHECK(p.panel_grain > 0.0f, "parchment must ask for paper grain, got %.3f", p.panel_grain);
    CHECK(p.panel_vignette > 0.0f, "parchment must ask for an inner vignette");
    CHECK(p.panel_inner_border > 0.0f, "parchment must ask for the inner rule");
    CHECK(p.font_style == VELUM_FONT_SERIF, "parchment is a serif theme, got %d", p.font_style);
    CHECK(p.radius_panel == 12.0f && p.radius_row == 8.0f && p.radius_modal == 14.0f,
          "parchment corners are restrained rounded, panel=%.1f row=%.1f modal=%.1f",
          p.radius_panel, p.radius_row, p.radius_modal);

    /* The light panel must stay legible over both a white and a black frame; see the 7:1 floor
     * in test_contrast_on_composited_panel for the numeric half of this. */
    CHECK(p.text_primary.r < p.surface.r, "parchment ink must be darker than its paper");

    /* Derived chrome: a dark preset has no explicit tokens, so the fallbacks must reproduce the
     * colours those three call sites used before the tokens existed. */
    velum_theme_t o;
    velum_theme_builtin(&o, VELUM_THEME_CONSOLE_OBSIDIAN);
    velum_color_t oi = velum_ink_on_accent(&o);
    CHECK(oi.r == o.toast_bg.r && oi.g == o.toast_bg.g && oi.b == o.toast_bg.b,
          "the dark preset must fall back to toast_bg for accent ink");
    CHECK(oi.a == 1.0f, "the accent ink fallback must be opaque, got %.2f", oi.a);
    velum_color_t ot = velum_control_thumb(&o);
    CHECK(ot.r == o.text_primary.r && ot.a == o.text_primary.a,
          "the dark preset must fall back to text_primary for the thumb");

    velum_color_t pi = velum_ink_on_accent(&p);
    CHECK(pi.r == p.text_on_accent.r && pi.a == 1.0f,
          "parchment ink on accent is its own token, not the toast surface");
    velum_color_t pt = velum_control_thumb(&p);
    CHECK(pt.r == p.control_thumb.r && pt.g == p.control_thumb.g,
          "parchment thumbs are their own token, not the ink");

    /* And the draw list: the panel must carry the gradient, grain, vignette and inner rule, while
     * the dark preset must still emit a flat fill with every finish at zero. */
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    API()->set_theme(c, &p);
    render_null(c, 1920, 1080);

    const velum_cmd_t *k = panel_cmd(c);
    CHECK(k != NULL, "the drawer must emit a panel rect");
    if (k) {
        CHECK(k->fill2.r != k->fill.r || k->fill2.g != k->fill.g,
              "the parchment panel must be a gradient, top==bottom");
        CHECK(k->fill2.r < k->fill.r, "the parchment gradient must darken downward");
        CHECK(k->effect[0] > 0.0f && k->effect[0] == p.panel_grain, "grain reaches the draw list");
        CHECK(k->effect[1] == p.panel_vignette, "vignette reaches the draw list");
        CHECK(k->effect[2] > 0.0f, "the inner rule inset must be in pixels, got %.2f", k->effect[2]);
        CHECK(k->effect[3] > 0.0f, "the dp factor must ride along for the grain cell");
    }

    API()->set_theme(c, &o);
    render_null(c, 1920, 1080);
    const velum_cmd_t *ok = panel_cmd(c);
    CHECK(ok != NULL, "the dark drawer must emit a panel rect too");
    if (ok) {
        CHECK(ok->fill2.r == ok->fill.r && ok->fill2.a == ok->fill.a,
              "a dark preset must keep a flat fill");
        CHECK(ok->effect[0] == 0.0f && ok->effect[1] == 0.0f && ok->effect[2] == 0.0f,
              "a dark preset must carry no grain, vignette or inner rule");
    }
    API()->destroy(c);

    /* Short struct: a host built against the header from before these tokens existed passes a
     * theme that stops at surface_bottom. Everything after it must read as zero/unset. */
    velum_context_t *s = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    velum_theme_t short_t;
    VELUM_INIT_STRUCT(&short_t);
    velum_theme_builtin(&short_t, VELUM_THEME_CONSOLE_OBSIDIAN);
    short_t.struct_size = (uint32_t)offsetof(velum_theme_t, surface_bottom);
    API()->set_theme(s, &short_t);
    CHECK(s->theme.surface_bottom.a == 0.0f, "a truncated theme must not invent a gradient stop");
    CHECK(s->theme.panel_grain == 0.0f && s->theme.panel_inner_border == 0.0f,
          "a truncated theme must not invent a finish");
    CHECK(s->theme.font_style == VELUM_FONT_SANS, "a truncated theme must stay sans");
    render_null(s, 1920, 1080);   /* and it must still lay out */
    API()->destroy(s);
}

/* A page far larger than any screen: the layout culls to the viewport, so a 250-item page costs
 * no more draw commands than a small one and never runs into a fixed cap. */
static void test_large_page_viewport_culling(void) {
    enum { N = 250 };
    velum_item_t *items = (velum_item_t *)calloc(N, sizeof *items);
    char (*ids)[16] = (char (*)[16])calloc(N, 16);
    char (*labels)[24] = (char (*)[24])calloc(N, 24);
    CHECK(items && ids && labels, "the culling fixture must allocate");
    if (!items || !ids || !labels) { free(items); free(ids); free(labels); return; }

    int32_t n = 0, focus_n = 0;
    int32_t sec = 0;
    int32_t last_focus = -1;
    char last_id[16] = { 0 };
    while (n < N) {
        if (n % 27 == 0) {
            snprintf(ids[n], 16, "h%d", sec);
            snprintf(labels[n], 24, "Group %d", sec);
            static_item(&items[n], ids[n], labels[n], NULL, VELUM_STATIC_SECTION);
            ++n;
            if (n < N) {
                snprintf(ids[n], 16, "nt%d", sec);
                snprintf(labels[n], 24, "Group %d", sec);
                static_item(&items[n], ids[n], labels[n], "A short note body for the group.",
                            VELUM_STATIC_NOTE);
                ++n;
            }
            ++sec;
            continue;
        }
        snprintf(ids[n], 16, "r%d", n);
        snprintf(labels[n], 24, "Row %d", n);
        item(&items[n], ids[n], labels[n], VELUM_ITEM_SWITCH);
        last_focus = n;
        snprintf(last_id, sizeof last_id, "%s", ids[n]);
        ++focus_n;
        ++n;
    }
    (void)0;

    static velum_page_t page;
    static velum_schema_t schema;
    memset(&page, 0, sizeof page);
    page.struct_size = (uint32_t)sizeof page;
    page.id = "big"; page.title = "Big";
    page.items = items; page.item_count = (uint32_t)n;
    memset(&schema, 0, sizeof schema);
    schema.struct_size = (uint32_t)sizeof schema;
    schema.game_title = "G"; schema.pages = &page; schema.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &schema);
    API()->open(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);

    CHECK(velum_page_visible_focusable(c, 0) == focus_n,
          "every switch must be a focus stop, got %d of %d",
          velum_page_visible_focusable(c, 0), focus_n);
    CHECK(c->row_n > 0 && c->row_n < 40,
          "the viewport must be culled, not the page: %d rows for %d items", c->row_n, n);
    CHECK(c->cmd_n < VELUM_MAX_CMDS, "the draw list must stay inside its cap, got %d", c->cmd_n);
    CHECK(c->zone_n < VELUM_MAX_ZONES, "the zone list must stay inside its cap, got %d",
          c->zone_n);
    CHECK(c->row_n < VELUM_MAX_ROWS, "the row table must stay inside its cap, got %d", c->row_n);
    CHECK(c->text_arena_used < VELUM_TEXT_ARENA,
          "the text arena must stay inside its cap, got %u of %d",
          c->text_arena_used, VELUM_TEXT_ARENA);

    /* Jump to the very bottom and measure again: the same caps, and the last row drawn. */
    int32_t prev = -1, guard = 0;
    while (prev != c->item && guard++ < 80) {
        prev = c->item;
        pad(c, VELUM_BTN_R2); pad(c, 0);
    }
    /* The jump only retargets the scroll; a layout computes it and a settle scrolls there, so
     * render before and after the settle or the bottom row is still culled. */
    render_null(c, 1920, 1080);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    CHECK(c->item == focus_n - 1, "repeated R2 must reach the last focus stop, got %d of %d",
          c->item, focus_n);
    const velum_item_t *lf = velum_focused_item(c);
    CHECK(lf && lf->id && strcmp(lf->id, last_id) == 0,
          "the last focus stop must be the last switch, got %s",
          lf && lf->id ? lf->id : "(none)");
    CHECK(row_of_item(c, last_focus) >= 0, "the focused row must be in the row table");
    CHECK(c->cmd_n < VELUM_MAX_CMDS, "the bottom of the page must stay inside the cap, got %d",
          c->cmd_n);
    CHECK(c->zone_n < VELUM_MAX_ZONES, "the bottom of the page must stay inside the zone cap");
    CHECK(c->row_n < VELUM_MAX_ROWS, "the bottom of the page must stay inside the row cap");
    CHECK(c->text_arena_used < VELUM_TEXT_ARENA,
          "the bottom of the page must stay inside the arena, got %u", c->text_arena_used);
    CHECK(velum_spring_rest(&c->scroll) || c->scroll.x >= 0.0f,
          "the scroll must stay a real offset");

    API()->destroy(c);
    free(items);
    free(ids);
    free(labels);
}

/* The slider read-out is the one place a number reaches the screen, so its rounding and its
 * formatting are worth pinning exactly: the old code truncated toward zero and printed "-5" for
 * -6.0, which is wrong in a way a player notices. */
static void slider_fmt(velum_item_t *it, float v, float step, const char *fmt, char *out,
                       size_t cap) {
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->kind = VELUM_ITEM_SLIDER;
    it->value.f = v;
    it->step_f = step;
    it->value_format = fmt;
    velum_format_slider_value(it, out, cap);
}

#define EXPECT_FMT(v, step, fmt, want) do {                                            \
    char _o[64];                                                                       \
    slider_fmt(&it, (v), (step), (fmt), _o, sizeof _o);                                 \
    CHECK(strcmp(_o, (want)) == 0, "%g step %g fmt %s: want \"%s\", got \"%s\"",        \
          (double)(v), (double)(step), (fmt) ? (fmt) : "(auto)", (want), _o);           \
} while (0)

static void test_slider_value_format(void) {
    velum_item_t it;

    /* Rounding is half away from zero, in both directions, and never prints "-0". */
    EXPECT_FMT(-6.0f, 1.0f, NULL, "-6");
    EXPECT_FMT(-6.4f, 1.0f, NULL, "-6");
    EXPECT_FMT(-6.6f, 1.0f, NULL, "-7");
    EXPECT_FMT(-0.0f, 1.0f, NULL, "0");
    EXPECT_FMT(-0.01f, 1.0f, NULL, "0");
    EXPECT_FMT(6.6f, 1.0f, NULL, "7");

    /* Auto decimals follow the step, so a half or quarter step is legible without a format. */
    EXPECT_FMT(55.0f, 1.0f, NULL, "55");
    EXPECT_FMT(55.0f, 5.0f, NULL, "55");
    EXPECT_FMT(1.5f, 0.5f, NULL, "1.5");
    EXPECT_FMT(1.25f, 0.25f, NULL, "1.25");
    EXPECT_FMT(42.0f, 0.0f, NULL, "42");
    EXPECT_FMT(2.005f, 0.01f, NULL, "2.01");

    /* A host format: units, a sign, literal text, and a literal percent. */
    EXPECT_FMT(85.0f, 5.0f, "%.0f%%", "85%");
    EXPECT_FMT(3.5f, 0.5f, "%+.1f dB", "+3.5 dB");
    EXPECT_FMT(-3.5f, 0.5f, "%+.1f dB", "-3.5 dB");
    EXPECT_FMT(-0.001f, 0.5f, "%+.1f dB", "+0.0 dB");
    EXPECT_FMT(0.0f, 0.5f, "%+.1f dB", "+0.0 dB");
    EXPECT_FMT(1.5f, 0.5f, "%.2fx", "1.50x");
    EXPECT_FMT(2.5f, 0.5f, "val=%g%%", "val=2.5%");
    EXPECT_FMT(55.0f, 5.0f, "%% %.0f", "% 55");

    /* Width and flags behave like printf, including zero padding after the sign. */
    EXPECT_FMT(3.5f, 0.5f, "%05.1f", "003.5");
    EXPECT_FMT(-3.5f, 0.5f, "%05.1f", "-03.5");
    EXPECT_FMT(3.5f, 0.5f, "%-8.1f|", "3.5     |");
    EXPECT_FMT(3.5f, 0.5f, "%8.1f|", "     3.5|");

    /* Anything that is not exactly one float conversion is rejected whole and falls back to
     * auto, so a host typo can never hand a foreign conversion to printf. */
    EXPECT_FMT(55.0f, 5.0f, "%s", "55");
    EXPECT_FMT(55.0f, 5.0f, "%n", "55");
    EXPECT_FMT(55.0f, 5.0f, "%d", "55");
    EXPECT_FMT(55.0f, 5.0f, "%f %f", "55");
    EXPECT_FMT(55.0f, 5.0f, "no-spec", "55");
    EXPECT_FMT(55.0f, 5.0f, "%", "55");
    EXPECT_FMT(55.0f, 5.0f, "%%", "55");
    EXPECT_FMT(55.0f, 5.0f, "%99.1f", "55");
    EXPECT_FMT(55.0f, 5.0f, "%.9f", "55");

    /* A non-finite value must not reach printf at all. The NaN is computed from a volatile at
     * runtime: MSVC rejects a constant 0/0 as C2124. */
    velum_item_t nan_it;
    char o[64];
    volatile float vzero = 0.0f;
    memset(&nan_it, 0, sizeof nan_it);
    nan_it.struct_size = (uint32_t)sizeof nan_it;
    nan_it.kind = VELUM_ITEM_SLIDER;
    nan_it.value.f = vzero / vzero;
    nan_it.step_f = 1.0f;
    velum_format_slider_value(&nan_it, o, sizeof o);
    CHECK(strcmp(o, "0") == 0, "a NaN read-out must print 0, got \"%s\"", o);

    /* The format string is copied by set_schema, so a host may free it: prove the drawn column
     * widened for a value that measures wider than the token, using a stack buffer we poison. */
    char fmt[16];
    strcpy(fmt, "%+.1f dB");
    velum_item_t items[1];
    memset(items, 0, sizeof items);
    items[0].struct_size = (uint32_t)sizeof items[0];
    items[0].id = "vol";
    items[0].label = "Volume";
    items[0].kind = VELUM_ITEM_SLIDER;
    items[0].min_f = -10.0f;
    items[0].max_f = 10.0f;
    items[0].step_f = 0.5f;
    items[0].value.f = 3.5f;
    items[0].value_format = fmt;

    velum_page_t page;
    velum_schema_t schema;
    velum_context_t *c = make_single_item_ctx(items, 1, &page, &schema,
                                              VELUM_LAYOUT_DRAWER_LEFT);
    memset(fmt, 'Z', sizeof fmt - 1);
    fmt[sizeof fmt - 1] = '\0';
    render_null(c, 1920, 1080);

    const velum_cmd_t *cmd = find_text_cmd(c, "+3.5 dB", 2);
    CHECK(cmd != NULL, "the formatted read-out must be drawn");
    if (cmd) {
        float min_w = c->theme.slider_value_w * c->ui_scale;
        CHECK(cmd->max_w > min_w,
              "a long read-out must widen its column past %.1f dp, got %.1f",
              (double)c->theme.slider_value_w, (double)(cmd->max_w / c->ui_scale));
        CHECK(cmd->align == 2, "the read-out must stay right-aligned in its widened column");
    }
    API()->destroy(c);
}

/* ------------------------------------------------------------------------------------------ */
/* Display classes: one design, four viewing conditions                                       */

/* The harness's render_null is fixed at 1920x1080 / dpi 320 / symmetric 96/24 insets because
 * every other case was written against it. These cases need to vary all four. */
static void render_frame(velum_context_t *c, uint32_t w, uint32_t h, float dpi,
                         float ins_l, float ins_t, float ins_r, float ins_b) {
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width = w; f.height = h; f.dpi = dpi;
    f.safe_insets[0] = ins_l; f.safe_insets[1] = ins_t;
    f.safe_insets[2] = ins_r; f.safe_insets[3] = ins_b;
    f.target_is_srgb = 1;
    f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
    API()->render(c, g_now, &f);
}

/* A wide, tall page so a scroll offset is always meaningful. */
static void build_tall_schema(velum_item_t *items, velum_page_t *page, velum_schema_t *schema,
                              char ids[][16], char labels[][24], int32_t n) {
    memset(items, 0, (size_t)n * sizeof *items);
    for (int32_t i = 0; i < n; ++i) {
        snprintf(ids[i], 16, "row%d", i);
        snprintf(labels[i], 24, "Row %d", i);
        item(&items[i], ids[i], labels[i], VELUM_ITEM_SWITCH);
    }
    memset(page, 0, sizeof *page);
    page->struct_size = (uint32_t)sizeof *page;
    page->id = "tall"; page->title = "Tall";
    page->items = items; page->item_count = (uint32_t)n;
    memset(schema, 0, sizeof *schema);
    schema->struct_size = (uint32_t)sizeof *schema;
    schema->game_title = "G"; schema->pages = page; schema->page_count = 1;
}

/* Both a config field and a runtime twin decide dp -> px. The numbers below are the contract:
 * each row is one screen the library is expected to look right on, and the assertion is the
 * rule, not a golden value that could drift with an unrelated theme edit. */
static void test_display_classes_and_viewport_fit(void) {
    struct { velum_display_class_t cls; const char *where; uint32_t w, h; float dpi;
             float l, t, r, b; float expect; } k_cases[] = {
        /* AUTO is the historical rule and is deliberately unaffected by insets. */
        { VELUM_DISPLAY_AUTO, "auto 1080p", 1920, 1080, 320.0f, 0, 0, 0, 0, 1.50f },
        { VELUM_DISPLAY_AUTO, "auto 4k", 3840, 2160, 320.0f, 0, 0, 0, 0, 2.50f },
        { VELUM_DISPLAY_AUTO, "auto portrait", 1080, 2400, 320.0f, 0, 0, 0, 0, 1.50f },

        /* A handheld reads its physical density, so 720p and 1080p keep the same physical type. */
        { VELUM_DISPLAY_HANDHELD, "handheld 720p@237", 1280, 720, 237.0f, 0, 0, 0, 0, 1.037f },
        { VELUM_DISPLAY_HANDHELD, "handheld 420dpi", 2400, 1080, 420.0f, 64, 0, 0, 0, 1.838f },
        /* 480 dpi would ask for 2.10; the fit cap holds it where the 560 dp height still fits. */
        { VELUM_DISPLAY_HANDHELD, "handheld 480dpi capped", 2400, 1080, 480.0f, 64, 0, 0, 0,
          1.929f },

        { VELUM_DISPLAY_TABLET, "tablet 320dpi", 2560, 1600, 320.0f, 0, 0, 0, 0, 1.70f },

        /* Desktop reads the platform's logical density: a Retina panel reports 320, not 460. */
        { VELUM_DISPLAY_DESKTOP, "desktop 1080p@160", 1920, 1080, 160.0f, 0, 0, 0, 0, 1.00f },
        { VELUM_DISPLAY_DESKTOP, "desktop 1440p@200", 2560, 1440, 200.0f, 0, 0, 0, 0, 1.25f },
        { VELUM_DISPLAY_DESKTOP, "desktop 4k@320", 3840, 2160, 320.0f, 0, 0, 0, 0, 2.00f },
        /* A small window at 2x asks for 2.0 and is held at 720/560 by the fit cap. */
        { VELUM_DISPLAY_DESKTOP, "desktop small window", 1280, 720, 320.0f, 0, 0, 0, 0, 1.286f },

        /* TV is viewport-driven: dpi is meaningless from three metres. Overscan makes the 560 dp
         * fit cap the deciding term, which is exactly the case it exists for. */
        { VELUM_DISPLAY_TV, "tv 1080p overscan", 1920, 1080, 0.0f, 96, 54, 96, 54, 1.7357f },
        { VELUM_DISPLAY_TV, "tv 4k overscan", 3840, 2160, 0.0f, 192, 108, 192, 108, 3.4714f },
        { VELUM_DISPLAY_TV, "tv 4k bare", 3840, 2160, 0.0f, 0, 0, 0, 0, 3.60f },
    };

    for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; ++i) {
        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_NULL;
        cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
        cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
        cfg.display_class = k_cases[i].cls;
        velum_context_t *c = API()->create(&cfg);
        CHECK(c != NULL, "%s: create", k_cases[i].where);
        if (!c) continue;
        API()->set_schema(c, &g_schema);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_frame(c, k_cases[i].w, k_cases[i].h, k_cases[i].dpi,
                     k_cases[i].l, k_cases[i].t, k_cases[i].r, k_cases[i].b);
        CHECK(fabsf(c->ui_scale - k_cases[i].expect) < 0.02f,
              "%s: ui_scale must be %.4f, got %.4f", k_cases[i].where,
              (double)k_cases[i].expect, (double)c->ui_scale);
        API()->destroy(c);
    }

    /* user_scale multiplies the class's own answer, and the survival cap is the last word:
     * even 3x on a small desktop window cannot push the drawer past the safe area. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.display_class = VELUM_DISPLAY_DESKTOP;
    cfg.user_scale = 3.0f;
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with a desktop class and 3x user_scale");
    if (c) {
        API()->set_schema(c, &g_schema);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_frame(c, 1280, 720, 160.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        CHECK(fabsf(c->ui_scale - 1.80f) < 0.02f,
              "a 3x user_scale on 720p must be held at the 400 dp survival cap, got %.4f",
              (double)c->ui_scale);
        /* The panel must still fit: 400 dp of drawer at 1.8 is 720, the whole height minus the
         * hint bar, and the hit-test rect may never exceed the viewport. */
        CHECK(c->panel_y + c->panel_h <= 720.0f + 0.5f,
              "the panel must stay inside the viewport, bottom %.1f",
              (double)(c->panel_y + c->panel_h));
        API()->destroy(c);
    }
}

/* A phone docked to a monitor is the reason the class is settable at all. Page, focus, values and
 * the restart baseline must survive; the pixel scroll offset must be rescaled so the list does not
 * jump, because a scroll offset in px means something different at every scale. */
static void test_runtime_display_switch(void) {
    enum { N = 24 };
    static velum_item_t items[N];
    static velum_page_t page;
    static velum_schema_t schema;
    static char ids[N][16];
    static char labels[N][24];
    build_tall_schema(items, &page, &schema, ids, labels, N);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.display_class = VELUM_DISPLAY_HANDHELD;
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create for the runtime switch");
    if (!c) return;
    API()->set_schema(c, &schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_frame(c, 2400, 1080, 420.0f, 64.0f, 0.0f, 0.0f, 0.0f);

    /* Walk down far enough that the scroll offset is well away from zero. */
    for (int32_t i = 0; i < 12; ++i) { pad(c, VELUM_BTN_DOWN); pad(c, 0); }
    render_frame(c, 2400, 1080, 420.0f, 64.0f, 0.0f, 0.0f, 0.0f);
    advance_ms(c, 600);
    render_frame(c, 2400, 1080, 420.0f, 64.0f, 0.0f, 0.0f, 0.0f);
    CHECK(c->scroll.x > 1.0f, "the tall page must have scrolled, got %.2f",
          (double)c->scroll.x);

    int32_t page0 = c->page, item0 = c->item;
    velum_value_t v;
    memset(&v, 0, sizeof v);
    set_i(c, "row3", 1);
    CHECK(API()->get_value(c, "row3", &v) && v.i == 1, "row3 must be set");
    int32_t restart0 = API()->needs_restart(c);

    const velum_display_class_t k_seq[] = { VELUM_DISPLAY_DESKTOP, VELUM_DISPLAY_TV,
                                            VELUM_DISPLAY_HANDHELD };
    for (size_t i = 0; i < sizeof k_seq / sizeof k_seq[0]; ++i) {
        /* The scroll position in dp must be what survives a rescale, not the pixel count. */
        float dp_before = c->scroll.x / c->ui_scale;
        API()->set_display_class(c, k_seq[i]);
        CHECK(c->chrome_dirty == 1, "a switch must want a frame");
        CHECK(API()->want_frame(c, g_now) == 1, "a switch must wake want_frame");
        render_frame(c, 2400, 1080, 420.0f, 64.0f, 0.0f, 0.0f, 0.0f);
        float dp_after = c->scroll.x / c->ui_scale;
        CHECK(fabsf(dp_after - dp_before) < 1.0f,
              "the scroll must keep its dp position across a switch (%.2f -> %.2f)",
              (double)dp_before, (double)dp_after);
        CHECK(c->page == page0 && c->item == item0,
              "a switch must keep page/focus, got page %d item %d", c->page, c->item);
        memset(&v, 0, sizeof v);
        CHECK(API()->get_value(c, "row3", &v) && v.i == 1, "a switch must keep values");
        CHECK(API()->needs_restart(c) == restart0, "a switch must keep the restart baseline");
        check_clip_balance(c, "display switch", 0, -1);
    }

    /* Setting the class it already has is not a change: no repaint, no scroll churn. */
    float s0 = c->ui_scale;
    API()->set_display_class(c, VELUM_DISPLAY_HANDHELD);
    CHECK(c->cfg.display_class == VELUM_DISPLAY_HANDHELD, "the class stays put");
    render_frame(c, 2400, 1080, 420.0f, 64.0f, 0.0f, 0.0f, 0.0f);
    CHECK(fabsf(c->ui_scale - s0) < 1e-4f, "a redundant switch must not move the scale");

    API()->destroy(c);
}

/* Asymmetric safe insets are the real phone case: a camera cutout on one side only. A surface
 * that subtracted ins_l twice would hang off the right edge; a tall list on a short viewport
 * would paint past its own border. Both are geometry bugs the layout has to prevent itself,
 * because nothing downstream clips the panel. */
static void test_asymmetric_insets_and_tight_surfaces(void) {
    enum { N = 10 };
    static velum_item_t items[N];
    static velum_page_t page;
    static velum_schema_t schema;
    static char ids[N][16];
    static char labels[N][24];
    build_tall_schema(items, &page, &schema, ids, labels, N);
    items[0].kind = VELUM_ITEM_DROPDOWN;
    items[0].options = k_options;
    items[0].option_count = 3;
    items[0].detail_text = "A body long enough to need the scrolling info viewport, with "
                           "several lines so the clip is real.";

    const float k_lr[][2] = { { 120.0f, 16.0f }, { 16.0f, 120.0f } };
    for (size_t i = 0; i < sizeof k_lr / sizeof k_lr[0]; ++i) {
        velum_context_t *c = make_ctx(VELUM_LAYOUT_CARD_CENTER);
        API()->set_schema(c, &schema);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);

        /* The list overlay: the widest surface in the drawer/card family. */
        pad(c, VELUM_BTN_A); pad(c, 0);
        CHECK(c->overlay == (int32_t)VELUM_OVERLAY_LIST, "A must open the list, overlay=%d",
              c->overlay);
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);
        CHECK(c->panel_x >= k_lr[i][0] - 0.5f,
              "insets %g/%g: the list must respect the left inset, x=%.1f",
              (double)k_lr[i][0], (double)k_lr[i][1], (double)c->panel_x);
        CHECK(c->panel_x + c->panel_w <= 1920.0f - k_lr[i][1] + 0.5f,
              "insets %g/%g: the list must respect the right inset, right=%.1f",
              (double)k_lr[i][0], (double)k_lr[i][1],
              (double)(c->panel_x + c->panel_w));
        pad(c, VELUM_BTN_B); pad(c, 0);
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);

        /* The confirm modal and the info modal, the other two subtract-the-inset paths. */
        API()->open_confirm_modal(c, "shop.buy", "Buy", "Spend?", 1, g_now);
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);
        CHECK(c->panel_x >= k_lr[i][0] - 0.5f && c->panel_x + c->panel_w <= 1920.0f - k_lr[i][1] + 0.5f,
              "insets %g/%g: the confirm modal must sit inside the safe width (%.1f..%.1f)",
              (double)k_lr[i][0], (double)k_lr[i][1], (double)c->panel_x,
              (double)(c->panel_x + c->panel_w));
        pad(c, VELUM_BTN_B); pad(c, 0);
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);

        CHECK(velum_open_row_info(c, g_now), "the focused row must open its info modal");
        render_frame(c, 1920, 1080, 320.0f, k_lr[i][0], 24.0f, k_lr[i][1], 24.0f);
        CHECK(c->overlay == (int32_t)VELUM_OVERLAY_INFO, "the info modal must be up");
        CHECK(c->panel_x >= k_lr[i][0] - 0.5f && c->panel_x + c->panel_w <= 1920.0f - k_lr[i][1] + 0.5f,
              "insets %g/%g: the info modal must sit inside the safe width (%.1f..%.1f)",
              (double)k_lr[i][0], (double)k_lr[i][1], (double)c->panel_x,
              (double)(c->panel_x + c->panel_w));
        pad(c, VELUM_BTN_B); pad(c, 0);
        API()->destroy(c);
    }

    /* A tight viewport: the panel must stop above the hint bar, and the list overlay's eight rows
     * must stay inside their own panel even when the safe height cannot hold them at row height. */
    for (int32_t preset = 0; preset < 2; ++preset) {
        const char *where = preset == 0 ? "drawer" : "card";
        velum_context_t *c = make_ctx(preset == 0 ? VELUM_LAYOUT_DRAWER_LEFT
                                                 : VELUM_LAYOUT_CARD_CENTER);
        velum_theme_builtin(&c->theme, VELUM_THEME_CONSOLE_OBSIDIAN);
        API()->set_display_class(c, VELUM_DISPLAY_DESKTOP);
        API()->set_schema(c, &schema);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_frame(c, 640, 420, 160.0f, 0.0f, 0.0f, 0.0f, 0.0f);

        float s = c->ui_scale;
        float reserve = c->theme.type_caption * s * 2.4f + c->theme.pad_y * s * 0.9f;
        float hint_top = 420.0f - reserve;
        CHECK(c->panel_y + c->panel_h <= hint_top + 0.5f,
              "%s: the panel must clear the hint bar (bottom %.1f, hint top %.1f)", where,
              (double)(c->panel_y + c->panel_h), (double)hint_top);
        CHECK(c->panel_y >= -0.5f, "%s: the panel must not start above the target", where);

        /* The hint bar itself: one pill, inside the right edge. */
        const velum_cmd_t *bar = NULL;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (fabsf(k->y + k->h - (420.0f - c->theme.pad_y * s * 0.5f)) < 1.5f) bar = k;
        }
        CHECK(bar != NULL, "%s: the hint bar must be drawn", where);
        if (bar) {
            CHECK(bar->x >= -0.5f && bar->x + bar->w <= 640.0f + 0.5f,
                  "%s: the hint bar must stay inside the target (%.1f..%.1f)", where,
                  (double)bar->x, (double)(bar->x + bar->w));
            CHECK(bar->h > 0.0f, "%s: the hint bar must have a height", where);
        }
        check_clip_balance(c, where, 0, -1);

        /* Now the list overlay on the same tight viewport: rows shrunk, still inside the panel,
         * and the clip pair balanced. */
        pad(c, VELUM_BTN_A); pad(c, 0);
        CHECK(c->overlay == (int32_t)VELUM_OVERLAY_LIST, "%s: A must open the list", where);
        render_frame(c, 640, 420, 160.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        CHECK(c->panel_y >= -0.5f && c->panel_y + c->panel_h <= 420.0f + 0.5f,
              "%s: the list overlay must stay inside the viewport (%.1f..%.1f)", where,
              (double)c->panel_y, (double)(c->panel_y + c->panel_h));
        check_clip_balance(c, where, 0, -1);
        pad(c, VELUM_BTN_B); pad(c, 0);
        API()->destroy(c);
    }
}

/* A crowded glyph atlas used to be a permanent dead end: the packer refused every new glyph for
 * the rest of the process. It now resets and re-warms once, and the caller repaints because every
 * uv moved. The logic suite runs with no rasterizer, which is enough to drive the cache-exhaustion
 * path: glyph_lookup scans the table before any bitmap is ever asked for. */
static void test_atlas_reset_recovery(void) {
    velum_atlas_t a;
    CHECK(velum_atlas_init(&a, NULL, NULL, NULL, NULL) == 1, "the atlas must initialise");
    CHECK(a.full == 0, "a fresh atlas must not be full");

    /* A direct reset must clear both the cursor and the no-longer-referenced rows. */
    a.shelf_x = 900; a.shelf_y = 2000; a.shelf_h = 48; a.full = 1;
    a.glyphs[0].used = 1; a.glyphs[17].used = 1;
    velum_atlas_reset(&a);
    CHECK(a.shelf_x == 1 && a.shelf_y == 1 && a.shelf_h == 0,
          "a reset must rewind the shelf cursor, got %u/%u/%u", a.shelf_x, a.shelf_y, a.shelf_h);
    CHECK(a.full == 0, "a reset must clear the full flag");
    CHECK(a.glyphs[0].used == 0 && a.glyphs[17].used == 0,
          "a reset must drop every cached row");

    /* Fill the hash table so the next lookup finds no free slot: that is what the shelf overflow
     * looks like from the cache's side, and it is the cheap headless way to reach the recovery. */
    for (uint32_t i = 0; i < VELUM_GLYPH_SLOTS; ++i) {
        a.glyphs[i].used = 1;
        a.glyphs[i].cp = 0x100000u + i;
    }
    a.shelf_x = 1234; a.shelf_y = 2040; a.shelf_h = 40; a.full = 0;
    /* A non-NULL face keeps the warm pass running; the build has no rasterizer, so every glyph
     * simply keeps its estimator advance, which is all this test needs. */
    int dummy_font = 0;
    a.font = (velum_font_t *)&dummy_font;

    velum_cmd_t k;
    memset(&k, 0, sizeof k);
    k.kind = VELUM_CMD_TEXT;
    k.text = "A";
    k.size = 32.0f;
    k.tier = 1;

    int32_t reset = velum_atlas_warm_cmds(&a, NULL, &k, 1);
    CHECK(reset == 1, "an exhausted cache must report that it reset, got %d", reset);
    CHECK(a.full == 0, "the recovery must leave the atlas usable");
    CHECK(a.shelf_x == 1 && a.shelf_y == 1 && a.shelf_h == 0,
          "the recovery must rewind the shelf cursor, got %u/%u/%u",
          a.shelf_x, a.shelf_y, a.shelf_h);
    CHECK(a.glyphs[0].used == 0, "the recovery must have dropped the old rows");

    /* A second warm on a now-healthy atlas is a no-op, which is what keeps the backends from
     * repainting every frame. */
    CHECK(velum_atlas_warm_cmds(&a, NULL, &k, 1) == 0,
          "a healthy atlas must not report a reset");

    a.font = NULL;
    velum_atlas_destroy(&a);
}

void run_suite_layout(void) {
    test_layout_and_hit();
    test_slider_value_format();
    test_hit_zones();
    test_focus_pill_not_clipped(VELUM_LAYOUT_DRAWER_LEFT);
    test_focus_pill_not_clipped(VELUM_LAYOUT_CARD_CENTER);
    test_clip_stack_balance();
    test_restart_badge();
    test_restart_baseline();
    test_segmented_collapse();
    test_theme_contrast();
    test_contrast_on_composited_panel();
    test_user_scale();
    test_theme_completion();
    test_theme_literal_zero();
    test_backdrop_blur_token();
    test_mono_font_style();
    test_set_theme_preserves_state();
    test_parchment_theme_and_surface_tokens();
    test_opaque_and_terminal_presets();
    test_drawer_slide_moves_clip();
    test_large_page_viewport_culling();
    test_display_classes_and_viewport_fit();
    test_runtime_display_switch();
    test_asymmetric_insets_and_tight_surfaces();
    test_atlas_reset_recovery();
}
