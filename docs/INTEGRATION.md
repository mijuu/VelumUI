# Integrating VelumUI

This is the host walkthrough: load the library, create the context, register a schema, drive the
frame loop, forward input, and react to callbacks. The public surface is
[`include/velum.h`](../include/velum.h); [ARCHITECTURE.md](ARCHITECTURE.md) explains why the
boundary looks the way it does, and [DESIGN_SPEC.md](DESIGN_SPEC.md) is the source of truth for
tokens, motion and the gamepad truth table.

The host owns the game frame, the command buffer, the target image, the present path, input
detection and audio. VelumUI owns the menu: ordering, focus, values, overlays, toasts and drawing.

## 1. Load the library

The only exported symbol is `velum_get_api`. Version 1 is the current table.

```c
#include <dlfcn.h>
#include <velum.h>

typedef const velum_api_t *(*velum_get_api_fn)(uint32_t);

static void *g_lib;
static const velum_api_t *g_api;

int load_velum(const char *path) {
    g_lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) return 0;

    velum_get_api_fn get_api = (velum_get_api_fn)dlsym(g_lib, "velum_get_api");
    if (!get_api) return 0;

    g_api = get_api(VELUM_API_VERSION);
    return g_api != NULL && g_api->api_version == VELUM_API_VERSION;
}
```

Keep the library handle open for as long as the context exists. On Windows use `LoadLibraryW` +
`GetProcAddress`; a consumer does not need an import library, because `VELUM_EXPORT` is empty
unless the library itself defines `VELUM_BUILD`.

That block is also available ready-made. `include/velum_helpers.h` contains, behind
`VELUM_ENABLE_LOADER`, a two-call loader for both platforms:

```c
#define VELUM_ENABLE_LOADER
#include <velum_helpers.h>

velum_library_t lib;
if (!velum_load_library("libvelum.so", &lib)) { /* not found or wrong version */ }
const velum_api_t *api = lib.api;
/* ... */
velum_unload_library(&lib);   /* idempotent */
```

It resolves `velum_get_api` and checks `VELUM_API_VERSION` for you, and on any failure it unloads
the library itself and zeroes the struct, so there is nothing to clean up. Nothing else in the
header depends on it.

Two variations on that call cover the two cases every host with a private copy hits:

```c
/* "the library beside my own module" — jniLibs, a payload directory, a portable install. */
static const int k_velum_anchor = 0;   /* any address in your module; data, not a function */
char err[256];
if (!velum_load_beside(&k_velum_anchor, NULL, &lib, err, sizeof err))
    fprintf(stderr, "velum: %s\n", err);

/* ... or when you resolved the path yourself, and want to know why it failed. */
if (!velum_load_library_err(path, &lib, err, sizeof err))
    fprintf(stderr, "velum: %s\n", err);
```

`velum_load_beside` takes the directory of the calling module from the OS and replaces only the
file name, which is what makes it work on Android with `extractNativeLibs="false"`:
`dladdr` reports `/data/app/…/base.apk!/lib/arm64-v8a/libyourgame.so`, and bionic's `dlopen` accepts
`…/base.apk!/lib/arm64-v8a/libvelum.so` while `realpath()` would fail on it. The anchor must be a
data address (`&some_static`) rather than a function: converting a function pointer to `void *` is
not guaranteed by C, and `-Wpedantic` rejects it. Passing `NULL` instead searches the directory of
the running executable, and `filename == NULL` means the platform's default name
(`libvelum.so` / `libvelum.dylib` / `velum.dll`). On a glibc build compiled without `_GNU_SOURCE`,
an anchor cannot be resolved at all; that case reports it through `err` instead of failing to
compile.

All three return 0 with the struct zeroed and nothing left open, so there is never a partial load
to undo. The `err` buffer is optional everywhere; it is the difference between "the menu did not
appear" and `dlopen failed: … (no such file)` in a player's log.

`velum_get_api` returns `NULL` for an unknown version. Treat that as "this library build is too
old for this host" rather than guessing at the table.

A table can also be *older than your header*: an entry point you compile against may be absent from
a library built before it. `VELUM_API_HAS` answers that from the table's own `struct_size`, so a
deliberately forward-compatible host can probe before calling:

```c
if (!VELUM_API_HAS(g_api, set_rail_action)) { /* use the older path, or disable the feature */ }
```

## 2. Create the context

### Versioning

`VELUM_API_VERSION` is 1 and v1 is frozen at the current header shape. The layout is strictly
append-only: new fields and entry
points go at the end, and a host built against this header keeps working against every later v1
build — swap the library, keep the binary. Rebuild against a newer header only to use its new
fields. Two current shape decisions are worth knowing: `velum_item_t::is_static` marks a
presentation item (0 is an ordinary focusable control), and `velum_config_t::strings` is a pointer
to a `velum_strings_t`, so growing the strings struct cannot move the callbacks and `be` below it.

Every descriptor starts with `VELUM_INIT_STRUCT`, which fills `struct_size` and zeroes the rest.
Never hand-set `struct_size` to a size smaller than the struct you actually declare, and never
leave it zero unless you mean "the whole struct" (the config and theme readers accept both).

```c
velum_config_t cfg;
VELUM_INIT_STRUCT(&cfg);
cfg.backend       = VELUM_BACKEND_VULKAN;
cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
cfg.theme_preset  = VELUM_THEME_CONSOLE_OBSIDIAN;
cfg.locale        = "zh-Hans";          /* font cascade, chrome preset + language pack, BCP 47 */
cfg.user_scale    = 1.0f;               /* multiplies the theme's dp scale */
cfg.on_action     = on_action;
cfg.on_sfx        = on_sfx;
cfg.on_closed     = on_closed;
cfg.on_change     = on_change;          /* optional: user-driven value changes */
cfg.user          = app;

cfg.be.vk.instance            = instance;
cfg.be.vk.physical_device     = physical_device;
cfg.be.vk.device              = device;
cfg.be.vk.queue               = queue;
cfg.be.vk.queue_family        = queue_family;
cfg.be.vk.get_instance_proc_addr = (void *)vkGetInstanceProcAddr;
cfg.be.vk.get_device_proc_addr   = (void *)vkGetDeviceProcAddr;
cfg.be.vk.has_dynamic_rendering  = 1;   /* set to what the device actually enabled */

velum_context_t *ui = g_api->create(&cfg);
if (!ui) { /* backend attach failed: check the handles above */ }
```

Metal uses the same struct with the other union member:

```c
cfg.backend       = VELUM_BACKEND_METAL;
cfg.be.mtl.device = (__bridge void *)device;   /* id<MTLDevice> */
```

| Field | Meaning |
|---|---|
| `backend` | `VELUM_BACKEND_NULL` (layout/input only), `METAL`, `VULKAN` |
| `layout_preset` | `VELUM_LAYOUT_DRAWER_LEFT` or `VELUM_LAYOUT_CARD_CENTER` |
| `display_class` | `VELUM_DISPLAY_AUTO` (default) scales from the short viewport edge; `HANDHELD`/`TABLET`/`DESKTOP` read the logical `dpi`, `TV` is viewport-driven; see DESIGN_SPEC §1 |
| `theme_preset` | One of the six built-ins, or `VELUM_THEME_CUSTOM` + `custom_theme` |
| `user_scale` | Multiplies the theme's dp scale; `0` = 1.0 |
| `locale` | BCP 47 hint: selects the CJK font cascade, a built-in chrome preset (`en`/`zh-Hans`/`zh-Hant`/`ja`) and the matching language pack for content, e.g. `"ja"`, `"zh-Hans"`; copied |
| `strings` | Pointer to per-field chrome overrides, or `NULL` to use the locale preset / active pack; see §7 |
| `on_action` / `on_sfx` / `on_closed` / `on_change` / `on_open` | Callbacks, with `user` passed back; `on_open` fires once per open, after the internal reset |
| `be.mtl.*` / `be.vk.*` | Backend handles; see the two snippets above |
| `font_path` | Optional first face of the glyph chain; copied |
| `on_log` | Optional diagnostics sink; `NULL` keeps warnings silent |
| `disable_stick_nav` | `0` (default) folds the left stick into the direction bits; `1` leaves the stick to the host |

The custom theme is copied, and so is `font_path`, `locale` and every string in `*cfg.strings`.
The context owns all of them, so the descriptor and the strings it points at may be freed or
reused the moment `create` returns — put nothing in a temporary buffer that dies first.

`strings` is a pointer rather than an embedded struct on purpose: `velum_strings_t` can grow
without shifting the callbacks below it in `velum_config_t`, so a host built against an older
header keeps working with a newer library.

For tests and headless hosts, `VELUM_BACKEND_NULL` needs no GPU at all: layout, focus, hit testing
and values still run, text is measured with the deterministic estimator, and nothing is drawn.

### Display class

`cfg.display_class` names the viewing condition. `VELUM_DISPLAY_AUTO` is the compatibility
default: it ignores `dpi`, scales from the short viewport edge and takes no fit cap. The other
four classes read the logical density where noted and add a safe-area fit cap; every class then
takes a survival cap, so a large `user_scale` cannot size the panel off the screen. `dpi` is the
platform's logical density (160 = one dp is one pixel), not the panel ppi. `api->set_display_class`
changes the class live: page, focus, values and the restart baseline stay put, and scroll offsets
are rescaled so the list holds its dp position.

### Diagnostics

`cfg.on_log` is off by default. When set, the library reports the mistakes that would otherwise
show up as "my menu looks wrong": a slider whose `max_f` is not above its `min_f`, a chooser with no
options, a duplicate item id, a `visible_if_id` that matches nothing, a page whose every row is
static, and a backend that could not attach. Nothing is reported from a shipped build unless you
ask for it, and nothing is *fixed*: every one of those schemas is still accepted and drawn.

```c
static void on_log(void *user, velum_log_level_t level, const char *message) {
    static const char *const k_name[] = { "error", "warn", "info" };
    fprintf(stderr, "velum %s: %s\n", k_name[level], message);
}
cfg.on_log = on_log;
```

The message is a short, already-formatted line with no trailing newline, valid only for the
duration of the call. Backend attach errors still reach `stderr` when no callback is installed, so a
broken integration is never silent.

## 3. Register the schema

The schema is the menu. Pages contain items; item ids are the stable keys used by callbacks,
`set_value`, `set_item_state` and `visible_if_id`. Order in the array is display order.

```c
static const char *const k_mode_opts[] = { "720p", "1080p", "1440p", "Native" };

static const velum_action_btn_t k_cheat_actions[] = {
    { .struct_size = sizeof(velum_action_btn_t),
      .id = "cheats.import", .label = "Import" },
    { .struct_size = sizeof(velum_action_btn_t),
      .id = "cheats.clear", .label = "Clear",
      .destructive = 1, .confirm_title = "Clear all cheats?" },
};

static const velum_item_t k_graphics_items[] = {
    { .struct_size = sizeof(velum_item_t),
      .id = "graphics.mode", .label = "Graphics Mode",
      .kind = VELUM_ITEM_SEGMENTED,
      .value.i = 1, .default_value.i = 1, .has_default = 1,
      .options = k_mode_opts, .option_count = 4 },

    { .struct_size = sizeof(velum_item_t),
      .id = "graphics.sharpness", .label = "Sharpness",
      .kind = VELUM_ITEM_SLIDER,
      .min_f = 0.0f, .max_f = 100.0f, .step_f = 1.0f, .value.f = 55.0f },

    { .struct_size = sizeof(velum_item_t),
      .id = "graphics.superres", .label = "Super Resolution",
      .kind = VELUM_ITEM_SWITCH, .value.i = 1 },

    { .struct_size = sizeof(velum_item_t),
      .id = "cheats.actions", .kind = VELUM_ITEM_ACTION_BAR,
      .actions = k_cheat_actions, .action_count = 2 },
};

static const velum_page_t k_pages[] = {
    { .struct_size = sizeof(velum_page_t),
      .id = "graphics", .title = "Graphics", .glyph = "◆",
      .items = k_graphics_items, .item_count = 4 },
};

static const velum_schema_t k_schema = {
    .struct_size = sizeof(velum_schema_t),
    .game_title  = "Aetherfall",
    .subtitle    = "1080p · 60 fps · build 2026.12",
    .pages = k_pages, .page_count = 1,
};

g_api->set_schema(ui, &k_schema);
```

The whole schema is deep-copied: ids, labels, subtypes, options, action buttons and strings. The
arrays above may live on the stack or be freed as soon as `set_schema` returns. Replacing the
schema is also how a host changes language; changed values of items that carry a default are
matched by id and carried over.

Arrays are indexed by each element's own `struct_size`, not by the size this library was built
with. A host compiled against an older header can therefore append nothing and still be read at
the right stride, and one compiled against a newer header may declare a longer element safely:
only the bytes it actually declares are ever read.

Useful item fields:

| Field | Effect |
|---|---|
| `subtitle` | One line under the label |
| `right_badge` | Read-only state text on a `ROW` (a count, a file name) |
| `apply_mode` | `RESTART_REQUIRED` marks the row and feeds `needs_restart()` |
| `has_default` + `default_value` | Gives `X` a reset target and the UI a modified marker |
| `disabled` | Dims the row and skips it in focus and hit testing |
| `is_static = 1` + `static_style` | Section heading, note, warning note or summary line |
| `visible_if_id` + `visible_if_int` | Declarative dependency on another item's integer value |
| `detail_text` | Read-only explanation, opened with `Y` or the detail cue |
| `confirm_title` / `confirm_body` | Confirmation before a `ROW` action or an action button fires |
| `actions` + `action_count` | The 1–4 buttons of a `VELUM_ITEM_ACTION_BAR`, or the options of a `VELUM_ITEM_PICKER` (paged, no button limit) |
| `option_subtitles` | One line under each `DROPDOWN` / `PAGED_LIST` option, parallel to `options`; a `PICKER` verb carries its own `subtitle` |

A `VELUM_ITEM_PICKER` is for a one-shot command whose argument is a choice: the row is a
plain button, its list has no current-value check, and choosing an option reports that option's
`id` through `on_action`. It never calls `on_change` and never appears in `for_each_value`, so a
host must not mirror it as a setting. An option with a `confirm_title` asks before it fires (on
Cancel first when it is `destructive`), and a `disabled` option is shown but cannot be chosen:

```c
static const velum_action_btn_t k_saves[] = {
    VELUM_ACTION_BTN_EX("save_1", "20251208-140200", .subtitle = "12 h 04 m · Chapter 4"),
    VELUM_ACTION_BTN_EX("save_2", "20251207-221530", .disabled = 1,
                        .subtitle = "08 h 12 m · Chapter 3"),
    VELUM_ACTION_BTN_EX("save_3", "20251206-040115",
                        .destructive = 1, .confirm_title = "Overwrite this save?",
                        .subtitle = "01 h 47 m · Chapter 1"),
};
static const velum_item_t k_save_items[] = {
    VELUM_PICKER("import_save", "Import Save", k_saves, VELUM_ARRAY_COUNT(k_saves)),
};
```

A hidden item can never strand focus, and a segmented control that does not fit becomes the
list-backed stepper automatically. Both are library behavior; do not duplicate them in the host.

A zero-initialized descriptor is an ordinary, usable control: focusability is the default and
`is_static` marks the exception. Set `is_static = 1` on a heading or a note, and give it a
`static_style`; it is then drawn but never focused, never a hit target and never editable.

### Writing a schema with the helpers

`include/velum_helpers.h` holds macros that expand to exactly the initializers above, so a schema
written with them is identical to one written by hand — and both forms can be mixed freely:

```c
#include <velum_helpers.h>

static const velum_item_t k_items[] = {
    VELUM_SECTION("h.video", "Video"),
    VELUM_SEGMENTED("mode", "Graphics Mode", k_modes, VELUM_ARRAY_COUNT(k_modes), 1),
    VELUM_SLIDER("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f),
    VELUM_SWITCH_EX("sr", "Super Resolution", 1,
                    .apply_mode = VELUM_APPLY_RESTART_REQUIRED),
    VELUM_NOTE("tip", "Tip", "Sharpness is applied after upscaling."),
};
static const velum_page_t k_pages[] = {
    VELUM_PAGE("video", "Video", "V", k_items, VELUM_ARRAY_COUNT(k_items)),
};
static const velum_schema_t k_schema =
    VELUM_SCHEMA("Aetherfall", "1080p · 60 fps", k_pages, VELUM_ARRAY_COUNT(k_pages));
```

Each widget has a short form and an `_EX` form whose tail appends more designated initializers. The
tail **adds** fields: it cannot restate one the short form already set, because C forbids
initializing the same member twice. The header is optional — the library never includes it — and
every macro is usable in a file-scope `static const` initializer.

### Slider values and units

A slider's read-out needs no configuration: the library rounds half away from zero, never prints
`-0`, and shows as many decimals as `step_f` needs (none for a whole step, one for a half step,
two for a quarter step). Give it a format only when the value carries a unit:

```c
VELUM_SLIDER_EX("sharp", "Sharpness", 0.0f, 100.0f, 5.0f, 60.0f,
                .value_format = "%.0f%%"),          /* 60%          */
VELUM_SLIDER_EX("gain", "Gain", -12.0f, 12.0f, 0.5f, 3.5f,
                .value_format = "%+.1f dB"),        /* +3.5 dB      */
VELUM_SLIDER_EX("res", "Resolution Scale", 0.5f, 1.0f, 0.05f, 0.85f,
                .value_format = "%.2fx"),           /* 0.85x        */
```

The accepted syntax is literal text around exactly one
`%[flags][width][.precision](f|F|g|G)` conversion, with `%%` for a literal percent. Flags are any of
`-`, `+`, space, `0`, `#`; width is at most 16 and precision at most 6. Anything else — a second
conversion, `%s`, `%d`, `%n`, a format with no conversion at all — is rejected whole and the auto
form is used instead, so a typo in a host format is a cosmetic surprise and never a crash. The
read-out column widens to fit its text (up to 42% of the control) rather than truncating the value,
so `"+3.5 dB"` fits and the track keeps at least 40 dp.

## 4. Drive the frame loop

Call `want_frame` every frame, including while the menu is closed: it advances springs, drains the
input queue and lets the library's own Menu-button toggle open the menu. It is a cheap check, not
a repaint request.

It is also where most callbacks come from. Because it drains input and advances lifecycle, it can
fire `on_open`, `on_closed`, `on_action`, `on_change`, `on_sfx` and `on_log` before it returns —
so never hold a host lock across it (§6, "Callback threading, locking, and re-entrancy").

```c
static int64_t monotonic_ns(void);   /* CLOCK_MONOTONIC, nanoseconds */

void host_frame(host *h, VkCommandBuffer cb) {
    int64_t now = monotonic_ns();

    velum_gamepad_t pad;             /* see §5 */
    VELUM_INIT_STRUCT(&pad);
    pad.buttons = h->held_buttons;
    g_api->submit_gamepad(ui, &pad, now);

    if (!g_api->want_frame(ui, now))
        return;                      /* leave the previous frame standing */

    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width  = h->target_w;
    f.height = h->target_h;
    f.dpi    = h->display_dpi;       /* 0 means 160 (Android's baseline) */
    f.safe_insets[0] = h->inset_left;
    f.safe_insets[1] = h->inset_top;
    f.safe_insets[2] = h->inset_right;
    f.safe_insets[3] = h->inset_bottom;
    f.target_is_srgb = h->target_is_srgb;
    f.backdrop_uv_rect[0] = 0.0f; f.backdrop_uv_rect[1] = 0.0f;
    f.backdrop_uv_rect[2] = 1.0f; f.backdrop_uv_rect[3] = 1.0f;
    f.backdrop_revision = h->game_frame_serial;

    f.be.vk.cmd_buffer           = (void *)cb;
    f.be.vk.target_image         = (uint64_t)h->target_image;
    f.be.vk.target_view          = (uint64_t)h->target_view;
    f.be.vk.target_format        = h->target_format;
    f.be.vk.target_current_layout = h->target_layout;
    f.be.vk.target_final_layout   = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    f.be.vk.backdrop_image       = (uint64_t)h->game_image;
    f.be.vk.backdrop_view        = (uint64_t)h->game_view;

    g_api->render(ui, now, &f);
    /* submit and present after render returns */
}
```

Metal is the same descriptor with the Metal member:

```c
f.be.mtl.cmd_buffer       = (__bridge void *)cb;
f.be.mtl.target_texture   = (__bridge void *)target;
f.be.mtl.backdrop_texture = (__bridge void *)frozen;   /* NULL = no blur */
```

Rules the backend relies on:

- The command buffer is ready for recording — Vulkan: **begun** and outside any
  `vkCmdBeginRenderPass` / `vkCmdBeginRendering`; Metal: not inside a render encoder. The library
  records atlas uploads and its blur chain there, which is illegal inside a pass.
- `target_current_layout` is the image's real current layout. The library transitions it and
  returns it in `target_final_layout` before returning. Use `TRANSFER_SRC_OPTIMAL` for readback,
  `PRESENT_SRC_KHR` for a swapchain.
- `backdrop_revision` changes **only** when the game frame content changed. The blurred backdrop is
  cached against it; bumping it every frame throws the cache away. A frozen pause frame keeps the
  same revision for the whole menu session.
- `backdrop_uv_rect` is a crop into the game frame, with a flipped V (`v0 > v1`) for bottom-up
  frames. Aspect-cover, pillarbox and letterbox math is the library's job once this rect is right.
- `target_is_srgb = 1` tells the library the format encodes sRGB; it composes in linear light and
  writes values accordingly. For a UNORM target pass `0` and it encodes explicitly.
- `dpi` and `safe_insets` are what keep the menu the right size and out of notches. Both are in
  display pixels; do not pass layout units or a guessed density.
- `pre_transform_deg` records the host's rotation (0/90/180/270). Rotation and presentation remain
  host-owned; pass the upright `width`/`height` you draw into.
- The library never clears or presents the target. A menu that is closed with no toast returns
  `want_frame == 0`. A toast can be drawn while the menu is closed: that frame has no backdrop
  command, so the backend **loads** the target and draws the pills over your game content.

For Android, the committed harness in `preview/vk_window_host.c` (shared with the Windows harness) is the reference:
it acquires a real swapchain image, tracks each image's layout, passes the frozen game texture as
the backdrop and presents after `render`.

## 5. Feed input

Gamepad input is a **held-state snapshot**, not an event stream. Submit it whenever the state
changes (or every frame); the library compares it with the previous snapshot and derives presses
and releases when it next advances.

```c
velum_gamepad_t pad;
VELUM_INIT_STRUCT(&pad);
pad.buttons = held;                 /* VELUM_BTN_* bitmask */
pad.lx = lx; pad.ly = ly;           /* -1..1, y down positive */
pad.rx = rx; pad.ry = ry;
pad.lt = trigger_l; pad.rt = trigger_r;   /* 0..1; controller test only */
g_api->submit_gamepad(ui, &pad, now);
```

| Bit | Semantic meaning |
|---|---|
| `VELUM_BTN_UP` / `DOWN` / `LEFT` / `RIGHT` | Navigation and stepping |
| `VELUM_BTN_A` | Confirm / activate |
| `VELUM_BTN_B` | Back / close |
| `VELUM_BTN_X` | Reset the focused item to its default |
| `VELUM_BTN_Y` | Open the focused row's detail text |
| `VELUM_BTN_L1` / `R1` | Previous / next category |
| `VELUM_BTN_L2` / `R2` | Previous / next page in a paged list; scroll the info body by most of a screen |
| `VELUM_BTN_MENU` | Toggle the menu open/closed |
| `VELUM_BTN_L3` / `R3` / `SELECT` | Controller test only; no navigation meaning |

Map the physical controller **by family layout** to these bits: whichever face button sits in the
confirm position becomes `VELUM_BTN_A`. `set_gamepad_type` changes only the hint labels, never the
semantics. The left stick is navigation too: the library folds it into the same four direction
bits with its own deadzone and hysteresis (§DESIGN_SPEC §8), so a host needs no quantizer of its
own. A host that binds the stick to something else sets `cfg.disable_stick_nav = 1`.

Pointer and touch events are submitted one at a time:

```c
velum_pointer_t p;
VELUM_INIT_STRUCT(&p);
p.kind = VELUM_POINTER_DOWN;        /* DOWN, MOVE, UP, SCROLL */
p.x = x; p.y = y;                   /* display pixels, origin top-left */
p.scroll_dy = dy;                   /* SCROLL only, positive = content down */
g_api->submit_pointer(ui, &p, now);
```

A release on the pressed target focuses that row and activates; a drag or a different target
cancels. A tap outside the panel closes the menu; inside an overlay it closes the overlay and
keeps the menu. Wheel and vertical drags share the same bounded rubber band. The focus emphasis
is the gamepad's cursor: any pointer event hides it - a finger acts directly, a mouse carries
its own pointer - while the shared focus still moves on the tap, and the next gamepad press
draws the pill there. All of this follows the pointer section of the design spec; do not replay
it with host state.

Every pointer event names the input source, so a host whose menu opens from a pointer can say
so immediately with an inert `VELUM_POINTER_MOVE` (a move with no press held changes nothing
else). Without it the pill is drawn until the first pointer event.

Threading: `submit_gamepad` and `submit_pointer` are the only entry points safe to call from
another thread (they write a locked queue). Everything else — `render`, `set_*`, `post_toast*`,
`open*`, `request_close` — is a render-thread call.

While `is_capturing_input(ui)` is true, do not forward game input to the game: the menu is opening,
open or waiting for a button release. Toasts do not capture input.

## 6. Lifecycle, callbacks and values

`VELUM_BTN_MENU` and `B` drive opening and closing inside the library, so a host that calls
`want_frame` every frame needs no menu-button state machine of its own. The programmatic calls are
`api->open` and `api->request_close`.

`CLOSING_WAIT_RELEASE` is deliberate: after the close spring finishes, the library keeps capturing
and dropping input until no button is held (or 500 ms passes), so the press that closed the menu
cannot also reach the game or reopen the menu. Unfreeze the game in `on_closed`, not earlier.

Callbacks:

| Callback | When |
|---|---|
| `on_action(user, id)` | A row action or action-bar button fired (after any confirmation) |
| `on_change(user, id, value)` | The **user** changed a control; never from `set_value` |
| `on_open(user)` | The menu began opening, from any path; push fresh values or a fresh schema here |
| `on_sfx(user, cue)` | The UI wants a short sound; the host plays it |
| `on_closed(user)` | The close animation finished; the game may resume |
| `on_log(user, level, message)` | A diagnostic: an invalid slider range, an unknown id, a backend that could not attach |

### Callback threading, locking, and re-entrancy

Every callback runs **synchronously on the thread that made the API call**, before that call
returns. There is no callback thread, no queue and no later delivery, so there is nothing to
synchronize with and no ordering to reason about beyond the call itself.

Which call can fire which callback:

| Call | Callbacks it can fire |
|---|---|
| `want_frame` | Any of them: it drains input and advances lifecycle, so `on_open`, `on_closed`, `on_action`, `on_change`, `on_sfx`, `on_log` |
| `open`, `open_page` (on a closed menu) | `on_open`, and `on_log` for an unknown page id |
| `create`, `set_schema`, `set_page`, `set_value`, `set_item_state`, `set_item_hidden` | `on_log` only; never `on_change` or `on_action` |
| `for_each_value` | The visitor, once per value-bearing item, in schema order |

**Never hold a non-recursive host mutex across `want_frame`.** This is the one mistake that hangs
a host outright, and it is easy to make: wrap the frame in a `lock()`/`unlock()`, have `on_closed`
unfreeze the game by taking the same mutex, and the thread deadlocks inside the library with no
message. The usual shape is:

```c
/* Wrong: on_closed takes h->lock, and want_frame called it while we hold it. */
lock(&h->lock);
int drew = api->want_frame(ui, now);
unlock(&h->lock);

/* Right: the callback sees an unlocked host, and the work happens inline. */
int drew = api->want_frame(ui, now);
```

If a callback's work genuinely must not run inside the frame, have it record the request (a flag
or a small queue) and act on it after the call returns. `render` itself fires no callbacks, so the
locking rule applies to `want_frame` and every call in the table above.

**Re-entering the library from a callback is supported.** A callback may replace the schema
(`set_schema`, `set_page`) or a single row's state, patch a value (`set_value`, `reset_all_defaults`,
`set_item_hidden`), post a toast, navigate (`open`, `open_page`, `request_close`) and change chrome
(`set_strings`, `set_locale`, `set_theme`, `set_gamepad_type`). `on_open` pushing a fresh schema is
the intended use.

**`destroy` is the one exception.** The API call that fired the callback is still using the
context, so destroying it there is a use-after-free. Defer it: set a flag, and destroy after the
call returns.

Values:

- `set_value(ui, id, &value)` patches a control without firing `on_change`.
- `get_value` reads the current value; `is_modified` compares it with the item's default.
- `needs_restart` reports whether any `RESTART_REQUIRED` item changed against the values captured
  when the menu opened for this schema. Read it when you are about to offer a restart; closing
  and reopening the menu does not clear it, while a new schema starts a new baseline.

Dynamic updates are all optional:

| Call | Use |
|---|---|
| `set_page(ui, page_id, &page)` | Replace one page in place (an import, an async list); surviving ids keep their values, and focus is kept by id when that row survives |
| `set_item_state(ui, id, disabled, badge)` | Patch one row's disabled state or badge; `-1` / `NULL` means "leave alone" |
| `post_toast_ex(ui, text, icon, ms)` | Non-blocking toast; `ms = 0` uses the default dwell |
| `set_toast_anchor(ui, anchor)` | One of six anchors; notices glide to the new one |
| `open_info_modal(ui, title, body, now)` | Read-only scrollable pane; ignored while the menu is closed |
| `set_rail_action(ui, &action)` | The top-level quit button at the rail's foot; `NULL` removes it |
| `open_gamepad_test(ui, now)` | Read-only controller surface; ignored while the menu is closed |
| `set_theme` / `theme_preset` | Live theme override / fill a preset to start a custom theme |
| `set_gamepad_type` / `set_gamepad_name` | Hint labels / device name for the test surface |
| `set_layout_preset` / `set_user_scale` / `set_locale` | The runtime twin of the three config fields: switch drawer↔card, rescale, change language (glyph cascade, chrome words **and** the active language pack's content). Page, focus, values, scroll and an open list are kept |
| `set_display_class(ui, class)` | Switch the viewing condition live; only the scale is recomputed, and page, focus, values and scroll keep their place |
| `open_page(ui, page_id, now)` | Open the menu on a named page in one call, or navigate an open menu to it. `on_open` fires only in the first case |
| `open_confirm_modal(ui, id, title, body, destructive, now)` | A confirmation for a verb that has no schema row (a purchase, a wipe). Confirming reports `id` through `on_action`, cancelling reports nothing, and `destructive` starts the cursor on Cancel |
| `set_item_hidden(ui, id, hidden)` | Session visibility, independent of `visible_if_id`. Survives `set_page` on another page; hides from layout, focus and hit testing without touching the value |
| `reset_all_defaults(ui)` | Restore every item that has a default; returns how many changed. Silent on `on_change` |
| `for_each_value(ui, visit, user)` | Visit every value-bearing item in schema order — the read side of a save or a sync |

The info modal and the rail action copy the strings they need, and `set_gamepad_name` copies the
device name, so temporaries are fine there. Chrome set through `set_strings` is copied too: the
context owns every string, so a caller's buffer may be freed on return.

## 7. Chrome, themes and fonts

`velum_strings_t` is the localized chrome. Every field is optional; leave it `NULL` for the
built-in default. The context deep-copies every string it is given, so the struct and its strings
may be freed or reused as soon as `set_strings` (or `create`) returns. A struct from an older
header is read field by field: every field you declared is kept, the rest falls back.

```c
velum_strings_t strings;
VELUM_INIT_STRUCT(&strings);
strings.cancel     = "取消";
strings.confirm    = "确定";
strings.hint_back  = "B  返回";
g_api->set_strings(ui, &strings);   /* copied: `strings` may go out of scope now */
```

You usually do not need that block at all. `cfg.locale` selects a **built-in chrome preset**:

| `cfg.locale` | Preset |
|---|---|
| `"en"`, unrecognized, `NULL` | English |
| `"zh"`, `"zh-Hans"`, `"zh-CN"`, `"zh-SG"` | Simplified Chinese |
| `"zh-Hant"`, `"zh-TW"`, `"zh-HK"`, `"zh-MO"` | Traditional Chinese |
| `"ja"`, `"ja-JP"` | Japanese |

So a Chinese menu is one config field:

```c
cfg.locale = "zh-Hans";   /* chrome words AND the CJK font cascade */
```

The presets carry words only; the button glyphs are composed with `set_gamepad_type` at lookup
time. Call `set_gamepad_type` (or let the host detect the pad) and Simplified Chinese prints
`✕  选择` on a PlayStation pad and `B  选择` on a Switch pad — you never keep four hint tables in
sync yourself. Precedence is per field: a non-NULL field in `cfg.strings` / `set_strings` wins, and
a NULL field keeps the active locale preset, so overriding one word still inherits the rest. Use
`set_strings(ui, NULL)` to drop overrides and return to the preset.

Any other language's **chrome** can come from a language pack's `strings` (see below); a field
left NULL still falls back to the built-in English defaults.

### Content language packs

Chrome is the library's own words. The menu's content — labels, options, page titles, confirm
text — is the game's, and a language pack keeps it out of the code: one table maps each source
string to its translation, and the host registers every language once. Adding a language is then
one data file, never a branch in a feature.

```c
static const velum_translation_t k_zh[] = {
    { .struct_size = sizeof(velum_translation_t), .source = "Graphics Mode", .localized = "画面模式" },
    { .struct_size = sizeof(velum_translation_t), .source = "Scaling Filter", .localized = "缩放滤镜" },
};
static const velum_strings_t k_ko_chrome = {
    .struct_size = sizeof(velum_strings_t), .cancel = "취소",
};
static const velum_language_t k_langs[] = {
    { .struct_size = sizeof(velum_language_t), .locale = "zh-Hans",
      .pairs = k_zh, .pair_count = VELUM_ARRAY_COUNT(k_zh) },
    { .struct_size = sizeof(velum_language_t), .locale = "ko",
      .strings = &k_ko_chrome },                 /* chrome only, no content pairs yet */
};

g_api->set_languages(ui, k_langs, VELUM_ARRAY_COUNT(k_langs));  /* copied */
g_api->set_schema(ui, &k_schema);                                /* source strings, usually English */
g_api->set_locale(ui, "zh-Hans");                                /* live: content + chrome together */
```

The rules:

- The schema keeps its natural source strings; they are the lookup key and the fallback. A
  missing pair keeps the source, so a partial translation is safe to ship.
- `locale` matches by primary subtag (`"ko-KR"` finds `"ko"`); Simplified and Traditional
  Chinese are distinct packs, never fallbacks of each other.
- Translated: item `label`, `subtitle`, `options`, `confirm_title`, `confirm_body`,
  `detail_text`, page titles, `game_title`/`subtitle`, static heading/note text, the rail
  action's label/confirm, and a picker's verbs and their confirms. `id`, `glyph`,
  `right_badge` and `value_format` are not content: a badge is state ("3 / 12"), so a pack never
  rewrites it.
- Chrome precedence is per field: host `set_strings` > the active pack's `strings` > the
  built-in preset > English. A pack's `strings` is how a language the presets do not cover
  (Korean) gets all of its words.
- The switch is live: page, focus, values, scroll and an open option list stay where they are.
  Only text widths change, so the menu re-lays out on the next frame.
- Pairs match the source exactly. The same English text in two different roles translates the
  same way; write different source strings when the meanings differ.
- Dynamic text the host builds itself (a toast, `open_confirm_modal`'s title/body, an info body)
  is translated by the host before the call; packs resolve what the schema declares.

Fonts: `cfg.font_path` optionally names a `.ttf`/`.otf`/`.ttc` on the device as the first face of
the chain; the platform cascade still follows it, so a partial face never turns CJK or the
controller glyphs into boxes. `font_style` in the theme picks sans, serif or fixed-pitch from the
platform.

Builds without a rasterizer (the static test library, a Windows DLL built without `--freetype`)
still lay out correctly with a deterministic width estimator; they just cannot draw glyphs.

## 8. Platform notes

| Platform | Build | Notes |
|---|---|---|
| macOS | `make`, `make snapshot-vk` | Metal backend, CoreText atlas; the same scenarios through MoltenVK |
| Linux | `make`, `make VELUM_NO_FREETYPE=1` | `libvelum.so` + `libvelum.a`, Vulkan only, FreeType through `pkg-config` when present |
| Android | `tools/build_android.py` | arm64 `.so`, Vulkan only, FreeType text, no `libvulkan` linkage |
| Windows | `tools/build_windows.py` | x64 DLL, Vulkan only, FreeType optional; built, tested and export-audited on `windows-latest` in CI. `--harness` also builds the on-screen Win32 preview (needs the Vulkan SDK headers + FreeType) |

On Linux, `make` produces both libraries and nothing else: the previewer and the snapshot sets are
an Objective-C host, so those targets print a note instead of failing obscurely. FreeType is picked
up automatically through `pkg-config --cflags/--libs freetype2`; `make VELUM_NO_FREETYPE=1` builds
the FreeType-free variant, which still lays out and passes every test but draws no glyphs. The
shared library links `-lpthread -lm` and never `-lvulkan`.

Two steps make the library easy to hand to someone else:

- `make pkgconfig` writes `build/velum.pc`, so `pkg-config --cflags --libs velum` works once the
  tree is installed. Override `PREFIX` (default `/usr/local`); `VERSION` comes from the `VERSION`
  file at the repo root (currently `0.1.1`), and `make VERSION=0.2.0` still overrides it for a
  one-off local build. The same file is what `tools/package_release.py` names its tree after, so a
  release archive and the `.pc` inside it cannot claim different versions.
- `tools/package_release.py` stages a consumer SDK tree — `include/`, `lib/` with the built
  libraries and `lib/pkgconfig/velum.pc`, `docs/`, `LICENSE` and `THIRD_PARTY_NOTICES.md` — and
  optionally archives it (`--archive tar.gz|zip|none`). `--dry-run` reports what it would stage; a
  platform whose primary library is missing is refused rather than shipped half-empty.

  `THIRD_PARTY_NOTICES.md` carries the FreeType credit an Android or Windows SDK owes, because
  those builds link FreeType statically; a macOS SDK uses the CoreText path and needs no such
  notice, but the file ships anyway so the tree is the same everywhere.

  On macOS the packager also inspects every dylib's install names (`otool -L`) and refuses one
  that points at an absolute host path — a Homebrew or `/usr/local` prefix, typically. That is the
  `build/ft/libvelum.dylib` parity artifact, which loads only on the machine that built it; ship
  `build/libvelum.dylib` (CoreText) instead, or pass `--allow-host-deps` for a local test tree.

Vulkan on any platform: the library includes no Vulkan headers and links no loader. It resolves
every entry point from the two function pointers you pass. That is what keeps AdrenoTools, Turnip
and other custom drivers working. The backend uses dynamic rendering when the host reports it and
a classic render pass otherwise; the two paths are snapshot-compared.

Android specifics: load the `.so` from the APK's `jniLibs`; pass the swapchain image's real
layout; fill `safe_insets` from the window insets; freeze the last game frame for the backdrop and
keep its revision stable while the menu is open.

## 9. Integration checklist

1. `VELUM_INIT_STRUCT` on every descriptor; `velum_get_api` returned a non-NULL table.
2. `create` returned non-NULL with the whole backend config filled in.
3. `want_frame` is called every frame, even while closed; `render` only when it returns true.
4. The command buffer is outside any render pass, and the target layout is accurate.
5. `backdrop_revision` changes only when the game frame changes.
6. `dpi` and `safe_insets` are display-correct, and the target is in the orientation you draw.
7. The pad is submitted as a held-state snapshot; confirm is mapped to `VELUM_BTN_A`; game input
   is swallowed while `is_capturing_input` is true.
8. Nothing in the schema, `cfg.strings`, `cfg.locale`, `cfg.font_path`, `set_strings` or
   `set_languages` must stay alive: the library copies all of it.
9. On restart-required settings, `needs_restart` is read when the restart prompt is shown.
10. No non-recursive host lock is held across `want_frame` (or any call that can fire a
    callback), and `destroy` is never called from inside one; see §6.
11. Present happens after `render`, using the target the library handed back.

## 10. Where to look next

- [`DESIGN_SPEC.md`](DESIGN_SPEC.md) — tokens, motion, chrome rules, gamepad truth table.
- [`ARCHITECTURE.md`](ARCHITECTURE.md) — boundary, frame contract, backdrop pipeline, text path,
  ABI compatibility.
- `preview/mac_preview.m` and `preview/vk_host.c` — a complete, small host for both backends.
- [`examples/`](../examples/) — the smallest possible hosts, one per renderer, plus a Vulkan
  adapter template that compiles with no SDK.
- `preview/android/` — a real swapchain host on Android.
- `tests/` — the headless contract tests, including the ABI and input truth tables.