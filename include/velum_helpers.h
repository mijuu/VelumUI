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

/* One verb in a strip or a picker. A strip is a single focus stop: Left/Right move between its
 * buttons. A picker lays the same verbs out as a paged list. */
#define VELUM_ACTION_BTN(id_, label_) VELUM_ACTION_BTN_EX(id_, label_, )

#define VELUM_ACTION_BTN_EX(id_, label_, ...)                                        \
    { .struct_size = (uint32_t)sizeof(velum_action_btn_t),                            \
      .id = (id_), .label = (label_), __VA_ARGS__ }

#define VELUM_ACTION_BAR(id_, btns_, count_) VELUM_ACTION_BAR_EX(id_, btns_, count_, )

#define VELUM_ACTION_BAR_EX(id_, btns_, count_, ...)                                 \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .kind = VELUM_ITEM_ACTION_BAR,                                     \
      .actions = (btns_), .action_count = (count_), __VA_ARGS__ }

/* A one-shot command list behind a button row: the row draws only its label, its list draws no
 * check, and choosing a verb fires on_action with that button's id. It holds no value and never
 * calls on_change. Few verbs fit a strip; many (saves to import, files to overwrite) belong
 * here. */
#define VELUM_PICKER(id_, label_, btns_, count_) VELUM_PICKER_EX(id_, label_, btns_, count_, )

#define VELUM_PICKER_EX(id_, label_, btns_, count_, ...)                             \
    { .struct_size = (uint32_t)sizeof(velum_item_t),                                 \
      .id = (id_), .label = (label_), .kind = VELUM_ITEM_PICKER,                      \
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
 *
 * Three calls, in the order most hosts want them:
 *
 *   velum_load_beside(&anchor, NULL, &lib, err, sizeof err)   the DLL/.so next to my module
 *   velum_load_library(path, &lib)                            a path I resolved myself
 *   velum_load_library_err(path, &lib, err, sizeof err)       ... and tell me why if it fails
 *
 * Every one of them leaves `out` zeroed on failure and unloads whatever it had opened, so a
 * caller never has to clean up a partial load. The `err`/`err_cap` pair is optional everywhere:
 * pass NULL and the failure is silent, exactly as before.
 * ------------------------------------------------------------------------------------------- */

#ifdef VELUM_ENABLE_LOADER

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#if defined(__linux__) || defined(__ANDROID__)
#include <unistd.h>
#endif
#endif

/* The loader's own name differs on every platform, and a host that ships "the library beside me"
 * should not have to spell it. */
#if defined(_WIN32)
#define VELUM_DEFAULT_LIB_NAME "velum.dll"
#elif defined(__APPLE__)
#define VELUM_DEFAULT_LIB_NAME "libvelum.dylib"
#else
#define VELUM_DEFAULT_LIB_NAME "libvelum.so"
#endif

typedef struct velum_library_t {
#if defined(_WIN32)
    HMODULE handle;
#else
    void *handle;
#endif
    const velum_api_t *api;
} velum_library_t;

/* Writes `msg` into the caller's buffer, doing nothing when there is no buffer. */
static inline void velum_loader_note_(char *err, size_t err_cap, const char *msg) {
    if (!err || err_cap == 0) return;
    (void)snprintf(err, err_cap, "%s", msg ? msg : "");
}

/* Resolves the table and asks for the version this header was compiled against. The handle is
 * already open; on failure it is closed here so no caller has to remember which stage failed. */
static inline int velum_loader_bind_(void *handle, velum_library_t *out,
                                     char *err, size_t err_cap) {
#if defined(_WIN32)
    HMODULE h = (HMODULE)handle;
    FARPROC raw = GetProcAddress(h, "velum_get_api");
    if (!raw) {
        velum_loader_note_(err, err_cap, "the library does not export velum_get_api");
        FreeLibrary(h);
        return 0;
    }
    /* The symbol is a function and the object holding it is data, so it is converted with memcpy
     * rather than a cast: that is portable, and it keeps -Wpedantic quiet (GetProcAddress returns
     * FARPROC on Windows, dlsym returns void* elsewhere). */
    void *sym = NULL;
    memcpy(&sym, &raw, sizeof sym);
#else
    void *h = handle;
    void *sym = dlsym(h, "velum_get_api");
    if (!sym) {
        /* dlerror() points into thread-local storage that dlclose() below would clobber, so the
         * text is copied out before the handle goes away. */
        const char *why = dlerror();
        char msg[256];
        (void)snprintf(msg, sizeof msg, "dlsym(velum_get_api) failed: %s", why ? why : "no detail");
        velum_loader_note_(err, err_cap, msg);
        dlclose(h);
        return 0;
    }
#endif

    const velum_api_t *(*get_api)(uint32_t) = NULL;
    memcpy(&get_api, &sym, sizeof get_api);
    const velum_api_t *api = get_api(VELUM_API_VERSION);
    if (!api) {
        char msg[160];
        (void)snprintf(msg, sizeof msg, "velum_get_api(%u) returned NULL: the library speaks a "
                                        "different ABI version than this header",
                       (unsigned)VELUM_API_VERSION);
        velum_loader_note_(err, err_cap, msg);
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

#if defined(_WIN32)
/* UTF-8 (the only encoding this header accepts) to UTF-16, without a heap allocation. The return
 * value is the character count including the terminator, or 0 on failure. */
static inline int velum_utf8_to_wide_(const char *utf8, wchar_t *out, int cap) {
    if (!utf8 || !out || cap <= 0) return 0;
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, cap);
}

/* The UTF-16 half of the loader. `LoadLibraryW` is deliberate: the ANSI entry point mangles a
 * path with any character outside the machine's code page, which a game installed under a
 * localized directory name has. */
static inline int velum_load_library_w_(const wchar_t *wpath, velum_library_t *out,
                                        char *err, size_t err_cap) {
    HMODULE h = LoadLibraryW(wpath);
    if (!h) {
        char msg[128];
        (void)snprintf(msg, sizeof msg, "LoadLibraryW failed (GetLastError %lu)",
                       (unsigned long)GetLastError());
        velum_loader_note_(err, err_cap, msg);
        return 0;
    }
    return velum_loader_bind_((void *)h, out, err, err_cap);
}
#endif

/* Loads `path`, resolves `velum_get_api` and asks for the version this header was compiled
 * against. Returns 1 and fills `out` on success. On failure it returns 0 with `out` zeroed and the
 * library already unloaded, so a caller has nothing to clean up.
 *
 * `err` is optional. When it is given it receives a short, NUL-terminated, human-readable reason
 * (a `dlerror()` line, `GetLastError()`, a missing export, an ABI mismatch) and is left empty on
 * success. It is written even for the argument errors, because "the path was empty" is exactly
 * the kind of thing a host spends an hour on. */
static inline int velum_load_library_err(const char *path, velum_library_t *out,
                                        char *err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!out) {
        velum_loader_note_(err, err_cap, "no output struct was given");
        return 0;
    }
    out->handle = NULL;
    out->api = NULL;
    if (!path || !*path) {
        velum_loader_note_(err, err_cap, "the library path is empty");
        return 0;
    }

#if defined(_WIN32)
    wchar_t wpath[1024];
    if (velum_utf8_to_wide_(path, wpath, (int)(sizeof wpath / sizeof wpath[0])) <= 0) {
        velum_loader_note_(err, err_cap, "the library path is not valid UTF-8");
        return 0;
    }
    return velum_load_library_w_(wpath, out, err, err_cap);
#else
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char *why = dlerror();
        char msg[512];
        (void)snprintf(msg, sizeof msg, "dlopen failed: %s", why ? why : "no detail");
        velum_loader_note_(err, err_cap, msg);
        return 0;
    }
    return velum_loader_bind_(h, out, err, err_cap);
#endif
}

/* The two-argument form every existing host already calls. */
static inline int velum_load_library(const char *path, velum_library_t *out) {
    return velum_load_library_err(path, out, NULL, 0);
}

#if defined(_WIN32)
/* The Windows half of velum_load_beside: build the UTF-16 path, then hand it to LoadLibraryW. */
static inline int velum_load_beside_w_(const void *anchor, const char *name,
                                       velum_library_t *out, char *err, size_t err_cap) {
    HMODULE mod = NULL;
    DWORD flags = anchor ? (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT) : 0;
    if (!GetModuleHandleExW(flags, (LPCWSTR)anchor, &mod)) {
        char msg[128];
        (void)snprintf(msg, sizeof msg, "GetModuleHandleExW failed (GetLastError %lu)",
                       (unsigned long)GetLastError());
        velum_loader_note_(err, err_cap, msg);
        return 0;
    }

    wchar_t wdir[1024];
    const DWORD cap = (DWORD)(sizeof wdir / sizeof wdir[0]);
    DWORD n = GetModuleFileNameW(mod, wdir, cap);
    if (n == 0 || n >= cap) {
        char msg[128];
        (void)snprintf(msg, sizeof msg, "GetModuleFileNameW failed (GetLastError %lu)",
                       (unsigned long)GetLastError());
        velum_loader_note_(err, err_cap, msg);
        return 0;
    }
    /* Cut after the last separator; `n` is a length, not an index, so this starts at the end. */
    DWORD cut = n;
    while (cut > 0 && wdir[cut - 1] != L'\\' && wdir[cut - 1] != L'/') --cut;
    if (cut == 0) {
        velum_loader_note_(err, err_cap, "the module path has no directory component");
        return 0;
    }

    wchar_t wname[256];
    int wlen = velum_utf8_to_wide_(name, wname, (int)(sizeof wname / sizeof wname[0]));
    if (wlen <= 0) {
        velum_loader_note_(err, err_cap, "the library file name is not valid UTF-8");
        return 0;
    }
    size_t total = (size_t)cut + (size_t)wlen;   /* wlen includes the terminator */
    if (total > sizeof wdir / sizeof wdir[0]) {
        velum_loader_note_(err, err_cap, "the resolved library path is too long");
        return 0;
    }
    memcpy(wdir + cut, wname, (size_t)wlen * sizeof(wchar_t));
    return velum_load_library_w_(wdir, out, err, err_cap);
}
#endif /* _WIN32 */

/* Loads the library that sits in the same directory as the calling module.
 *
 * `anchor` is any address inside the module whose directory should be searched -- normally the
 * address of a static variable in the host's own translation unit:
 *
 *   static const int k_velum_anchor = 0;
 *   if (!velum_load_beside(&k_velum_anchor, NULL, &lib, err, sizeof err)) ...
 *
 * A data address is preferred to a function address because converting a function pointer to
 * `const void *` is not guaranteed by C and `-Wpedantic` rejects it; a variable's address cannot
 * be anything else. Passing NULL instead asks for the directory of the running executable, which
 * is what a plain desktop host wants.
 *
 * `filename` NULL or "" selects VELUM_DEFAULT_LIB_NAME. The directory is taken verbatim from the
 * OS -- the last path component is replaced and nothing else is touched. That matters on Android,
 * where an app built with `extractNativeLibs="false"` loads straight out of the APK and the module
 * path looks like `/data/app/.../base.apk!/lib/arm64-v8a/libother.so`; bionic's dlopen accepts
 * that form, while `realpath()` would fail on it and truncating at the `!` would point inside the
 * APK's zip entry table instead of the extracted library.
 *
 * `err`/`err_cap` behave as in velum_load_library_err. On a glibc build compiled without
 * _GNU_SOURCE there is no `dladdr`, so an `anchor` cannot be resolved; that case reports its
 * reason through `err` rather than failing silently or refusing to compile. */
static inline int velum_load_beside(const void *anchor, const char *filename,
                                    velum_library_t *out, char *err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!out) {
        velum_loader_note_(err, err_cap, "no output struct was given");
        return 0;
    }
    out->handle = NULL;
    out->api = NULL;

    const char *name = (filename && *filename) ? filename : VELUM_DEFAULT_LIB_NAME;

#if defined(_WIN32)
    return velum_load_beside_w_(anchor, name, out, err, err_cap);
#else

    char dir[2048];
    dir[0] = '\0';

    if (anchor) {
#if defined(__APPLE__) || defined(__ANDROID__) || defined(_GNU_SOURCE) || \
    defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
        Dl_info info;
        if (dladdr(anchor, &info) == 0 || !info.dli_fname || !*info.dli_fname) {
            velum_loader_note_(err, err_cap, "dladdr could not resolve the anchor address");
            return 0;
        }
        (void)snprintf(dir, sizeof dir, "%s", info.dli_fname);
#else
        /* glibc hides dladdr behind _GNU_SOURCE, and it is too late to define it here: the host
         * may already have included a system header. Report it instead of failing to compile. */
        velum_loader_note_(err, err_cap,
                           "velum_load_beside with an anchor needs _GNU_SOURCE on glibc");
        return 0;
#endif
    } else {
#if defined(__APPLE__)
        char buf[2048];
        uint32_t sz = (uint32_t)sizeof buf;
        if (_NSGetExecutablePath(buf, &sz) != 0) {
            velum_loader_note_(err, err_cap, "_NSGetExecutablePath needs a larger buffer");
            return 0;
        }
        (void)snprintf(dir, sizeof dir, "%s", buf);
#elif defined(__ANDROID__) ||                                                        \
    (defined(__linux__) && (defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) ||      \
                            (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L) || \
                            (defined(_XOPEN_SOURCE) && _XOPEN_SOURCE >= 500)))
        /* bionic always declares readlink; glibc only declares it once a feature-test macro asks
         * for POSIX 2001, so a host compiling with plain `-std=c11` (no _DEFAULT_SOURCE, no
         * _GNU_SOURCE) must not reach this line or the header stops compiling on Linux. That
         * build still gets the whole anchor form, so only the NULL-anchor shortcut is missing. */
        ssize_t got = readlink("/proc/self/exe", dir, sizeof dir - 1);
        if (got <= 0) {
            velum_loader_note_(err, err_cap, "readlink(/proc/self/exe) failed");
            return 0;
        }
        dir[got] = '\0';
#else
        velum_loader_note_(err, err_cap,
                           "velum_load_beside needs an anchor on this platform");
        return 0;
#endif
    }

    char *slash = strrchr(dir, '/');
    if (!slash) {
        velum_loader_note_(err, err_cap, "the module path has no directory component");
        return 0;
    }
    slash[1] = '\0';

    char full[2048];
    size_t dlen = strlen(dir);
    size_t nlen = strlen(name);
    if (dlen + nlen + 1 > sizeof full) {
        velum_loader_note_(err, err_cap, "the resolved library path is too long");
        return 0;
    }
    memcpy(full, dir, dlen);
    memcpy(full + dlen, name, nlen + 1);
    return velum_load_library_err(full, out, err, err_cap);
#endif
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