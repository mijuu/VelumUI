/* Motion: springs, scrolling, tickers and surface transitions.
 *
 * Shared fixtures live in test_harness.h; anything used only here is static below. */

#include "test_harness.h"

/* A long selected option scrolls after a dwell; the ticker resets on every selection/page
 * change and stops when the text fits or the overlay closes. */
static const char *const k_tick3[] = {
    "A very long option name that cannot fit inside the overlay text column",
    "Another very long option name that also cannot fit in the overlay column",
    "Short"
};

static const char *const k_tick9[] = {
    "Page two option alpha with a very long label that overflows the column",
    "Page two option bravo with a very long label that overflows the column",
    "Page two option charlie with a very long label that overflows the column",
    "Page two option delta with a very long label that overflows the column",
    "Page two option echo with a very long label that overflows the column",
    "Page three option foxtrot with a long label that overflows the column",
    "Page three option golf with a very long label that overflows the column",
    "Page three option hotel with a very long label that overflows the column",
    "Page three option india with a very long label that overflows the column"
};

/* The focused list-backed current value scrolls after the same dwell; every focus/value/page
 * change restarts it, and an overlay takes over. */
static const char *const k_row_long[] = {
    "A very long current value that cannot fit inside the stepper value column",
    "Another very long current value that also cannot fit the stepper column",
    "Short"
};

/* ------------------------------------------------------------------------------------------ */

static void test_spring(void) {
    const float steps[3] = { 1.0f / 60.0f, 1.0f / 120.0f, 0.5f };
    for (int k = 0; k < 3; ++k) {
        velum_spring_t s;
        velum_spring_init(&s, 24.0f, 1.0f, 0.0f);
        velum_spring_set(&s, 100.0f);
        for (int i = 0; i < 4000 && !velum_spring_rest(&s); ++i) velum_spring_step(&s, steps[k]);
        CHECK(velum_spring_rest(&s), "spring did not settle at dt=%.4f (x=%.3f v=%.3f)", steps[k], s.x, s.v);
        CHECK(fabsf(s.x - 100.0f) < 0.5f, "spring settled at %.3f, wanted 100", s.x);
        CHECK(isfinite(s.x) && isfinite(s.v), "spring produced a non-finite value");
    }

    velum_spring_t s;
    velum_spring_init(&s, 32.0f, 0.92f, 0.0f);
    velum_spring_set(&s, 1.0f);
    float peak = 0.0f;
    for (int i = 0; i < 600; ++i) { velum_spring_step(&s, 1.0f / 60.0f); if (s.x > peak) peak = s.x; }
    CHECK(peak < 1.12f, "underdamped spring overshot to %.3f", peak);
    CHECK(velum_spring_rest(&s), "widget spring did not settle");

    /* One 60 Hz step must not leap most of the way to the target: that is the signature of
     * the dt*omega^2 integrator bug, and it hides every omega change from the eye. */
    velum_spring_t one;
    velum_spring_init(&one, 14.0f, 0.9f, 0.0f);
    velum_spring_set(&one, 1.0f);
    velum_spring_step(&one, 1.0f / 60.0f);
    CHECK(one.x > 0.0f && one.x < 0.1f,
          "one 60 Hz step must stay near the start, got x=%.3f", one.x);
}

static void test_overlay_ticker(void) {
    static velum_item_t it[2];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "tlong", "Long options", VELUM_ITEM_DROPDOWN);
    it[0].options = k_tick3; it[0].option_count = 3; it[0].value.i = 0;
    item(&it[1], "tpaged", "Long paged", VELUM_ITEM_PAGED_LIST);
    it[1].options = k_tick9; it[1].option_count = 9; it[1].page_size = 4;
    it[1].value.i = 4;

    velum_context_t *c = make_single_item_ctx(it, 2, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(fabsf(c->theme.ticker_delay - 0.7f) < 1e-6f, "ticker_delay default is 0.7 s");
    CHECK(fabsf(c->theme.ticker_speed - 32.0f) < 1e-6f, "ticker_speed default is 32 dp/s");
    CHECK(fabsf(c->theme.ticker_gap - 24.0f) < 1e-6f, "ticker_gap default is 24 dp");
    CHECK(fabsf(c->theme.scroll_over - 48.0f) < 1e-6f, "scroll_over default is 48 dp");
    CHECK(fabsf(c->theme.scroll_resist - 0.25f) < 1e-6f, "scroll_resist default is 0.25");
    CHECK(fabsf(c->theme.scroll_over_delay - 0.15f) < 1e-6f, "scroll_over_delay default is 0.15 s");
    CHECK(fabsf(c->theme.omega_scroll_band - 14.0f) < 1e-6f, "omega_scroll_band default is 14");
    CHECK(fabsf(c->theme.zeta_scroll_band - 0.90f) < 1e-6f, "zeta_scroll_band default is 0.90");

    render_null(c, 1920, 1080);
    float s = c->ui_scale;
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "the long list must be open");
    /* The surface enters over ~340 ms; the row must be at its settled place and scale before
     * the dwell is measured, so `base_x` describes the text's resting position. */
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    /* Pending during the dwell; the text still takes the ellipsis path. */
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0,
          "a long selected option must arm the ticker (pending=%d active=%d)",
          c->ticker_pending, c->ticker_active);
    const velum_cmd_t *m[8];
    int32_t mn = collect_text_cmds(c, k_tick3[0], 1, m, 8);
    CHECK(mn >= 1, "the long option must be drawn");
    const velum_cmd_t *base = m[mn - 1];
    float base_x = base->x, base_w = base->max_w;
    CHECK(velum_text_estimate(k_tick3[0], base->size) > base_w,
          "the selected option must actually overflow its column");
    CHECK(API()->want_frame(c, g_now), "the dwell must keep frames coming");

    advance_ms(c, 200);   /* total 600 ms: inside the 0.7 s dwell */
    render_null(c, 1920, 1080);
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0, "before the dwell only pending is set");
    mn = collect_text_cmds(c, k_tick3[0], 1, m, 8);
    base = m[mn - 1];
    CHECK(base->x == base_x && base->max_w == base_w,
          "before the dwell the text must not move or lose its ellipsis");

    advance_ms(c, 250);   /* past 0.7 s */
    render_null(c, 1920, 1080);
    CHECK(c->ticker_pending == 1 && c->ticker_active == 1,
          "after the dwell the ticker must be active (pending=%d active=%d)",
          c->ticker_pending, c->ticker_active);
    mn = collect_text_cmds(c, k_tick3[0], 1, m, 8);
    CHECK(mn >= 2, "the scrolling row must draw two copies");
    const velum_cmd_t *a = m[mn - 2];
    const velum_cmd_t *b = m[mn - 1];
    float full = velum_text_estimate(k_tick3[0], a->size);
    float span = full + c->theme.ticker_gap * s;
    CHECK(a->x < base_x, "the scrolling copy must move left (%.2f vs %.2f)", a->x, base_x);
    CHECK(fabsf((b->x - a->x) - span) < 0.5f,
          "the second copy must follow one span behind (%.2f vs %.2f)", b->x - a->x, span);
    CHECK(a->max_w > full, "the scrolling run must not ask the backend for an ellipsis");
    CHECK(API()->want_frame(c, g_now), "an active ticker must keep frames coming");

    /* Selecting another long option resets the dwell. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 1 && c->ticker_pending == 1 && c->ticker_active == 0,
          "a selection change must reset the ticker");
    render_null(c, 1920, 1080);
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0, "the new selection dwells again");
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    CHECK(c->ticker_active == 0, "the reset dwell must not scroll early");

    /* Closing the overlay stops the ticker. */
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0 && c->ticker_pending == 0 && c->ticker_active == 0,
          "closing the overlay must clear the ticker");

    /* Paging resets the ticker too (Left/Right and L2/R2). */
    c->item = 1;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->overlay_page == 1, "the paged overlay opens on the current value's page");
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0, "page 2 dwells first");
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->ticker_active == 1, "page 2 must start scrolling after the dwell");

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 2 && c->ticker_pending == 1 && c->ticker_active == 0,
          "Right must page and reset the ticker");
    render_null(c, 1920, 1080);
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0, "the new page dwells again");
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    CHECK(c->ticker_active == 0, "the page reset dwell must not scroll early");

    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->ticker_pending == 1 && c->ticker_active == 0,
          "L2 must page and reset the ticker");
    render_null(c, 1920, 1080);
    CHECK(c->ticker_active == 0, "L2 must reset the dwell");

    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->ticker_active == 1, "the L2 page must scroll after the dwell");
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->overlay_page == 2 && c->ticker_pending == 1 && c->ticker_active == 0,
          "R2 must page and reset the ticker");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->ticker_pending == 0 && c->ticker_active == 0, "close clears both flags");

    /* A selected option that fits never arms the ticker and causes no extra frames. */
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2, "the short option must be selected");
    advance_ms(c, 500);   /* settle the selection glide before asserting 0 fps idle */
    render_null(c, 1920, 1080);
    CHECK(c->ticker_pending == 0 && c->ticker_active == 0,
          "a fitting option must not arm the ticker");
    CHECK(!API()->want_frame(c, g_now), "a fitting option must not keep requesting frames");

    API()->destroy(c);
}

static void test_row_ticker(void) {
    static velum_item_t it[3];
    static velum_page_t pg[2];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "rlong", "Current Value", VELUM_ITEM_DROPDOWN);
    it[0].options = k_row_long; it[0].option_count = 3; it[0].value.i = 0;
    item(&it[1], "rfocus", "Another Row", VELUM_ITEM_SWITCH);
    item(&it[2], "rother", "Other Page", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p0"; pg[0].title = "Page 0"; pg[0].items = &it[0]; pg[0].item_count = 2;
    pg[1].struct_size = (uint32_t)sizeof pg[1];
    pg[1].id = "p1"; pg[1].title = "Page 1"; pg[1].items = &it[2]; pg[1].item_count = 1;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 2;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    float s = c->ui_scale;
    float vx = 0.0f, vw = 0.0f;
    int32_t r = row_of_item(c, 0);
    CHECK(r >= 0, "the long value row must be laid out");
    if (r >= 0) stepper_geometry(c, 0, s, &vx, &vw);

    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "a focused overflowing value must arm the row ticker");
    const velum_cmd_t *m[8];
    int32_t mn = collect_text_cmds(c, k_row_long[0], 1, m, 8);
    CHECK(mn >= 1, "the focused value must be drawn");
    const velum_cmd_t *base = m[mn - 1];
    CHECK(fabsf(base->x - vx) < 0.5f && fabsf(base->max_w - vw) < 0.5f,
          "the pending row value must start in the value column (x=%.1f w=%.1f)",
          base->x, base->max_w);
    float base_x = base->x, base_w = base->max_w;
    CHECK(velum_text_estimate(k_row_long[0], base->size) > vw,
          "the focused value must actually overflow its column");
    CHECK(API()->want_frame(c, g_now), "the row dwell must keep frames coming");

    advance_ms(c, 50);   /* open already supplied 600 ms of the 700 ms dwell */
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "the row must not scroll before the dwell");
    mn = collect_text_cmds(c, k_row_long[0], 1, m, 8);
    base = m[mn - 1];
    CHECK(base->x == base_x && base->max_w == base_w,
          "before the dwell the row value must not move or lose its ellipsis");

    advance_ms(c, 200);   /* past 0.7 s since open */
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 1, "the row ticker must run after the dwell");
    mn = collect_text_cmds(c, k_row_long[0], 1, m, 8);
    CHECK(mn >= 2, "the scrolling row must draw two copies");
    const velum_cmd_t *a = m[mn - 2];
    const velum_cmd_t *b = m[mn - 1];
    float full = velum_text_estimate(k_row_long[0], a->size);
    float span = full + c->theme.ticker_gap * s;
    CHECK(a->x < vx, "the row copy must scroll left (%.2f vs %.2f)", a->x, vx);
    CHECK(fabsf((b->x - a->x) - span) < 0.5f,
          "the second row copy must follow one span behind (%.2f vs %.2f)",
          b->x - a->x, span);
    CHECK(a->max_w > full, "the scrolling row must not ask for an ellipsis");
    CHECK(API()->want_frame(c, g_now), "an active row ticker must keep frames coming");

    /* The clip commands must be strictly balanced: a viewport push, the value window's push, and
     * one pop for each. The backends now restore the previous intersection instead of the whole
     * target, so no manual re-push of the viewport is needed. */
    {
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
        CHECK(underflow == 0, "a ticker frame must never pop past the stack (%d underflow)",
              underflow);
        CHECK(pushes == pops, "every clip push must have a matching pop (%d vs %d)",
              pushes, pops);
        CHECK(depth == 0, "the clip stack must be empty at the end of the frame (depth %d)",
              depth);
        CHECK(max_depth == 2, "the row ticker must nest exactly two clips (got %d)", max_depth);
    }

    /* Leaving the row clears it; coming back starts a new dwell. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus must move to the switch");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "an unfocused row must not ticker");
    pad(c, VELUM_BTN_UP); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "returning to the long row must restart its dwell");

    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 1, "the returned row must scroll again");

    /* A value change restarts the dwell. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "the value must step");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "a value change must reset the row dwell");
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 0, "the reset dwell must not scroll early");

    advance_ms(c, 500);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 1, "the new value must scroll after its dwell");

    /* Opening the overlay hands the ticker over; closing starts a fresh row dwell. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "the list overlay must open");
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "the overlay must clear the row ticker");
    CHECK(c->ticker_pending == 1 && c->ticker_active == 0,
          "the overlay ticker must take over");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must close the overlay");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "closing the overlay must start a row dwell");

    /* A fitting value never arms it and the menu can idle. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);   /* value 1 -> 2: Short */
    CHECK(c->items[0].value.i == 2, "the short value must be selected");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "a fitting value must not arm the row ticker");
    CHECK(!API()->want_frame(c, g_now), "a fitting value must not keep requesting frames");

    /* Disabled rows never ticker. */
    set_i(c, "rlong", 0);
    c->items[0].disabled = 1;
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "a disabled focused row must not ticker");
    c->items[0].disabled = 0;

    /* A page change restarts/clears it. */
    render_null(c, 1920, 1080);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 1, "the long row must scroll before paging");
    pad(c, VELUM_BTN_R1); pad(c, 0);
    CHECK(c->page == 1, "R1 must change the page");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "a category change must clear the row ticker");
    pad(c, VELUM_BTN_L1); pad(c, 0);
    CHECK(c->page == 0, "L1 must return to page 0");
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "returning to the page must restart the dwell");

    /* A schema swap restarts the dwell. */
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    CHECK(c->row_ticker_active == 1, "the row must be scrolling before the schema swap");
    API()->set_schema(c, &sc);
    CHECK(c->row_ticker_pending == 1 && c->row_ticker_active == 0,
          "set_schema must restart the row dwell");

    /* Closing the menu clears it too. */
    API()->request_close(c, g_now);
    CHECK(c->row_ticker_pending == 0 && c->row_ticker_active == 0,
          "closing the menu must clear the row ticker");

    API()->destroy(c);
}

/* ------------------------------------------------------------------------------------------ */


/* Wheel and touch share the scroll band. The logical target is clamped before the spring, so no
 * event can overshoot; the wheel holds one band while events keep arriving and releases it after
 * the idle delay, while a touch drag is held by the finger and springs back on release. */
static void test_scroll_clamped(void) {
    static velum_item_t it[30];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    static char ids[30][16], labels[30][16];
    memset(it, 0, sizeof it);
    for (int i = 0; i < 30; ++i) {
        snprintf(ids[i], sizeof ids[i], "r%d", i);
        snprintf(labels[i], sizeof labels[i], "Row %d", i);
        item(&it[i], ids[i], labels[i], VELUM_ITEM_SWITCH);
    }
    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "long"; pg[0].title = "Long"; pg[0].items = it; pg[0].item_count = 30;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    c->item = 29;
    render_null(c, 1920, 1080);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    float max = c->scroll_max;
    CHECK(max > 0.0f, "the long page must be scrollable");
    CHECK(fabsf(c->scroll_target - max) < 0.5f,
          "focus-last must rest at the bottom: target=%.2f max=%.2f", c->scroll_target, max);

    /* A wheel and a drag share the same overscroll. Small wheel events accumulate into the
     * same bounded band, so a trackpad can pull it all the way like a finger. */
    float s = c->ui_scale > 0.0f ? c->ui_scale : 1.0f;
    float band_max = c->theme.scroll_over * s;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 0.5f);
    CHECK(c->wheel_mode, "a scroll gesture must own the list");
    CHECK(fabsf(c->scroll_target - max) < 0.01f,
          "a bottom wheel target must clamp at the bottom: target=%.2f max=%.2f", c->scroll_target, max);
    CHECK(c->scroll_band > 0.0f && c->scroll_band < band_max,
          "the first small wheel must start a band: band=%.2f", c->scroll_band);
    for (int i = 0; i < 16; ++i)
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 0.5f);
    CHECK(fabsf(c->scroll_band - band_max) < 0.01f,
          "repeated wheel travel must reach the same limit as a drag: band=%.2f max=%.2f",
          c->scroll_band, band_max);
    for (int i = 0; i < 10; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
        render_null(c, 1920, 1080);
    }
    CHECK(c->scroll_band > 0.0f, "the band must be held while the wheel is still active");
    CHECK(c->scroll.x > max && c->scroll.x <= max + band_max + 0.5f,
          "the list must sit in the band: x=%.2f max=%.2f band=%.2f",
          c->scroll.x, max, c->scroll_band);

    /* Idle release: the band starts returning through its own slower spring. */
    advance_ms(c, 160);
    CHECK(!c->wheel_live, "the wheel band must be released after the idle delay");
    CHECK(c->scroll_band > 0.0f, "the band must return slowly, not snap to zero");
    float band_before = c->scroll_band;

    /* Trackpad momentum keeps sending the same direction right after the release. It must
     * stay clamped and must not grow or re-pull the band, or the list twitches. */
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(!c->wheel_live && c->scroll_band <= band_before + 0.01f,
          "same-end momentum must not grow or re-pull the band");
    CHECK(fabsf(c->scroll_target - max) < 0.01f, "same-end momentum must stay clamped");
    advance_ms(c, 800);
    CHECK(c->scroll_band == 0.0f && fabsf(c->scroll.x - max) < 1.0f,
          "the wheel band must settle back at the bottom: band=%.2f x=%.2f",
          c->scroll_band, c->scroll.x);

    /* A pause longer than the debounce means a new gesture: the band arms again. */
    advance_ms(c, 400);
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(c->scroll_band > 0.0f, "a new wheel gesture must re-arm the band");
    advance_ms(c, 200);
    CHECK(!c->wheel_live && c->scroll_band > 0.0f, "the re-armed band must return slowly");
    advance_ms(c, 800);
    CHECK(c->scroll_band == 0.0f && fabsf(c->scroll.x - max) < 1.0f,
          "the re-armed band must settle at the bottom");

    /* While a wheel gesture is active, focus-follow must not pull the target back; otherwise
     * scrolling up from the bottom bounces. */
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, -10.0f);
    CHECK(c->wheel_mode, "the wheel gesture must stay active");
    CHECK(c->scroll_target < max - 1.0f, "wheel-up must move the target away from the bottom");
    CHECK(c->scroll_band == 0.0f, "wheel-up inside the list has no rubber band");
    float up_target = c->scroll_target;
    render_null(c, 1920, 1080);
    CHECK(fabsf(c->scroll_target - up_target) < 0.01f,
          "layout must not snap a wheel target back to the focused row");
    for (int i = 0; i < 60; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
        render_null(c, 1920, 1080);
    }
    CHECK(fabsf(c->scroll.x - up_target) < 1.0f,
          "the list must settle at the wheel target: x=%.2f target=%.2f", c->scroll.x, up_target);

    /* The top pulls a negative band the same way. */
    c->wheel_mode = 0;
    c->item = 0;
    render_null(c, 1920, 1080);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(fabsf(c->scroll_target) < 0.5f, "focus-first must rest at the top");
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, -100.0f);
    CHECK(c->scroll_target >= -0.01f, "a top wheel target must clamp at zero");
    CHECK(c->scroll_band < 0.0f && c->scroll_band >= -band_max,
          "a top wheel must pull a bounded negative band: band=%.2f", c->scroll_band);
    for (int i = 0; i < 10; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
        render_null(c, 1920, 1080);
    }
    CHECK(c->scroll.x < -0.5f, "the list must sit in the top band: x=%.2f", c->scroll.x);
    CHECK(c->scroll.x >= -band_max - 0.5f, "the top band must stay bounded");
    advance_ms(c, 200);
    CHECK(!c->wheel_live && c->scroll_band < 0.0f, "the top band must start returning");
    advance_ms(c, 800);
    CHECK(c->scroll_band == 0.0f && fabsf(c->scroll.x) < 1.0f,
          "the list must spring back to the top: x=%.2f", c->scroll.x);

    /* Touch drag at the top: pulling down compresses a bounded, negative band. The drag also
     * cancels the tap on the switch it started from. */
    const velum_zone_t *zs = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    CHECK(zs != NULL, "the first switch must have a zone");
    int32_t before = c->items[0].value.i;
    if (zs) {
        float sx = zone_cx(zs), sy = zone_cy(zs);
        pt_event(c, VELUM_POINTER_DOWN, sx, sy, 0.0f);
        pt_event(c, VELUM_POINTER_MOVE, sx, sy + 100.0f, 0.0f);
        CHECK(c->press.scroll_drag, "a vertical drag must become a scroll gesture");
        CHECK(c->wheel_mode, "a touch scroll must suspend focus-follow");
        CHECK(fabsf(c->scroll_target) < 0.01f, "the logical target must stay at the top");
        CHECK(c->scroll_band < 0.0f && c->scroll_band >= -band_max,
              "the top drag must pull a bounded band: band=%.2f", c->scroll_band);
        pt_event(c, VELUM_POINTER_MOVE, sx, sy + 400.0f, 0.0f);
        CHECK(fabsf(c->scroll_band + band_max) < 0.01f,
              "the top band must cap at scroll_over: band=%.2f", c->scroll_band);
        CHECK(fabsf(c->scroll.x - (c->scroll_target + c->scroll_band)) < 0.5f,
              "the list must follow the finger into the band: x=%.2f", c->scroll.x);
        pt_event(c, VELUM_POINTER_UP, sx, sy + 400.0f, 0.0f);
        CHECK(!c->press.valid && c->scroll_band < 0.0f,
              "release must hand the band to the return spring, not snap it: band=%.2f",
              c->scroll_band);
        CHECK(c->items[0].value.i == before, "a scroll drag must not activate the row");
        for (int i = 0; i < 10; ++i) {
            g_now += 8000000ll;
            (void)API()->want_frame(c, g_now);
            render_null(c, 1920, 1080);
        }
        CHECK(c->scroll_band < -5.0f, "the iOS-like return must still be moving after 80 ms: band=%.2f",
              c->scroll_band);
        advance_ms(c, 800);
        CHECK(c->scroll_band == 0.0f && fabsf(c->scroll.x) < 1.0f,
              "the top band must spring back: band=%.2f x=%.2f", c->scroll_band, c->scroll.x);
    }

    /* Touch drag at the bottom: the band is positive and bounded, and the spring returns. */
    c->wheel_mode = 0;
    c->item = 29;
    render_null(c, 1920, 1080);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    const velum_zone_t *zb = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 29, -1);
    CHECK(zb != NULL, "the last switch must have a zone");
    if (zb) {
        float bx = zone_cx(zb), by = zone_cy(zb);
        pt_event(c, VELUM_POINTER_DOWN, bx, by, 0.0f);
        pt_event(c, VELUM_POINTER_MOVE, bx, by - 400.0f, 0.0f);
        CHECK(c->press.scroll_drag, "the bottom drag must become a scroll gesture");
        CHECK(fabsf(c->scroll_target - max) < 0.01f, "the logical target must stay at the bottom");
        CHECK(fabsf(c->scroll_band - band_max) < 0.01f,
              "the bottom band must cap at scroll_over: band=%.2f", c->scroll_band);
        pt_event(c, VELUM_POINTER_UP, bx, by - 400.0f, 0.0f);
        CHECK(c->scroll_band > 0.0f, "release must hand the bottom band to the return spring");
        advance_ms(c, 800);
        CHECK(c->scroll_band == 0.0f && fabsf(c->scroll.x - max) < 1.0f,
              "the bottom band must spring back: x=%.2f max=%.2f", c->scroll.x, max);
    }

    /* Inside the range a drag is one-to-one: no band, and the release keeps the position. */
    if (zb) {
        float bx = zone_cx(zb), by = zone_cy(zb);
        pt_event(c, VELUM_POINTER_DOWN, bx, by, 0.0f);
        pt_event(c, VELUM_POINTER_MOVE, bx, by + 100.0f, 0.0f);
        CHECK(fabsf(c->scroll_target - (max - 100.0f)) < 1.0f,
              "a downward drag must move the target up by the drag distance: target=%.2f",
              c->scroll_target);
        CHECK(c->scroll_band == 0.0f, "a drag inside the range has no band");
        pt_event(c, VELUM_POINTER_UP, bx, by + 100.0f, 0.0f);
        for (int i = 0; i < 40; ++i) {
            g_now += 8000000ll;
            (void)API()->want_frame(c, g_now);
            render_null(c, 1920, 1080);
        }
        CHECK(fabsf(c->scroll.x - (max - 100.0f)) < 1.0f,
              "the list must rest at the dragged position: x=%.2f target=%.2f",
              c->scroll.x, c->scroll_target);
    }

    /* A gamepad action ends the gesture and hands the list back to focus-follow. */
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(!c->wheel_mode, "a gamepad action must end the scroll gesture");
    render_null(c, 1920, 1080);
    CHECK(c->scroll_target >= -0.01f && c->scroll_target <= max + 0.01f,
          "focus-follow must stay inside the scroll range");

    API()->destroy(c);
}

/* ------------------------------------------------------------------------------------------ */
/* Motion                                                                                      */

/* A normalized spring must travel visibly before it settles. The dp rest band (0.25) would
 * snap a 0..1 channel almost immediately, which is why unit springs carry their own band. */
static void test_unit_spring_precision(void) {
    velum_spring_t s;
    velum_spring_init_unit(&s, 26.0f, 0.95f, 0.0f);
    velum_spring_set(&s, 1.0f);
    velum_spring_step(&s, 1.0f / 60.0f);
    CHECK(s.x > 0.02f && s.x < 0.35f,
          "one 60 Hz step of a unit spring must travel a little, not all the way: x=%.4f", s.x);

    int32_t frames = 1;
    while (!velum_spring_rest(&s) && frames < 400) { velum_spring_step(&s, 1.0f / 60.0f); ++frames; }
    CHECK(velum_spring_rest(&s), "the unit spring must settle");
    CHECK(s.x == 1.0f && s.v == 0.0f, "a settled unit spring must snap to its target exactly");
    CHECK(frames > 10, "a unit spring must take more than 10 frames to settle, took %d", frames);

    /* A small normalized step (a slider's 0.5 -> 0.55) must animate: the dp band snapped it on
     * the very first frame, which is exactly what made widgets feel stiff. */
    velum_spring_init_unit(&s, 32.0f, 0.92f, 0.50f);
    velum_spring_set(&s, 0.55f);
    velum_spring_step(&s, 1.0f / 60.0f);
    CHECK(s.x > 0.50f && s.x < 0.55f,
          "a 0.05 unit step must still be in flight after one frame, got %.4f", s.x);

    /* The dp band is unchanged, so layout channels keep their old, coarser rest test. */
    velum_spring_t dp_s;
    velum_spring_init(&dp_s, 28.0f, 1.0f, 0.0f);
    velum_spring_set(&dp_s, 0.2f);
    CHECK(velum_spring_rest(&dp_s), "a dp spring inside a quarter dp is at rest");

    /* The new channels are defaulted like every other spring. */
    velum_theme_t t;
    velum_theme_builtin(&t, VELUM_THEME_CONSOLE_OBSIDIAN);
    CHECK(fabsf(t.omega_toast - 26.0f) < 1e-6f, "omega_toast default is 26, got %.2f", t.omega_toast);
    CHECK(fabsf(t.zeta_toast - 0.95f) < 1e-6f, "zeta_toast default is 0.95");
    CHECK(fabsf(t.omega_modal - 28.0f) < 1e-6f, "omega_modal default is 28, got %.2f", t.omega_modal);
    CHECK(fabsf(t.zeta_modal - 0.95f) < 1e-6f, "zeta_modal default is 0.95");
}

/* The panel, the frozen frame behind it and the toast all ride one progress channel: none of
 * them may appear fully formed on the first frame. */
static void test_panel_and_backdrop_motion(velum_layout_preset_t preset) {
    velum_context_t *c = make_ctx(preset);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);

    /* Mid-flight: the dim, the vignette and the glass are all partial, and a card is scaled. */
    advance_ms(c, 120);
    render_null(c, 1920, 1080);
    const velum_cmd_t *bd = &c->cmds[0];
    CHECK(bd->kind == VELUM_CMD_BACKDROP, "the backdrop must be the first command");
    CHECK(c->panel.x > 0.05f && c->panel.x < 0.95f,
          "120 ms into the open the panel must be mid-flight, got %.3f", c->panel.x);
    CHECK(bd->glass > 0.05f && bd->glass < 0.95f,
          "the blur mix must ramp with the panel, got %.3f", bd->glass);
    CHECK(bd->fill.a > 0.0f && bd->fill.a < c->theme.bg_dim.a,
          "the dim must fade in, got %.3f of %.3f", bd->fill.a, c->theme.bg_dim.a);
    CHECK(bd->border.a > 0.0f && bd->border.a < c->theme.bg_vignette.a,
          "the vignette must fade in, got %.3f", bd->border.a);

    if (preset == VELUM_LAYOUT_CARD_CENTER) {
        const velum_cmd_t *title = find_text_cmd(c, "Graphics", 0);
        CHECK(title != NULL, "the card page title must be drawn");
        if (title)
            CHECK(title->scale > 0.0f && title->scale < 1.0f,
                  "a card still entering must carry a glyph scale, got %.3f", title->scale);
    }

    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    bd = &c->cmds[0];
    CHECK(c->panel.x == 1.0f, "the panel must settle fully open, got %.4f", c->panel.x);
    CHECK(bd->glass == 1.0f, "a settled panel must sample the blur fully, got %.4f", bd->glass);
    CHECK(color_is(bd->fill, c->theme.bg_dim), "a settled backdrop must use the dim verbatim");
    CHECK(color_is(bd->border, c->theme.bg_vignette),
          "a settled backdrop must use the vignette verbatim");
    if (preset == VELUM_LAYOUT_CARD_CENTER) {
        const velum_cmd_t *title = find_text_cmd(c, "Graphics", 0);
        CHECK(title && (title->scale == 0.0f),
              "a settled card must carry no residual scale, got %.4f",
              title ? title->scale : -1.0f);
    }
    CHECK(!API()->want_frame(c, g_now), "a settled panel must reach 0 fps idle");

    /* Closing is the same channel in reverse: the panel leaves before the state does. */
    API()->request_close(c, g_now);
    advance_ms(c, 100);
    render_null(c, 1920, 1080);
    CHECK(c->panel.x > 0.0f && c->panel.x < 1.0f,
          "the close must animate, got %.3f", c->panel.x);
    bd = &c->cmds[0];
    CHECK(bd->glass < 1.0f, "the blur must fade out with the panel, got %.3f", bd->glass);

    API()->destroy(c);
}

/* The focus pill is one rect that glides: moving focus between rows of different heights moves
 * both its position and its height through intermediate values. */
static void test_focus_and_tab_motion(void) {
    static velum_item_t it[3];
    static velum_page_t pg[2];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "a", "Plain", VELUM_ITEM_SWITCH);
    item(&it[1], "b", "With a subtitle", VELUM_ITEM_SWITCH);
    it[1].subtitle = "and a second line";
    item(&it[2], "c", "Other page", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p0"; pg[0].title = "First"; pg[0].items = it; pg[0].item_count = 2;
    pg[1].struct_size = (uint32_t)sizeof pg[1];
    pg[1].id = "p1"; pg[1].title = "Second"; pg[1].items = &it[2]; pg[1].item_count = 1;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.pages = pg; sc.page_count = 2;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 800);

    float y0 = c->focus_y.x, h0 = c->focus_h.x;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    advance_ms(c, 80);
    CHECK(c->focus_y.x > y0 && c->focus_y.x < c->focus_y.target,
          "the pill must glide, not cut: y=%.2f (from %.2f to %.2f)",
          c->focus_y.x, y0, c->focus_y.target);
    CHECK(c->focus_h.x > h0 - 0.01f && c->focus_h.x < c->focus_h.target,
          "the pill height must grow with the row: h=%.2f (from %.2f to %.2f)",
          c->focus_h.x, h0, c->focus_h.target);

    /* Exactly one pill is drawn, and it is the bordered rect under the rows. */
    render_null(c, 1920, 1080);
    int32_t pills = 0;
    for (int32_t i = 0; i < c->cmd_n; ++i)
        if (c->cmds[i].kind == VELUM_CMD_RECT && c->cmds[i].border_w > 0.0f &&
            color_is(c->cmds[i].fill, c->theme.surface_raised))
            ++pills;
    CHECK(pills == 1, "exactly one focus pill must be drawn, found %d", pills);

    advance_ms(c, 700);
    CHECK(c->focus_y.x == c->focus_y.target && c->focus_h.x == c->focus_h.target,
          "the pill must settle on the focused row (y=%.3f h=%.3f)", c->focus_y.x, c->focus_h.x);

    /* The rail indicator and the page content ride their own springs. */
    pad(c, VELUM_BTN_R1); pad(c, 0);
    advance_ms(c, 60);
    CHECK(c->tab_anim.x > 0.0f && c->tab_anim.x < 1.0f,
          "the rail indicator must glide, got %.3f", c->tab_anim.x);
    CHECK(c->page_anim.x > 0.0f && c->page_anim.x < 1.0f,
          "the page content must enter, got %.3f", c->page_anim.x);
    advance_ms(c, 700);
    CHECK(c->tab_anim.x == 1.0f && c->page_anim.x == 1.0f, "the page change must settle");
    render_null(c, 1920, 1080);
    CHECK(!API()->want_frame(c, g_now), "a settled page change must reach 0 fps idle");

    API()->destroy(c);
}

/* Widgets animate from their old state: a switch thumb slides, a slider fill grows, a segmented
 * pill travels. None of them may teleport. */
static void test_widget_motion(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    CHECK(c->item_springs != NULL, "every item must own a spring");
    CHECK(c->items[0].value.i == 0, "the switch must start off");
    velum_spring_t *sw = &c->item_springs[0];
    CHECK(sw->omega == c->theme.omega_widget && sw->zeta == c->theme.zeta_widget,
          "an item spring must adopt the widget constants");

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);   /* toggle the switch */
    advance_ms(c, 40);
    CHECK(sw->x > 0.0f && sw->x < 1.0f,
          "the switch must animate its thumb, got %.3f", sw->x);
    advance_ms(c, 700);
    CHECK(sw->x == 1.0f && sw->target == 1.0f, "the switch must settle on, got %.3f", sw->x);

    /* A slider step is a small normalized move and must still animate. */
    c->item = 1;
    velum_spring_t *sl = &c->item_springs[1];
    float before = sl->x;
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    advance_ms(c, 40);
    CHECK(sl->x > before && sl->x < sl->target,
          "the slider fill must grow smoothly (%.4f -> %.4f)", before, sl->x);
    advance_ms(c, 700);
    CHECK(sl->x == sl->target, "the slider must settle on its new value");

    /* A segmented control slides its pill from cell to cell. */
    c->item = 2;
    velum_spring_t *sg = &c->item_springs[2];
    float was = sg->x;
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    advance_ms(c, 40);
    CHECK(sg->x > was && sg->x < sg->target,
          "the segmented pill must travel (%.3f -> %.3f)", was, sg->x);
    advance_ms(c, 700);
    CHECK(sg->x == sg->target, "the segmented pill must settle in the new cell");

    /* A theme swap adopts the new constants on live springs without teleporting them. */
    velum_theme_t t;
    API()->theme_preset(&t, VELUM_THEME_HORIZON_SLATE);
    t.omega_widget = 20.0f;
    t.omega_modal = 18.0f;
    t.omega_toast = 16.0f;
    float keep = sg->x;
    API()->post_toast(c, "Saved", 0, 4000);
    const velum_toast_slot_t *ts = &c->toast_q.slots[c->toast_q.head];
    float keep_a = ts->alpha.x;
    API()->set_theme(c, &t);
    CHECK(sg->omega == 20.0f, "set_theme must adopt omega_widget, got %.2f", sg->omega);
    CHECK(sg->x == keep, "set_theme must not teleport a widget, got %.4f", sg->x);
    CHECK(c->overlay_anim.omega == 18.0f, "set_theme must adopt omega_modal");
    CHECK(ts->alpha.omega == 16.0f, "set_theme must adopt omega_toast, got %.2f", ts->alpha.omega);
    CHECK(ts->offset_y.omega == 16.0f, "the stack offset must adopt omega_toast too");
    CHECK(ts->alpha.x == keep_a, "set_theme must not teleport a toast, got %.4f", ts->alpha.x);

    API()->destroy(c);
}

/* An overlay and a modal enter and leave on one progress channel. The closing surface is visual
 * only: the root list is interactive from the frame the state returned. */
static void test_overlay_and_modal_motion(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    /* List overlay: it grows in and registers its zones at once. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);   /* sr -> fps */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);   /* fps -> filter */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A must open the option overlay (item=%d)", c->item);
    CHECK(c->overlay_anim.x == 0.0f, "the surface must start from nothing");
    advance_ms(c, 80);
    render_null(c, 1920, 1080);
    CHECK(c->overlay_anim.x > 0.0f && c->overlay_anim.x < 1.0f,
          "the overlay must animate in, got %.3f", c->overlay_anim.x);
    CHECK(count_zones(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW) > 0,
          "an entering overlay must already accept input");
    advance_ms(c, 700);
    CHECK(c->overlay_anim.x == 1.0f, "the overlay must settle fully open");

    /* Moving the selection glides the highlight instead of cutting. */
    float sel_from = c->overlay_sel_anim.x;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    float sel_to = c->overlay_sel_anim.target;
    CHECK(sel_to > sel_from, "the selection must move forward (%.2f -> %.2f)", sel_from, sel_to);
    advance_ms(c, 40);
    CHECK(c->overlay_sel_anim.x > sel_from && c->overlay_sel_anim.x < sel_to,
          "the overlay highlight must glide, got %.3f (from %.2f to %.2f)",
          c->overlay_sel_anim.x, sel_from, sel_to);
    advance_ms(c, 700);
    CHECK(c->overlay_sel_anim.x == sel_to, "the highlight must settle on its row, got %.3f",
          c->overlay_sel_anim.x);

    /* Closing keeps the surface on screen while the root becomes interactive at once. */
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must pop the overlay immediately");
    CHECK(c->overlay_closing == 1, "the closing surface must be kept for the fade");
    advance_ms(c, 80);
    render_null(c, 1920, 1080);
    CHECK(c->overlay_anim.x > 0.0f && c->overlay_anim.x < 1.0f,
          "the overlay must fade out, got %.3f", c->overlay_anim.x);
    CHECK(count_zones(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW) == 0,
          "a closing overlay must register no hit zones");
    CHECK(c->zone_n > 0 && find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, -1, -1) != NULL,
          "the root list must be interactive while the overlay fades");
    advance_ms(c, 700);
    CHECK(c->overlay_closing == 0, "a settled fade must retire the closing surface");
    CHECK(c->overlay_anim.x == 0.0f, "the fade must end at nothing");
    render_null(c, 1920, 1080);
    CHECK(!API()->want_frame(c, g_now), "a retired overlay must reach 0 fps idle");

    /* The confirm modal uses the same channel with its own constants. */
    pad(c, VELUM_BTN_R1); pad(c, 0);     /* page 0 -> 1 */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);   /* cheats -> reset all settings */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "A on a confirming row must open the modal (item=%d)", c->item);
    advance_ms(c, 80);
    render_null(c, 1920, 1080);
    CHECK(c->overlay_anim.x > 0.0f && c->overlay_anim.x < 1.0f,
          "the modal must animate in, got %.3f", c->overlay_anim.x);
    CHECK(count_zones(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON) == 2,
          "the entering modal must expose both buttons");
    advance_ms(c, 700);
    CHECK(c->overlay_anim.x == 1.0f, "the modal must settle fully open");

    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0 && c->overlay_closing == 2,
          "B must leave the modal fading out");
    advance_ms(c, 700);
    CHECK(c->overlay_closing == 0, "the modal fade must retire");
    render_null(c, 1920, 1080);
    CHECK(!API()->want_frame(c, g_now), "a retired modal must reach 0 fps idle");

    API()->destroy(c);
}

/* The 0 fps idle contract: a menu that has never animated anything still settles to no frames. */
static void test_idle_after_open(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    CHECK(!API()->want_frame(c, g_now), "an idle menu must not want frames");
    API()->destroy(c);
}

void run_suite_motion(void) {
    test_scroll_clamped();
    test_spring();
    test_unit_spring_precision();
    test_idle_after_open();
    test_panel_and_backdrop_motion(VELUM_LAYOUT_DRAWER_LEFT);
    test_panel_and_backdrop_motion(VELUM_LAYOUT_CARD_CENTER);
    test_focus_and_tab_motion();
    test_widget_motion();
    test_overlay_and_modal_motion();
    test_overlay_ticker();
    test_row_ticker();
}
