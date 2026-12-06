/* Headless logic tests. No GPU, no window: springs, focus, visibility, overlays and the
 * key-release handshake must all be provable without a display. */
#include "../src/velum_internal.h"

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

static void test_layout_and_hit(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_CARD_CENTER);
    API()->set_schema(c, &g_schema);
    API()->open(c, g_now);
    advance_ms(c, 800);

    render_null(c, 1920, 1080);
    CHECK(c->cmd_n > 0, "the layout must have produced commands");
    CHECK(c->row_n > 0, "the layout must have produced hit-testable rows");
    CHECK(c->tab_n == 2, "the card must have one tab per page, got %d", c->tab_n);

    CHECK(c->panel_x >= 95.0f, "the panel must clear the left inset (x=%.1f)", c->panel_x);
    CHECK(c->panel_x + c->panel_w <= 1920.0f - 95.0f,
          "the panel must clear the right inset (right=%.1f)", c->panel_x + c->panel_w);
    CHECK(c->panel_y >= 23.0f, "the panel must clear the top inset (y=%.1f)", c->panel_y);

    float rx = c->rows[0].x + c->rows[0].w * 0.5f;
    float ry = c->rows[0].y + c->rows[0].h * 0.5f;
    CHECK(velum_hit_test(c, rx, ry, 0.0f) >= 0, "a click on a row must hit it");
    CHECK(velum_hit_test(c, 4.0f, 4.0f, 0.0f) == -3, "a click outside the panel must report -3");

    int32_t tabx = (int32_t)(c->tabs[1].x + c->tabs[1].w * 0.5f);
    int32_t taby = (int32_t)(c->tabs[1].y + c->tabs[1].h * 0.5f);
    CHECK(velum_hit_test(c, (float)tabx, (float)taby, 0.0f) == -2, "a click on a tab must switch pages");
    CHECK(c->page == 1, "the tab click must select page 1, page=%d", c->page);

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
 * A pure-white game frame is the worst case for a dark panel. */
static float composite_luminance(const velum_theme_t *t, int white_frame, int raised) {
    float g = white_frame ? 1.0f : 0.0f;
    float dim = velum_srgb_to_linear1(t->bg_dim.r);
    float bg = g + (dim - g) * t->bg_dim.a;         /* backdrop dim */
    const velum_color_t *s = raised ? &t->surface_raised : &t->surface;
    float sr = velum_srgb_to_linear1(s->r);
    return sr * s->a + bg * (1.0f - s->a);          /* src-over, premultiplied */
}

static void test_contrast_on_composited_panel(void) {
    const velum_theme_preset_t presets[2] = { VELUM_THEME_CONSOLE_OBSIDIAN,
                                              VELUM_THEME_HORIZON_SLATE };
    const char *names[2] = { "obsidian", "slate" };

    for (int i = 0; i < 2; ++i) {
        velum_theme_t t;
        velum_theme_builtin(&t, presets[i]);
        float ink = velum_srgb_to_linear1(t.text_primary.r);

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

/* Chrome strings: defaults when unset, per-field override when set. */
static void test_chrome_strings(void) {
    velum_context_t *c = make_ctx(VELUM_LAYOUT_DRAWER_LEFT);
    CHECK(strcmp(velum_str(c, VELUM_STR_CANCEL), "Cancel") == 0, "default cancel string");
    CHECK(strcmp(velum_str(c, VELUM_STR_COUNTER_FMT), "%d / %d") == 0, "default counter format");
    API()->destroy(c);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    VELUM_INIT_STRUCT(&cfg.strings);
    cfg.strings.cancel = "取消";
    cfg.strings.settings_title = "设置";
    /* Everything else left NULL must fall back individually, not wholesale. */

    velum_context_t *z = API()->create(&cfg);
    CHECK(z != NULL, "create with partial strings must succeed");
    if (!z) return;
    CHECK(strcmp(velum_str(z, VELUM_STR_CANCEL), "取消") == 0, "an overridden string is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_SETTINGS), "设置") == 0, "a second override is used");
    CHECK(strcmp(velum_str(z, VELUM_STR_CONFIRM), "Confirm") == 0,
          "an unset string keeps its default, got %s", velum_str(z, VELUM_STR_CONFIRM));
    API()->destroy(z);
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
        }
        CHECK(get(VELUM_API_VERSION + 7) == NULL, "an unknown version must return NULL");
    }
    dlclose(h);
}

/* ------------------------------------------------------------------------------------------ */

int main(void) {
    printf("velum core tests\n");
    build_schema();
    test_spring();
    test_lifecycle();
    test_focus_and_visibility();
    test_reset_and_restart();
    test_overlays();
    test_key_release_drain();
    test_layout_and_hit();
    test_focus_pill_not_clipped(VELUM_LAYOUT_DRAWER_LEFT);
    test_focus_pill_not_clipped(VELUM_LAYOUT_CARD_CENTER);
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
    test_chrome_strings();
    test_dlopen();

    printf("%d checks, %d failed\n", g_checks, g_fail);
    printf("%s\n", g_fail ? "TESTS FAILED" : "ALL TESTS PASSED");
    return g_fail ? 1 : 0;
}