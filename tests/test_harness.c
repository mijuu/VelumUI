/* The shared fixtures declared in test_harness.h. */
#include "test_harness.h"

#include <stdlib.h>
#include <string.h>

int g_fail = 0;
int g_checks = 0;

int g_actions = 0;

void on_action(void *user, const char *id) { (void)user; (void)id; ++g_actions; }

const velum_api_t *API(void) { return velum_get_api(VELUM_API_VERSION); }

velum_context_t *make_ctx(velum_layout_preset_t layout) {
    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend = VELUM_BACKEND_NULL;
    cfg.layout_preset = layout;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action = on_action;
    return API()->create(&cfg);
}

int64_t g_now = 1000000000ll;

void pad(velum_context_t *c, uint32_t buttons) {
    velum_gamepad_t p;
    VELUM_INIT_STRUCT(&p);
    p.buttons = buttons;
    API()->submit_gamepad(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
}

void advance_ms(velum_context_t *c, int ms) {
    for (int i = 0; i < ms / 8; ++i) {
        g_now += 8000000ll;
        (void)API()->want_frame(c, g_now);
    }
}

/* ------------------------------------------------------------------------------------------ */

const char *const k_options[] = { "Off", "Low", "Medium", "High", "Ultra" };

const char *const k_fps[] = { "30", "40", "60", "90", "120" };

const char *const k_cheats[] = { "Infinite health", "Infinite ammo", "Max money" };

velum_item_t g_items[6];

velum_page_t g_pages[2];

velum_schema_t g_schema;

void item(velum_item_t *it, const char *id, const char *label, velum_item_kind_t kind) {
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id; it->label = label; it->kind = kind; it->is_static = 0;
}

void build_schema(void) {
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

void render_null(velum_context_t *c, uint32_t w, uint32_t h) {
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

const velum_cmd_t *find_text_cmd(velum_context_t *c, const char *s, int32_t tier) {
    for (int32_t i = 0; i < c->cmd_n; ++i) {
        const velum_cmd_t *k = &c->cmds[i];
        if (k->kind == VELUM_CMD_TEXT && k->tier == tier && k->text && strcmp(k->text, s) == 0)
            return k;
    }
    return NULL;
}

int32_t row_of_item(const velum_context_t *c, int32_t item_index) {
    for (int32_t i = 0; i < c->row_n; ++i)
        if (c->rows[i].first == item_index) return i;
    return -1;
}

/* Every text command carrying `s` at `tier`, in draw order. The overlay is drawn after the
 * panel, so its (possibly duplicated) ticker runs are the last entries. */
int32_t collect_text_cmds(velum_context_t *c, const char *s, int32_t tier,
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

const velum_zone_t *find_zone(const velum_context_t *c, int32_t surface, int32_t part,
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

int32_t count_zones(const velum_context_t *c, int32_t surface, int32_t part) {
    int32_t n = 0;
    for (int32_t i = 0; i < c->zone_n; ++i)
        if (c->zones[i].surface == surface && c->zones[i].part == part) ++n;
    return n;
}

/* Pointer events are queued and drained by want_frame; each helper is one event. */
void pt_event(velum_context_t *c, velum_pointer_kind_t kind, float x, float y, float dy) {
    velum_pointer_t p;
    VELUM_INIT_STRUCT(&p);
    p.kind = kind;
    p.x = x; p.y = y; p.scroll_dy = dy;
    API()->submit_pointer(c, &p, g_now);
    (void)API()->want_frame(c, g_now);
}

void pt_click(velum_context_t *c, float x, float y) {
    pt_event(c, VELUM_POINTER_DOWN, x, y, 0.0f);
    pt_event(c, VELUM_POINTER_UP, x, y, 0.0f);
}

float zone_cx(const velum_zone_t *z) { return z->x + z->w * 0.5f; }

float zone_cy(const velum_zone_t *z) { return z->y + z->h * 0.5f; }

int32_t color_is(velum_color_t a, velum_color_t b) {
    return fabsf(a.r - b.r) < 1e-4f && fabsf(a.g - b.g) < 1e-4f &&
           fabsf(a.b - b.b) < 1e-4f && fabsf(a.a - b.a) < 1e-4f;
}

/* The value column of a list-backed stepper sits between two permanently reserved arrow slots:
 * 16 dp + 4 dp gap on each side, then a 16 dp list marker and one more 4 dp gap. The control
 * column is 42% of the content width; the thin glyphs take the title tier. */
void stepper_geometry(const velum_context_t *c, int32_t item_index, float s,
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

velum_context_t *make_single_item_ctx(velum_item_t *items, uint32_t n, velum_page_t *page,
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

void set_i(velum_context_t *c, const char *id, int32_t v) {
    velum_value_t val;
    memset(&val, 0, sizeof val);
    val.i = v;
    API()->set_value(c, id, &val);
}

const char *const k_seg_long[] = { "Balanced (40 fps)", "Performance (unlocked)",
                                          "Battery saver" };

/* ------------------------------------------------------------------------------------------ */
/* Dynamic pages: static items, section jumps, details, set_page, set_item_state, on_change  */

/* A non-focusable item: the shape the host uses for headings and read-only notes. */
void static_item(velum_item_t *it, const char *id, const char *label,
                        const char *body, velum_static_style_t style) {
    memset(it, 0, sizeof *it);
    it->struct_size = (uint32_t)sizeof *it;
    it->id = id;
    it->label = label;
    it->subtitle = body;
    it->kind = VELUM_ITEM_ROW;
    it->is_static = 1;          /* presentation only: never focusable, never a hit zone */
    it->static_style = style;
}
