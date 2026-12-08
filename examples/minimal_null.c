/* The smallest complete VelumUI host: no GPU, no window, one C file.
 *
 * This is the example to read first, because it shows the whole contract with nothing else in the
 * way: load the library, describe a menu as data, run the frame loop, and read the settings back.
 * VELUM_BACKEND_NULL means nothing is drawn, so it runs anywhere -- a server, a test rig, a
 * machine with no display -- and prints what a real host would have shown.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Iinclude examples/minimal_null.c -o minimal_null
 *   ./minimal_null                       # build/libvelum.dylib, or libvelum.so on Linux
 *   ./minimal_null /path/to/libvelum.so  # or the library you shipped
 *
 * The other two examples add a renderer: examples/minimal_metal.m and examples/minimal_vk.c.
 */

#define VELUM_ENABLE_LOADER     /* also pull in the two-call dlopen helper */
#include "velum_helpers.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------
 * 1. The menu is data.
 *
 * Every string here is either static storage or owned by this file for the life of the program:
 * the library copies what it needs during create(), but a schema stays borrowed for as long as
 * the context lives, so a page may not point at a buffer that goes out of scope.
 * ------------------------------------------------------------------------------------------- */

static const char *const k_modes[] = { "720p", "1080p", "1440p" };
static const char *const k_rates[] = { "30", "60", "120" };

static const velum_item_t k_graphics[] = {
    VELUM_SECTION("h.video", "Video"),
    VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
    VELUM_SWITCH_EX("sr", "Super Resolution", 1,
                    .apply_mode = VELUM_APPLY_RESTART_REQUIRED,
                    .detail_text = "Upscales the frame before the UI is composited."),
    /* `value_format` is optional: without it the read-out is the number with the decimals the
     * step implies, which is what most sliders want. */
    VELUM_SLIDER_EX("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f, .value_format = "%.0f%%"),
    VELUM_SEGMENTED("rate", "Frame Rate", k_rates, VELUM_ARRAY_COUNT(k_rates), 1),
    VELUM_NOTE("h.note", "Tip", "Sharpness is applied after upscaling, so it costs nothing."),
};

static const velum_item_t k_play[] = {
    VELUM_SECTION("h.play", "Play"),
    VELUM_SWITCH("haptics", "Haptics", 1),
    VELUM_SWITCH("subtitles", "Subtitles", 0),
    VELUM_ROW_EX("wipe", "Delete save data",
                 .confirm_title = "Delete everything?",
                 .confirm_body = "This cannot be undone.",
                 .confirm_destructive = 1),
};

static const velum_page_t k_pages[] = {
    VELUM_PAGE("graphics", "Graphics", "G", k_graphics, VELUM_ARRAY_COUNT(k_graphics)),
    VELUM_PAGE("play", "Play", "P", k_play, VELUM_ARRAY_COUNT(k_play)),
};

static const velum_schema_t k_schema =
    VELUM_SCHEMA("Aetherfall", "1080p - 60 fps", k_pages, VELUM_ARRAY_COUNT(k_pages));

/* The one top-level action at the foot of the rail. `destructive` is 1 for the usual "quit". */
static const velum_rail_action_t k_quit =
    VELUM_RAIL_ACTION("quit", "Quit to desktop", VELUM_RAIL_ICON_EXIT, 1);

/* ---------------------------------------------------------------------------------------------
 * 2. The callbacks. `user` is whatever the config carried, so a host does not need globals.
 * ------------------------------------------------------------------------------------------- */

typedef struct host_t {
    int actions;
    int changes;
    int opened;
    int closed;
} host_t;

static void on_action(void *user, const char *id) {
    host_t *h = (host_t *)user;
    ++h->actions;
    printf("  action: %s\n", id ? id : "(null)");
}

static void on_change(void *user, const char *id, velum_value_t value) {
    host_t *h = (host_t *)user;
    ++h->changes;
    printf("  changed: %s -> %d / %.1f\n", id, value.i, (double)value.f);
}

static void on_open(void *user) {
    ((host_t *)user)->opened += 1;
    printf("  opened\n");
}

static void on_closed(void *user) {
    ((host_t *)user)->closed += 1;
    printf("  closed\n");
}

/* Warnings are the library telling you that your schema is not what you meant. A shipped host
 * would route them to its own log; this one prints them, so a first run is self-explanatory. */
static void on_log(void *user, velum_log_level_t level, const char *message) {
    static const char *const k_name[] = { "error", "warn", "info" };
    (void)user;
    printf("  [%s] %s\n", k_name[level], message);
}

/* A C++17 host passes a lambda instead; `api->for_each_value` takes a plain function and a
 * context pointer, so a member function needs no glue beyond a small trampoline like this. */
static void print_one(void *user, const char *id, velum_item_kind_t kind,
                      const velum_value_t *value) {
    int *n = (int *)user;
    ++*n;
    if (kind == VELUM_ITEM_SLIDER) printf("  %-10s %.1f\n", id, (double)value->f);
    else                           printf("  %-10s %d\n", id, value->i);
}

/* ---------------------------------------------------------------------------------------------
 * 3. The frame loop.
 * ------------------------------------------------------------------------------------------- */

/* A host feeds a held-state snapshot, not edge events: `buttons` is what is down now. */
static void press(const velum_api_t *api, velum_context_t *c, int64_t *now, uint32_t buttons) {
    velum_gamepad_t pad;
    VELUM_INIT_STRUCT(&pad);
    pad.buttons = buttons;
    *now += 16000000ll;                       /* 16 ms: one frame at 60 fps */
    api->submit_gamepad(c, &pad, *now);
    (void)api->want_frame(c, *now);           /* the host would render here if it returned 1 */
}

/* Advance real time without input, so the open/close springs can settle. */
static void idle(const velum_api_t *api, velum_context_t *c, int64_t *now, int frames) {
    for (int i = 0; i < frames; ++i) {
        *now += 16000000ll;
        (void)api->want_frame(c, *now);
    }
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1]
#if defined(__APPLE__)
                                : "build/libvelum.dylib";
#else
                                : "build/libvelum.so";
#endif

    velum_library_t lib;
    if (!velum_load_library(path, &lib)) {
        fprintf(stderr, "cannot load %s (build it with `make` first)\n", path);
        return 1;
    }
    const velum_api_t *api = lib.api;

    host_t host;
    memset(&host, 0, sizeof host);

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend      = VELUM_BACKEND_NULL;   /* nothing is drawn: layout, input and values only */
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.locale       = "zh-Hans";            /* also selects the built-in chrome words */
    cfg.user_scale   = 1.0f;
    cfg.user         = &host;
    cfg.on_action    = on_action;
    cfg.on_change    = on_change;
    cfg.on_open      = on_open;
    cfg.on_closed    = on_closed;
    cfg.on_log       = on_log;

    velum_context_t *ui = api->create(&cfg);
    if (!ui) {
        fprintf(stderr, "create() failed: the backend could not attach\n");
        velum_unload_library(&lib);
        return 1;
    }

    api->set_schema(ui, &k_schema);
    api->set_rail_action(ui, &k_quit);

    int64_t now = 1000000000ll;
    printf("open\n");
    api->open(ui, now);                      /* fires on_open once */
    idle(api, ui, &now, 20);

    /* A left stick is navigation: holding it down steps the focus, like the D-pad would. */
    velum_gamepad_t pad;
    VELUM_INIT_STRUCT(&pad);
    pad.ly = 0.8f;
    now += 16000000ll;
    api->submit_gamepad(ui, &pad, now);
    (void)api->want_frame(ui, now);
    pad.ly = 0.0f;
    press(api, ui, &now, 0);                 /* release, so the next press is a fresh one */

    /* Right on a focused slider steps its value and reports it through on_change. */
    press(api, ui, &now, VELUM_BTN_DOWN);
    press(api, ui, &now, 0);
    press(api, ui, &now, VELUM_BTN_RIGHT);
    press(api, ui, &now, 0);

    /* A confirmation for a verb the host owns, with no schema row behind it. */
    printf("purchase confirm\n");
    api->open_confirm_modal(ui, "shop.buy", "Buy bundle", "Costs 500 credits.", 0, now);
    idle(api, ui, &now, 20);
    press(api, ui, &now, VELUM_BTN_A);       /* no-op on this build if the pointer is NULL */
    press(api, ui, &now, 0);
    idle(api, ui, &now, 20);

    /* Values, the read side of a save. */
    int visited = 0;
    printf("values\n");
    if (VELUM_API_HAS(api, for_each_value)) api->for_each_value(ui, print_one, &visited);
    printf("  (%d value-bearing items)\n", visited);

    printf("close\n");
    api->request_close(ui, now);
    idle(api, ui, &now, 40);                 /* the close spring, then on_closed */
    printf("actions=%d changes=%d opened=%d closed=%d\n",
           host.actions, host.changes, host.opened, host.closed);

    api->destroy(ui);
    velum_unload_library(&lib);
    return 0;
}