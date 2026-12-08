// Compile-and-run check for extras/velum.hpp. Not part of the C library or its Makefile targets:
// nothing here is built by `make`, only by CI (and by hand when the wrapper changes).
//
//   c++ -std=c++17 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -Iinclude -Iextras \
//       extras/velum_hpp_smoke.cpp -o /tmp/velum_hpp_smoke
//   /tmp/velum_hpp_smoke build/libvelum.dylib        (build/libvelum.so on Linux)
//
// What it proves, in order: the library loads through the wrapper, a context is created and
// destroyed by RAII, an empty/moved-from context ignores every call instead of crashing, the
// guarded entry points are reachable, a lambda works through for_each_value, and move-assignment
// transfers ownership exactly once.

#include "velum.hpp"

#include <cstdio>
#include <utility>

static int g_actions = 0;

static void on_action(void *, const char *) { ++g_actions; }

static const char *const k_opts[] = { "720p", "1080p", "1440p" };

// Written in declaration order: C++ (unlike C) requires designated initializers to follow the
// struct's own order, so the schema macros are ordered too.
static const velum_item_t k_items[] = {
    VELUM_SECTION("h", "Video"),
    VELUM_SEGMENTED("mode", "Mode", k_opts, VELUM_ARRAY_COUNT(k_opts), 1),
    VELUM_SWITCH("sr", "Super Resolution", 1),
    VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
};

static const velum_page_t k_pages[] = {
    VELUM_PAGE("video", "Video", "V", k_items, VELUM_ARRAY_COUNT(k_items)),
    VELUM_PAGE("audio", "Audio", "A", k_items, 1),
};

static const velum_schema_t k_schema =
    VELUM_SCHEMA("Smoke", "c++17", k_pages, VELUM_ARRAY_COUNT(k_pages));

int main(int argc, char **argv) {
    velum::Library lib;

    // A failure has to say why: the whole point of the diagnostic variant is that a host's startup
    // log names the missing file rather than "the menu did not appear".
    {
        char err[256];
        velum::Library missing;
        if (missing.load("/nonexistent/libvelum-does-not-exist.so", err, sizeof err)) {
            std::printf("a nonexistent library must not load\n");
            return 1;
        }
        if (!err[0]) {
            std::printf("a failed load must explain itself\n");
            return 1;
        }
        std::printf("load error: %s\n", err);
    }

    // The default path is beside the test binary, which is how a host that ships the DLL next to
    // its own executable loads it. The anchor is a static variable, as the header asks.
    static const int k_anchor = 0;
    if (!lib.load_beside(&k_anchor)) {
        if (!lib.load(argc > 1 ? argv[1] : "build/libvelum.dylib")) {
            std::printf("load failed\n");
            return 1;
        }
    }
    if (!lib) {
        std::printf("the library reports an empty table\n");
        return 1;
    }

    velum_config_t cfg;
    VELUM_INIT_STRUCT(&cfg);
    cfg.backend       = VELUM_BACKEND_NULL;
    cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
    cfg.theme_preset  = VELUM_THEME_CONSOLE_OBSIDIAN;
    cfg.on_action     = on_action;
    cfg.locale        = "zh-Hans";

    velum::Context ui = velum::Context::create(lib.api(), cfg);
    if (!ui) {
        std::printf("create failed\n");
        return 1;
    }

    // An empty context must ignore everything rather than dereference a null handle.
    velum::Context empty;
    empty.open(0);
    empty.set_value("sr", velum_value_t{});
    empty.set_layout_preset(VELUM_LAYOUT_CARD_CENTER);
    empty.set_display_class(VELUM_DISPLAY_TV);
    empty.set_item_hidden("sr", true);
    (void)empty.lifecycle();
    (void)empty.want_frame(0);
    std::printf("empty context inert: %s\n", empty ? "no" : "yes");

    ui.set_schema(&k_schema);
    std::int64_t now = 1000000000ll;
    ui.open_page("audio", now);              // opens on the named page, firing on_open once
    for (int i = 0; i < 30; ++i) {
        now += 16000000ll;
        (void)ui.want_frame(now);
    }

    velum_value_t v{};
    v.f = 75.0f;
    ui.set_value("sharp", v);

    int visited = 0;
    ui.for_each_value([&](const char *id, velum_item_kind_t kind, const velum_value_t &value) {
        ++visited;
        std::printf("  %-6s kind=%d i=%d f=%.1f\n", id, (int)kind, value.i, (double)value.f);
    });
    std::printf("visited %d\n", visited);

    std::printf("reset changed %u\n", ui.reset_all_defaults());

    // The newer entry points: a programmatic confirmation, and the three runtime twins.
    ui.open_confirm_modal("shop.buy", "Buy", "Spend?", true, now);
    (void)ui.want_frame(now);
    ui.set_locale("en");
    ui.set_user_scale(1.25f);
    ui.set_layout_preset(VELUM_LAYOUT_CARD_CENTER);
    ui.set_display_class(VELUM_DISPLAY_DESKTOP);
    ui.set_item_hidden("mode", true);
    ui.post_toast("hello", VELUM_TOAST_ICON_SUCCESS, 1200);
    (void)ui.needs_restart();

    // Move-assignment: the source must become inert and the target must own the one handle.
    velum::Context moved = std::move(ui);
    std::printf("source inert: %s, target owns: %s\n", ui ? "no" : "yes", moved ? "yes" : "no");
    moved.request_close(now);
    for (int i = 0; i < 40; ++i) {
        now += 16000000ll;
        (void)moved.want_frame(now);
    }
    std::printf("lifecycle=%d actions=%d\n", (int)moved.lifecycle(), g_actions);

    // Both destructors run here: the context first, then the library.
    return moved.lifecycle() == VELUM_STATE_CLOSED && !ui ? 0 : 1;
}