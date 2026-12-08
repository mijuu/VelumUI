/* Optional conveniences for hosts, in one header that is never part of the library.
 *
 * The C ABI is a set of plain structs with `struct_size`, which is what keeps it stable across
 * compilers and languages -- but it is verbose to write a menu with. These macros are compile-time
 * sugar over the same descriptors: they expand to ordinary braced initializers, so a schema written
 * with them is byte-identical to one written by hand, and a host may use them for part of a menu
 * and hand-write the rest.
 *
 *   static const char *const k_modes[] = { "720p", "1080p", "1440p" };
 *
 *   static const velum_item_t k_items[] = {
 *       VELUM_SECTION("h.video", "Video"),
 *       VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
 *       VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
 *       VELUM_NOTE("hint", "Tip", "Sharpness is applied after upscaling."),
 *   };
 *   static const velum_page_t k_pages[] = {
 *       VELUM_PAGE("video", "Video", "V", k_items, VELUM_ARRAY_COUNT(k_items)),
 *   };
 *   static const velum_schema_t k_schema =
 *       VELUM_SCHEMA("Aetherfall", "1080p · 60 fps", k_pages, VELUM_ARRAY_COUNT(k_pages));
 *
 * Every macro has a short form (id, label, and the fields its control needs) and an `_EX` variant
 * that appends any further designated initializers. An `_EX` tail *adds* fields; it cannot restate
 * one the short form already set, because C forbids initializing the same member twice:
 *
 *   VELUM_SWITCH_EX("sr", "Super Resolution", 1,
 *                   .apply_mode = VELUM_APPLY_RESTART_REQUIRED,
 *                   .detail_text = "Upscales the frame before the UI is composited.")
 *
 * The plain form is the `_EX` form with an empty tail. That is why every body ends in a comma
 * before the tail: a trailing comma in an initializer list is legal C, so the empty case is too.
 *
 * Nothing here computes at runtime, allocates or calls the library, so every macro is usable in a
 * file-scope `static const` initializer. Values are still clamped and snapped by the library: a
 * slider `init_` outside [min_, max_] is corrected there, not here.
 *
 * The fields are written in declaration order, which matters for a C++ host: C accepts designated
 * initializers in any order, but C++20 requires that order and GCC/Clang reject the out-of-order
 * form even in C++17 mode. Keeping the macros ordered is what lets the same schema literal compile
 * as both C11 and C++20. An `_EX` tail is the host's own responsibility on that front: it must
 * name fields that come after the ones the short form set.
 *
 * Strict C11, no C++, no third-party code. Including this header costs nothing at runtime. */
#ifndef VELUM_HELPERS_H
#define VELUM_HELPERS_H

#include "velum.h"

#include <stdint.h>

#define VELUM_ARRAY_COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))

/* ---------------------------------------------------------------------------------------------
 * Widgets
 * ------------------------------------------------------------------------------------------- */

#define VELUM_ROW(id_, label_) VELUM_ROW_EX(id_, label_, )

#define VELUM_ROW_EX(id_, label_, ...)                                               \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_ROW, __VA_ARGS__ }

/* A two-state control. `init_` is 0 or 1. */
#define VELUM_SWITCH(id_, label_, init_) VELUM_SWITCH_EX(id_, label_, init_, )

#define VELUM_SWITCH_EX(id_, label_, init_, ...)                                     \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_SWITCH,                      \
      .value = { .i = (init_) }, .default_value = { .i = (init_) }, .has_default = 1, \
      __VA_ARGS__ }

/* `init_` is the value itself; the library snaps it to the nearest step. */
#define VELUM_SLIDER(id_, label_, min_, max_, step_, init_) \
    VELUM_SLIDER_EX(id_, label_, min_, max_, step_, init_, )

#define VELUM_SLIDER_EX(id_, label_, min_, max_, step_, init_, ...)                   \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_SLIDER,                      \
      .value = { .f = (init_) }, .default_value = { .f = (init_) }, .has_default = 1, \
      .min_f = (min_), .max_f = (max_), .step_f = (step_),                            \
      __VA_ARGS__ }

/* 2-4 short choices that all deserve to be visible. More than that becomes the stepper anyway. */
#define VELUM_SEGMENTED(id_, label_, opts_, count_, init_) \
    VELUM_SEGMENTED_EX(id_, label_, opts_, count_, init_, )

#define VELUM_SEGMENTED_EX(id_, label_, opts_, count_, init_, ...)                    \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_SEGMENTED,                   \
      .value = { .i = (init_) }, .default_value = { .i = (init_) }, .has_default = 1, \
      .options = (opts_), .option_count = (count_),                                   \
      __VA_ARGS__ }

/* A pushed list, for many choices where the row shows only the current one. */
#define VELUM_DROPDOWN(id_, label_, opts_, count_, init_) \
    VELUM_DROPDOWN_EX(id_, label_, opts_, count_, init_, )

#define VELUM_DROPDOWN_EX(id_, label_, opts_, count_, init_, ...)                     \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_DROPDOWN,                    \
      .value = { .i = (init_) }, .default_value = { .i = (init_) }, .has_default = 1, \
      .options = (opts_), .option_count = (count_),                                   \
      __VA_ARGS__ }

/* A paged list, committed on open. `page_sz_` 0 uses the library's default. */
#define VELUM_PAGED_LIST(id_, label_, opts_, count_, page_sz_, init_) \
    VELUM_PAGED_LIST_EX(id_, label_, opts_, count_, page_sz_, init_, )

#define VELUM_PAGED_LIST_EX(id_, label_, opts_, count_, page_sz_, init_, ...)          \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_PAGED_LIST,                  \
      .value = { .i = (init_) }, .default_value = { .i = (init_) }, .has_default = 1, \
      .options = (opts_), .option_count = (count_), .page_size = (page_sz_),           \
      __VA_ARGS__ }

/* One verb in a strip. A strip is a single focus stop: Left/Right move between its buttons. */
#define VELUM_ACTION_BTN(id_, label_) VELUM_ACTION_BTN_EX(id_, label_, )

#define VELUM_ACTION_BTN_EX(id_, label_, ...)                                        \
    { .struct_size = (uint32_t)sizeof(velum_action_btn_t),                            \
      .id = (id_), .label = (label_), __VA_ARGS__ }

#define VELUM_ACTION_BAR(id_, btns_, count_) VELUM_ACTION_BAR_EX(id_, btns_, count_, )

#define VELUM_ACTION_BAR_EX(id_, btns_, count_, ...)                                 \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .kind = VELUM_ITEM_ACTION_BAR,                                     \
      .actions = (btns_), .action_count = (count_), __VA_ARGS__ }

/* ---------------------------------------------------------------------------------------------
 * Static presentation: headings, notes, and read-only metadata. These are drawn but never
 * focused, edited or hit -- `is_static` is the flag that says so.
 * ------------------------------------------------------------------------------------------- */

#define VELUM_SECTION(id_, label_) VELUM_SECTION_EX(id_, label_, )

#define VELUM_SECTION_EX(id_, label_, ...)                                           \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_ROW,                          \
      .is_static = 1, .static_style = VELUM_STATIC_SECTION, __VA_ARGS__ }

/* A read-only tip: `body` is the wrapped text, drawn beside an accent bar. */
#define VELUM_NOTE(id_, label_, body_) VELUM_NOTE_EX(id_, label_, body_, )

#define VELUM_NOTE_EX(id_, label_, body_, ...)                                       \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .subtitle = (body_), .kind = VELUM_ITEM_ROW,     \
      .is_static = 1, .static_style = VELUM_STATIC_NOTE, __VA_ARGS__ }

/* The same tip, tinted as a risk or compatibility notice. */
#define VELUM_NOTE_WARN(id_, label_, body_) VELUM_NOTE_WARN_EX(id_, label_, body_, )

#define VELUM_NOTE_WARN_EX(id_, label_, body_, ...)                                  \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .subtitle = (body_), .kind = VELUM_ITEM_ROW,     \
      .is_static = 1, .static_style = VELUM_STATIC_NOTE_WARN, __VA_ARGS__ }

/* `label` left, `badge` in a pill on the right: a version, a file name, a count. */
#define VELUM_SUMMARY(id_, label_, badge_) VELUM_SUMMARY_EX(id_, label_, badge_, )

#define VELUM_SUMMARY_EX(id_, label_, badge_, ...)                                   \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .right_badge = (badge_), .kind = VELUM_ITEM_ROW, \
      .is_static = 1, .static_style = VELUM_STATIC_SUMMARY, __VA_ARGS__ }

/* ---------------------------------------------------------------------------------------------
 * Pages, schema and the rail action
 * ------------------------------------------------------------------------------------------- */

/* `glyph_` is the rail tag: NULL or "" falls back to the title. */
#define VELUM_PAGE(id_, title_, glyph_, items_, count_) \
    VELUM_PAGE_EX(id_, title_, glyph_, items_, count_, )

#define VELUM_PAGE_EX(id_, title_, glyph_, items_, count_, ...)                      \
    { .struct_size = (uint32_t)sizeof(velum_page_t),                                 \
      .id = (id_), .title = (title_), .glyph = (glyph_),                               \
      .items = (items_), .item_count = (count_), __VA_ARGS__ }

/* `sub_` may be NULL. A NULL `pages_` with a zero count is a valid empty schema. */
#define VELUM_SCHEMA(title_, sub_, pages_, count_) \
    VELUM_SCHEMA_EX(title_, sub_, pages_, count_, )

#define VELUM_SCHEMA_EX(title_, sub_, pages_, count_, ...)                           \
    { .struct_size = (uint32_t)sizeof(velum_schema_t),                               \
      .game_title = (title_), .subtitle = (sub_),                                     \
      .pages = (pages_), .page_count = (count_), __VA_ARGS__ }

/* The one top-level action at the foot of the rail. `destructive_` is 1 for the usual "quit the
 * game", which then asks for confirmation first. */
#define VELUM_RAIL_ACTION(id_, label_, icon_, destructive_)                          \
    VELUM_RAIL_ACTION_EX(id_, label_, icon_, destructive_, )

#define VELUM_RAIL_ACTION_EX(id_, label_, icon_, destructive_, ...)                  \
    { .struct_size = (uint32_t)sizeof(velum_rail_action_t),                          \
      .id = (id_), .label = (label_), .icon = (icon_), .destructive = (destructive_), \
      __VA_ARGS__ }

/* ---------------------------------------------------------------------------------------------
 * Optional dynamic loader
 *
 * Define VELUM_ENABLE_LOADER before including this header to get it. A host that links directly
 * needs none of this; one that ships the library beside its binary (Android's jniLibs, a game's
 * payload directory) has to resolve it at runtime, which otherwise means a dozen lines of
 * dlopen/LoadLibrary per platform plus a function-pointer cast that `-Wpedantic` objects to.
 * ------------------------------------------------------------------------------------------- */

#ifdef VELUM_ENABLE_LOADER

#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef struct velum_library_t {
#if defined(_WIN32)
    HMODULE handle;
#else
    void *handle;
#endif
    const velum_api_t *api;
} velum_library_t;

/* Loads `path`, resolves `velum_get_api` and asks for the version this header was compiled
 * against. Returns 1 and fills `out` on success. On failure it returns 0 with `out` zeroed and the
 * library already unloaded, so a caller has nothing to clean up. */
static inline int velum_load_library(const char *path, velum_library_t *out) {
    if (!out) return 0;
    out->handle = NULL;
    out->api = NULL;
    if (!path || !*path) return 0;

    /* The symbol is a function and the object holding it is data, so it is converted with memcpy
     * rather than a cast: that is portable, and it keeps -Wpedantic quiet on both platforms
     * (GetProcAddress returns FARPROC on Windows, dlsym returns void* elsewhere). */
    void *sym = NULL;

#if defined(_WIN32)
    HMODULE h = LoadLibraryA(path);
    if (!h) return 0;
    FARPROC raw = GetProcAddress(h, "velum_get_api");
    if (!raw) { FreeLibrary(h); return 0; }
    memcpy(&sym, &raw, sizeof sym);
#else
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) return 0;
    sym = dlsym(h, "velum_get_api");
    if (!sym) { dlclose(h); return 0; }
#endif

    const velum_api_t *(*get_api)(uint32_t) = NULL;
    memcpy(&get_api, &sym, sizeof get_api);
    const velum_api_t *api = get_api(VELUM_API_VERSION);
    if (!api) {
#if defined(_WIN32)
        FreeLibrary(h);
#else
        dlclose(h);
#endif
        return 0;
    }
    out->handle = h;
    out->api = api;
    return 1;
}

/* Safe on a zeroed struct, and a second call is a no-op rather than a double free. */
static inline void velum_unload_library(velum_library_t *lib) {
    if (!lib || !lib->handle) return;
#if defined(_WIN32)
    FreeLibrary(lib->handle);
#else
    dlclose(lib->handle);
#endif
    lib->handle = NULL;
    lib->api = NULL;
}

#endif /* VELUM_ENABLE_LOADER */

#endif /* VELUM_HELPERS_H */