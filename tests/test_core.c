/* Headless logic tests. No GPU, no window: springs, focus, visibility, overlays and the
 * key-release handshake must all be provable without a display. */
#include "../src/velum_internal.h"
/* The Vulkan ABI subset, so the attach-failure test can hand the backend real function-pointer
 * types instead of casting through void*. Header-only: nothing here links libvulkan. */
#include "../src/vk/velum_vk_abi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

static int g_fail = 0;
static int g_checks = 0;

#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_fail; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static int g_actions = 0;
static void on_action(void *user, const char *id) { (void)user; (void)id; ++g_actions; }
static const velum_api_t *API(void) { return velum_get_api(VELUM_API_VERSION); }

/* Defined later, used by earlier tests too. */
static void render_null(velum_context_t *c, uint32_t w, uint32_t h);
static const velum_zone_t *find_zone(const velum_context_t *c, int32_t surface, int32_t part,
                                     int32_t item, int32_t index);

static velum_context_t *make_ctx(velum_layout_preset_t layout) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = layout;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    return API()->create(&cfg);
}

static int64_t g_now = 1000000000ll;

static void pad(velum_context_t *c, uint32_t buttons) {
    velum_gamepad_t p;
    VELUM_INIT_STRUCT(&p);
    p.buttons = buttons;
    API()->submit_gamepad(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
}

static void advance_ms(velum_context_t *c, int ms) {
    for (int i = 0; i < ms / 8; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
    }
}

/* ------------------------------------------------------------------------------------------ */

static const char *const k_options[] = { "Off", "Low", "Medium", "High", "Ultra" };
static const char *const k_fps[] = { "30", "40", "60", "90", "120" };
static const char *const k_cheats[] = { "Infinite health", "Infinite ammo", "Max money" };

static velum_item_t g_items[6];
static velum_page_t g_pages[2];
static velum_schema_t g_schema;

static void item(velum_item_t *it, const char *id, const char *label, velum_item_kind_t kind) {
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id; it->label = label; it->kind = kind; it->focusable = 1;
}

static void build_schema(void) {
    item(&g_items[0], "sr", "Super Resolution", VELUM_ITEM_SWITCH);
    g_items[0].has_default = 1;

    item(&g_items[1], "sharp", "Sharpness", VELUM_ITEM_SLIDER);
    g_items[1].value.f = 60.0f; g_items[1].default_value.f = 60.0f;
    g_items[1].has_default = 1; g_items[1].min_f = 0.0f; g_items[1].max_f = 100.0f; g_items[1].step_f = 5.0f;
    g_items[1].visible_if_id = "sr"; g_items[1].visible_if_int = 1;

    item(&g_items[2], "fps", "Frame Rate", VELUM_ITEM_SEGMENTED);
    g_items[2].value.i = 2; g_items[2].default_value.i = 2; g_items[2].has_default = 1;
    g_items[2].options = k_fps; g_items[2].option_count = 5;
    g_items[2].apply_mode = VELUM_APPLY_RESTART_REQUIRED;

    item(&g_items[3], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    g_items[3].value.i = 1; g_items[3].default_value.i = 1; g_items[3].has_default = 1;
    g_items[3].options = k_options; g_items[3].option_count = 5;

    item(&g_items[4], "cheat", "Active cheat", VELUM_ITEM_PAGED_LIST);
    g_items[4].options = k_cheats; g_items[4].option_count = 3; g_items[4].page_size = 2;

    item(&g_items[5], "resetall", "Reset all settings", VELUM_ITEM_ROW);
    g_items[5].confirm_title = "Reset everything?";
    g_items[5].confirm_body = "All settings return to their defaults.";
    g_items[5].confirm_destructive = 1;

    memset(g_pages, 0, sizeof g_pages);
    g_pages[0].struct_size = (uint32_t)sizeof g_pages[0];
    g_pages[0].id = "graphics"; g_pages[0].title = "Graphics"; g_pages[0].glyph = "G";
    g_pages[0].items = &g_items[0]; g_pages[0].item_count = 4;
    g_pages[1].struct_size = (uint32_t)sizeof g_pages[1];
    g_pages[1].id = "cheats"; g_pages[1].title = "Cheats"; g_pages[1].glyph = "C";
    g_pages[1].items = &g_items[4]; g_pages[1].item_count = 2;

    memset(&g_schema, 0, sizeof g_schema);
    g_schema.struct_size = (uint32_t)sizeof g_schema;
    g_schema.game_title = "Test Game";
    g_schema.subtitle = "1080p - 60 fps";
    g_schema.pages = g_pages;
    g_schema.page_count = 2;
}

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

static void test_lifecycle(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c != NULL, "context creation failed");
    if (!c) return;
    API()->set_schema(c, &g_schema);

    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "a new context must start closed");
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    API()->open(c, g_now);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPENING, "open() must enter OPENING");
    CHECK(API()->is_capturing_input(c), "an opening menu must capture input");
    CHECK(API()->want_frame(c, g_now), "the open animation must want frames");

    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu must settle to OPEN, got %d",
          (int)API()->lifecycle(c));
    CHECK(!API()->want_frame(c, g_now), "an idle open menu must not want frames (0 fps idle)");

    API()->request_close(c, g_now);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE, "close must enter the release phase");
    API()->destroy(c);
}

static void test_focus_and_visibility(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "menu did not open");

    CHECK(velum_page_visible_focusable(c, 0) == 3, "page 0 should have 3 visible rows, has %d",
          velum_page_visible_focusable(c, 0));
    CHECK(c->item == 0, "focus must start on the first row");

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "down must move to row 1, got %d", c->item);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "down must move to row 2, got %d", c->item);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "focus must clamp at the last row, got %d", c->item);

    pad(c, VELUM_BTN_UP); pad(c, 0);
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(c->item == 0, "up must reach the first row, got %d", c->item);

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "right on a switch must toggle it on");
    CHECK(velum_page_visible_focusable(c, 0) == 4, "sharp must become visible, page has %d",
          velum_page_visible_focusable(c, 0));

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus must land on the revealed slider, got %d", c->item);

    pad(c, VELUM_BTN_UP); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "right on a switch must toggle it off");
    advance_ms(c, 80);
    CHECK(c->item <= 2, "focus must be clamped after a row disappeared, got %d", c->item);

    API()->destroy(c);
}

static void test_reset_and_restart(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "sr must be on");
    CHECK(API()->is_modified(c, "sr"), "sr must report as modified");
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "X must restore the default");
    CHECK(!API()->is_modified(c, "sr"), "sr must report as unmodified after the reset");

    CHECK(!API()->needs_restart(c), "nothing changed yet");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus should be on fps (sharp hidden), got %d", c->item);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[2].value.i == 3, "segmented must step, got %d", c->items[2].value.i);
    CHECK(API()->needs_restart(c), "a changed restart-required item must be reported");

    API()->destroy(c);
}

static void test_overlays(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    /* "sharp" is hidden while sr == 0, so page 0 exposes three focusable rows
     * (sr, fps, filter) and focus indexes those, not the raw item array. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 2, "focus should be on the dropdown row, got %d", c->item);

    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A on a dropdown must push its overlay, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu must stay open under an overlay");

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2, "down must move inside the overlay, sel=%d", c->overlay_sel);
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must pop the overlay");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B in an overlay must not close the menu");
    CHECK(c->items[3].value.i == 1, "B must leave the value unchanged");

    pad(c, VELUM_BTN_A); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A must commit and pop");
    CHECK(c->items[3].value.i == 2, "A must commit the new value, got %d", c->items[3].value.i);

    pad(c, VELUM_BTN_R1); pad(c, 0);
    CHECK(c->page == 1, "R1 must change page, page=%d", c->page);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus should be on reset-all, got %d", c->item);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "a confirming ROW must push a modal, overlay=%d", c->overlay);
    CHECK(c->overlay_sel == 0, "a destructive modal must focus Cancel, sel=%d", c->overlay_sel);

    render_null(c, 1920, 1080);
    const velum_zone_t *mb0 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 0);
    const velum_zone_t *mb1 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 1);
    CHECK(mb0 && mb1, "the modal must expose both button zones");
    if (mb0 && mb1) {
        CHECK(mb0->h >= 44.0f * c->ui_scale && mb1->h >= 44.0f * c->ui_scale,
              "modal button targets must reach 44 dp");
        velum_hit_t h = velum_hit_test(c, mb0->x + mb0->w * 0.5f, mb0->y + mb0->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.part == VELUM_ZONE_MODAL_BUTTON &&
              h.index == 0, "the first modal button must hit MODAL_BUTTON 0");
        h = velum_hit_test(c, mb1->x + mb1->w * 0.5f, mb1->y + mb1->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.part == VELUM_ZONE_MODAL_BUTTON &&
              h.index == 1, "the second modal button must hit MODAL_BUTTON 1");
        h = velum_hit_test(c, c->panel_x + c->panel_w * 0.5f,
                           c->panel_y + c->panel_h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_MODAL && h.surface != VELUM_SURFACE_ROOT,
              "the modal panel must never leak a ROOT hit");
    }

    int before = g_actions;
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must pop the modal");
    CHECK(g_actions == before, "B must not fire the action");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B in a modal must not close the menu");

    /* Confirming fires exactly one action. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "A must reopen the modal");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_sel == 1, "right must move to Confirm, sel=%d", c->overlay_sel);
    int before2 = g_actions;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 0, "A on Confirm must pop the modal");
    CHECK(g_actions == before2 + 1, "A on Confirm must fire exactly one action (%d -> %d)",
          before2, g_actions);

    API()->destroy(c);
}

static void test_key_release_drain(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    pad(c, VELUM_BTN_B);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE, "B at root must start closing");
    for (int i = 0; i < 40; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
        CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE,
              "a held B must keep the release phase (i=%d state=%d)", i, (int)API()->lifecycle(c));
        CHECK(API()->is_capturing_input(c), "the release phase must keep capturing input");
    }

    pad(c, 0);
    advance_ms(c, 600);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "releasing B must finish the close, state=%d",
          (int)API()->lifecycle(c));
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    API()->destroy(c);
}

static void render_null(velum_context_t *c, uint32_t w, uint32_t h) {
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width = w; f.height = h; f.dpi = 320.0f;
    f.safe_insets[0] = 96.0f; f.safe_insets[2] = 96.0f;
    f.safe_insets[1] = 24.0f; f.safe_insets[3] = 24.0f;
    f.target_is_srgb = 1;
    f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
    API()->render(c, g_now, &f);
}

/* ------------------------------------------------------------------------------------------ */
/* Layout probes                                                                               */

static const velum_cmd_t *find_text_cmd(velum_context_t *c, const char *s, int32_t tier) {
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_TEXT && k->tier == tier && k->text && strcmp(k->text, s) == 0)
            return k;
    }
    return NULL;
}

/* The overlay is emitted after the panel, so its copy of a repeated string is the later one. */
static const velum_cmd_t *find_last_text_cmd(velum_context_t *c, const char *s, int32_t tier) {
    for (int32_t i = c->cmd_n - 1; i >= 0; --i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_TEXT && k->tier == tier && k->text && strcmp(k->text, s) == 0)
            return k;
    }
    return NULL;
}

/* Several rows can show the same glyph; scope the lookup to the row under test. */
static const velum_cmd_t *find_text_in_row(velum_context_t *c, const char *s, int32_t tier,
                                           int32_t row_index) {
    if (row_index < 0 || row_index >= c->row_n) return NULL;
    float x0 = c->rows[row_index].x - 1.0f;
    float x1 = c->rows[row_index].x + c->rows[row_index].w + 1.0f;
    float y0 = c->rows[row_index].y - 1.0f;
    float y1 = c->rows[row_index].y + c->rows[row_index].h + 1.0f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != tier || !k->text) continue;
        if (strcmp(k->text, s) != 0) continue;
        if (k->x >= x0 && k->x <= x1 && k->y >= y0 && k->y <= y1) return k;
    }
    return NULL;
}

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

static int32_t row_of_item(const velum_context_t *c, int32_t item_index) {
    for (int32_t i = 0; i < c->row_n; ++i)
        if (c->rows[i].first == item_index) return i;
    return -1;
}

/* Every text command carrying `s` at `tier`, in draw order. The overlay is drawn after the
 * panel, so its (possibly duplicated) ticker runs are the last entries. */
static int32_t collect_text_cmds(velum_context_t *c, const char *s, int32_t tier,
                                 const velum_cmd_t *out[], int32_t cap) {
    int32_t n = 0;
    for (int32_t i = 0; i < c->cmd_n && n < cap; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != tier || !k->text) continue;
        if (strcmp(k->text, s) != 0) continue;
        out[n++] = k;
    }
    return n;
}

static const velum_zone_t *find_zone(const velum_context_t *c, int32_t surface, int32_t part,
                                     int32_t item, int32_t index) {
    for (int32_t i = 0; i < c->zone_n; ++i) {
        const velum_zone_t *z = &c->zones[i];
        if (z->surface != surface || z->part != part) continue;
        if (item >= 0 && z->item != item) continue;
        if (index >= 0 && z->index != index) continue;
        return z;
    }
    return NULL;
}

static int32_t count_zones(const velum_context_t *c, int32_t surface, int32_t part) {
    int32_t n = 0;
    for (int32_t i = 0; i < c->zone_n; ++i)
        if (c->zones[i].surface == surface && c->zones[i].part == part) ++n;
    return n;
}

/* Pointer events are queued and drained by want_frame; each helper is one event. */
static void pt_event(velum_context_t *c, velum_pointer_kind_t kind, float x, float y, float dy) {
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = kind;
    p.x = x; p.y = y; p.scroll_dy = dy;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
}

static void pt_click(velum_context_t *c, float x, float y) {
    pt_event(c, VELUM_POINTER_DOWN, x, y, 0.0f);
    pt_event(c, VELUM_POINTER_UP, x, y, 0.0f);
}

static float zone_cx(const velum_zone_t *z) { return z->x + z->w * 0.5f; }
static float zone_cy(const velum_zone_t *z) { return z->y + z->h * 0.5f; }

static int32_t color_is(velum_color_t a, velum_color_t b) {
    return fabsf(a.r - b.r) < 1e-4f && fabsf(a.g - b.g) < 1e-4f &&
           fabsf(a.b - b.b) < 1e-4f && fabsf(a.a - b.a) < 1e-4f;
}

/* The value column of a list-backed stepper sits between two permanently reserved arrow slots:
 * 16 dp + 4 dp gap on each side, then a 16 dp list marker and one more 4 dp gap. The control
 * column is 42% of the content width; the thin glyphs take the title tier. */
static void stepper_geometry(const velum_context_t *c, int32_t item_index, float s,
                             float *value_x, float *value_w) {
    int32_t r = row_of_item(c, item_index);
    float cx = c->rows[r].x + 8.0f * s;
    float cw = c->rows[r].w - 16.0f * s;
    float right_w = cw * 0.42f;
    if (right_w > cw * 0.58f) right_w = cw * 0.58f;
    if (right_w > cw - 60.0f * s) right_w = cw - 60.0f * s;
    float wx = cx + cw - right_w;
    *value_x = wx + 20.0f * s;
    *value_w = right_w - 60.0f * s;
}

static velum_context_t *make_single_item_ctx(velum_item_t *items, uint32_t n, velum_page_t *page,
                                             velum_schema_t *schema, velum_layout_preset_t layout) {
    memset(page, 0, sizeof *page);
    page->struct_size = (uint32_t)sizeof *page;
    page->id = "p";
    page->title = "Page";
    page->items = items;
    page->item_count = n;
    memset(schema, 0, sizeof *schema);
    schema->struct_size = (uint32_t)sizeof *schema;
    schema->game_title = "G";
    schema->pages = page;
    schema->page_count = 1;
    velum_context_t *c = make_ctx(layout);
    API()->set_schema(c, schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    return c;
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

    /* A pointer DOWN on a root row still focuses it. */
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 1, "gamepad focus must move before the pointer check (item=%d)", c->item);
    p.kind = VELUM_POINTER_DOWN;
    p.x = lx; p.y = ly;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->page == page0 && c->item == 0,
          "a pointer DOWN on the first row must focus it (page=%d item=%d)", c->page, c->item);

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

/* Pointer DOWN locates, UP on the same target activates; drags and mismatches cancel. */
static void test_pointer_root(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* Switch pill: the tap toggles it and focuses the row. */
    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    CHECK(z != NULL, "the switch must have a zone");
    if (!z) { API()->destroy(c); return; }
    pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 1, "tapping a switch must toggle it");
    CHECK(c->item == 0, "a switch tap must focus its row");
    render_null(c, 1920, 1080);   /* sharp becomes visible */

    /* Slider: DOWN sets, MOVE drags, UP only ends the drag. */
    const velum_zone_t *zt = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SLIDER_TRACK, 1, -1);
    CHECK(zt != NULL, "the slider must have a track zone");
    if (zt) {
        float tx = zt->x, tw = zt->w, ty = zone_cy(zt);
        pt_event(c, VELUM_POINTER_DOWN, tx + tw * 0.8f, ty, 0.0f);
        CHECK(fabsf(c->items[1].value.f - 80.0f) < 0.01f,
              "DOWN must set the slider to 80, got %.1f", c->items[1].value.f);
        pt_event(c, VELUM_POINTER_MOVE, tx - 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 0.0f, "a drag left must clamp to the minimum");
        pt_event(c, VELUM_POINTER_UP, tx - 100.0f, ty, 0.0f);
        CHECK(c->overlay == 0, "a slider drag must not activate");

        pt_event(c, VELUM_POINTER_DOWN, tx + tw * 0.5f, ty, 0.0f);
        CHECK(fabsf(c->items[1].value.f - 50.0f) < 0.01f, "DOWN at 50%% must set 50");
        pt_event(c, VELUM_POINTER_MOVE, tx + tw + 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 100.0f, "a drag right must clamp to the maximum");
        pt_event(c, VELUM_POINTER_UP, tx + tw + 100.0f, ty, 0.0f);
        CHECK(c->items[1].value.f == 100.0f, "UP must keep the dragged value");
    }

    /* A slider label tap is inert. */
    const velum_zone_t *zrow1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 1, -1);
    CHECK(zrow1 != NULL, "the slider row must have a ROW zone");
    if (zrow1) pt_click(c, zone_cx(zrow1), zone_cy(zrow1));
    CHECK(c->items[1].value.f == 100.0f, "the slider label must not change the value");

    /* Switch off via the pill, then focus another row and tap the switch label. */
    z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    if (z) pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 0, "the second switch tap must toggle it off");
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 1, "gamepad focus must move before the label tap");
    const velum_zone_t *zrow0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zrow0 != NULL, "the switch row must have a ROW zone");
    if (zrow0) pt_click(c, zone_cx(zrow0), zone_cy(zrow0));
    CHECK(c->item == 0, "a row label tap must focus it");
    CHECK(c->items[0].value.i == 0, "a switch label tap must not toggle the switch");
    render_null(c, 1920, 1080);

    /* Turn it back on from its own control so the slider row is visible again. */
    z = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SWITCH, 0, -1);
    if (z) pt_click(c, zone_cx(z), zone_cy(z));
    CHECK(c->items[0].value.i == 1, "the pill must still toggle the switch");
    render_null(c, 1920, 1080);

    /* Segmented cell. */
    const velum_zone_t *zc = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_SEG_CELL, 2, 3);
    CHECK(zc != NULL, "the segmented row must have cell 3");
    if (zc) pt_click(c, zone_cx(zc), zone_cy(zc));
    CHECK(c->items[2].value.i == 3, "tapping cell 3 must select it, got %d", c->items[2].value.i);

    /* Stepper arrows: renders keep the boundary zones honest. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->item == 3, "focus must be on the dropdown row (item=%d)", c->item);
    const velum_zone_t *zl = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1);
    const velum_zone_t *zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1);
    CHECK(zl && zr, "both stepper arrows must be present at value 1");
    if (zr) pt_click(c, zone_cx(zr), zone_cy(zr));
    CHECK(c->items[3].value.i == 2, "tapping › must step forward, got %d", c->items[3].value.i);
    render_null(c, 1920, 1080);
    zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1);
    if (zr) pt_click(c, zone_cx(zr), zone_cy(zr));
    CHECK(c->items[3].value.i == 3, "the second › tap must step forward");
    render_null(c, 1920, 1080);
    zr = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1);
    if (zr) pt_click(c, zone_cx(zr), zone_cy(zr));
    CHECK(c->items[3].value.i == 4, "the third › tap must reach the last value");
    render_null(c, 1920, 1080);
    zl = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1);
    CHECK(zl && !find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_RIGHT, 3, -1),
          "the last value must hide the right arrow zone");
    if (zl) pt_click(c, zone_cx(zl), zone_cy(zl));
    CHECK(c->items[3].value.i == 3, "tapping ‹ must step back, got %d", c->items[3].value.i);
    render_null(c, 1920, 1080);
    zl = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_LEFT, 3, -1);
    if (zl) pt_click(c, zone_cx(zl), zone_cy(zl));
    CHECK(c->items[3].value.i == 2, "the second ‹ tap must return to 2");

    /* Value opens the list; scroll is ignored under an overlay; outside closes the overlay. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zv = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, 3, -1);
    CHECK(zv != NULL, "the stepper value must have a zone");
    if (zv) pt_click(c, zone_cx(zv), zone_cy(zv));
    CHECK(c->overlay == 1 && c->overlay_sel == 2,
          "tapping the value must open the list on the current value (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    {
        float st = c->scroll_target;
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
        CHECK(c->scroll_target == st, "scrolling must be ignored under an overlay");
    }
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0, "a click outside the overlay must close the overlay");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "closing an overlay must keep the menu open");

    /* The list opener and the value open the overlay; the label only focuses the row. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zo = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_LIST_OPENER, 3, -1);
    CHECK(zo != NULL, "the list opener must have a zone");
    if (zo) pt_click(c, zone_cx(zo), zone_cy(zo));
    CHECK(c->overlay == 1, "tapping the list opener must open the overlay");
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must still close the overlay");
    render_null(c, 1920, 1080);
    const velum_zone_t *zrow3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(zrow3 != NULL, "the dropdown row must have a ROW zone");
    if (zrow3) pt_click(c, zone_cx(zrow3), zone_cy(zrow3));
    CHECK(c->overlay == 0, "a dropdown label tap must not open the overlay");
    const velum_zone_t *zvopen = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_STEP_VALUE, 3, -1);
    CHECK(zvopen != NULL, "the stepper value must have a zone");
    if (zvopen) pt_click(c, zone_cx(zvopen), zone_cy(zvopen));
    CHECK(c->overlay == 1, "the stepper value must open the overlay");

    /* Commit an overlay row. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zopt = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW,
                                         3, 4);
    CHECK(zopt != NULL, "the overlay must expose its fifth row");
    if (zopt) pt_click(c, zone_cx(zopt), zone_cy(zopt));
    CHECK(c->items[3].value.i == 4, "tapping an overlay row must commit it, got %d",
          c->items[3].value.i);
    CHECK(c->overlay == 0, "committing must close the overlay");

    /* Tab to page 1 and drive the ROW confirmation with the pointer. */
    render_null(c, 1920, 1080);
    const velum_zone_t *ztab1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(ztab1 != NULL, "the second tab must have a zone");
    if (ztab1) pt_click(c, zone_cx(ztab1), zone_cy(ztab1));
    CHECK(c->page == 1, "a tab tap must switch pages");
    render_null(c, 1920, 1080);
    const velum_zone_t *zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    CHECK(zreset != NULL, "the reset ROW must have a zone");
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    CHECK(c->overlay == 2, "a confirming ROW tap must open the modal");
    render_null(c, 1920, 1080);
    int before = g_actions;
    const velum_zone_t *zbtn0 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 0);
    CHECK(zbtn0 != NULL, "the modal must expose its Cancel button");
    if (zbtn0) pt_click(c, zone_cx(zbtn0), zone_cy(zbtn0));
    CHECK(c->overlay == 0 && g_actions == before, "Cancel must close without firing");

    /* Clicking outside the modal closes only the modal. */
    render_null(c, 1920, 1080);
    zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    CHECK(c->overlay == 2, "the modal must reopen");
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "a click outside a modal must close the modal and keep the menu");

    /* Confirm fires the action. */
    render_null(c, 1920, 1080);
    zreset = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    if (zreset) pt_click(c, zone_cx(zreset), zone_cy(zreset));
    render_null(c, 1920, 1080);
    const velum_zone_t *zbtn1 = find_zone(c, VELUM_SURFACE_MODAL, VELUM_ZONE_MODAL_BUTTON, -1, 1);
    CHECK(zbtn1 != NULL, "the modal must expose its Confirm button");
    if (zbtn1) pt_click(c, zone_cx(zbtn1), zone_cy(zbtn1));
    CHECK(c->overlay == 0 && g_actions == before + 1, "Confirm must fire exactly one action");

    /* Cancellation and purity of the press. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zrowp = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    const velum_zone_t *ztab0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 0);
    const velum_zone_t *ztab1b = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(zrowp && ztab0 && ztab1b, "the root zones must be present for cancellation");
    if (zrowp) {
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        pt_event(c, VELUM_POINTER_UP, 4.0f, 4.0f, 0.0f);
        CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
              "DOWN inside / UP outside must cancel, not close");
        pt_event(c, VELUM_POINTER_DOWN, 4.0f, 4.0f, 0.0f);
        pt_event(c, VELUM_POINTER_UP, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
              "DOWN outside / UP inside must cancel");
    }
    if (ztab0 && ztab1b) {
        int32_t page = c->page;
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(ztab0), zone_cy(ztab0), 0.0f);
        pt_event(c, VELUM_POINTER_UP, zone_cx(ztab1b), zone_cy(ztab1b), 0.0f);
        CHECK(c->page == page, "a tab mismatch must cancel");
    }

    /* This short page fits, so a root wheel must not move it; the long-page wheel path has
     * its own test below. An outside click still closes the menu. */
    {
        float st = c->scroll_target;
        pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
        CHECK(c->scroll_max == 0.0f, "a short page has no scroll range");
        CHECK(c->scroll_target == st, "a fitting root page must not scroll");
    }

    /* A vertical drag on a page that fits cancels the tap but must not bounce the list. */
    if (zrowp) {
        pt_event(c, VELUM_POINTER_DOWN, zone_cx(zrowp), zone_cy(zrowp), 0.0f);
        pt_event(c, VELUM_POINTER_MOVE, zone_cx(zrowp), zone_cy(zrowp) - 100.0f, 0.0f);
        CHECK(c->press.scroll_drag, "the vertical drag must still cancel the tap");
        CHECK(c->scroll_target == 0.0f && c->scroll_band == 0.0f,
              "a fitting page must not band: target=%.2f band=%.2f",
              c->scroll_target, c->scroll_band);
        pt_event(c, VELUM_POINTER_UP, zone_cx(zrowp), zone_cy(zrowp) - 100.0f, 0.0f);
        CHECK(c->overlay == 0, "a fitting-page drag must not activate the row");
    }
    pt_click(c, 4.0f, 4.0f);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSING_WAIT_RELEASE,
          "a click outside the root panel must close the menu");

    API()->destroy(c);
}

/* A label tap only focuses. Every widget with a control column is inert from the label, so a
 * touch near the text can never change a value by accident, while a plain ROW - whose only
 * control is the row itself - keeps its A semantics. */
static void test_pointer_label_inert(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    /* Switch: focus moves, the value stays. */
    const velum_zone_t *zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
    CHECK(zrow != NULL, "the switch row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 0 && c->items[0].value.i == 0,
          "a switch label tap must focus without toggling (item=%d value=%d)",
          c->item, c->items[0].value.i);

    /* Segmented: the pills are the control. The switch is off, so the hidden slider means
     * the segmented row is visible index 1 (raw item 2). */
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 2, -1);
    CHECK(zrow != NULL, "the segmented row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 1 && c->items[2].value.i == 2,
          "a segmented label tap must focus without selecting (item=%d value=%d)",
          c->item, c->items[2].value.i);

    /* Dropdown: the value/list opener opens the list, the label does not. */
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 3, -1);
    CHECK(zrow != NULL, "the dropdown row must have a ROW zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->item == 2 && c->overlay == 0,
          "a dropdown label tap must focus without opening (item=%d overlay=%d)",
          c->item, c->overlay);

    /* A plain ROW has no control column: the row itself is the button. */
    render_null(c, 1920, 1080);
    const velum_zone_t *ztab1 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_TAB, -1, 1);
    CHECK(ztab1 != NULL, "the second tab must have a zone");
    if (ztab1) pt_click(c, zone_cx(ztab1), zone_cy(ztab1));
    render_null(c, 1920, 1080);
    zrow = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 5, -1);
    CHECK(zrow != NULL, "the reset ROW must have a zone");
    if (zrow) pt_click(c, zone_cx(zrow), zone_cy(zrow));
    CHECK(c->overlay == 2, "a plain ROW label tap must still open its confirmation");

    API()->destroy(c);
}

/* Overlay paging and commit through the pointer; the overlay owns scroll and outside clicks. */
static void test_pointer_overlay_pager(void) {
    static const char *const k_opts[] = { "One", "Two", "Three", "Four", "Five" };
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    memset(it, 0, sizeof it);
    item(&it[0], "paged", "Paged", VELUM_ITEM_PAGED_LIST);
    it[0].options = k_opts; it[0].option_count = 5; it[0].page_size = 3; it[0].value.i = 0;

    velum_context_t *c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1 && c->overlay_page == 0, "the paged overlay must open on page 0");
    float s = c->ui_scale;
    const velum_zone_t *zn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    const velum_zone_t *zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    CHECK(zn && zp, "the pager must expose both arrow zones");
    CHECK(zn && zn->h >= 44.0f * s && zp && zp->h >= 44.0f * s,
          "pager targets must reach 44 dp");
    CHECK(zn && zp && zp->x + zp->w <= zn->x + 0.01f,
          "expanded pager targets must not overlap");
    if (zn) pt_click(c, zone_cx(zn), zone_cy(zn));
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "the next pager tap must page and select the first row");
    render_null(c, 1920, 1080);
    zn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    if (zn) pt_click(c, zone_cx(zn), zone_cy(zn));
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3, "the last page must clamp");
    zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    if (zp) pt_click(c, zone_cx(zp), zone_cy(zp));
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "the previous pager tap must page back");
    render_null(c, 1920, 1080);
    zp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    if (zp) pt_click(c, zone_cx(zp), zone_cy(zp));
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "the first page must clamp");

    /* Row commit. */
    const velum_zone_t *zo = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, 0, 2);
    CHECK(zo != NULL, "the overlay must expose row 2");
    if (zo) pt_click(c, zone_cx(zo), zone_cy(zo));
    CHECK(c->items[0].value.i == 2 && c->overlay == 0,
          "an overlay row tap must commit and close");

    /* Outside closes only the overlay. */
    render_null(c, 1920, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1, "the overlay must reopen");
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an outside click must close the overlay, not the menu");

    /* Scroll is ignored under the overlay and works again at the root. */
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 1920, 1080);
    float st = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(c->scroll_target == st, "an overlay must ignore scrolling");
    pad(c, VELUM_BTN_B); pad(c, 0);
    render_null(c, 1920, 1080);
    st = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 300.0f, 10.0f);
    CHECK(c->scroll_target == st, "a fitting root page must not scroll after the overlay closes");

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

/* ------------------------------------------------------------------------------------------ */
/* Restart badge: state-driven, fixed slot, aligned, never hidden.                            */

static velum_item_t badge_items[4];
static velum_page_t badge_page[1];
static velum_schema_t badge_schema;

static void set_i(velum_context_t *c, const char *id, int32_t v) {
    velum_value_t val;
    memset(&val, 0, sizeof val);
    val.i = v;
    API()->set_value(c, id, &val);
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

/* A SEGMENTED control whose options do not fit as pills degrades to a select. */
static const char *const k_seg_short[] = { "30", "40", "60", "90", "120" };
static const char *const k_seg_long[] = { "Balanced (40 fps)", "Performance (unlocked)",
                                          "Battery saver" };
static const char *const k_seg_long_zh[] = { "均衡（40 帧）", "性能优先（解锁帧率）", "省电" };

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

/* Overlay check gutter + explicit paging footer + mode-aware hints. */
static const char *const k_ov_five[] = { "One", "Two", "Three", "Four", "Five" };
static const char *const k_ov_nine[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };

static void test_overlay_gutter_and_pager(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    /* A PAGED_LIST opened on a non-first page. */
    memset(it, 0, sizeof it);
    item(&it[0], "cheat", "Cheat", VELUM_ITEM_PAGED_LIST);
    it[0].options = k_ov_five; it[0].option_count = 5; it[0].page_size = 3; it[0].value.i = 4;

    velum_context_t *c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1, "A must open the paged list overlay");
    CHECK(c->overlay_page == 1, "the overlay must open on the current value's page, page=%d",
          c->overlay_page);
    advance_ms(c, 500);   /* the enter spring settles in ~340 ms; glyphs and arrows are at rest */
    render_null(c, 2400, 1080);

    const velum_cmd_t *counter = find_text_cmd(c, "2 / 2", 2);
    const velum_cmd_t *larr = find_text_cmd(c, "\xE2\x80\xB9", 2);
    const velum_cmd_t *rarr = find_text_cmd(c, "\xE2\x80\xBA", 2);
    const velum_cmd_t *check = find_text_cmd(c, "\xE2\x9C\x93", 1);
    CHECK(counter != NULL, "a multi-page overlay must show ‹ page / pages ›");
    CHECK(larr != NULL && rarr != NULL, "the pager must have both arrows");
    CHECK(check != NULL, "the current option must carry a check");
    CHECK(find_text_cmd(c, "← / →  Page", 2) != NULL,
          "a multi-page overlay must name the paging input");
    CHECK(find_text_cmd(c, "X  Reset", 2) == NULL,
          "an overlay must not advertise actions that do nothing");
    CHECK(find_text_cmd(c, "A  Select", 2) != NULL, "an overlay still advertises select");

    if (counter && larr && rarr && check) {
        float s = c->ui_scale;
        float padx = c->theme.pad_x * s;
        float check_size = c->theme.type_body * s;
        float check_w = velum_text_estimate("\xE2\x9C\x93", check_size);
        CHECK(fabsf(check->x - (c->panel_x + c->panel_w - padx - check_w)) < 0.5f,
              "the check must sit one pad inside the border (x=%.2f)", check->x);
        float distance = (c->panel_x + c->panel_w) - (check->x + check->max_w);
        CHECK(distance >= padx - 0.01f,
              "the check must keep at least pad_x from the border, got %.2f", distance);

        const velum_cmd_t *five = find_last_text_cmd(c, "Five", 1);
        CHECK(five != NULL, "the current option text must be drawn");
        if (five)
            CHECK(fabsf((five->x + five->max_w) - (check->x - 8.0f * s)) < 0.5f,
                  "the option column must stop short of the check gutter (% .2f vs %.2f)",
                  five->x + five->max_w, check->x - 8.0f * s);

        CHECK(color_is(larr->fill, c->theme.accent),
              "a non-first page must light the previous arrow");
        CHECK(color_is(rarr->fill, c->theme.text_disabled),
              "the last page must dim the next arrow");
    }

    /* The pager arrows and the overlay rows are hit zones from the same rects. */
    const velum_zone_t *pp = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_PREV, -1, 0);
    const velum_zone_t *pn = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_PAGER_NEXT, -1, 1);
    const velum_zone_t *orow = find_zone(c, VELUM_SURFACE_OVERLAY, VELUM_ZONE_OVERLAY_ROW, -1, 4);
    CHECK(pp && pn && orow, "the paged overlay must expose pager and row zones");
    if (pp && pn) {
        velum_hit_t h = velum_hit_test(c, pp->x + pp->w * 0.5f, pp->y + pp->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_OVERLAY && h.part == VELUM_ZONE_PAGER_PREV,
              "the previous pager arrow must hit PAGER_PREV");
        h = velum_hit_test(c, pn->x + pn->w * 0.5f, pn->y + pn->h * 0.5f);
        CHECK(h.surface == VELUM_SURFACE_OVERLAY && h.part == VELUM_ZONE_PAGER_NEXT,
              "the next pager arrow must hit PAGER_NEXT");
    }

    /* L2/R2 page; the selection follows the page. */
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "L2 must page back to the first page");
    advance_ms(c, 500);   /* let the page transition settle before reading its colours */
    render_null(c, 2400, 1080);
    larr = find_text_cmd(c, "\xE2\x80\xB9", 2);
    rarr = find_text_cmd(c, "\xE2\x80\xBA", 2);
    CHECK(find_text_cmd(c, "1 / 2", 2) != NULL, "the footer must follow the page");
    CHECK(larr && color_is(larr->fill, c->theme.text_disabled),
          "the first page must dim the previous arrow");
    CHECK(rarr && color_is(rarr->fill, c->theme.accent),
          "a non-last page must light the next arrow");

    /* Left/Right page exactly like L2/R2; the selection lands on the page's first row. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "right must page forward and select the page's first row (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3,
          "right at the last page must clamp");
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0,
          "left must page back and select the first row (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0,
          "left at the first page must clamp");

    /* L2/R2 still page. */
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->overlay_page == 1 && c->overlay_sel == 3, "R2 must still page forward");
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->overlay_page == 0 && c->overlay_sel == 0, "L2 must still page back");

    /* Down past the page's last row moves the page with it. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 2 && c->overlay_page == 0, "the selection must stay on page 0");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 3 && c->overlay_page == 1,
          "down past the page edge must page forward (sel=%d page=%d)",
          c->overlay_sel, c->overlay_page);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 2", 2) != NULL, "the footer must show the new page");
    API()->destroy(c);

    /* A five-option DROPDOWN is one page: no footer, no paging hint, check gutter still there. */
    memset(it, 0, sizeof it);
    item(&it[0], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[0].options = k_ov_five; it[0].option_count = 5; it[0].value.i = 2;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    render_null(c, 2400, 1080);
    CHECK(c->overlay == 1, "A must open the dropdown overlay");
    CHECK(find_text_cmd(c, "1 / 1", 2) == NULL, "a single-page overlay must not show a counter");
    CHECK(find_text_cmd(c, "\xE2\x80\xB9", 2) == NULL, "a single-page overlay must not show arrows");
    CHECK(find_text_cmd(c, "← / →  Page", 2) == NULL,
          "a single-page overlay must not advertise paging");
    CHECK(find_text_cmd(c, "\xE2\x9C\x93", 1) != NULL, "the check must still be drawn");
    API()->destroy(c);

    /* Nine DROPDOWN options auto-page and therefore get the same explicit footer. */
    memset(it, 0, sizeof it);
    item(&it[0], "lang", "Language", VELUM_ITEM_DROPDOWN);
    it[0].options = k_ov_nine; it[0].option_count = 9; it[0].value.i = 7;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay_page == 0, "an auto-paged dropdown must open on page 0");
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "1 / 2", 2) != NULL,
          "an auto-paged dropdown must show the same footer as a PAGED_LIST");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->overlay_sel == 8 && c->overlay_page == 1,
          "down must page the auto-paged dropdown (sel=%d page=%d)", c->overlay_sel,
          c->overlay_page);
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "2 / 2", 2) != NULL, "the dropdown footer must advance");
    API()->destroy(c);

    /* The modal advertises only select/back. */
    memset(it, 0, sizeof it);
    item(&it[0], "wipe", "Wipe", VELUM_ITEM_ROW);
    it[0].confirm_title = "Wipe?";
    it[0].confirm_destructive = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_CARD_CENTER);
    render_null(c, 2400, 1080);
    c->item = 0;
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 2, "A must push the confirm modal");
    render_null(c, 2400, 1080);
    CHECK(find_text_cmd(c, "A  Select", 2) != NULL, "the modal advertises select");
    CHECK(find_text_cmd(c, "B  Back", 2) != NULL, "the modal advertises back");
    CHECK(find_text_cmd(c, "X  Reset", 2) == NULL, "the modal must not advertise reset");
    CHECK(find_text_cmd(c, "L1 / R1  Category", 2) == NULL,
          "the modal must not advertise category");
    API()->destroy(c);
}

/* List-backed values are explicit steppers: ‹ value › ▾ on the focused row, value ▾ otherwise.
 * The arrow slots never collapse, so the value column does not move. */
static const char *const k_step_opts[] = { "Alpha", "Bravo", "Charlie", "Delta", "Echo" };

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

/* The focused list-backed current value scrolls after the same dwell; every focus/value/page
 * change restarts it, and an overlay takes over. */
static const char *const k_row_long[] = {
    "A very long current value that cannot fit inside the stepper value column",
    "Another very long current value that also cannot fit the stepper column",
    "Short"
};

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

/* Create, replace and destroy a context carrying every owned kind of schema data: item strings,
 * option arrays, action buttons, page headers and a host font path. Leaks here would show up as
 * unbounded growth in a host that swaps language or pages at runtime; the ASan build of this
 * suite is what proves the teardown, this test proves it also stays coherent. */
static void test_schema_lifecycle_cleanup(void) {
    static const char *const k_a[] = { "Alpha", "Bravo", "Charlie" };
    static const char *const k_b[] = { "One", "Two" };
    static velum_action_btn_t btns[2];
    static velum_item_t items[3];
    static velum_page_t pages[2];
    static velum_schema_t sc;

    memset(btns, 0, sizeof btns);
    for (int32_t b = 0; b < 2; ++b) {
        btns[b].struct_size = (uint32_t)sizeof btns[b];
        btns[b].id = b == 0 ? "act_a" : "act_b";
        btns[b].label = b == 0 ? "Apply" : "Discard";
        btns[b].confirm_title = b == 1 ? "Discard changes?" : NULL;
        btns[b].confirm_body = b == 1 ? "Every edit is lost." : NULL;
    }

    memset(items, 0, sizeof items);
    item(&items[0], "opt", "Option", VELUM_ITEM_DROPDOWN);
    items[0].options = k_a; items[0].option_count = 3;
    item(&items[1], "bar", "Actions", VELUM_ITEM_ACTION_BAR);
    items[1].actions = btns; items[1].action_count = 2;
    item(&items[2], "opt2", "Other", VELUM_ITEM_PAGED_LIST);
    items[2].options = k_b; items[2].option_count = 2; items[2].page_size = 1;

    memset(pages, 0, sizeof pages);
    pages[0].struct_size = (uint32_t)sizeof pages[0];
    pages[0].id = "alpha"; pages[0].title = "Alpha"; pages[0].glyph = "A";
    pages[0].items = &items[0]; pages[0].item_count = 2;
    pages[1].struct_size = (uint32_t)sizeof pages[1];
    pages[1].id = "beta"; pages[1].title = "Beta"; pages[1].glyph = "B";
    pages[1].items = &items[2]; pages[1].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "Lifecycle";
    sc.subtitle = "owned copies";
    sc.pages = pages; sc.page_count = 2;

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.font_path = "/nonexistent/velum-lifecycle.ttf";
    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "a config with a font path must still create a context");
    if (!c) return;
    CHECK(c->font_path != NULL && strcmp(c->font_path, cfg.font_path) == 0,
          "the host font path must be copied into the context");

    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    CHECK(c->page_count == 2 && c->item_total == 3,
          "the full schema must copy every page and item (%u pages, %u items)",
          c->page_count, c->item_total);
    CHECK(c->items[0].options != k_a && c->items[0].options[0] != k_a[0],
          "option strings must be owned copies, not the host's pointers");
    CHECK(c->items[1].actions != NULL && c->items[1].action_count == 2,
          "action buttons must survive the copy");
    CHECK(c->items[1].actions[1].confirm_title != NULL,
          "a per-button confirmation must survive the copy");
    CHECK(c->pages[0].id != pages[0].id && strcmp(c->pages[0].id, "alpha") == 0,
          "a page id must be an owned copy");

    /* Replacing the schema releases the whole previous copy and takes the new one. */
    API()->set_schema(c, &sc);
    CHECK(c->item_total == 3 && c->page_count == 2, "a schema swap must rebuild the copy");

    /* Replacing one page in place shifts the flat item array and keeps the other page. */
    API()->set_page(c, "beta", &pages[1]);
    CHECK(c->item_total == 3, "a page swap must keep the total item count");
    CHECK(c->pages[1].id != pages[1].id && strcmp(c->pages[1].id, "beta") == 0,
          "the replaced page must own its id");

    /* A patch only touches the named row. */
    API()->set_item_state(c, "opt", 1, "paused");
    CHECK(c->items[0].disabled == 1, "set_item_state must patch the row");

    API()->destroy(c);
}

static void test_select_stepper(void) {
    static velum_item_t it[4];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    item(&it[0], "toggle", "Toggle", VELUM_ITEM_SWITCH);
    item(&it[1], "filter", "Filter", VELUM_ITEM_DROPDOWN);
    it[1].options = k_step_opts; it[1].option_count = 5; it[1].value.i = 2;
    item(&it[2], "cheat", "Cheat", VELUM_ITEM_PAGED_LIST);
    it[2].options = k_step_opts; it[2].option_count = 5; it[2].page_size = 3;
    it[2].value.i = 1;
    item(&it[3], "mode", "Mode", VELUM_ITEM_SEGMENTED);
    it[3].options = k_seg_long; it[3].option_count = 3; it[3].value.i = 1;

    velum_context_t *c = make_single_item_ctx(it, 4, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);

    float s = c->ui_scale;
    float vx = 0.0f, vw = 0.0f;
    int32_t r = row_of_item(c, 1);
    CHECK(r >= 0, "the dropdown row must be laid out");
    if (r >= 0) stepper_geometry(c, 1, s, &vx, &vw);

    float body_px = c->theme.type_body * s;
    float title_px = c->theme.type_title * s;

    /* Unfocused: value + ▾, no step arrows; the value sits in the permanent slot. */
    const velum_cmd_t *val = find_text_cmd(c, "Charlie", 1);
    const velum_cmd_t *chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);   /* ▾ */
    CHECK(val != NULL && chev != NULL, "an unfocused list value must show its value and ▾");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL,
          "an unfocused row must not show step arrows");
    if (val && r >= 0) {
        CHECK(fabsf(val->x - vx) < 0.5f, "the value must start in the stepper slot (%.1f vs %.1f)",
              val->x, vx);
        CHECK(fabsf(val->max_w - vw) < 0.5f, "the value column is w - 60 dp (%.1f vs %.1f)",
              val->max_w, vw);
        CHECK(fabsf(val->size - body_px) < 0.01f, "the value stays on the body tier");
        float cx0 = c->rows[r].x + 8.0f * s;
        float cw0 = c->rows[r].w - 16.0f * s;
        float rw = cw0 * 0.42f;
        if (rw > cw0 * 0.58f) rw = cw0 * 0.58f;
        if (rw > cw0 - 60.0f * s) rw = cw0 - 60.0f * s;
        CHECK(fabsf((cx0 + cw0 - rw) - (val->x - 20.0f * s)) < 0.5f,
              "list-backed rows must use a 42%% control column");
    }
    CHECK(chev && color_is(chev->fill, c->theme.text_secondary),
          "an unfocused ▾ uses one quiet ink: text_secondary");
    CHECK(chev && fabsf(chev->size - title_px) < 0.01f,
          "▾ must use the title tier (%.2f, want %.2f)", chev ? chev->size : -1.0f, title_px);
    float base_x = val ? val->x : -1.0f;
    float base_w = val ? val->max_w : -1.0f;

    /* Focused mid-value: both step arrows plus an accent list marker; same slot. */
    c->item = 1;
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Charlie", 1);
    const velum_cmd_t *larr = find_text_in_row(c, "\xE2\x80\xB9", 0, r);   /* ‹ */
    const velum_cmd_t *rarr = find_text_in_row(c, "\xE2\x80\xBA", 0, r);   /* › */
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(larr && rarr, "a focused mid-value row must show ‹ ›");
    CHECK(chev != NULL, "the list marker must stay visible on the focused row");
    CHECK(chev && color_is(chev->fill, c->theme.accent),
          "the focused list marker is accent, not hidden");
    CHECK(chev && fabsf(chev->size - title_px) < 0.01f,
          "the focused ▾ keeps the title tier (%.2f, want %.2f)", chev ? chev->size : -1.0f,
          title_px);
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "focus must not move or resize the value column");
    CHECK(larr && color_is(larr->fill, c->theme.accent), "step arrows are accent when focused");
    CHECK(larr && fabsf(larr->size - title_px) < 0.01f,
          "‹ must use the title tier (%.2f, want %.2f)", larr ? larr->size : -1.0f, title_px);
    CHECK(rarr && fabsf(rarr->size - title_px) < 0.01f,
          "› must use the title tier (%.2f, want %.2f)", rarr ? rarr->size : -1.0f, title_px);

    /* First value: ‹ hidden, › present, slot kept. */
    set_i(c, "filter", 0);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Alpha", 1);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL, "no previous arrow at the first option");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, r) != NULL, "a next arrow remains at the first option");
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "the value column must not shift at the first option");

    /* Last value: › hidden, ‹ present, slot kept. */
    set_i(c, "filter", 4);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Echo", 1);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) != NULL, "a previous arrow remains at the last option");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL, "no next arrow at the last option");
    CHECK(val && fabsf(val->x - base_x) < 0.01f && fabsf(val->max_w - base_w) < 0.01f,
          "the value column must not shift at the last option");

    /* Disabled focused: value, arrows and marker use the disabled ink. */
    set_i(c, "filter", 2);
    c->items[1].disabled = 1;
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Charlie", 1);
    larr = find_text_in_row(c, "\xE2\x80\xB9", 0, r);
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(val && color_is(val->fill, c->theme.text_disabled), "a disabled value is dimmed");
    CHECK(larr && color_is(larr->fill, c->theme.text_disabled), "disabled step arrows are dimmed");
    CHECK(chev && color_is(chev->fill, c->theme.text_disabled),
          "a focused disabled row keeps ▾ in the disabled ink");

    /* Disabled unfocused: the marker is still present, in the disabled ink. */
    c->item = 0;
    render_null(c, 1920, 1080);
    chev = find_text_in_row(c, "\xE2\x96\xBE", 0, r);
    CHECK(chev && color_is(chev->fill, c->theme.text_disabled),
          "an unfocused disabled ▾ uses the disabled ink");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r) == NULL,
          "a disabled unfocused row still shows no step arrows");
    c->items[1].disabled = 0;

    /* L/R still step; A still opens the full list on the current page/value. */
    c->item = 1;
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[1].value.i == 3, "right must step the dropdown, got %d", c->items[1].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[1].value.i == 2, "left must step back, got %d", c->items[1].value.i);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1 && c->overlay_sel == 2,
          "A must open the full list on the current value (overlay=%d sel=%d)",
          c->overlay, c->overlay_sel);
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == 0, "B must close the list");

    /* PAGED_LIST uses the same stepper. */
    c->item = 2;
    render_null(c, 1920, 1080);
    int32_t rp = row_of_item(c, 2);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, rp),
          "a focused PAGED_LIST row must show ‹ ›");
    CHECK(find_text_in_row(c, "\xE2\x96\xBE", 0, rp) &&
          color_is(find_text_in_row(c, "\xE2\x96\xBE", 0, rp)->fill, c->theme.accent),
          "a focused PAGED_LIST row must keep an accent ▾");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[2].value.i == 2, "the PAGED_LIST stepper must step in place");
    set_i(c, "cheat", 0);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) == NULL, "no previous arrow on a PAGED_LIST first row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rp) != NULL, "a PAGED_LIST next arrow remains at the first row");
    set_i(c, "cheat", 4);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rp) != NULL, "a PAGED_LIST previous arrow remains at the last row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rp) == NULL, "no next arrow on a PAGED_LIST last row");
    set_i(c, "cheat", 1);

    /* A collapsed SEGMENTED row uses the same stepper. */
    c->item = 3;
    render_null(c, 1920, 1080);
    int32_t rm = row_of_item(c, 3);
    CHECK(rm >= 0 && c->rows[rm].select_form == 1, "the long segmented row must be a select");
    CHECK(find_text_cmd(c, "Performance (unlocked)", 1) != NULL,
          "the collapsed row must show its current value");
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, rm),
          "a collapsed SEGMENTED row must show ‹ ›");
    CHECK(find_text_in_row(c, "\xE2\x96\xBE", 0, rm) &&
          color_is(find_text_in_row(c, "\xE2\x96\xBE", 0, rm)->fill, c->theme.accent),
          "a focused collapsed SEGMENTED row must keep an accent ▾");
    set_i(c, "mode", 0);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) == NULL, "no previous arrow on a segmented first row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rm) != NULL, "a segmented next arrow remains at the first row");
    set_i(c, "mode", 2);
    render_null(c, 1920, 1080);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, rm) != NULL, "a segmented previous arrow remains at the last row");
    CHECK(find_text_in_row(c, "\xE2\x80\xBA", 0, rm) == NULL, "no next arrow on a segmented last row");
    set_i(c, "mode", 1);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == 1 && c->overlay_sel == 1,
          "A must open the collapsed segmented list");
    pad(c, VELUM_BTN_B); pad(c, 0);

    API()->destroy(c);

    /* A single option has nothing to step or open: only the value. */
    static const char *const k_one[] = { "Solo" };
    memset(it, 0, sizeof it);
    item(&it[0], "only", "Only", VELUM_ITEM_DROPDOWN);
    it[0].options = k_one; it[0].option_count = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    int32_t r1 = row_of_item(c, 0);
    CHECK(find_text_in_row(c, "\xE2\x80\xB9", 0, r1) == NULL &&
          find_text_in_row(c, "\xE2\x80\xBA", 0, r1) == NULL &&
          find_text_in_row(c, "\xE2\x96\xBE", 0, r1) == NULL,
          "a single-option value must draw neither arrows nor ▾");
    val = find_text_cmd(c, "Solo", 1);
    CHECK(val != NULL, "the single option must be drawn");
    API()->destroy(c);

    /* The approved 42% control column plus 60 dp of slots leaves the real filter value intact;
     * the CJK sample is verified by the snapshots because the headless estimator overestimates
     * CJK advance widths. */
    static const char *const k_fsr[] = { "Nearest", "Bilinear", "Bicubic (FSR)", "Lanczos",
                                         "SGSR 1.0" };
    memset(it, 0, sizeof it);
    item(&it[0], "filter", "Scaling Filter", VELUM_ITEM_DROPDOWN);
    it[0].options = k_fsr; it[0].option_count = 5; it[0].value.i = 2;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, "Bicubic (FSR)", 1);
    CHECK(val != NULL, "the filter value must be drawn");
    if (val) {
        float fx = 0.0f, fw = 0.0f;
        stepper_geometry(c, 0, c->ui_scale, &fx, &fw);
        CHECK(fabsf(val->max_w - fw) < 0.5f, "the filter value must use the 42%% value column");
        CHECK(velum_text_estimate("Bicubic (FSR)", c->theme.type_body * c->ui_scale) <=
                  val->max_w + 0.01f,
              "the 42%% column must leave 'Bicubic (FSR)' intact (%.1f <= %.1f)",
              velum_text_estimate("Bicubic (FSR)", c->theme.type_body * c->ui_scale),
              val->max_w);
    }
    API()->destroy(c);

    /* A long option is ellipsised inside the stepper; the type size does not shrink. */
    static const char *const k_long[] = { "Short",
        "This option is far too long for the stepper value column" };
    memset(it, 0, sizeof it);
    item(&it[0], "long", "Long", VELUM_ITEM_DROPDOWN);
    it[0].options = k_long; it[0].option_count = 2; it[0].value.i = 1;
    c = make_single_item_ctx(it, 1, pg, &sc, VELUM_LAYOUT_DRAWER_LEFT);
    render_null(c, 1920, 1080);
    val = find_text_cmd(c, k_long[1], 1);
    CHECK(val != NULL, "the long value must be emitted");
    if (val) {
        float lx = 0.0f, lw = 0.0f;
        stepper_geometry(c, 0, c->ui_scale, &lx, &lw);
        CHECK(fabsf(val->max_w - lw) < 0.5f,
              "the long value must be capped at the value column (%.1f vs %.1f)", val->max_w, lw);
        CHECK(fabsf(val->size - c->theme.type_body * c->ui_scale) < 0.01f,
              "the value must keep its type size instead of shrinking");
        CHECK(velum_text_estimate(val->text, val->size) > val->max_w,
              "the long value must actually overflow and be ellipsised");
    }
    API()->destroy(c);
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

static void test_contrast_on_composited_panel(void) {
    const velum_theme_preset_t presets[3] = { VELUM_THEME_CONSOLE_OBSIDIAN,
                                              VELUM_THEME_HORIZON_SLATE,
                                              VELUM_THEME_PARCHMENT };
    const char *names[3] = { "obsidian", "slate", "parchment" };

    for (int i = 0; i < 3; ++i) {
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

/* A confirm body that cannot fit one line must be broken into several, and the modal must grow
 * to hold them. Without wrapping the text ran under the buttons. */

/* True when `s` is well-formed UTF-8: no truncated sequence, no stray continuation byte. */
static int utf8_well_formed(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int n;
        if (p[0] < 0x80u) { ++p; continue; }
        else if ((p[0] & 0xE0u) == 0xC0u) n = 2;
        else if ((p[0] & 0xF0u) == 0xE0u) n = 3;
        else if ((p[0] & 0xF8u) == 0xF0u) n = 4;
        else return 0;
        for (int i = 1; i < n; ++i)
            if (!p[i] || (p[i] & 0xC0u) != 0x80u) return 0;
        p += n;
    }
    return 1;
}

/* Copy `src` into `dst`, collapsing every whitespace run to one space and trimming the ends, so
 * a wrapped-and-rejoined paragraph can be compared with the original body. */
static void normalize_ws(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    int pending = 0;
    for (const char *p = src; *p; ++p) {
        int space = (*p == ' ' || *p == '\n' || *p == '\t');
        if (space) { pending = (o > 0); continue; }
        if (pending && o + 1 < cap) dst[o++] = ' ';
        pending = 0;
        if (o + 1 < cap) dst[o++] = *p;
    }
    if (o < cap) dst[o] = 0;
}

/* Tier-2 text runs drawn inside the modal rect: those are the wrapped body lines. */
typedef struct { int32_t idx[16]; int32_t n; } body_runs_t;

static void collect_body_runs(velum_context_t *c, body_runs_t *r) {
    r->n = 0;
    for (int32_t i = 0; i < c->cmd_n && r->n < 16; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT || k->tier != 2) continue;
        if (!k->text || !*k->text) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->x < c->panel_x || k->x > c->panel_x + c->panel_w) continue;
        r->idx[r->n++] = i;
    }
}

static void check_wrapped_body(velum_context_t *c, const char *body) {
    body_runs_t r;
    collect_body_runs(c, &r);
    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(r.n >= 2, "the long body must wrap onto several lines, got %d", r.n);
    if (r.n < 2) return;

    size_t joined_cap = strlen(body) + 16;
    char *joined = (char *)malloc(joined_cap);
    CHECK(joined != NULL, "out of memory");
    if (!joined) return;
    joined[0] = 0;

    float widest_allowed = 0.0f;
    for (int32_t i = 0; i < r.n; ++i) {
        const velum_cmd_t *k = &c->cmds[r.idx[i]];
        CHECK(utf8_well_formed(k->text), "body line %d is not well-formed UTF-8: %s", i, k->text);
        widest_allowed = k->max_w;
        if (i + 1 < r.n) {
            /* Every line but the last must fit the column; the last may overflow and is
             * ellipsised by the backend when drawn. */
            float w = velum_text_estimate(k->text, k->size);
            CHECK(w <= k->max_w + 0.5f, "body line %d is %.1f px wide, column is %.1f px", i, w,
                  k->max_w);
        }
        if (i > 0) {
            /* The breaker consumes the space at a break, so a latin line break is rejoined with
             * one; a CJK break has no space to restore. */
            const char *prev = c->cmds[r.idx[i - 1]].text;
            size_t plen = strlen(prev);
            if (plen > 0 && (unsigned char)prev[plen - 1] < 0x80u)
                strncat(joined, " ", joined_cap - strlen(joined) - 1);
        }
        strncat(joined, k->text, joined_cap - strlen(joined) - 1);
    }

    char *a = (char *)malloc(joined_cap);
    char *b = (char *)malloc(joined_cap);
    if (a && b) {
        normalize_ws(a, joined_cap, body);
        normalize_ws(b, joined_cap, joined);
        CHECK(strcmp(a, b) == 0, "the wrapped lines must reproduce the body:\n  want %s\n  got  %s",
              a, b);
    } else {
        CHECK(0, "out of memory");
    }
    free(a); free(b); free(joined);
    (void)widest_allowed;

    /* The body must stop above the button row, whatever the line count. */
    float body_bottom = 0.0f, button_top = 1e9f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->tier == 2 && k->y + k->size * 1.25f > body_bottom) body_bottom = k->y + k->size * 1.25f;
        if (k->tier == 1 && k->y < button_top) button_top = k->y;
    }
    CHECK(button_top > 1e8f || body_bottom <= button_top,
          "the body (bottom %.1f) must stay above the buttons (top %.1f)", body_bottom, button_top);
}

static void test_modal_body_wraps(void) {
    static velum_item_t body_items[1];
    static velum_page_t body_page[1];
    static velum_schema_t body_schema;

    memset(body_items, 0, sizeof body_items);
    body_items[0].struct_size = (uint32_t)sizeof body_items[0];
    body_items[0].id = "wipe";
    body_items[0].label = "Reset all settings";
    body_items[0].kind = VELUM_ITEM_ROW;
    body_items[0].focusable = 1;
    body_items[0].confirm_title = "Reset all settings?";
    body_items[0].confirm_body =
        "Every graphics, performance and gamepad setting will return to its default value. "
        "Imported cheat files are kept. This cannot be undone.";
    body_items[0].confirm_destructive = 1;

    memset(body_page, 0, sizeof body_page);
    body_page[0].struct_size = (uint32_t)sizeof body_page[0];
    body_page[0].id = "p";
    body_page[0].title = "System";
    body_page[0].items = body_items;
    body_page[0].item_count = 1;

    memset(&body_schema, 0, sizeof body_schema);
    body_schema.struct_size = (uint32_t)sizeof body_schema;
    body_schema.game_title = "G";
    body_schema.pages = body_page;
    body_schema.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &body_schema);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_A);          /* ROW with a confirm opens the modal */
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    check_wrapped_body(c, body_items[0].confirm_body);

    API()->destroy(c);
}

/* Chinese has no spaces at all: the breaker must fall back to CJK boundaries. */
static void test_modal_body_wraps_cjk(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "重置所有设置";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].focusable = 1;
    it[0].confirm_title = "重置所有设置？";
    it[0].confirm_body =
        "所有画质、性能与手柄设置都将恢复为默认值，已导入的金手指文件会保留，此操作无法撤销。";
    it[0].confirm_destructive = 1;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "系统";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    check_wrapped_body(c, it[0].confirm_body);

    API()->destroy(c);
}

/* A theme with a short modal must grow to fit the body rather than let it slide under the
 * buttons. */
static void test_modal_grows_for_body(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "Reset all settings";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].focusable = 1;
    it[0].confirm_title = "Reset all settings?";
    it[0].confirm_body =
        "Every graphics, performance and gamepad setting will return to its default value. "
        "Imported cheat files are kept. This cannot be undone.";

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "System";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_theme_t th;
    memset(&th, 0, sizeof th);
    th.struct_size = (uint32_t)sizeof th;
    th.modal_h = 120.0f;          /* far too short for three caption lines */

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &th;

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with a custom theme must succeed");
    if (!c) return;

    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(c->panel_h > c->theme.modal_h * c->ui_scale + 1.0f,
          "the modal must grow past modal_h (%.1f) for a wrapped body, got %.1f",
          c->theme.modal_h * c->ui_scale, c->panel_h);
    check_wrapped_body(c, it[0].confirm_body);

    API()->destroy(c);
}

/* A body longer than the 3-line clamp must stop at 3 lines, with the remainder handed over
 * whole so the backend can ellipsise it instead of spilling under the buttons. */
static void test_modal_body_clamps(void) {
    static velum_item_t it[1];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    const char *body =
        "Every graphics, performance and gamepad setting will return to its default value, "
        "including the resolution, the frame rate cap, the scaling filter and the menu blur "
        "strength. Imported cheat files are kept. Custom per-game profiles are kept too. "
        "This cannot be undone, and there is no way to recover the previous values.";

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "wipe";
    it[0].label = "Reset all settings";
    it[0].kind = VELUM_ITEM_ROW;
    it[0].focusable = 1;
    it[0].confirm_title = "Reset all settings?";
    it[0].confirm_body = body;

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p";
    pg[0].title = "System";
    pg[0].items = it;
    pg[0].item_count = 1;

    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G";
    sc.pages = pg;
    sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);

    body_runs_t r;
    collect_body_runs(c, &r);
    CHECK(c->overlay == 2, "the confirm modal must be open, overlay=%d", c->overlay);
    CHECK(r.n == VELUM_PARAGRAPH_MAX_LINES, "the body must clamp to %d lines, got %d",
          VELUM_PARAGRAPH_MAX_LINES, r.n);
    if (r.n == VELUM_PARAGRAPH_MAX_LINES) {
        const velum_cmd_t *last = &c->cmds[r.idx[r.n - 1]];
        CHECK(velum_text_estimate(last->text, last->size) > last->max_w,
              "the clamped last line must overflow so the backend ellipsises it (%.1f <= %.1f)",
              velum_text_estimate(last->text, last->size), last->max_w);
        CHECK(strstr(last->text, "\n") == NULL, "a drawn line must not contain a newline");
    }

    /* Still clear of the buttons. */
    float bottom = 0.0f, top = 1e9f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_TEXT) continue;
        if (k->y < c->panel_y || k->y > c->panel_y + c->panel_h) continue;
        if (k->tier == 2 && k->y + k->size * 1.25f > bottom) bottom = k->y + k->size * 1.25f;
        if (k->tier == 1 && k->y < top) top = k->y;
    }
    CHECK(top > 1e8f || bottom <= top, "the clamped body (%.1f) must stay above the buttons (%.1f)",
          bottom, top);

    API()->destroy(c);
}

/* Switching the schema is how a host changes language; values the user already edited must
 * survive it, matched by item id. */
static void test_language_switch_keeps_values(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 400);

    velum_value_t v = { .i = 0, .f = 0.0f };
    v.i = 0;                                   /* fps default is 2 */
    API()->set_value(c, "fps", &v);
    v.i = 0;
    CHECK(API()->get_value(c, "fps", &v) && v.i == 0, "the value must be applied before the switch");
    CHECK(API()->is_modified(c, "fps"), "the edited value must read as modified");

    /* Same ids, different strings: a translation, not a different schema. */
    static velum_item_t tr[4];
    static velum_page_t tpage[2];
    static velum_schema_t sch;
    memcpy(tr, &g_items[0], sizeof tr);
    tr[2].label = "Bildwiederholungsrate";
    memcpy(tpage, g_pages, sizeof tpage);
    tpage[0].items = tr;
    memset(&sch, 0, sizeof sch);
    sch.struct_size = (uint32_t)sizeof sch;
    sch.game_title = "Testspiel";
    sch.pages = tpage;
    sch.page_count = 2;

    API()->set_schema(c, &sch);
    v.i = -1;
    CHECK(API()->get_value(c, "fps", &v) && v.i == 0,
          "the edited value must survive a language switch, got %d", v.i);
    CHECK(API()->is_modified(c, "fps"), "the row must still read as modified after the switch");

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

/* Chrome strings: defaults when unset, per-field override when set. */
static void test_chrome_strings(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "default cancel string");
    CHECK(strcmp(velum_str(c, VELUM_STR_COUNTER_FMT), "%d / %d") == 0, "default counter format");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_PAGE), "← / →  Page") == 0, "default page hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "default detail hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0, "default jump hint");
    CHECK(strcmp(velum_str(c, VELUM_STR_INFO_CLOSE), "Close") == 0, "default info close label");
    CHECK(strcmp(velum_str(c, VELUM_STR_INFO_SCROLL), "↑ / ↓  Scroll") == 0,
          "default info scroll hint");
    API()->destroy(c);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    VELUM_INIT_STRUCT(&cfg.strings);
    cfg.strings.cancel = "取消";
    cfg.strings.settings_title = "设置";
    cfg.strings.hint_page = "翻页";
    cfg.strings.hint_detail = "说明";
    cfg.strings.info_close = "关闭";
    /* Everything else left NULL must fall back individually, not wholesale. */

    velum_context_t *z = API()->create(&cfg);
    CHECK(z != NULL, "create with partial strings must succeed");
    if (!z) return;
    CHECK(strcmp(velum_str(z, VELUM_STR_CANCEL), "取消") == 0, "an overridden string is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_SETTINGS), "设置") == 0, "a second override is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_CONFIRM), "Confirm") == 0,
          "an unset string keeps its default, got %s", velum_str(z, VELUM_STR_CONFIRM));
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_PAGE), "翻页") == 0,
          "a per-field hint_page override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_DETAIL), "说明") == 0,
          "a per-field hint_detail override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_INFO_CLOSE), "关闭") == 0,
          "a per-field info_close override must be used");
    CHECK(strcmp(velum_str(z, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0,
          "an unset hint_section keeps its default, got %s", velum_str(z, VELUM_STR_HINT_SECTION));
    API()->destroy(z);
}

/* Gamepad type selects chrome labels only. GENERIC keeps the historical strings and every
 * face-button family uses position semantics (bottom confirm, right back, left reset). */
static void test_gamepad_type_labels(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "GENERIC select keeps the existing default");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "B  Back") == 0, "GENERIC back");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "X  Reset") == 0, "GENERIC reset");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L1 / R1  Category") == 0,
          "GENERIC category");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_PAGE), "← / →  Page") == 0, "GENERIC page");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "GENERIC detail");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0, "GENERIC jump");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_XBOX);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0, "XBOX select");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "X  Reset") == 0, "XBOX reset");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "LB / RB  Category") == 0,
          "XBOX category labels the bumpers");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0, "XBOX detail is Y");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "LT / RT  Jump") == 0,
          "XBOX jump labels the analog triggers");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "✕  Select") == 0, "PS select is cross");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "○  Back") == 0, "PS back is circle");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "□  Reset") == 0, "PS reset is square");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L1 / R1  Category") == 0, "PS category");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "△  Details") == 0,
          "PS detail is triangle");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "L2 / R2  Jump") == 0,
          "PS jump keeps the L2 / R2 labels");
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0,
          "non-hint strings are unchanged by the type");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "B  Select") == 0,
          "Switch confirm is the bottom physical B");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "A  Back") == 0,
          "Switch back is the right physical A");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "Y  Reset") == 0,
          "Switch reset is the left physical Y");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_CATEGORY), "L / R  Category") == 0,
          "Switch category labels the shoulders");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "X  Details") == 0,
          "Switch detail is the left physical X");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SECTION), "ZL / ZR  Jump") == 0,
          "Switch jump labels ZL / ZR");

    /* An unknown type is GENERIC, not a crash and not a leftover value. */
    API()->set_gamepad_type(c, (velum_gamepad_type_t)99);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "an out-of-range type falls back to GENERIC");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_DETAIL), "Y  Details") == 0,
          "the detail hint follows the same fallback");
    API()->destroy(c);
}

/* A type or string swap while the menu is open keeps page, focus, overlay and lifecycle, and
 * asks for exactly one repaint even when every spring is at rest. */
static void test_gamepad_type_preserves_state(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 600);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_DOWN);
    pad(c, 0);
    pad(c, VELUM_BTN_A);   /* open the Filter dropdown */
    pad(c, 0);
    advance_ms(c, 650);   /* three focus moves plus the overlay enter must settle */
    render_null(c, 1920, 1080);
    CHECK(c->overlay == 1, "the dropdown must be open before the swap, overlay=%d", c->overlay);

    int32_t page = c->page, item = c->item, sel = c->overlay_sel;
    velum_lifecycle_t st = API()->lifecycle(c);
    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(c->page == page && c->item == item && c->overlay_sel == sel,
          "a type swap must preserve page/focus/overlay selection");
    CHECK(API()->lifecycle(c) == st, "a type swap must not change the lifecycle");

    int32_t frames = 0;
    for (int i = 0; i < 4; ++i)
        frames += API()->want_frame(c, g_now) ? 1 : 0;
    CHECK(frames == 1, "a type swap must request exactly one extra frame, got %d", frames);

    /* The same setter value is a no-op: no frame is requested. */
    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(API()->want_frame(c, g_now) == 0, "setting the same type must not dirty the chrome");

    /* set_strings follows the same contract: state survives and one frame is requested. */
    velum_strings_t s;
    VELUM_INIT_STRUCT(&s);
    s.cancel = "Zurück";
    API()->set_strings(c, &s);
    CHECK(c->page == page && c->item == item && c->overlay_sel == sel,
          "a string swap must preserve page/focus/overlay selection");
    CHECK(API()->want_frame(c, g_now) == 1 && API()->want_frame(c, g_now) == 0,
          "a string swap must request exactly one frame");

    API()->destroy(c);
}

/* Host strings win field by field; a NULL field falls back to the family default, and an
 * incomplete strings struct is ignored entirely instead of hiding the family labels. */
static void test_gamepad_strings_priority(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    VELUM_INIT_STRUCT(&cfg.strings);
    cfg.strings.cancel = "取消";
    cfg.strings.hint_select = "Enter  选择";   /* host wins over the type default */
    cfg.strings.hint_back = NULL;              /* NULL falls back to the type default */

    velum_context_t *c = API()->create(&cfg);
    CHECK(c != NULL, "create with partial strings must succeed");
    if (!c) return;

    API()->set_gamepad_type(c, VELUM_GAMEPAD_SWITCH);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "Enter  选择") == 0,
          "a provided hint wins over the family default");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_BACK), "A  Back") == 0,
          "a NULL hint falls back to the family default, got %s",
          velum_str(c, VELUM_STR_HINT_BACK));
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0, "a non-hint override survives");

    /* A full replacement, then NULL restores the built-in type default. */
    velum_strings_t s;
    VELUM_INIT_STRUCT(&s);
    s.cancel = "Abbrechen";
    s.hint_reset = "Zurücksetzen";
    API()->set_strings(c, &s);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Abbrechen") == 0, "set_strings overrides");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_RESET), "Zurücksetzen") == 0,
          "set_strings replaces the whole struct, so the host field wins");
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "B  Select") == 0,
          "a field dropped by set_strings falls back to the family default");
    API()->set_strings(c, NULL);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0,
          "set_strings(NULL) restores the built-in defaults");
    API()->set_gamepad_type(c, VELUM_GAMEPAD_XBOX);
    CHECK(strcmp(velum_str(c, VELUM_STR_HINT_SELECT), "A  Select") == 0,
          "and the restored chrome still follows the current family");
    API()->destroy(c);

    /* An old host: struct_size below the current struct. Its fields must not be read and the
     * family default must still be reachable. */
    velum_config_t old;
    VELUM_INIT_STRUCT(&old);
    old.backend = VELUM_BACKEND_NULL;
    old.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    memset(&old.strings, 0, sizeof old.strings);
    old.strings.struct_size = (uint32_t)offsetof(velum_strings_t, hint_back);
    old.strings.cancel = "legacy";
    velum_context_t *o = API()->create(&old);
    CHECK(o != NULL, "create with an old strings struct must succeed");
    if (!o) return;
    API()->set_gamepad_type(o, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(strcmp(velum_str(o, VELUM_STR_CANCEL), "Cancel") == 0,
          "an incomplete strings struct must be ignored, not partially read");
    CHECK(strcmp(velum_str(o, VELUM_STR_HINT_SELECT), "✕  Select") == 0,
          "an old host still gets the family labels");
    API()->destroy(o);
}

/* Every public descriptor is copied with struct_size: a host built against an older header must
 * never have bytes past its declared end read, and everything it did not declare must fall back
 * to the built-in value. Each case poisons the truncated tail so a stray read would be visible. */
static void test_abi_short_structs(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c != NULL, "create for the ABI cases");
    if (!c) return;

    /* 1. A strings struct that ends before the controller-test chrome keeps `cancel` and falls
     * back for the field past its end. */
    velum_strings_t s;
    memset(&s, 0, sizeof s);
    s.struct_size = (uint32_t)offsetof(velum_strings_t, padtest_title);
    s.cancel = "取消";
    s.padtest_title = "OOB";
    API()->set_strings(c, &s);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "取消") == 0,
          "a declared string must survive, got %s", velum_str(c, VELUM_STR_CANCEL));
    CHECK(strcmp(velum_str(c, VELUM_STR_PADTEST_TITLE), "Controller Test") == 0,
          "a field past struct_size must fall back, got %s",
          velum_str(c, VELUM_STR_PADTEST_TITLE));
    API()->destroy(c);

    /* 1b. A strings struct that ends exactly at the detail chrome keeps everything before it and
     * falls back for both the detail hint and the info-modal labels. */
    memset(&s, 0, sizeof s);
    s.struct_size = (uint32_t)offsetof(velum_strings_t, hint_detail);
    s.hint_section = "OOB";
    s.info_close = "OOB";
    s.hint_page = "Seite";
    velum_context_t *sd = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_strings(sd, &s);
    CHECK(strcmp(velum_str(sd, VELUM_STR_HINT_PAGE), "Seite") == 0,
          "a declared string before the cut must survive, got %s",
          velum_str(sd, VELUM_STR_HINT_PAGE));
    CHECK(strcmp(velum_str(sd, VELUM_STR_HINT_DETAIL), "Y  Details") == 0,
          "hint_detail past struct_size must fall back, got %s",
          velum_str(sd, VELUM_STR_HINT_DETAIL));
    CHECK(strcmp(velum_str(sd, VELUM_STR_INFO_CLOSE), "Close") == 0,
          "info_close past struct_size must fall back, got %s",
          velum_str(sd, VELUM_STR_INFO_CLOSE));
    API()->destroy(sd);

    /* 2a. A config that ends exactly at `strings` provides no chrome at all. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    VELUM_INIT_STRUCT(&cfg.strings);
    cfg.strings.cancel = "OOB";
    cfg.strings.hint_select = "OOB";
    cfg.struct_size = (uint32_t)offsetof(velum_config_t, strings);
    velum_context_t *a = API()->create(&cfg);
    CHECK(a != NULL, "create with a config ending at strings");
    if (a) {
        CHECK(strcmp(velum_str(a, VELUM_STR_CANCEL), "Cancel") == 0,
              "an undeclared strings block must fall back entirely");
        CHECK(strcmp(velum_str(a, VELUM_STR_HINT_SELECT), "A  Select") == 0,
              "and the family labels stay reachable");
        API()->destroy(a);
    }

    /* 2b. A config that ends inside `strings` keeps only the fields that fit. */
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    VELUM_INIT_STRUCT(&cfg.strings);
    cfg.strings.hint_select = "OK  Select";
    cfg.strings.cancel = "OOB";
    cfg.struct_size = (uint32_t)(offsetof(velum_config_t, strings) +
                                 offsetof(velum_strings_t, hint_back));
    velum_context_t *b = API()->create(&cfg);
    CHECK(b != NULL, "create with a config ending inside strings");
    if (b) {
        CHECK(strcmp(velum_str(b, VELUM_STR_HINT_SELECT), "OK  Select") == 0,
              "the field that fits must be used, got %s",
              velum_str(b, VELUM_STR_HINT_SELECT));
        CHECK(strcmp(velum_str(b, VELUM_STR_CANCEL), "Cancel") == 0,
              "a field past the declared end must fall back, got %s",
              velum_str(b, VELUM_STR_CANCEL));
        API()->destroy(b);
    }

    /* 3. A custom theme that ends before the controller-test tokens: the palette it did declare
     * is kept and every missing token is completed, never read as garbage. */
    velum_theme_t def;
    API()->theme_preset(&def, VELUM_THEME_CONSOLE_OBSIDIAN);

    velum_theme_t short_t = def;
    short_t.struct_size = (uint32_t)offsetof(velum_theme_t, padtest_w);
    short_t.accent = (velum_color_t){ 0.9f, 0.2f, 0.4f, 1.0f };
    short_t.padtest_w = 999.0f;
    short_t.padtest_h = 999.0f;
    short_t.padtest_exit_hold = 99.0f;

    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &short_t;
    velum_context_t *t = API()->create(&cfg);
    CHECK(t != NULL, "create with a short custom theme");
    if (t) {
        CHECK(t->theme.accent.r == 0.9f, "the declared accent must be kept, got %.2f",
              (double)t->theme.accent.r);
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_h == def.padtest_h &&
              t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "the truncated tokens must be completed, got %.1f/%.1f/%.2f",
              (double)t->theme.padtest_w, (double)t->theme.padtest_h,
              (double)t->theme.padtest_exit_hold);

        /* A runtime swap of the same shape completes the same way... */
        velum_theme_t other = def;
        other.struct_size = (uint32_t)offsetof(velum_theme_t, padtest_w);
        other.accent = (velum_color_t){ 0.1f, 0.2f, 0.9f, 1.0f };
        other.padtest_w = 999.0f;
        other.padtest_h = 999.0f;
        other.padtest_exit_hold = 99.0f;
        API()->set_theme(t, &other);
        CHECK(t->theme.accent.b == 0.9f, "set_theme must adopt the short theme's palette");
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_h == def.padtest_h &&
              t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "set_theme must complete the truncated tokens");

        /* ...and NULL goes back to the theme the host configured, still complete. */
        API()->set_theme(t, NULL);
        CHECK(t->theme.accent.r == 0.9f, "set_theme(NULL) restores the custom theme");
        CHECK(t->theme.padtest_w == def.padtest_w && t->theme.padtest_exit_hold == def.padtest_exit_hold,
              "the restored custom theme must still be complete");
        API()->destroy(t);
    }

    /* 3b. A theme that ends at the info-modal tokens: the three appended geometry values are
     * completed from the defaults, never read as garbage past the host's struct. */
    velum_theme_t info_t = def;
    info_t.struct_size = (uint32_t)offsetof(velum_theme_t, info_modal_w);
    info_t.accent = (velum_color_t){ 0.2f, 0.8f, 0.3f, 1.0f };
    info_t.info_modal_w = 9999.0f;
    info_t.info_modal_max_h = 9999.0f;
    info_t.section_h = 9999.0f;

    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CUSTOM;
    cfg.custom_theme = &info_t;
    velum_context_t *it2 = API()->create(&cfg);
    CHECK(it2 != NULL, "create with a theme that ends at the info tokens");
    if (it2) {
        CHECK(it2->theme.accent.g == 0.8f, "the declared palette must be kept");
        CHECK(it2->theme.info_modal_w == def.info_modal_w &&
              it2->theme.info_modal_max_h == def.info_modal_max_h &&
              it2->theme.section_h == def.section_h,
              "the info-modal tokens must be completed, got %.0f/%.0f/%.0f",
              (double)it2->theme.info_modal_w, (double)it2->theme.info_modal_max_h,
              (double)it2->theme.section_h);
        API()->destroy(it2);
    }

    /* 4. A pointer event that ends before `scroll_dy` is a no-op, not a huge scroll. */
    static velum_item_t rows[20];
    static velum_page_t rpage[1];
    static velum_schema_t rschema;
    static char rids[20][8], rlabels[20][16];
    for (int i = 0; i < 20; ++i) {
        snprintf(rids[i], sizeof rids[i], "r%d", i);
        snprintf(rlabels[i], sizeof rlabels[i], "Row %d", i);
        item(&rows[i], rids[i], rlabels[i], VELUM_ITEM_SWITCH);
    }
    memset(rpage, 0, sizeof rpage);
    rpage[0].struct_size = (uint32_t)sizeof rpage[0];
    rpage[0].id = "long"; rpage[0].title = "Long";
    rpage[0].items = rows; rpage[0].item_count = 20;
    memset(&rschema, 0, sizeof rschema);
    rschema.struct_size = (uint32_t)sizeof rschema;
    rschema.game_title = "G"; rschema.pages = rpage; rschema.page_count = 1;

    velum_context_t *p = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(p, &rschema);
    API()->open(p, g_now);
    advance_ms(p, 600);
    render_null(p, 1920, 1080);
    CHECK(p->scroll_max > 0.0f, "the pointer case needs a scrollable list");

    velum_pointer_t sp;
    memset(&sp, 0, sizeof sp);
    sp.struct_size = (uint32_t)offsetof(velum_pointer_t, scroll_dy);
    sp.kind = VELUM_POINTER_SCROLL;
    sp.x = 600.0f; sp.y = 300.0f;
    sp.scroll_dy = 99.0f;
    API()->submit_pointer(p, &sp, g_now);
    (void)API()->want_frame(p, g_now);
    CHECK(p->scroll_target == 0.0f && p->scroll_band == 0.0f,
          "an unscrollable descriptor must not scroll: target=%.2f band=%.2f",
          (double)p->scroll_target, (double)p->scroll_band);
    CHECK(!p->wheel_mode, "an undeclared scroll_dy must not start a wheel gesture");
    API()->destroy(p);

    /* 5. A schema item that ends before the appended confirm fields reads as "not provided". */
    static velum_item_t short_item;
    static velum_page_t ipage[1];
    static velum_schema_t ischema;
    memset(&short_item, 0, sizeof short_item);
    short_item.struct_size = (uint32_t)offsetof(velum_item_t, confirm_title);
    short_item.id = "only";
    short_item.label = "Only";
    short_item.kind = VELUM_ITEM_ROW;
    short_item.focusable = 1;
    short_item.confirm_title = "OOB";
    short_item.confirm_body = "OOB";
    memset(ipage, 0, sizeof ipage);
    ipage[0].struct_size = (uint32_t)sizeof ipage[0];
    ipage[0].id = "p"; ipage[0].title = "P";
    ipage[0].items = &short_item; ipage[0].item_count = 1;
    memset(&ischema, 0, sizeof ischema);
    ischema.struct_size = (uint32_t)sizeof ischema;
    ischema.game_title = "G"; ischema.pages = ipage; ischema.page_count = 1;

    velum_context_t *it = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(it, &ischema);
    CHECK(it->item_total == 1, "the short item must still be adopted");
    CHECK(it->items[0].confirm_title == NULL && it->items[0].confirm_body == NULL,
          "fields past a short item's struct_size must read as absent");
    CHECK(it->items[0].id && strcmp(it->items[0].id, "only") == 0,
          "the fields inside struct_size must be copied");
    API()->destroy(it);

    /* 6. An item that ends before the appended static presentation fields reads as "not
     * provided": a section style of 0 and no detail text, never garbage. */
    static velum_item_t static_item_short;
    static velum_page_t spage[1];
    static velum_schema_t sschema;
    memset(&static_item_short, 0, sizeof static_item_short);
    static_item_short.struct_size = (uint32_t)offsetof(velum_item_t, static_style);
    static_item_short.id = "s";
    static_item_short.label = "S";
    static_item_short.kind = VELUM_ITEM_ROW;
    static_item_short.focusable = 1;
    static_item_short.static_style = VELUM_STATIC_NOTE_WARN;   /* past the declared end */
    static_item_short.detail_text = "OOB";
    memset(spage, 0, sizeof spage);
    spage[0].struct_size = (uint32_t)sizeof spage[0];
    spage[0].id = "p"; spage[0].title = "P";
    spage[0].items = &static_item_short; spage[0].item_count = 1;
    memset(&sschema, 0, sizeof sschema);
    sschema.struct_size = (uint32_t)sizeof sschema;
    sschema.game_title = "G"; sschema.pages = spage; sschema.page_count = 1;

    velum_context_t *sc_ctx = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(sc_ctx, &sschema);
    CHECK(sc_ctx->item_total == 1, "the short static item must still be adopted");
    CHECK(sc_ctx->items[0].static_style == VELUM_STATIC_SECTION,
          "a static_style past struct_size must read as the first enum value, got %d",
          (int)sc_ctx->items[0].static_style);
    CHECK(sc_ctx->items[0].detail_text == NULL,
          "a detail_text past struct_size must read as absent");
    API()->destroy(sc_ctx);

    /* 7. An item that ends before the appended action-strip fields reads as "no buttons": the
     * array pointer is NULL and the count is zero, so a short descriptor can never be walked as
     * a strip of garbage. */
    static velum_item_t bar_short;
    static velum_action_btn_t bar_btns[2];
    static velum_page_t bpage[1];
    static velum_schema_t bschema;
    memset(bar_btns, 0, sizeof bar_btns);
    bar_btns[0].struct_size = (uint32_t)sizeof bar_btns[0];
    bar_btns[0].id = "b0"; bar_btns[0].label = "Zero";
    bar_btns[1].struct_size = (uint32_t)sizeof bar_btns[1];
    bar_btns[1].id = "b1"; bar_btns[1].label = "One";
    memset(&bar_short, 0, sizeof bar_short);
    bar_short.struct_size = (uint32_t)offsetof(velum_item_t, actions);
    bar_short.id = "bar";
    bar_short.label = "Bar";
    bar_short.kind = VELUM_ITEM_ACTION_BAR;
    bar_short.focusable = 1;
    bar_short.actions = bar_btns;      /* past the declared end */
    bar_short.action_count = 2;
    memset(bpage, 0, sizeof bpage);
    bpage[0].struct_size = (uint32_t)sizeof bpage[0];
    bpage[0].id = "p"; bpage[0].title = "P";
    bpage[0].items = &bar_short; bpage[0].item_count = 1;
    memset(&bschema, 0, sizeof bschema);
    bschema.struct_size = (uint32_t)sizeof bschema;
    bschema.game_title = "G"; bschema.pages = bpage; bschema.page_count = 1;

    velum_context_t *bc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(bc, &bschema);
    CHECK(bc->item_total == 1, "the short strip must still be adopted");
    CHECK(bc->items[0].actions == NULL,
          "an actions pointer past struct_size must read as absent");
    CHECK(bc->items[0].action_count == 0,
          "an action_count past struct_size must read as zero, got %u",
          bc->items[0].action_count);
    API()->destroy(bc);
}

/* The family label is chrome only: the same button still toggles a switch and fires a row. */
static void test_gamepad_type_keeps_semantics(void) {
    const velum_gamepad_type_t types[3] = { VELUM_GAMEPAD_GENERIC, VELUM_GAMEPAD_PLAYSTATION,
                                            VELUM_GAMEPAD_SWITCH };
    for (int k = 0; k < 3; ++k) {
        g_actions = 0;
        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        API()->set_schema(c, &g_schema);
        API()->set_gamepad_type(c, types[k]);
        API()->open(c, g_now);
        advance_ms(c, 600);
        render_null(c, 1920, 1080);

        int32_t before = c->items[0].value.i;
        pad(c, VELUM_BTN_RIGHT);
        pad(c, 0);
        CHECK(c->items[0].value.i == !before,
              "type %d must not change the SWITCH toggle result", (int)types[k]);

        /* Row "resetall" lives on page 1, row 1; its A opens a confirm modal. */
        pad(c, VELUM_BTN_R1); pad(c, 0);
        pad(c, VELUM_BTN_DOWN); pad(c, 0);
        pad(c, VELUM_BTN_A); pad(c, 0);
        CHECK(c->overlay == 2, "type %d must not change ROW A semantics, overlay=%d",
              (int)types[k], c->overlay);
        API()->destroy(c);
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Controller test                                                                              */

static int g_sfx_back = 0;
static int g_sfx_confirm = 0;
static void on_sfx_count(void *user, velum_sfx_t cue) {
    (void)user;
    if (cue == VELUM_SFX_BACK) ++g_sfx_back;
    else if (cue == VELUM_SFX_CONFIRM) ++g_sfx_confirm;
}

/* A context that also reports cues, so the test can prove the hold fires exactly one BACK. */
static velum_context_t *make_pad_ctx(void) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    cfg.on_sfx = on_sfx_count;
    return API()->create(&cfg);
}

/* Opens the menu, settles it, then pushes the test surface and settles that too. */
static velum_context_t *open_padtest_ctx(velum_gamepad_type_t type, int32_t with_schema) {
    velum_context_t *c = make_pad_ctx();
    if (with_schema) API()->set_schema(c, &g_schema);
    API()->set_gamepad_type(c, type);
    API()->open(c, g_now);
    advance_ms(c, 900);
    API()->open_gamepad_test(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    return c;
}

/* The two stick wells are the largest equal-sided circles the diagram emits; the left one is the
 * smaller x. PlayStation swaps the stick and D-pad columns, so its left well sits further right. */
static int32_t stick_well_x(velum_context_t *c, float *out_x) {
    float best = 0.0f;
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_RECT || k->w <= 0.0f) continue;
        if (fabsf(k->w - k->h) > 0.5f) continue;
        if (fabsf(k->radius - k->w * 0.5f) > 0.5f) continue;
        if (k->w > best) best = k->w;
    }
    if (best <= 0.0f) return 0;
    float xs[2] = { 0.0f, 0.0f };
    int32_t n = 0;
    for (int32_t i = 0; i < c->cmd_n && n < 2; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind != VELUM_CMD_RECT) continue;
        if (fabsf(k->w - best) > 0.5f || fabsf(k->h - best) > 0.5f) continue;
        xs[n++] = k->x + k->w * 0.5f;
    }
    if (n != 2) return 0;
    *out_x = xs[0] < xs[1] ? xs[0] : xs[1];
    return 1;
}

/* The surface belongs to no schema row and is pushed by the host, so its only guard is the
 * lifecycle: closed means no-op, open means overlay 3. */
static void test_padtest_open_guard(void) {
    velum_context_t *c = make_pad_ctx();
    API()->set_schema(c, &g_schema);

    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 0 && API()->lifecycle(c) == VELUM_STATE_CLOSED,
          "open_gamepad_test must be a no-op while the menu is closed");

    API()->open(c, g_now);
    advance_ms(c, 900);
    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 3, "open_gamepad_test must push overlay 3, got %d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "the menu stays OPEN under the test");

    /* A second call while it is already up is harmless, not a re-enter. */
    API()->open_gamepad_test(c, g_now);
    CHECK(c->overlay == 3, "re-pushing the test must keep it up");
    API()->destroy(c);
}

/* Everything is displayed and nothing is routed: no button may move the root list, flip a value
 * or close the menu, MENU included. */
static void test_padtest_swallows_input(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    int32_t page = c->page, item = c->item;
    int32_t v0 = c->items[0].value.i, v2 = c->items[2].value.i;

    const uint32_t all[] = {
        VELUM_BTN_MENU, VELUM_BTN_UP, VELUM_BTN_DOWN, VELUM_BTN_LEFT, VELUM_BTN_RIGHT,
        VELUM_BTN_A, VELUM_BTN_B, VELUM_BTN_X, VELUM_BTN_Y, VELUM_BTN_L1, VELUM_BTN_R1,
        VELUM_BTN_L2, VELUM_BTN_R2, VELUM_BTN_L3, VELUM_BTN_R3, VELUM_BTN_SELECT
    };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; ++i) {
        pad(c, all[i]);
        pad(c, 0);
    }

    CHECK(c->page == page && c->item == item,
          "the test must not move the root focus (page %d item %d)", c->page, c->item);
    CHECK(c->items[0].value.i == v0 && c->items[2].value.i == v2,
          "the test must not change a row value");
    CHECK(c->overlay == 3, "a button press must not leave the test surface");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "MENU must not close the menu from the test surface");
    API()->destroy(c);
}

/* B is the only exit, and only when held: a short press does nothing, the bar tracks the hold,
 * a release clears it, and the firing hold must not leak into the root list. */
static void test_padtest_hold_exit(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_GENERIC, 1);
    g_sfx_back = 0;

    pad(c, VELUM_BTN_B);
    advance_ms(c, 500);
    CHECK(c->overlay == 3, "a 500 ms hold must not close the test");
    CHECK(c->padtest.holding == 1, "the hold must be running");
    CHECK(c->padtest.hold_frac > 0.3f && c->padtest.hold_frac < 0.7f,
          "the bar must report partial progress, got %.3f", c->padtest.hold_frac);
    CHECK(API()->want_frame(c, g_now) == 1, "a running hold must keep asking for frames");

    pad(c, 0);
    CHECK(c->padtest.holding == 0 && c->padtest.hold_frac == 0.0f,
          "releasing B must clear the hold progress");
    CHECK(c->overlay == 3, "a short hold must not close the test");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "a short hold must keep the menu open");
    CHECK(g_sfx_back == 0, "a short hold must make no sound, got %d", g_sfx_back);

    pad(c, VELUM_BTN_B);
    advance_ms(c, 1100);
    CHECK(c->overlay == 0, "a full hold must pop the test surface, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "the menu must stay open after the test closes, lifecycle=%d",
          (int)API()->lifecycle(c));
    CHECK(g_sfx_back == 1, "the hold must fire exactly one BACK cue, got %d", g_sfx_back);

    /* The release after the firing hold is not a second back press. */
    pad(c, 0);
    advance_ms(c, 200);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN,
          "releasing B after the hold must not close the menu, lifecycle=%d",
          (int)API()->lifecycle(c));
    CHECK(c->overlay == 0, "the root list must own input again");
    CHECK(g_sfx_back == 1, "the release must not fire another BACK cue, got %d", g_sfx_back);
    API()->destroy(c);
}

/* Only two pointer targets exist: Close, and outside the panel. The diagram is a read-out, and a
 * hit query must be pure. */
static void test_padtest_pointer(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_PLAYSTATION, 1);

    const velum_zone_t *z = find_zone(c, VELUM_SURFACE_PADTEST, VELUM_ZONE_PADTEST_CLOSE, -1, -1);
    CHECK(z != NULL, "the test must register its Close button");
    if (!z) { API()->destroy(c); return; }

    int32_t page = c->page, item = c->item;
    velum_hit_t h = velum_hit_test(c, zone_cx(z), z->y + z->h * 0.5f);
    CHECK(h.surface == VELUM_SURFACE_PADTEST && h.part == VELUM_ZONE_PADTEST_CLOSE,
          "a hit on Close must resolve to the test surface, got %d/%d", h.surface, h.part);
    CHECK(c->page == page && c->item == item && c->overlay == 3,
          "a hit query must not change page, focus or overlay");

    g_sfx_back = 0;
    pt_click(c, c->panel_x + c->panel_w * 0.5f, c->panel_y + c->panel_h * 0.5f);
    CHECK(c->overlay == 3, "a tap inside the diagram must not leave the test");
    CHECK(g_sfx_back == 0, "a tap inside the diagram must make no sound, got %d", g_sfx_back);

    pt_click(c, zone_cx(z), z->y + z->h * 0.5f);
    CHECK(c->overlay == 0, "the Close button must pop the test, overlay=%d", c->overlay);
    CHECK(g_sfx_back == 1, "Close must fire one BACK cue, got %d", g_sfx_back);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "Close must keep the menu open");

    /* An outside tap pops it too; the menu underneath does not close. */
    advance_ms(c, 600);
    API()->open_gamepad_test(c, g_now);
    advance_ms(c, 900);
    render_null(c, 1920, 1080);
    g_sfx_back = 0;
    pt_click(c, 4.0f, 4.0f);
    CHECK(c->overlay == 0, "an outside tap must pop the test, overlay=%d", c->overlay);
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "an outside tap must keep the menu open");
    CHECK(g_sfx_back == 1, "an outside tap must fire one BACK cue, got %d", g_sfx_back);
    API()->destroy(c);
}

/* The surface animates nothing, so a resting pad costs zero frames; a changed value, family or
 * device name buys exactly one repaint. */
static void test_padtest_idle_and_wake(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    pad(c, 0);
    advance_ms(c, 900);
    CHECK(API()->want_frame(c, g_now) == 0, "a resting test surface must ask for zero frames");

    velum_gamepad_t p;
    VELUM_INIT_STRUCT(&p);
    p.lx = 0.25f;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a stick nudge must wake the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    p.rt = 0.40f;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a trigger pull must wake the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    API()->set_gamepad_type(c, VELUM_GAMEPAD_PLAYSTATION);
    CHECK(API()->want_frame(c, g_now) == 1, "a family change must repaint the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");

    API()->set_gamepad_name(c, "DualSense Wireless Controller");
    CHECK(API()->want_frame(c, g_now) == 1, "a device-name change must repaint the surface");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");
    API()->set_gamepad_name(c, "DualSense Wireless Controller");
    CHECK(API()->want_frame(c, g_now) == 0, "an identical name must not repaint");

    /* And a changed button still wakes it. A *held* button deliberately keeps the repeat clock
     * alive, so the release is the frame that settles back to zero. */
    p.buttons = VELUM_BTN_A;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "a button press must wake the surface");
    p.buttons = 0;
    API()->submit_gamepad(c, &p, g_now);
    CHECK(API()->want_frame(c, g_now) == 1, "the release is one more change");
    CHECK(API()->want_frame(c, g_now) == 0, "one change is one repaint");
    API()->destroy(c);
}

/* Every family lays out inside the safe rect, at 1080p and on a cramped phone viewport, and the
 * printed glyphs and the stick column follow the family. */
static void test_padtest_families_and_bounds(void) {
    const velum_gamepad_type_t fam[4] = { VELUM_GAMEPAD_GENERIC, VELUM_GAMEPAD_XBOX,
                                          VELUM_GAMEPAD_PLAYSTATION, VELUM_GAMEPAD_SWITCH };
    const uint32_t dims[2][2] = { { 1920u, 1080u }, { 480u, 800u } };
    for (int d = 0; d < 2; ++d) {
        for (int k = 0; k < 4; ++k) {
            velum_context_t *c = make_pad_ctx();
            API()->set_schema(c, &g_schema);
            API()->set_gamepad_type(c, fam[k]);
            API()->open(c, g_now);
            advance_ms(c, 900);
            API()->open_gamepad_test(c, g_now);
            advance_ms(c, 900);
            render_null(c, dims[d][0], dims[d][1]);
            float w = (float)dims[d][0], ht = (float)dims[d][1];
            CHECK(c->panel_w > 0.0f && c->panel_h > 0.0f,
                  "family %d at %ux%u must lay out a panel", (int)fam[k], dims[d][0], dims[d][1]);
            CHECK(c->panel_x >= c->ins_l - 0.5f && c->panel_y >= c->ins_t - 0.5f &&
                  c->panel_x + c->panel_w <= w - c->ins_r + 0.5f &&
                  c->panel_y + c->panel_h <= ht - c->ins_b + 0.5f,
                  "family %d at %ux%u must stay inside the safe rect (%.1f,%.1f %.1fx%.1f)",
                  (int)fam[k], dims[d][0], dims[d][1], c->panel_x, c->panel_y,
                  c->panel_w, c->panel_h);
            API()->destroy(c);
        }
    }

    /* The face cluster prints the family's own glyphs; the bottom one is confirm. */
    static const struct { velum_gamepad_type_t t; const char *bottom; const char *left; } k_face[3] = {
        { VELUM_GAMEPAD_PLAYSTATION, "\xE2\x9C\x95", "\xE2\x96\xA1" },  /* ✕  □ */
        { VELUM_GAMEPAD_SWITCH,      "B",            "Y" },
        { VELUM_GAMEPAD_XBOX,        "A",            "X" }
    };
    for (int k = 0; k < 3; ++k) {
        velum_context_t *c = open_padtest_ctx(k_face[k].t, 1);
        CHECK(find_text_cmd(c, k_face[k].bottom, 2) != NULL,
              "family %d must print its confirm glyph", (int)k_face[k].t);
        CHECK(find_text_cmd(c, k_face[k].left, 2) != NULL,
              "family %d must print its left face glyph", (int)k_face[k].t);
        API()->destroy(c);
    }

    /* PlayStation mirrors the layout: the left stick moves to the other column and the D-pad takes
     * its place, while the right stick and face cluster never move. */
    velum_context_t *xb = open_padtest_ctx(VELUM_GAMEPAD_XBOX, 1);
    velum_context_t *ps = open_padtest_ctx(VELUM_GAMEPAD_PLAYSTATION, 1);
    float xb_lx = 0.0f, ps_lx = 0.0f;
    int32_t ok_xb = stick_well_x(xb, &xb_lx);
    int32_t ok_ps = stick_well_x(ps, &ps_lx);
    CHECK(ok_xb && ok_ps, "both families must draw two stick wells (xbox=%d ps=%d)", ok_xb, ok_ps);
    if (ok_xb && ok_ps)
        CHECK(ps_lx > xb_lx + 20.0f,
              "the PS left stick must sit right of the Xbox one (%.1f vs %.1f)", ps_lx, xb_lx);
    API()->destroy(xb);
    API()->destroy(ps);
}

/* An older host declares a shorter velum_gamepad_t: the appended trigger fields must read as
 * released instead of as whatever follows its struct in memory. */
static void test_padtest_old_gamepad_struct(void) {
    velum_context_t *c = open_padtest_ctx(VELUM_GAMEPAD_GENERIC, 1);

    struct old_pad {
        uint32_t struct_size;
        uint32_t buttons;
        float lx, ly, rx, ry;
        float garbage_lt, garbage_rt;
    } old;
    memset(&old, 0, sizeof old);
    old.struct_size = (uint32_t)offsetof(velum_gamepad_t, lt);
    old.buttons = VELUM_BTN_A;
    old.lx = 0.5f;
    old.garbage_lt = 99.0f;   /* past the declared end: must never be read */
    old.garbage_rt = 99.0f;

    API()->submit_gamepad(c, (const velum_gamepad_t *)&old, g_now);
    (void)API()->want_frame(c, g_now);
    CHECK(c->padtest.live.lt == 0.0f && c->padtest.live.rt == 0.0f,
          "an old pad struct must read its triggers as released, got %.2f/%.2f",
          c->padtest.live.lt, c->padtest.live.rt);
    CHECK(c->padtest.live.lx > 0.4f && c->padtest.live.lx < 0.6f,
          "an old pad struct still carries its sticks, got %.2f", c->padtest.live.lx);
    render_null(c, 1920, 1080);   /* the layout must not read the garbage either */
    CHECK(c->overlay == 3, "an old pad struct must not break the test surface");
    API()->destroy(c);
}

/* ------------------------------------------------------------------------------------------ */
/* The Vulkan backend must refuse an incomplete host cleanly, not crash on the way out.
 *
 * This is the one path that cannot be exercised against a real device in a unit test, and it is
 * also the path a host takes when it forgets a field: attach runs partway down a 40-entry function
 * table, hits a NULL, and unwinds through vk_impl_destroy() with half the Destroy* pointers still
 * unresolved. A segfault there would reach the user as "the menu crashes on startup", so each
 * stage of that unwind is exercised here. */

static PFN_vkVoidFunction fake_gipa_null(VkInstance i, const char *name) {
    (void)i; (void)name;
    return NULL;
}

static PFN_vkVoidFunction fake_gdpa_partial(VkDevice d, const char *name) {
    (void)d;
    if (!name) return NULL;
    /* Only the very first Create* resolves, so VK_LOAD_DEV fails on the second one and the
     * cleanup path runs with one entry point set and almost everything else NULL. */
    if (strcmp(name, "vkCreateBuffer") == 0) return (PFN_vkVoidFunction)fake_gipa_null;
    return NULL;
}

static PFN_vkVoidFunction fake_gipa_partial(VkInstance i, const char *name) {
    (void)i;
    if (!name) return NULL;
    if (strcmp(name, "vkGetDeviceProcAddr") == 0) return (PFN_vkVoidFunction)fake_gdpa_partial;
    if (strcmp(name, "vkGetPhysicalDeviceMemoryProperties") == 0)
        return (PFN_vkVoidFunction)fake_gipa_null;   /* only resolved, never called */
    if (strcmp(name, "vkGetPhysicalDeviceFormatProperties") == 0)
        return (PFN_vkVoidFunction)fake_gipa_null;
    return NULL;
}

/* Fills the four handles a Vulkan attach needs, so each case below varies one thing only. */
static void vk_cfg_with_handles(velum_config_t *cfg, PFN_vkGetInstanceProcAddr gipa) {
    VELUM_INIT_STRUCT(cfg);
    cfg->backend = VELUM_BACKEND_VULKAN;
    cfg->be.vk.instance = (void *)(uintptr_t)1;
    cfg->be.vk.physical_device = (void *)(uintptr_t)1;
    cfg->be.vk.device = (void *)(uintptr_t)1;
    cfg->be.vk.get_instance_proc_addr = (void *)gipa;
}

static void test_vk_attach_guards(void) {
    const velum_api_t *api = API();

    /* 1. Nothing provided at all. */
    {
        velum_config_t cfg;
        VELUM_INIT_STRUCT(&cfg);
        cfg.backend = VELUM_BACKEND_VULKAN;
        CHECK(api->create(&cfg) == NULL, "a Vulkan config with no handles must be refused");
    }

    /* 2. Handles present, but the loader resolves nothing. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_null);
        CHECK(api->create(&cfg) == NULL,
              "a Vulkan loader that resolves nothing must be refused");
    }

    /* 3. A loader that answers the device queries and exactly one entry point, so attach fails
     *    inside VK_LOAD_DEV with a partly-built table to unwind. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_partial);
        CHECK(api->create(&cfg) == NULL,
              "a half-resolved entry-point table must be refused, not crash on cleanup");
    }

    /* 4. No get_device_proc_addr, and an instance loader that cannot supply one. */
    {
        velum_config_t cfg;
        vk_cfg_with_handles(&cfg, fake_gipa_null);
        cfg.be.vk.get_device_proc_addr = NULL;
        CHECK(api->create(&cfg) == NULL,
              "a Vulkan config without vkGetDeviceProcAddr must be refused");
    }

    /* A NULL-backend context must still work afterwards: a failed attach may not leave anything
     * global behind. */
    {
        velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
        CHECK(c != NULL, "a NULL-backend context must still be creatable after failed attaches");
        if (c) api->destroy(c);
    }
}

static void test_dlopen(void) {
    void *h = dlopen("build/libvelum.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "note: dlopen check skipped (%s)\n", dlerror());
        return;
    }
    typedef const velum_api_t *(*get_api_fn)(uint32_t);
    get_api_fn get = (get_api_fn)dlsym(h, "velum_get_api");
    CHECK(get != NULL, "velum_get_api must be exported");
    if (get) {
        const velum_api_t *api = get(VELUM_API_VERSION);
        CHECK(api != NULL, "the exported table must answer the current version");
        if (api) {
            CHECK(api->api_version == VELUM_API_VERSION, "the table must report its version");
            CHECK(api->create && api->render && api->want_frame, "the table must be populated");
            CHECK(api->set_gamepad_type && api->set_strings,
                  "the appended chrome setters must be populated");
            CHECK(api->open_gamepad_test && api->set_gamepad_name,
                  "the appended controller-test entry points must be populated");
            CHECK(api->post_toast_ex, "the appended typed toast entry point must be populated");
            CHECK(api->set_toast_anchor,
                  "the appended toast-anchor setter must be populated");
        }
        CHECK(get(VELUM_API_VERSION + 7) == NULL, "an unknown version must return NULL");
    }
    dlclose(h);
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

/* The toast channel is a stack, not a single string. These cases cover the queue's whole
 * contract: entrance and dwell, the push-up of the older rows, the visible cap, out-of-order
 * retirement, the four tones, UTF-8 truncation, survival across a menu close, and the guarantee
 * that a toast never becomes something the player can click or focus. */
/* The ring arithmetic the module keeps private, mirrored here so the cases can read slots by
 * logical index (0 = oldest) instead of raw array position. */
static const velum_toast_slot_t *slot_at_test(const velum_toast_queue_t *q, uint32_t i) {
    return &q->slots[(q->head + i) % VELUM_TOAST_RING_CAP];
}

static uint32_t count_live_toasts(const velum_toast_queue_t *q) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < q->count; ++i)
        if (!slot_at_test(q, i)->exiting) ++n;
    return n;
}

/* The notice that was posted last: the one a case just added, whatever its array position. */
static const velum_toast_slot_t *newest_toast(const velum_toast_queue_t *q) {
    return q->count ? slot_at_test(q, q->count - 1u) : NULL;
}

static void test_toast_motion(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    /* One notice: it enters, dwells, then leaves and retires to 0 fps idle. */
    API()->post_toast(c, "Saved", 0, 1200);
    CHECK(c->toast_q.count == 1, "one post must queue exactly one notice");
    const velum_toast_slot_t *s0 = &c->toast_q.slots[c->toast_q.head];
    CHECK(s0->alpha.x == 0.0f && s0->alpha.target == 1.0f,
          "a new toast must enter from nothing");
    CHECK(s0->icon == VELUM_TOAST_ICON_INFO, "is_error 0 must map to INFO");
    advance_ms(c, 60);
    render_null(c, 1920, 1080);
    CHECK(s0->alpha.x > 0.0f && s0->alpha.x < 1.0f,
          "the toast must animate in, got %.3f", s0->alpha.x);
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "the toast text must be drawn while it enters");
    advance_ms(c, 700);
    CHECK(s0->alpha.x == 1.0f, "the toast must settle fully visible, got %.3f", s0->alpha.x);

    /* Past its deadline it leaves on the same spring and the string survives the fade. */
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(s0->exiting, "the deadline must start the exit");
    CHECK(s0->text[0] != 0, "the string must still exist while the toast fades");
    CHECK(s0->alpha.x < 1.0f && s0->alpha.x > 0.0f,
          "the toast must fade out smoothly, got %.3f", s0->alpha.x);
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "a fading toast must still be drawn");

    advance_ms(c, 800);
    CHECK(c->toast_q.count == 0, "a settled exit must retire the slot");
    CHECK(!API()->want_frame(c, g_now), "a finished toast must reach 0 fps idle");

    /* A stack: the newest owns the row nearest the anchor and every older one is pushed one
     * stride further into the stack. */
    API()->post_toast_ex(c, "First", VELUM_TOAST_ICON_INFO, 9000);
    advance_ms(c, 400);
    API()->post_toast_ex(c, "Second", VELUM_TOAST_ICON_SUCCESS, 9000);
    advance_ms(c, 400);
    API()->post_toast_ex(c, "Third", VELUM_TOAST_ICON_WARN, 9000);
    const velum_toast_slot_t *a = &c->toast_q.slots[c->toast_q.head];
    const velum_toast_slot_t *b = slot_at_test(&c->toast_q, 1);
    const velum_toast_slot_t *d = slot_at_test(&c->toast_q, 2);
    float stride = c->theme.type_body * 2.3f + c->theme.row_gap;
    CHECK(c->toast_q.count == 3, "three posts must stack three notices, got %u", c->toast_q.count);
    CHECK(fabsf(d->offset_y.target) < 1e-4f, "the newest must stay on the innermost row");
    CHECK(fabsf(b->offset_y.target - stride) < 1e-4f,
          "the second must be pushed one stride further, got %.2f", b->offset_y.target);
    CHECK(fabsf(a->offset_y.target - 2.0f * stride) < 1e-4f,
          "the oldest must be pushed two strides further, got %.2f", a->offset_y.target);
    CHECK(a->offset_y.x > 0.0f && a->offset_y.x < 2.0f * stride,
          "the push-up must animate, not teleport, got %.2f", a->offset_y.x);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    {   /* every row of the stack is drawn, one below the other on the default top anchor */
        const velum_cmd_t *f1 = find_text_cmd(c, "First", 1);
        const velum_cmd_t *f2 = find_text_cmd(c, "Second", 1);
        const velum_cmd_t *f3 = find_text_cmd(c, "Third", 1);
        CHECK(f1 && f2 && f3, "all three notices must be drawn at once");
        if (f1 && f2 && f3)
            CHECK(f1->y > f2->y && f2->y > f3->y,
                  "older rows must sit below newer ones on the top anchor (%.1f %.1f %.1f)",
                  f1->y, f2->y, f3->y);
    }
    API()->post_toast_ex(c, "Fourth", VELUM_TOAST_ICON_ERROR, 9000);
    API()->post_toast_ex(c, "Fifth", VELUM_TOAST_ICON_INFO, 9000);
    CHECK(count_live_toasts(&c->toast_q) == VELUM_TOAST_MAX_VISIBLE,
          "a fifth notice must retire the oldest, live=%u", count_live_toasts(&c->toast_q));
    CHECK(a->exiting, "the notice that leaves early must be the oldest live one");
    advance_ms(c, 40);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "!" , 2) != NULL, "an ERROR notice must draw its badge glyph");
    /* A burst never grows past the ring and always drains to nothing. */
    for (int i = 0; i < 12; ++i) API()->post_toast_ex(c, "Burst", VELUM_TOAST_ICON_INFO, 300);
    CHECK(c->toast_q.count <= VELUM_TOAST_RING_CAP, "the ring must cap at %u slots, got %u",
          (unsigned)VELUM_TOAST_RING_CAP, c->toast_q.count);
    advance_ms(c, 3000);
    CHECK(c->toast_q.count == 0, "a burst must drain to nothing, got %u", c->toast_q.count);
    CHECK(!API()->want_frame(c, g_now), "a drained stack must reach 0 fps idle");

    /* Out-of-order retirement: the short one leaves first, the long one slides back to the row
     * the short one was occupying. */
    API()->post_toast_ex(c, "Long", VELUM_TOAST_ICON_INFO, 6000);
    advance_ms(c, 300);
    API()->post_toast_ex(c, "Short", VELUM_TOAST_ICON_SUCCESS, 400);
    const velum_toast_slot_t *lo = &c->toast_q.slots[c->toast_q.head];
    CHECK(c->toast_q.count == 2, "two notices must be alive");
    CHECK(lo->offset_y.target > 1e-4f, "the older notice must start pushed up");
    advance_ms(c, 1200);
    CHECK(c->toast_q.count == 1, "the short notice must retire on its own, got %u",
          c->toast_q.count);
    CHECK(&c->toast_q.slots[c->toast_q.head] == lo, "the survivor must stay in its own slot");
    CHECK(fabsf(lo->offset_y.target) < 1e-4f,
          "the survivor must slide back to the bottom row, got %.2f", lo->offset_y.target);
    CHECK(!lo->exiting, "the survivor must still be dwelling");
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Long", 1) != NULL, "the survivor must still be drawn");
    API()->post_toast(c, "Boom", 1, 800);
    render_null(c, 1920, 1080);
    CHECK(c->toast_q.count == 2, "the error notice must be queued");
    CHECK(slot_at_test(&c->toast_q, 1)->icon == VELUM_TOAST_ICON_ERROR,
          "is_error 1 must map to ERROR");
    advance_ms(c, 7000);
    CHECK(c->toast_q.count == 0, "the stack must drain fully, got %u", c->toast_q.count);

    /* UTF-8 truncation: 210 bytes of CJK is far past the cap, and the cut must land on a
     * codepoint boundary rather than mid-sequence. */
    char utf8_long[220];
    memset(utf8_long, 0, sizeof utf8_long);
    for (int i = 0; i < 70; ++i) memcpy(utf8_long + i * 3, "\xE4\xB8\xAD", 3);
    API()->post_toast_ex(c, utf8_long, VELUM_TOAST_ICON_WARN, 5000);
    const velum_toast_slot_t *ts = newest_toast(&c->toast_q);
    CHECK(ts != NULL, "the truncated notice must be queued");
    if (!ts) { API()->destroy(c); return; }
    size_t len = strlen(ts->text);
    CHECK(len == 189, "the cut must back up to a codepoint boundary (189), got %zu", len);
    CHECK(len % 3u == 0, "a 3-byte CJK string must truncate on a 3-byte boundary, len=%zu", len);
    int32_t chunks_ok = 1;
    for (size_t k = 0; k + 3u <= len; k += 3u) {
        if ((unsigned char)ts->text[k] != 0xE4u || (unsigned char)ts->text[k + 1] != 0xB8u ||
            (unsigned char)ts->text[k + 2] != 0xADu)
            chunks_ok = 0;
    }
    CHECK(chunks_ok, "every kept codepoint must be whole, no split continuation byte");
    CHECK(ts->icon == VELUM_TOAST_ICON_WARN, "the WARN tone must be recorded");
    advance_ms(c, 7000);
    CHECK(c->toast_q.count == 0, "the truncated notice must retire too");

    /* A toast survives the menu closing, and a closed menu still posts and draws one. */
    API()->post_toast(c, "Saved", 0, 4000);
    advance_ms(c, 200);
    CHECK(c->toast_q.count == 1, "the toast must be live before the close");
    API()->request_close(c, g_now);
    CHECK(c->toast_q.count == 1, "closing must not clear the toast channel");
    advance_ms(c, 900);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "the menu must finish closing");
    CHECK(c->toast_q.count == 1, "the toast must outlive the menu, got %u", c->toast_q.count);
    CHECK(!API()->is_capturing_input(c), "a closed menu must not capture input");

    /* Combat: the menu is closed, nothing was opened, and a notice still renders on its own. */
    API()->post_toast_ex(c, "Frame Generation: 2x", VELUM_TOAST_ICON_SUCCESS, 4000);
    CHECK(API()->lifecycle(c) == VELUM_STATE_CLOSED, "posting must never open the menu");
    CHECK(API()->want_frame(c, g_now), "a closed menu owes frames while a toast is visible");
    advance_ms(c, 600);
    render_null(c, 1920, 1080);
    CHECK(c->zone_n == 0, "a toast-only frame must add no hit zones, got %d", c->zone_n);
    for (int32_t i = 0; i < c->cmd_n; ++i)
        CHECK(c->cmds[i].kind != VELUM_CMD_BACKDROP,
              "a toast-only frame must not dim the frame (cmd %d)", i);
    CHECK(find_text_cmd(c, "Frame Generation: 2x", 1) != NULL,
          "the combat toast must be drawn with the menu closed");
    {   /* A short message must not be ellipsised by float32 ULP loss at a large x. */
        const velum_cmd_t *k = find_text_cmd(c, "Frame Generation: 2x", 1);
        float need = velum_text_estimate("Frame Generation: 2x", k ? k->size : 0.0f);
        CHECK(k && k->max_w >= need + 0.5f,
              "a fitting message must get headroom, max_w=%.2f need=%.2f",
              k ? k->max_w : -1.0f, need);
    }
    CHECK(find_text_cmd(c, "Saved", 1) != NULL, "the earlier notice must still be drawn");
    advance_ms(c, 6000);
    render_null(c, 1920, 1080);
    CHECK(c->toast_q.count == 0, "the combat stack must retire");
    CHECK(!API()->want_frame(c, g_now), "a closed menu with no toast must reach 0 fps idle");

    /* Zero focus preemption: the page, the focus row, the overlay and the selection are all
     * exactly what they were before a burst of notices. */
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    int32_t zone_before = c->zone_n;
    int32_t page_before = c->page, item_before = c->item;
    int32_t overlay_before = c->overlay, sel_before = c->overlay_sel;
    API()->post_toast_ex(c, "Applied", VELUM_TOAST_ICON_SUCCESS, 4000);
    render_null(c, 1920, 1080);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    CHECK(c->zone_n == zone_before, "a toast must add no hit zones (%d -> %d)",
          zone_before, c->zone_n);
    CHECK(c->page == page_before && c->item == item_before,
          "a toast must not move the page or the focus row");
    CHECK(c->overlay == overlay_before && c->overlay_sel == sel_before,
          "a toast must not move an overlay selection");
    /* A press on the pill lands on whatever is underneath, never on the toast. */
    const velum_cmd_t *msg = find_text_cmd(c, "Applied", 1);
    const velum_cmd_t *pill = NULL;
    for (int32_t i = c->cmd_n - 1; msg && i >= 0; --i) {
        if (c->cmds[i].kind == VELUM_CMD_RECT && c->cmds[i].radius > c->cmds[i].h * 0.49f &&
            c->cmds[i].h > 0.0f && c->cmds[i].w > c->cmds[i].h * 1.5f &&
            msg->y >= c->cmds[i].y && msg->y <= c->cmds[i].y + c->cmds[i].h) {
            pill = &c->cmds[i];
            break;
        }
    }
    CHECK(pill != NULL, "the toast pill must be emitted");
    if (pill) {
        velum_hit_t hit = velum_hit_test(c, pill->x + pill->w * 0.5f, pill->y + pill->h * 0.5f);
        CHECK(hit.surface != VELUM_SURFACE_NONE || hit.part == VELUM_ZONE_NONE,
              "a toast rect must never resolve to a toast surface");
        CHECK(hit.part == VELUM_ZONE_NONE,
              "a point on a toast must hit nothing (part=%d)", hit.part);
    }

    API()->destroy(c);
}

/* The stale-dt guard: a host that stalls for seconds before posting must not have that stall
 * charged to the new notice's dwell, or a default 2.2 s toast would expire before it was drawn. */
static void test_toast_stale_dt(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    int64_t before = g_now;
    g_now += 5000000000ll;   /* the host was busy for five seconds */
    API()->post_toast(c, "Queued", 0, 2200);
    (void)API()->want_frame(c, g_now);
    CHECK(g_now != before, "the clock must have jumped");
    const velum_toast_slot_t *s = &c->toast_q.slots[c->toast_q.head];
    CHECK(s->elapsed < 0.1f, "a stalled frame must not be billed to a new toast, elapsed=%.3f",
          s->elapsed);
    CHECK(!s->exiting, "a new toast must not exit on the frame it was posted");
    advance_ms(c, 400);
    CHECK(c->toast_q.count == 1, "the toast must still be dwelling a moment later");
    CHECK(!s->exiting, "the toast must still be dwelling");

    API()->destroy(c);
}

/* Every anchor places the stack inside the safe insets, with the newest notice nearest the
 * anchor edge: top anchors stack downward, bottom anchors upward. The default is the top centre,
 * which keeps a phone's thumb zones and left drawer clear. */
static void test_toast_anchors(void) {
    static const velum_toast_anchor_t k_anchors[6] = {
        VELUM_TOAST_ANCHOR_TOP_CENTER, VELUM_TOAST_ANCHOR_TOP_LEFT,
        VELUM_TOAST_ANCHOR_TOP_RIGHT, VELUM_TOAST_ANCHOR_BOTTOM_CENTER,
        VELUM_TOAST_ANCHOR_BOTTOM_LEFT, VELUM_TOAST_ANCHOR_BOTTOM_RIGHT
    };

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_TOP_CENTER,
          "the built-in default anchor must be the top centre, got %d", (int)c->toast_anchor);

    /* A host passing a name from its own config must never park the stack off-screen. */
    API()->set_toast_anchor(c, (velum_toast_anchor_t)99);
    CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_TOP_CENTER,
          "an out-of-range anchor must fall back to the top centre, got %d", (int)c->toast_anchor);

    /* Moving an empty stack must not ask for a frame: the anchor alone is not an animation. */
    API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_BOTTOM_RIGHT);
    CHECK(!API()->want_frame(c, g_now), "an anchor change with no notice must not want a frame");

    for (size_t k = 0; k < sizeof k_anchors / sizeof k_anchors[0]; ++k) {
        velum_toast_anchor_t anc = k_anchors[k];
        int32_t is_top = (anc == VELUM_TOAST_ANCHOR_TOP_CENTER ||
                          anc == VELUM_TOAST_ANCHOR_TOP_LEFT ||
                          anc == VELUM_TOAST_ANCHOR_TOP_RIGHT);
        int32_t is_left = (anc == VELUM_TOAST_ANCHOR_TOP_LEFT ||
                           anc == VELUM_TOAST_ANCHOR_BOTTOM_LEFT);
        int32_t is_right = (anc == VELUM_TOAST_ANCHOR_TOP_RIGHT ||
                            anc == VELUM_TOAST_ANCHOR_BOTTOM_RIGHT);

        API()->set_toast_anchor(c, anc);
        API()->post_toast_ex(c, "Older", VELUM_TOAST_ICON_INFO, 6000);
        advance_ms(c, 200);
        API()->post_toast_ex(c, "Newer", VELUM_TOAST_ICON_SUCCESS, 6000);
        advance_ms(c, 700);
        render_null(c, 1920, 1080);

        float s = c->ui_scale;
        float avail_x0 = 96.0f + c->theme.pad_x * s;               /* render_null's ins_l */
        float avail_x1 = 1920.0f - 96.0f - c->theme.pad_x * s;      /* render_null's ins_r */
        float mid_x = 0.5f * (avail_x0 + avail_x1);

        const velum_cmd_t *old_t = find_text_cmd(c, "Older", 1);
        const velum_cmd_t *new_t = find_text_cmd(c, "Newer", 1);
        CHECK(old_t && new_t, "both notices must be drawn at anchor %d", (int)anc);

        /* The pill is the rounded rect that contains the newest message's baseline. */
        const velum_cmd_t *pill = NULL;
        for (int32_t i = c->cmd_n - 1; new_t && i >= 0; --i) {
            if (c->cmds[i].kind == VELUM_CMD_RECT && c->cmds[i].h > 0.0f &&
                c->cmds[i].radius > c->cmds[i].h * 0.49f &&
                c->cmds[i].w > c->cmds[i].h * 1.5f &&
                new_t->y >= c->cmds[i].y && new_t->y <= c->cmds[i].y + c->cmds[i].h) {
                pill = &c->cmds[i];
                break;
            }
        }
        CHECK(pill != NULL, "the toast pill must be emitted at anchor %d", (int)anc);
        if (!pill || !old_t || !new_t) { advance_ms(c, 7000); continue; }

        if (is_left)
            CHECK(fabsf(pill->x - avail_x0) < 0.5f,
                  "a left anchor must align to the inset band, x=%.2f want=%.2f",
                  pill->x, avail_x0);
        else if (is_right)
            CHECK(fabsf((pill->x + pill->w) - avail_x1) < 0.5f,
                  "a right anchor must end at the inset band, right=%.2f want=%.2f",
                  pill->x + pill->w, avail_x1);
        else
            CHECK(fabsf((pill->x + pill->w * 0.5f) - mid_x) < 0.5f,
                  "a centre anchor must centre the pill, mid=%.2f want=%.2f",
                  pill->x + pill->w * 0.5f, mid_x);

        if (is_top) {
            CHECK(pill->y < 200.0f, "a top anchor must stay near the top, y=%.2f", pill->y);
            CHECK(old_t->y > new_t->y,
                  "a top anchor must stack older rows below newer ones (%.2f vs %.2f)",
                  old_t->y, new_t->y);
        } else {
            CHECK(pill->y > 1080.0f - 200.0f, "a bottom anchor must stay near the bottom, y=%.2f",
                  pill->y);
            CHECK(old_t->y < new_t->y,
                  "a bottom anchor must stack older rows above newer ones (%.2f vs %.2f)",
                  old_t->y, new_t->y);
        }

        /* Still no hit zone at any anchor: the layer is a display everywhere. */
        CHECK(c->zone_n == 0, "a toast-only frame must add no hit zones at anchor %d", (int)anc);
        advance_ms(c, 7000);
        CHECK(c->toast_q.count == 0, "the stack must drain at anchor %d, got %u", (int)anc,
              c->toast_q.count);
    }

    /* Moving the anchor mid-dwell relocates the stack without touching the notice's clock, its
     * order or anything the menu owns: it is a layout read, not a queue mutation. */
    API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_TOP_CENTER);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);
    render_null(c, 1920, 1080);
    API()->post_toast_ex(c, "Live", VELUM_TOAST_ICON_SUCCESS, 4000);
    advance_ms(c, 300);
    {
        uint32_t count_before = c->toast_q.count;
        float elapsed_before = newest_toast(&c->toast_q)->elapsed;
        int32_t page_before = c->page, item_before = c->item;
        int32_t overlay_before = c->overlay, sel_before = c->overlay_sel;
        API()->set_toast_anchor(c, VELUM_TOAST_ANCHOR_BOTTOM_LEFT);
        CHECK(c->toast_anchor == VELUM_TOAST_ANCHOR_BOTTOM_LEFT, "the anchor must be adopted");
        CHECK(c->toast_q.count == count_before, "an anchor change must keep the queue");
        CHECK(newest_toast(&c->toast_q)->elapsed == elapsed_before,
              "an anchor change must not reset the dwell clock");
        CHECK(c->page == page_before && c->item == item_before && c->overlay == overlay_before &&
              c->overlay_sel == sel_before,
              "an anchor change must not touch the page, focus or overlay");
    }
    advance_ms(c, 700);
    render_null(c, 1920, 1080);
    {
        const velum_cmd_t *live = find_text_cmd(c, "Live", 1);
        CHECK(live != NULL, "the moved notice must still be drawn");
        if (live) CHECK(live->y > 1080.0f - 200.0f, "the moved notice must be at the new anchor");
    }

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

/* ------------------------------------------------------------------------------------------ */
/* Dynamic pages: static items, section jumps, details, set_page, set_item_state, on_change  */

/* A non-focusable item: the shape the host uses for headings and read-only notes. */
static void static_item(velum_item_t *it, const char *id, const char *label,
                        const char *body, velum_static_style_t style) {
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = label;
    it->subtitle = body;
    it->kind = VELUM_ITEM_ROW;
    it->focusable = 0;          /* presentation only: never focusable, never a hit zone */
    it->static_style = style;
}

/* Moves focus to `id` from wherever it is. Up clamps at the top and Down at the bottom, so the
 * walk first rewinds to the first row and then steps forward; the target is always found whatever
 * the starting focus. */
static void focus_id(velum_context_t *c, const char *id) {
    for (int i = 0; i < 64 && c->item > 0; ++i) { pad(c, VELUM_BTN_UP); pad(c, 0); }
    for (int i = 0; i < 64; ++i) {
        const velum_item_t *f = velum_focused_item(c);
        if (f && f->id && strcmp(f->id, id) == 0) return;
        pad(c, VELUM_BTN_DOWN); pad(c, 0);
    }
}

/* Static headings and notes take vertical space and draw, but they are not focus stops: Down
 * steps over them, they register no zone, and the focus pill measures their height exactly. */
static void test_static_items_and_focus(void) {
    static velum_item_t it[6];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    static_item(&it[0], "sec_a", "Section A", NULL, VELUM_STATIC_SECTION);
    static_item(&it[1], "note_a", "Setup note", "Some body text.", VELUM_STATIC_NOTE);
    item(&it[2], "s0", "First switch", VELUM_ITEM_SWITCH);
    static_item(&it[3], "sec_b", "Section B", NULL, VELUM_STATIC_SECTION);
    static_item(&it[4], "note_b", "Careful", "Warn body.", VELUM_STATIC_NOTE_WARN);
    item(&it[5], "s1", "Second switch", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Static";
    pg[0].items = it; pg[0].item_count = 6;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s0") == 0,
          "focus must start on the first focusable row, got %s", f && f->id ? f->id : "(none)");
    CHECK(velum_page_visible_focusable(c, 0) == 2,
          "only the two switches may be focus stops, got %d",
          velum_page_visible_focusable(c, 0));

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s1") == 0,
          "Down must skip the heading and the warn note, got %s", f && f->id ? f->id : "(none)");
    pad(c, VELUM_BTN_UP); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "s0") == 0,
          "Up must skip them in reverse, got %s", f && f->id ? f->id : "(none)");

    CHECK(count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW) == 2,
          "static items must register no ROW zone, found %d",
          count_zones(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW));

    /* The pill is positioned in page coordinates, so the two blocks above s0 shift it down by
     * exactly their measured height plus one gap each. */
    float y_dp = 0.0f, h_dp = 0.0f;
    CHECK(velum_focus_rect_dp(c, &y_dp, &h_dp), "the focused row must have a rect");
    float expect_y = 0.0f;
    for (int i = 0; i < 2; ++i)
        expect_y += velum_item_h_dp(c, &c->items[i], c->last_content_w, c->ui_scale) +
                    c->theme.row_gap;
    CHECK(y_dp > 0.0f, "a heading and a note above the row must push the pill down, got %.2f",
          (double)y_dp);
    CHECK(fabsf(y_dp - expect_y) < 0.5f,
          "the pill must sit under the static blocks: %.2f vs %.2f", (double)y_dp,
          (double)expect_y);
    CHECK(fabsf(h_dp - velum_row_h_dp(&c->theme, &c->items[2])) < 0.5f,
          "the pill height must be the row height, not a note's, got %.2f", (double)h_dp);

    /* The heading text is drawn as a caption; the note body is wrapped, not ellipsised. */
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Section A", 2) != NULL, "a section heading must be drawn");
    CHECK(find_text_cmd(c, "Careful", 2) != NULL, "a warn note heading must be drawn");

    /* Neither tip form may paint a band behind itself: a full-width tint reads as a selected
     * row, and at linear alpha it lands as a muddy block. The bar and the heading carry the
     * tone instead, so no wide rect may use the warn colour as a fill anywhere on the page. */
    {
        int32_t wide_warn_bands = 0;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (k->w < 10.0f * c->ui_scale) continue;
            if (color_is(k->fill, c->theme.warn)) ++wide_warn_bands;
        }
        CHECK(wide_warn_bands == 0,
              "a warn tip must not paint a background band, found %d", wide_warn_bands);
        /* The bar itself survives: a 2.5 dp `warn` rule is the whole signal. */
        int32_t bars = 0;
        for (int32_t i = 0; i < c->cmd_n; ++i) {
            const velum_cmd_t *k = &c->cmds[i];
            if (k->kind != VELUM_CMD_RECT) continue;
            if (k->w <= 3.0f * c->ui_scale + 0.5f && color_is(k->fill, c->theme.warn)) ++bars;
        }
        CHECK(bars >= 1, "the warn tip must keep its left bar, found %d", bars);
    }
    API()->destroy(c);

    /* A summary is one metadata line: a label and a state pill on the right, never a focus
     * stop, never a hit zone. Its pill is state, so it only appears while the badge is set. */
    static velum_item_t sit[3];
    static velum_page_t spg[1];
    static velum_schema_t ssc;
    static_item(&sit[0], "sum", "hyrule.txt", NULL, VELUM_STATIC_SUMMARY);
    sit[0].right_badge = "0 / 6 active";
    static_item(&sit[1], "sum_plain", "no badge here", NULL, VELUM_STATIC_SUMMARY);
    item(&sit[2], "sum_row", "Real row", VELUM_ITEM_SWITCH);

    memset(spg, 0, sizeof spg);
    spg[0].struct_size = (uint32_t)sizeof spg[0];
    spg[0].id = "s"; spg[0].title = "Summary";
    spg[0].items = sit; spg[0].item_count = 3;
    memset(&ssc, 0, sizeof ssc);
    ssc.struct_size = (uint32_t)sizeof ssc;
    ssc.game_title = "G"; ssc.pages = spg; ssc.page_count = 1;

    velum_context_t *sc2 = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(sc2, &ssc);
    API()->open(sc2, g_now);
    advance_ms(sc2, 700);
    render_null(sc2, 1920, 1080);
    CHECK(velum_page_visible_focusable(sc2, 0) == 1,
          "a summary must not be a focus stop, got %d",
          velum_page_visible_focusable(sc2, 0));
    CHECK(count_zones(sc2, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW) == 1,
          "a summary must register no ROW zone, found %d",
          count_zones(sc2, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW));
    CHECK(find_text_cmd(sc2, "hyrule.txt", 2) != NULL, "the summary label must be drawn");
    CHECK(find_text_cmd(sc2, "0 / 6 active", 2) != NULL, "the summary badge must be drawn");
    CHECK(find_text_cmd(sc2, "no badge here", 2) != NULL,
          "a summary without a badge must still draw its label");
    /* The band is exactly one section tall, whatever the text. */
    float sum_dp = velum_item_h_dp(sc2, &sc2->items[0], sc2->last_content_w, sc2->ui_scale);
    CHECK(fabsf(sum_dp - sc2->theme.section_h) < 0.01f,
          "a summary must take one section band, got %.2f", (double)sum_dp);
    API()->destroy(sc2);
    /* A tall page: the heading block above the focused row is revealed with it, not scrolled
     * half out of view. */
    static velum_item_t tall[12];
    static velum_page_t tpage[1];
    static velum_schema_t tsc;
    static char tall_ids[8][8];
    memset(tall, 0, sizeof tall);
    static_item(&tall[0], "tsec_a", "Working", NULL, VELUM_STATIC_SECTION);
    static_item(&tall[1], "tnote_a", "How it works", "These rows are padding.", VELUM_STATIC_NOTE);
    item(&tall[2], "t0", "Row zero", VELUM_ITEM_SWITCH);
    for (int i = 3; i < 9; ++i) {
        snprintf(tall_ids[i - 3], sizeof tall_ids[i - 3], "f%d", i);
        item(&tall[i], tall_ids[i - 3], "Filler", VELUM_ITEM_SWITCH);
    }
    tall[2].subtitle = "with a second line";
    static_item(&tall[9], "tsec_b", "Tuning", NULL, VELUM_STATIC_SECTION);
    static_item(&tall[10], "tnote_b", "One-shot", "Read this before enabling.", VELUM_STATIC_NOTE_WARN);
    item(&tall[11], "t1", "Last row", VELUM_ITEM_SWITCH);

    memset(tpage, 0, sizeof tpage);
    tpage[0].struct_size = (uint32_t)sizeof tpage[0];
    tpage[0].id = "t"; tpage[0].title = "Tall";
    tpage[0].items = tall; tpage[0].item_count = 12;
    memset(&tsc, 0, sizeof tsc);
    tsc.struct_size = (uint32_t)sizeof tsc;
    tsc.game_title = "G"; tsc.pages = tpage; tsc.page_count = 1;

    velum_context_t *tc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(tc, &tsc);
    API()->open(tc, g_now);
    advance_ms(tc, 700);
    render_null(tc, 1920, 1080);
    CHECK(tc->page_total_h > tc->page_view_h,
          "the tall page must overflow for the reveal to matter (%.0f vs %.0f)",
          (double)tc->page_total_h, (double)tc->page_view_h);

    /* Walk to the last row so the heading block above it must come into view with it. The
     * scroll target is only computed by a layout, so render once before letting it settle. */
    for (int i = 0; i < 10; ++i) { pad(tc, VELUM_BTN_DOWN); pad(tc, 0); }
    render_null(tc, 1920, 1080);
    advance_ms(tc, 900);
    render_null(tc, 1920, 1080);
    const velum_item_t *tf = velum_focused_item(tc);
    CHECK(tf && tf->id && strcmp(tf->id, "t1") == 0,
          "focus must reach the last row, got %s", tf && tf->id ? tf->id : "(none)");

    /* Page-space y of the second heading: everything above it, measured the same way. */
    float sec_y = 0.0f;
    for (int i = 0; i < 9; ++i)
        sec_y += velum_item_h_dp(tc, &tc->items[i], tc->last_content_w, tc->ui_scale) +
                 tc->theme.row_gap;
    sec_y *= tc->ui_scale;
    float top = sec_y - tc->scroll.x;
    CHECK(top >= -0.5f && top < tc->page_view_h,
          "the heading above the focused row must be revealed with it: top=%.1f view=%.1f",
          (double)top, (double)tc->page_view_h);
    API()->destroy(tc);
}

/* L2/R2 jump between sections, or by one viewport on a flat page that overflows. On a flat page
 * that fits, the old meaning survives: a focused PAGED_LIST still steps. */
static void test_section_and_page_jump(void) {
    static velum_item_t it[9];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    static_item(&it[0], "h1", "One", NULL, VELUM_STATIC_SECTION);
    item(&it[1], "a0", "A zero", VELUM_ITEM_SWITCH);
    item(&it[2], "a1", "A one", VELUM_ITEM_SWITCH);
    static_item(&it[3], "h2", "Two", NULL, VELUM_STATIC_SECTION);
    item(&it[4], "b0", "B zero", VELUM_ITEM_SWITCH);
    item(&it[5], "b1", "B one", VELUM_ITEM_SWITCH);
    static_item(&it[6], "h3", "Three", NULL, VELUM_STATIC_SECTION);
    item(&it[7], "c0", "C zero", VELUM_ITEM_SWITCH);
    item(&it[8], "c1", "C one", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Sections";
    pg[0].items = it; pg[0].item_count = 9;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    CHECK(velum_page_has_sections(c, 0), "the fixture must report two inner sections");
    CHECK(c->item == 0, "focus starts at the top, got %d", c->item);

    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 2, "R2 must jump to the first row of section Two, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 4, "R2 must jump to the first row of section Three, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 5, "past the last section R2 must land on the last row, got %d", c->item);
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->item == 5, "a further R2 must clamp, not wrap, got %d", c->item);

    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 4, "L2 must return to the last section's first row, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 2, "L2 must return to section Two, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 0, "L2 must return to the top, got %d", c->item);
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->item == 0, "a further L2 must clamp at the top, got %d", c->item);
    API()->destroy(c);

    /* Flat page, no headings: the jump becomes one viewport of rows. */
    static velum_item_t flat[20];
    static velum_page_t fpage[1];
    static velum_schema_t fsc;
    static char fids[20][8];
    for (int i = 0; i < 20; ++i) {
        snprintf(fids[i], sizeof fids[i], "r%d", i);
        item(&flat[i], fids[i], "Flat row", VELUM_ITEM_SWITCH);
    }
    memset(fpage, 0, sizeof fpage);
    fpage[0].struct_size = (uint32_t)sizeof fpage[0];
    fpage[0].id = "f"; fpage[0].title = "Flat";
    fpage[0].items = flat; fpage[0].item_count = 20;
    memset(&fsc, 0, sizeof fsc);
    fsc.struct_size = (uint32_t)sizeof fsc;
    fsc.game_title = "G"; fsc.pages = fpage; fsc.page_count = 1;

    velum_context_t *fc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(fc, &fsc);
    API()->open(fc, g_now);
    advance_ms(fc, 700);
    render_null(fc, 1920, 1080);
    CHECK(!velum_page_has_sections(fc, 0), "the flat page must report no sections");
    CHECK(fc->page_total_h > fc->page_view_h, "the flat page must overflow");

    pad(fc, VELUM_BTN_R2); pad(fc, 0);
    CHECK(fc->item > 1 && fc->item < 19,
          "R2 on an overflowing flat page must stride by a viewport, got %d", fc->item);
    int32_t after = fc->item;
    pad(fc, VELUM_BTN_L2); pad(fc, 0);
    CHECK(fc->item == 0, "L2 must stride back to the top, got %d (from %d)", fc->item, after);
    pad(fc, VELUM_BTN_L2); pad(fc, 0);
    CHECK(fc->item == 0, "L2 must clamp at the top, got %d", fc->item);
    API()->destroy(fc);

    /* A flat page that fits keeps the PAGED_LIST meaning of the shoulder keys. */
    velum_context_t *pc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(pc, &g_schema);
    API()->open(pc, g_now);
    advance_ms(pc, 700);
    render_null(pc, 1920, 1080);
    pad(pc, VELUM_BTN_R1); pad(pc, 0);
    render_null(pc, 1920, 1080);
    const velum_item_t *pf = velum_focused_item(pc);
    CHECK(pf && pf->kind == VELUM_ITEM_PAGED_LIST,
          "the fixture must focus the paged list on its second page");
    int32_t v0 = pf ? pf->value.i : -1;
    pad(pc, VELUM_BTN_R2); pad(pc, 0);
    pf = velum_focused_item(pc);
    CHECK(pf && pf->value.i == v0 + 1,
          "on a fitting flat page R2 must still step the paged list (was %d, now %d)",
          v0, pf ? pf->value.i : -999);
    API()->destroy(pc);
}

/* The detail text: an `i` marker on the row, Y (or a tap) opens a read-only modal, and the
 * modal scrolls, settles to rest and dismisses without ever closing the menu. */
static char g_detail_buf[4096];

static void build_detail(void) {
    size_t off = (size_t)snprintf(g_detail_buf, sizeof g_detail_buf,
                                  "Infinite Stamina keeps the stamina wheel full.\n\n");
    for (int i = 0; i < 10 && off + 260 < sizeof g_detail_buf; ++i) {
        off += (size_t)snprintf(g_detail_buf + off, sizeof g_detail_buf - off,
                                "Paragraph %d: this paragraph only exists so the body is "
                                "longer than the modal, and it repeats a sentence so that it "
                                "wraps onto more than one line.\n\n", i);
    }
}

static void test_detail_and_info_modal(void) {
    build_detail();

    static velum_item_t it[3];
    static velum_page_t pg[1];
    static velum_schema_t sc;
    item(&it[0], "r_detail", "Infinite Stamina", VELUM_ITEM_SWITCH);
    it[0].detail_text = g_detail_buf;
    item(&it[1], "r_disabled", "Locked code", VELUM_ITEM_SWITCH);
    it[1].detail_text = "Still readable when the row is disabled.";
    it[1].disabled = 1;
    item(&it[2], "r_plain", "Plain row", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Details";
    pg[0].items = it; pg[0].item_count = 3;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    const velum_zone_t *zbtn = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 0, -1);
    CHECK(zbtn != NULL, "a row with a detail text must expose an info marker zone");
    if (zbtn) {
        CHECK(zbtn->h >= 44.0f * c->ui_scale - 0.5f,
              "the marker's touch target must reach 44 dp, got %.1f", (double)zbtn->h);
        const velum_zone_t *zrow0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ROW, 0, -1);
        CHECK(zrow0 && zbtn->priority > zrow0->priority,
              "the marker must win over its own row (%d vs %d)", zbtn->priority,
              zrow0 ? zrow0->priority : -1);
    }
    CHECK(find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 2, -1) == NULL,
          "a row without a detail text must expose no marker");

    /* The hint bar advertises the details action only while such a row is focused. */
    CHECK(find_text_cmd(c, velum_str(c, VELUM_STR_HINT_DETAIL), 2) != NULL,
          "the detail hint must appear while a row with a detail text is focused");

    /* The row advertises the key in place, on its own line: a square keycap holding only the
     * key, with the verb as plain text beside it. It sits after the title, nowhere near the
     * control column, so it can never read as a second switch. */
    {
        const char *hint = velum_str(c, VELUM_STR_HINT_DETAIL);
        const char *sp = strstr(hint, "  ");
        char key[16];
        size_t klen = sp ? (size_t)(sp - hint) : strlen(hint);
        if (klen >= sizeof key) klen = sizeof key - 1;
        memcpy(key, hint, klen);
        key[klen] = '\0';

        const velum_cmd_t *kkey = find_text_cmd(c, key, 2);
        CHECK(kkey != NULL, "the focused row must draw the detail key as a keycap");
        /* The hint bar repeats the same verb at the bottom of the panel, so match the one that
         * follows this row's key rather than the first copy in the list. */
        const velum_cmd_t *kverb = NULL;
        if (sp && kkey) {
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_TEXT || k->tier != 2 || !k->text) continue;
                if (strcmp(k->text, sp + 2) != 0) continue;
                if (k->x < kkey->x + kkey->max_w - 0.5f) continue;
                if (k->y > kkey->y + kkey->max_w + 0.5f) continue;
                kverb = k;
                break;
            }
        }
        CHECK(kverb != NULL, "the keycap's verb must be drawn beside the key");

        const velum_zone_t *zi = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 0, -1);
        CHECK(zi != NULL, "the cue must expose its touch target");

        if (kkey && kverb) {
            CHECK(kverb->x >= kkey->x + kkey->max_w - 0.5f,
                  "the verb must follow the key, key ends %.1f verb starts %.1f",
                  (double)(kkey->x + kkey->max_w), (double)kverb->x);
            /* The keycap under the key is a rounded square, never a capsule. */
            const velum_cmd_t *cap = NULL;
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_RECT) continue;
                if (fabsf(k->x - kkey->x) <= 0.5f && fabsf(k->w - kkey->max_w) <= 0.5f &&
                    k->y <= kkey->y + 0.5f && k->y + k->h >= kkey->y + 1.0f) {
                    cap = k;
                }
            }
            CHECK(cap != NULL, "the key must sit inside its own keycap");
            if (cap) {
                CHECK(cap->radius < cap->h * 0.5f - 0.5f,
                      "a keycap must be a rounded square, not a capsule (r=%.1f h=%.1f)",
                      (double)cap->radius, (double)cap->h);
            }
            /* The cue is anchored after the title, not floated at the row's right edge: it can
             * never be read as a second control beside the switch. */
            const velum_cmd_t *label = find_text_cmd(c, "Infinite Stamina", 1);
            CHECK(label != NULL, "the focused row must draw its label");
            if (label) {
                CHECK(kkey->x > label->x + 0.5f,
                      "the cue must follow the title, not precede it");
                CHECK(kkey->x <= label->x + label->max_w + 8.0f * c->ui_scale + 0.5f,
                      "the cue must hug the title, key x=%.1f title col ends %.1f",
                      (double)kkey->x, (double)(label->x + label->max_w));
            }
            CHECK(zi && kkey->x >= zi->x - 0.5f &&
                      kverb->x + kverb->max_w <= zi->x + zi->w + 0.5f,
                  "the cue must sit inside its own touch target, key x=%.1f zone=[%.1f..%.1f]",
                  (double)kkey->x, zi ? (double)zi->x : 0.0, zi ? (double)(zi->x + zi->w) : 0.0);
        }
        /* Only the unfocused row with details keeps the quiet `i`. */
        const velum_cmd_t *dots[8];
        int32_t dn = collect_text_cmds(c, "i", 2, dots, 8);
        CHECK(dn == 1, "only the unfocused detail row may draw the quiet `i`, got %d", dn);
        if (dn == 1) {
            const velum_cmd_t *d = dots[0];
            const velum_cmd_t *ring = NULL;
            for (int32_t i = 0; i < c->cmd_n; ++i) {
                const velum_cmd_t *k = &c->cmds[i];
                if (k->kind != VELUM_CMD_RECT) continue;
                if (k->x <= d->x + 0.5f && k->x + k->w >= d->x + d->max_w - 0.5f &&
                    k->y <= d->y + 0.5f && k->y + k->h >= d->y + 1.0f &&
                    k->h <= d->max_w + 0.5f)
                    ring = k;
            }
            CHECK(ring && ring->radius < ring->h * 0.5f - 0.5f,
                  "the quiet `i` must use the same rounded square, not a capsule");
        }
    }

    /* Y opens it. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must open the info modal, overlay=%d", c->overlay);
    CHECK(c->info.from_row == 1,
          "the modal opened from a row must remember its source");
    CHECK(c->info.title && strcmp(c->info.title, "Infinite Stamina") == 0,
          "the title must be the row label, got %s", c->info.title ? c->info.title : "(null)");
    CHECK(c->info.body && strcmp(c->info.body, g_detail_buf) == 0,
          "the body must be a copy of the detail text");

    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    CHECK(c->info.scroll_max > 0.0f, "a long body must be scrollable, max=%.1f",
          (double)c->info.scroll_max);
    CHECK(find_zone(c, VELUM_SURFACE_INFO, VELUM_ZONE_INFO_CLOSE, -1, -1) != NULL,
          "the info modal must expose its Close button");
    CHECK(find_text_cmd(c, velum_str(c, VELUM_STR_INFO_SCROLL), 2) != NULL,
          "an overflowing body must advertise the scroll hint");

    /* Scrolling: the d-pad by lines, the triggers by most of a viewport. */
    float t0 = c->info.scroll_target;
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->info.scroll_target > t0, "Down must scroll the modal down");
    float t1 = c->info.scroll_target;
    pad(c, VELUM_BTN_R2); pad(c, 0);
    CHECK(c->info.scroll_target > t1, "R2 must scroll the modal by most of a viewport");
    float t2 = c->info.scroll_target;
    pad(c, VELUM_BTN_UP); pad(c, 0);
    CHECK(c->info.scroll_target < t2, "Up must scroll back");
    pad(c, VELUM_BTN_L2); pad(c, 0);
    CHECK(c->info.scroll_target <= t1, "L2 must scroll back by the same viewport step");
    for (int i = 0; i < 40; ++i) { pad(c, VELUM_BTN_UP); pad(c, 0); }
    CHECK(c->info.scroll_target == 0.0f, "scrolling up must clamp at the top, got %.2f",
          (double)c->info.scroll_target);

    /* The wheel scrolls the modal, not the list underneath it. */
    float root_before = c->scroll_target;
    pt_event(c, VELUM_POINTER_SCROLL, 600.0f, 400.0f, 2.0f);
    CHECK(c->info.scroll_target > 0.0f, "the wheel must scroll the info modal");
    CHECK(c->scroll_target == root_before, "the wheel must not reach the root list (%.1f vs %.1f)",
          (double)c->scroll_target, (double)root_before);

    /* It settles: no spring keeps asking for frames once the scroll comes to rest. */
    advance_ms(c, 1200);
    CHECK(velum_spring_rest(&c->info.scroll), "the info scroll must reach rest");
    CHECK(!API()->want_frame(c, g_now), "a settled info modal must reach 0 fps idle");

    /* B dismisses it and the menu stays open. */
    pad(c, VELUM_BTN_B); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "B must pop the info modal");
    CHECK(API()->lifecycle(c) == VELUM_STATE_OPEN, "B must keep the menu open");
    advance_ms(c, 900);
    CHECK(c->info.title == NULL && c->info.body == NULL,
          "the strings must be freed once the closing fade has settled");

    /* A dismisses it too: reading is not a two-step flow. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must reopen the modal");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "A must dismiss the info modal and keep the menu open");
    advance_ms(c, 900);

    /* So does Y, the pointer Close button, and an outside tap. */
    pad(c, VELUM_BTN_Y); pad(c, 0);
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "a second Y must dismiss the modal");
    advance_ms(c, 900);

    pad(c, VELUM_BTN_Y); pad(c, 0);
    advance_ms(c, 300);
    render_null(c, 1920, 1080);
    const velum_zone_t *zclose = find_zone(c, VELUM_SURFACE_INFO, VELUM_ZONE_INFO_CLOSE, -1, -1);
    CHECK(zclose != NULL, "the info modal must expose its Close button");
    if (zclose) pt_click(c, zone_cx(zclose), zone_cy(zclose));
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "the Close button must dismiss the modal and keep the menu open");
    advance_ms(c, 900);

    pad(c, VELUM_BTN_Y); pad(c, 0);
    advance_ms(c, 300);
    pt_event(c, VELUM_POINTER_UP, 4.0f, 4.0f, 0.0f);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an outside tap must dismiss the modal and keep the menu open");
    advance_ms(c, 900);

    /* A row with no detail text: Y is a no-op, never an empty modal. */
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "r_plain") == 0, "focus must reach the plain row");
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Y on a row without a detail text must do nothing");

    /* A disabled row still shows its details: reading changes no value. */
    pad(c, VELUM_BTN_UP); pad(c, 0);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "r_disabled") == 0, "focus must reach the disabled row");
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_INFO, "Y must open the details of a disabled row");
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    render_null(c, 1920, 1080);
    const velum_zone_t *zd = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_INFO_BTN, 1, -1);
    CHECK(zd != NULL, "a disabled row must keep its marker");
    if (zd) pt_click(c, zone_cx(zd), zone_cy(zd));
    CHECK(c->overlay == VELUM_OVERLAY_INFO,
          "tapping a disabled row's marker must open its details");
    CHECK(c->info.from_row == 1,
          "a marker tap must remember its source row too");
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    /* The host may open the modal itself, with text that belongs to no row. */
    API()->open_info_modal(c, "Host Title", "Host Body", g_now);
    CHECK(c->overlay == VELUM_OVERLAY_INFO && c->info.title &&
          strcmp(c->info.title, "Host Title") == 0,
          "open_info_modal must push the surface");
    CHECK(c->info.from_row == 0,
          "a host-opened modal has no source row, got %d", c->info.from_row);
    pad(c, VELUM_BTN_B); pad(c, 0);
    advance_ms(c, 900);

    /* A closed or closing menu ignores it. */
    API()->request_close(c, g_now);
    API()->open_info_modal(c, "Late", "Late", g_now);
    CHECK(c->overlay == VELUM_OVERLAY_NONE,
          "a closing menu must ignore open_info_modal");
    CHECK(c->info.title == NULL, "an ignored open must not leak its strings");
    API()->destroy(c);
}

/* set_page replaces one page in place: other pages keep their values and restart baselines, the
 * page's own title survives a NULL, focus is restored by id, and a stale overlay is dropped. */
static void test_set_page_preserves_other_pages(void) {
    static velum_item_t g_items2[4];
    static velum_page_t g_pages2[2];
    static velum_schema_t g_scope;
    static const char *const k_opts3[] = { "A", "B", "C" };

    item(&g_items2[0], "sr", "Super Resolution", VELUM_ITEM_SWITCH);
    g_items2[0].has_default = 1;
    item(&g_items2[1], "fps", "Frame Rate", VELUM_ITEM_SEGMENTED);
    g_items2[1].value.i = 2; g_items2[1].default_value.i = 2; g_items2[1].has_default = 1;
    g_items2[1].options = k_fps; g_items2[1].option_count = 5;
    g_items2[1].apply_mode = VELUM_APPLY_RESTART_REQUIRED;
    item(&g_items2[2], "c1", "First code", VELUM_ITEM_SWITCH);
    item(&g_items2[3], "c2", "Second code", VELUM_ITEM_PAGED_LIST);
    g_items2[3].options = k_opts3; g_items2[3].option_count = 3; g_items2[3].page_size = 2;

    memset(g_pages2, 0, sizeof g_pages2);
    g_pages2[0].struct_size = (uint32_t)sizeof g_pages2[0];
    g_pages2[0].id = "graphics"; g_pages2[0].title = "Graphics"; g_pages2[0].glyph = "G";
    g_pages2[0].items = &g_items2[0]; g_pages2[0].item_count = 2;
    g_pages2[1].struct_size = (uint32_t)sizeof g_pages2[1];
    g_pages2[1].id = "cheats"; g_pages2[1].title = "Cheats"; g_pages2[1].glyph = "C";
    g_pages2[1].items = &g_items2[2]; g_pages2[1].item_count = 2;

    memset(&g_scope, 0, sizeof g_scope);
    g_scope.struct_size = (uint32_t)sizeof g_scope;
    g_scope.game_title = "G"; g_scope.pages = g_pages2; g_scope.page_count = 2;

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_scope);
    API()->open(c, g_now);
    advance_ms(c, 700);

    /* Leave a restart-pending edit on the page we are not replacing. */
    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.i = 4;
    API()->set_value(c, "fps", &v);
    CHECK(API()->needs_restart(c), "the fixture needs a restart-pending value");

    pad(c, VELUM_BTN_R1); pad(c, 0);
    render_null(c, 1920, 1080);
    focus_id(c, "c2");
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "c2") == 0, "focus must be on c2 before the swap");

    /* Replace the cheats page: c2 survives at a new index, a row is added, title/glyph NULL. */
    static velum_item_t n_items[3];
    static velum_page_t n_page;
    item(&n_items[0], "c0new", "Brand new", VELUM_ITEM_SWITCH);
    item(&n_items[1], "c2", "Second code", VELUM_ITEM_PAGED_LIST);
    n_items[1].options = k_opts3; n_items[1].option_count = 3; n_items[1].page_size = 2;
    n_items[1].value.i = 1;
    item(&n_items[2], "c3", "Third code", VELUM_ITEM_SWITCH);
    memset(&n_page, 0, sizeof n_page);
    n_page.struct_size = (uint32_t)sizeof n_page;
    n_page.id = "cheats";
    n_page.title = NULL;         /* keep the existing title */
    n_page.glyph = NULL;         /* and the existing glyph */
    n_page.items = n_items; n_page.item_count = 3;

    API()->set_page(c, "cheats", &n_page);
    CHECK(c->page_count == 2, "set_page must not add or remove pages");
    CHECK(c->pages[1].title && strcmp(c->pages[1].title, "Cheats") == 0,
          "a NULL title must keep the page's own, got %s",
          c->pages[1].title ? c->pages[1].title : "(null)");
    CHECK(c->pages[1].glyph && strcmp(c->pages[1].glyph, "C") == 0,
          "a NULL glyph must keep the page's own");
    CHECK(c->pages[1].item_count == 3, "the page must carry the new count");
    CHECK(c->item_total == 5, "the flat array must be resized, got %u", c->item_total);

    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "c2") == 0,
          "focus must follow the row's id, got %s", f && f->id ? f->id : "(none)");
    CHECK(c->item == 1, "c2 now sits at focus index 1, got %d", c->item);
    CHECK(API()->get_value(c, "c2", &v) && v.i == 1,
          "a surviving row keeps the value the host passed, got %d", v.i);

    /* The other page is untouched: value and restart baseline both survived. */
    CHECK(API()->get_value(c, "fps", &v) && v.i == 4,
          "the untouched page must keep its value, got %d", v.i);
    CHECK(API()->needs_restart(c), "the untouched page must keep its restart baseline");

    /* Replacing again with a page that no longer contains the focused id: focus resets. */
    render_null(c, 1920, 1080);
    c->scroll_target = 40.0f;      /* give the reset something to clear */
    static velum_page_t e_page;
    item(&n_items[0], "only", "Only row", VELUM_ITEM_SWITCH);
    memset(&e_page, 0, sizeof e_page);
    e_page.struct_size = (uint32_t)sizeof e_page;
    e_page.id = "cheats";
    e_page.items = n_items; e_page.item_count = 1;
    API()->set_page(c, "cheats", &e_page);
    CHECK(c->item == 0, "a missing focused id must reset focus to the top, got %d", c->item);
    CHECK(c->scroll_target == 0.0f, "a reset focus must also reset the scroll, got %.1f",
          (double)c->scroll_target);
    f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "only") == 0, "focus must land on the new first row");

    /* A stale option overlay cannot outlive the page it was built from. */
    static velum_item_t o_items[1];
    static velum_page_t o_page;
    item(&o_items[0], "pick", "Pick", VELUM_ITEM_PAGED_LIST);
    o_items[0].options = k_opts3; o_items[0].option_count = 3; o_items[0].page_size = 2;
    memset(&o_page, 0, sizeof o_page);
    o_page.struct_size = (uint32_t)sizeof o_page;
    o_page.id = "cheats";
    o_page.items = o_items; o_page.item_count = 1;
    API()->set_page(c, "cheats", &o_page);
    advance_ms(c, 400);
    render_null(c, 1920, 1080);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "the fixture must open the option list");
    API()->set_page(c, "cheats", &e_page);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "set_page must drop a stale overlay, got %d",
          c->overlay);
    API()->destroy(c);
}

/* set_item_state patches one row's runtime chrome without moving focus or rebuilding a page. */
static void test_set_item_state(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 700);
    render_null(c, 1920, 1080);

    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    CHECK(c->item == 1, "focus must be on the second row, got %d", c->item);

    const velum_item_t *sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr != NULL, "the fixture must contain sr");
    if (!sr) { API()->destroy(c); return; }

    API()->set_item_state(c, "sr", 1, "2 / 6");
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 1, "set_item_state must disable the row");
    CHECK(sr && sr->right_badge && strcmp(sr->right_badge, "2 / 6") == 0,
          "set_item_state must set the badge, got %s",
          sr && sr->right_badge ? sr->right_badge : "(null)");
    CHECK(c->item == 1, "patching a row must not move focus, got %d", c->item);

    /* -1 and NULL mean "leave it alone". */
    API()->set_item_state(c, "sr", -1, NULL);
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 1, "-1 must leave the disabled flag alone");
    CHECK(sr && sr->right_badge && strcmp(sr->right_badge, "2 / 6") == 0,
          "NULL must leave the badge alone");

    /* An empty string clears the badge. */
    API()->set_item_state(c, "sr", 0, "");
    sr = velum_find_item(c, "sr", NULL, NULL);
    CHECK(sr && sr->disabled == 0, "0 must re-enable the row");
    CHECK(sr && sr->right_badge == NULL, "an empty badge must be freed, got %s",
          sr && sr->right_badge ? sr->right_badge : "(null)");

    /* An unknown id is a no-op, not a crash. */
    int32_t before = c->item;
    API()->set_item_state(c, "nope", 1, "x");
    CHECK(c->item == before, "an unknown id must change nothing");

    /* The badge draws in the row, in the control column. Only a ROW draws its right_badge, so
     * the draw half of this test uses the ROW on the second page. */
    pad(c, VELUM_BTN_R1); pad(c, 0);      /* page 1: "resetall" is a ROW */
    render_null(c, 1920, 1080);
    API()->set_item_state(c, "resetall", -1, "2 / 6");
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "2 / 6", 1) != NULL, "a ROW's right badge must be drawn");
    API()->destroy(c);
}

/* on_change reports user-driven value changes and nothing else, and survives a callback that
 * replaces the page or patches a row from underneath it. */
static int g_chg_n = 0;
static char g_chg_id[32];
static velum_value_t g_chg_val;
static velum_context_t *g_chg_ctx = NULL;
static int g_chg_hook = 0;
static velum_page_t g_chg_page;
static velum_item_t g_chg_pitems[1];

static void change_cb(void *user, const char *id, velum_value_t value) {
    (void)user;
    ++g_chg_n;
    snprintf(g_chg_id, sizeof g_chg_id, "%s", (id && *id) ? id : "");
    g_chg_val = value;
    if (!g_chg_ctx) return;
    if (g_chg_hook == 1) {
        API()->set_item_state(g_chg_ctx, "fps", 1, "hooked");
    } else if (g_chg_hook == 2) {
        API()->set_page(g_chg_ctx, "graphics", &g_chg_page);
    }
}

static void test_on_change_callback(void) {
    static const char *const k_hook_opts[] = { "Off", "On" };

    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 700);
    API()->set_on_change(c, change_cb);
    g_chg_ctx = c;
    g_chg_hook = 0;

    /* A switch toggle. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1, "a switch toggle must report once, got %d", g_chg_n);
    CHECK(strcmp(g_chg_id, "sr") == 0, "the reported id must be the row's, got %s", g_chg_id);
    CHECK(g_chg_val.i == 1, "the reported value must be the new one, got %d", g_chg_val.i);

    /* A slider step. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "sharp");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "sharp") == 0,
          "a slider step must report once (n=%d id=%s)", g_chg_n, g_chg_id);
    CHECK(g_chg_val.f > 60.0f, "the slider value must have stepped, got %.1f",
          (double)g_chg_val.f);

    /* A segmented step, and the same key at the boundary: no change, no report. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "fps");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "fps") == 0,
          "a segmented step must report once (n=%d)", g_chg_n);
    CHECK(g_chg_val.i == 3, "the value must have stepped from 2 to 3, got %d", g_chg_val.i);

    velum_value_t v;
    memset(&v, 0, sizeof v);
    v.i = 4;
    API()->set_value(c, "fps", &v);
    g_chg_n = 0; g_chg_id[0] = 0;
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 0, "a step that clamps to the same value must not report, got %d", g_chg_n);

    /* A host set_value is not a user change. */
    g_chg_n = 0;
    API()->set_value(c, "fps", &v);
    CHECK(g_chg_n == 0, "set_value must never report, got %d", g_chg_n);

    /* X resets to the default and reports it. */
    g_chg_n = 0; g_chg_id[0] = 0;
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "fps") == 0, "X must report the reset");
    CHECK(g_chg_val.i == 2, "the reset must report the default, got %d", g_chg_val.i);

    /* Committing an option list reports once. */
    g_chg_n = 0; g_chg_id[0] = 0;
    focus_id(c, "filter");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_LIST, "the fixture must open the filter list");
    pad(c, VELUM_BTN_DOWN); pad(c, 0);
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_chg_n == 1 && strcmp(g_chg_id, "filter") == 0,
          "committing a list must report once (n=%d id=%s)", g_chg_n, g_chg_id);

    /* A callback that patches a row from inside the report is safe. */
    g_chg_hook = 1;
    g_chg_n = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    const velum_item_t *fps = velum_find_item(c, "fps", NULL, NULL);
    CHECK(g_chg_n == 1, "the hooked change must still report once");
    CHECK(fps && fps->disabled == 1, "the callback's patch must have landed");
    CHECK(fps && fps->right_badge && strcmp(fps->right_badge, "hooked") == 0,
          "the callback's badge must have landed");
    CHECK(API()->lifecycle(c) != VELUM_STATE_CLOSING_WAIT_RELEASE,
          "the menu must still be open after a re-entrant patch");
    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the layout must still run after a re-entrant patch");

    /* Detaching stops the reporting. */
    API()->set_on_change(c, NULL);
    g_chg_hook = 0;
    g_chg_n = 0;
    focus_id(c, "sr");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(g_chg_n == 0, "a detached callback must not fire, got %d", g_chg_n);
    API()->destroy(c);

    /* A callback that replaces the whole page from inside the report must not crash. */
    g_chg_page.struct_size = (uint32_t)sizeof g_chg_page;
    memset(&g_chg_page, 0, sizeof g_chg_page);
    g_chg_page.struct_size = (uint32_t)sizeof g_chg_page;
    g_chg_page.id = "graphics";
    g_chg_page.title = "Replaced";
    g_chg_page.items = g_chg_pitems; g_chg_page.item_count = 1;
    memset(&g_chg_pitems[0], 0, sizeof g_chg_pitems[0]);
    g_chg_pitems[0].struct_size = (uint32_t)sizeof g_chg_pitems[0];
    g_chg_pitems[0].id = "only";
    g_chg_pitems[0].label = "Only";
    g_chg_pitems[0].kind = VELUM_ITEM_SEGMENTED;
    g_chg_pitems[0].focusable = 1;
    g_chg_pitems[0].options = k_hook_opts; g_chg_pitems[0].option_count = 2;

    velum_context_t *rc = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    API()->set_schema(rc, &g_schema);
    API()->open(rc, g_now);
    advance_ms(rc, 700);
    API()->set_on_change(rc, change_cb);
    g_chg_ctx = rc;
    g_chg_hook = 2;
    g_chg_n = 0;
    pad(rc, VELUM_BTN_RIGHT); pad(rc, 0);      /* toggles sr, callback replaces page 0 */
    CHECK(g_chg_n == 1, "the replacing change must report once, got %d", g_chg_n);
    CHECK(rc->pages[0].item_count == 1, "the callback's page must have landed");
    CHECK(rc->item_total >= 2, "the flat array must have been rebuilt, got %u", rc->item_total);
    render_null(rc, 1920, 1080);
    CHECK(rc->cmd_n > 0, "the layout must still run after a re-entrant set_page");
    g_chg_hook = 0;
    g_chg_ctx = NULL;
    API()->destroy(rc);
}

/* An action strip is one focus stop holding up to four verbs. Moving inside it is a cursor move,
 * not a value change; firing a button is an action, and a destructive one can ask first. Neither
 * path may ever call on_change: a host that mirrors values would otherwise store a button index
 * as if it were a setting. */
static int g_ab_action_n = 0;
static char g_ab_action_id[32];
static void ab_action_cb(void *user, const char *id) {
    (void)user;
    ++g_ab_action_n;
    g_ab_action_id[0] = 0;
    if (id) snprintf(g_ab_action_id, sizeof g_ab_action_id, "%s", id);
}

static int g_ab_change_n = 0;
static void ab_change_cb(void *user, const char *id, velum_value_t v) {
    (void)user; (void)id; (void)v; ++g_ab_change_n;
}

static void test_action_bar(void) {
    static velum_item_t it[2];
    static velum_action_btn_t btns[4];
    static velum_page_t pg[1];
    static velum_schema_t sc;

    memset(btns, 0, sizeof btns);
    for (int i = 0; i < 4; ++i) btns[i].struct_size = (uint32_t)sizeof btns[i];
    btns[0].id = "reimport";   btns[0].label = "Re-import";
    btns[1].id = "disable";    btns[1].label = "Disable All";
    btns[2].id = "clear";      btns[2].label = "Clear";
    btns[2].destructive = 1;
    btns[2].confirm_title = "Clear all cheats?";
    btns[2].confirm_body = "The imported file will be removed.";
    btns[3].id = "spare";      btns[3].label = "Spare";
    btns[3].disabled = 1;

    memset(it, 0, sizeof it);
    it[0].struct_size = (uint32_t)sizeof it[0];
    it[0].id = "toolbar"; it[0].label = "Toolbar";
    it[0].kind = VELUM_ITEM_ACTION_BAR; it[0].focusable = 1;
    it[0].actions = btns; it[0].action_count = 4;
    item(&it[1], "row", "A plain row", VELUM_ITEM_SWITCH);

    memset(pg, 0, sizeof pg);
    pg[0].struct_size = (uint32_t)sizeof pg[0];
    pg[0].id = "p"; pg[0].title = "Bar";
    pg[0].items = it; pg[0].item_count = 2;
    memset(&sc, 0, sizeof sc);
    sc.struct_size = (uint32_t)sizeof sc;
    sc.game_title = "G"; sc.pages = pg; sc.page_count = 1;

    /* The action callback is a config field, so this fixture builds its own context: the test
     * has to see which button id fired. */
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = ab_action_cb;
    velum_context_t *c = API()->create(&cfg);
    API()->set_schema(c, &sc);
    API()->open(c, g_now);
    API()->set_on_change(c, ab_change_cb);
    g_ab_action_n = 0;
    g_ab_change_n = 0;
    advance_ms(c, 700);    render_null(c, 1920, 1080);

    /* One focus stop, and it is the strip. */
    CHECK(velum_page_visible_focusable(c, 0) == 2,
          "the strip and the switch must be the only stops, got %d",
          velum_page_visible_focusable(c, 0));
    const velum_item_t *f = velum_focused_item(c);
    CHECK(f && f->id && strcmp(f->id, "toolbar") == 0, "focus must start on the strip");
    CHECK(c->items[0].value.i == 0, "the cursor must start on the first enabled button, got %d",
          c->items[0].value.i);

    /* One button zone per button, even the disabled one, so the row has no dead holes. */
    int32_t zn = 0;
    for (int32_t i = 0; i < c->zone_n; ++i)
        if (c->zones[i].surface == VELUM_SURFACE_ROOT &&
            c->zones[i].part == VELUM_ZONE_ACTION_BTN) ++zn;
    CHECK(zn == 4, "the strip must expose one zone per button, found %d", zn);

    /* Every button is drawn, and the row ring is suppressed in favour of the strip's own
     * emphasis inside the buttons. */
    CHECK(find_text_cmd(c, "Re-import", 2) != NULL, "the first button must be drawn");
    CHECK(find_text_cmd(c, "Clear", 2) != NULL, "the destructive button must be drawn");
    const velum_zone_t *z0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 0);
    const velum_zone_t *z3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 3);
    CHECK(z0 && z3, "the first and last buttons must have zones");
    if (z0 && z3) {
        CHECK(fabsf(z0->w - z3->w) < 0.5f,
              "the buttons must be equal width (%.1f vs %.1f)", (double)z0->w, (double)z3->w);
        CHECK(z3->x > z0->x, "the last button must sit to the right of the first");
        float span = z0->w * 4.0f + c->theme.button_gap * c->ui_scale * 3.0f;
        CHECK(fabsf(z3->x + z3->w - (z0->x + span)) < 1.0f,
              "the four cells and their gutters must fill one content column");
    }

    /* Right steps, skipping the disabled fourth button and clamping at the last enabled one. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "Right must move to the second button, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2, "Right must move to the destructive button, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2,
          "Right must skip the disabled button and clamp at it, got %d", c->items[0].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 1, "Left must step back, got %d", c->items[0].value.i);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "Left must clamp at the first button, got %d",
          c->items[0].value.i);
    CHECK(g_ab_change_n == 0, "moving inside a strip must never call on_change, got %d",
          g_ab_change_n);
    CHECK(g_ab_action_n == 0, "moving inside a strip must never fire an action, got %d",
          g_ab_action_n);

    /* A fires the selected button with its own id, and the menu stays open. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 1, "A must fire the selected button, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "reimport") == 0,
          "the action must report the button id, got %s", g_ab_action_id);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "an unconfirmed button must not open or close anything");
    CHECK(g_ab_change_n == 0, "firing a button must never call on_change");

    /* A destructive button asks first, and the safe default is Cancel. */
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->items[0].value.i == 2, "the destructive button must be selected");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM,
          "a button with a confirm_title must open the confirmation, overlay=%d", c->overlay);
    CHECK(c->overlay_sel == 0, "a destructive confirm must open on Cancel, got %d",
          c->overlay_sel);
    CHECK(c->overlay_action_idx == 2,
          "the confirmation must remember which button it belongs to, got %d",
          c->overlay_action_idx);
    render_null(c, 1920, 1080);
    CHECK(find_text_cmd(c, "Clear all cheats?", 0) != NULL,
          "the confirmation must use the button's own title");
    CHECK(find_text_cmd(c, "The imported file will be removed.", 2) != NULL,
          "the confirmation must use the button's own body");

    /* Cancel: nothing fires. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 1, "Cancel must not fire the action, got %d", g_ab_action_n);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Cancel must close the confirmation");
    advance_ms(c, 900);

    /* Confirm: it fires with the button's id. */
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_CONFIRM, "A must reopen the confirmation");
    pad(c, VELUM_BTN_RIGHT); pad(c, 0);
    CHECK(c->overlay_sel == 1, "Right must move to Confirm");
    pad(c, VELUM_BTN_A); pad(c, 0);
    CHECK(g_ab_action_n == 2, "Confirm must fire once, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "clear") == 0,
          "a strip confirmation must report the button id, got %s", g_ab_action_id);
    CHECK(c->overlay == VELUM_OVERLAY_NONE && API()->lifecycle(c) == VELUM_STATE_OPEN,
          "Confirm must close the modal and keep the menu open");
    advance_ms(c, 900);

    /* The host can grey out one verb by its own id, and a selection may not sit on it. */
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    pad(c, VELUM_BTN_LEFT); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "the first button must be selected");
    API()->set_item_state(c, "reimport", 1, NULL);
    CHECK(c->items[0].actions[0].disabled == 1, "the button must be disabled by its own id");
    CHECK(c->items[0].value.i == 1,
          "a selection must move off a newly disabled button, got %d", c->items[0].value.i);
    CHECK(c->items[0].disabled == 0, "disabling a button must not disable the whole strip");
    API()->set_item_state(c, "reimport", 0, NULL);
    CHECK(c->items[0].actions[0].disabled == 0, "the button must re-enable");
    CHECK(API()->get_value(c, "toolbar", NULL) == 1,
          "the strip must still be findable by its item id");

    /* A pointer tap selects on DOWN and fires on UP; a disabled button does neither. */
    render_null(c, 1920, 1080);
    const velum_zone_t *zb0 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 0);
    CHECK(zb0 != NULL, "the first button must still have a zone");
    if (zb0) pt_click(c, zone_cx(zb0), zone_cy(zb0));
    CHECK(g_ab_action_n == 3, "a pointer tap must fire the button, got %d", g_ab_action_n);
    CHECK(strcmp(g_ab_action_id, "reimport") == 0,
          "a pointer tap must report the tapped id, got %s", g_ab_action_id);

    API()->set_item_state(c, "spare", 0, NULL);
    API()->set_item_state(c, "spare", 1, NULL);
    render_null(c, 1920, 1080);
    const velum_zone_t *zb3 = find_zone(c, VELUM_SURFACE_ROOT, VELUM_ZONE_ACTION_BTN, 0, 3);
    CHECK(zb3 != NULL, "a disabled button keeps its zone");
    if (zb3) pt_click(c, zone_cx(zb3), zone_cy(zb3));
    CHECK(g_ab_action_n == 3, "a disabled button must not fire, got %d", g_ab_action_n);
    CHECK(g_ab_change_n == 0, "no path through a strip may call on_change, got %d",
          g_ab_change_n);

    /* X has nothing to reset on a strip, and Y does nothing without a detail text. */
    API()->set_on_change(c, NULL);
    pad(c, VELUM_BTN_X); pad(c, 0);
    CHECK(c->items[0].value.i == 0, "X must not reset a strip cursor, got %d",
          c->items[0].value.i);
    pad(c, VELUM_BTN_Y); pad(c, 0);
    CHECK(c->overlay == VELUM_OVERLAY_NONE, "Y on a strip without details must do nothing");
    API()->destroy(c);
}

/* A page far larger than any screen: the layout culls to the viewport, so a 250-item page costs
 * no more draw commands than a small one and never runs into a fixed cap. */static void test_large_page_viewport_culling(void) {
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

int main(void) {
    printf("velum core tests\n");
    build_schema();
    test_scroll_clamped();
    test_spring();
    test_unit_spring_precision();
    test_idle_after_open();
    test_panel_and_backdrop_motion(VELUM_LAYOUT_DRAWER_LEFT);
    test_panel_and_backdrop_motion(VELUM_LAYOUT_CARD_CENTER);
    test_focus_and_tab_motion();
    test_widget_motion();
    test_overlay_and_modal_motion();
    test_toast_motion();
    test_toast_stale_dt();
    test_toast_anchors();
    test_lifecycle();
    test_focus_and_visibility();
    test_reset_and_restart();
    test_overlays();
    test_key_release_drain();
    test_layout_and_hit();
    test_hit_zones();
    test_pointer_root();
    test_pointer_label_inert();
    test_pointer_overlay_pager();
    test_focus_pill_not_clipped(VELUM_LAYOUT_DRAWER_LEFT);
    test_focus_pill_not_clipped(VELUM_LAYOUT_CARD_CENTER);
    test_clip_stack_balance();
    test_schema_lifecycle_cleanup();
    test_restart_badge();
    test_restart_baseline();
    test_segmented_collapse();
    test_overlay_gutter_and_pager();
    test_overlay_ticker();
    test_row_ticker();
    test_select_stepper();
    test_theme_contrast();
    test_contrast_on_composited_panel();
    test_modal_body_wraps();
    test_modal_body_wraps_cjk();
    test_modal_body_clamps();
    test_modal_grows_for_body();
    test_user_scale();
    test_language_switch_keeps_values();
    test_theme_completion();
    test_set_theme_preserves_state();
    test_parchment_theme_and_surface_tokens();
    test_chrome_strings();
    test_gamepad_type_labels();
    test_gamepad_type_preserves_state();
    test_gamepad_strings_priority();
    test_abi_short_structs();
    test_gamepad_type_keeps_semantics();
    test_padtest_open_guard();
    test_padtest_swallows_input();
    test_padtest_hold_exit();
    test_padtest_pointer();
    test_padtest_idle_and_wake();
    test_padtest_families_and_bounds();
    test_padtest_old_gamepad_struct();
    test_static_items_and_focus();
    test_section_and_page_jump();
    test_detail_and_info_modal();
    test_set_page_preserves_other_pages();
    test_set_item_state();
    test_on_change_callback();
    test_action_bar();
    test_large_page_viewport_culling();
    test_vk_attach_guards();
    test_dlopen();

    printf("%d checks, %d failed\n", g_checks, g_fail);
    printf("%s\n", g_fail ? "TESTS FAILED" : "ALL TESTS PASSED");
    return g_fail ? 1 : 0;
}