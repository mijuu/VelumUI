# VelumUI

**A native, console-grade pause menu, modal and toast overlay for games and apps.**

VelumUI draws a controller-first pause menu, confirmation modals and non-blocking toasts natively
over a frozen frame — no engine dependency, no HTML/CSS runtime, no C++ ABI surface. It was built
for ported games and works the same for native titles or any other application that owns its
render loop and needs the same surfaces. One C header, one prebuilt shared library, one thin host
adapter.

```c
#include <velum.h>

static velum_context_t *g_ui;

void host_init(void) {
  velum_config_t cfg;
  VELUM_INIT_STRUCT(&cfg);            // fills struct_size, zeroes the rest
  cfg.backend       = VELUM_BACKEND_METAL;
  cfg.layout_preset = VELUM_LAYOUT_DRAWER_LEFT;
  cfg.theme_preset  = VELUM_THEME_CONSOLE_OBSIDIAN;
  cfg.be.mtl.device = (__bridge void *)mtl_device;

  const velum_api_t *api = velum_get_api(VELUM_API_VERSION);
  g_ui = api->create(&cfg);
}
```

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/images/castle-blackout-drawer-en.png" width="100%" alt="Castle scene at night with Blackout, the drawer layout and English chrome"><br>
      <sub>Castle · Blackout · drawer, en</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/images/volcano-obsidian-card-en.png" width="100%" alt="Volcano scene with Console Obsidian, the card layout and English chrome"><br>
      <sub>Volcano · Console Obsidian · card, en</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/images/desert-parchment-card-zh.png" width="100%" alt="Desert scene at golden hour with Parchment, the card layout and Chinese chrome"><br>
      <sub>Desert · Parchment · card, zh</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/images/orbit-slate-toasts-drawer-zh.png" width="100%" alt="Orbit scene with Horizon Slate, the drawer layout and four toast tones"><br>
      <sub>Orbit · Horizon Slate · drawer + toasts, zh</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/images/orbit-obsidian-padtest-drawer-en.png" width="100%" alt="Orbit scene with Console Obsidian, the drawer layout and the read-only controller test surface"><br>
      <sub>Orbit · Console Obsidian · controller test, en</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/images/volcano-gunmetal-cheats-card-en.png" width="100%" alt="Volcano scene with Gunmetal, the card layout and a cheat-file page with an action bar"><br>
      <sub>Volcano · Gunmetal · cheats page, en</sub>
    </td>
  </tr>
</table>

## Why another menu library

Existing options are either a debug tool (Dear ImGui), a whole browser engine (CEF/Gameface), a
closed commercial product (NoesisGUI), or they cannot be reused across engines at all (RetroArch's
hand-drawn menu). VelumUI is deliberately narrow:

- **Schema driven** — a settings schema produces the whole menu; a new page or item is data.
- **Language packs are data** — the schema keeps its source strings and each language is one
  `source → localized` table plus optional chrome, selected live by `set_locale`. Adding a
  language is a table, never a branch in a feature.
- **Closed control set** — eight widget kinds: row, switch, segmented, slider, dropdown, paged
  list, action bar and picker. Plus confirmation/info modals, toasts and a read-only controller
  test.
- **Design-token themed** — six presets (Console Obsidian, Horizon Slate, Parchment, Blackout,
  Gunmetal, Phosphor) and a custom token struct. Colors, radii, type, grain, blur, shadow and
  motion are all theme data.
- **Two layouts** — a floating left drawer with a category rail, or a centered two-column card.
- **Display classes** — AUTO, handheld, tablet, desktop and TV pick a dp scale from the logical
  `dpi` and the safe area; switch at runtime with `set_display_class`.
- **SDF rendered** — crisp rounded geometry, analytic soft shadows and frosted glass in one pass.
- **Spring motion** — interruptible, frame-rate independent, settles to 0 fps when idle.
- **Zero C++** — pure C11 core; Objective-C only inside the Metal backend. An optional
  header-only C++17 wrapper lives in `extras/` and is never compiled into the library.

## Surfaces

- **Pause menu** — pages with static headings and notes, declarative visibility, restart-required
  markers, and an optional top-level rail action (quit) behind a confirmation.
- **Controls** — switch, segmented (which auto-collapses to a list-backed stepper when it does not
  fit), slider, dropdown, paged list and action bar. List options can carry a second line, so a
  save shows its playtime and a filter shows its trade-off. Long values dwell then scroll; pointer,
  touch, wheel and gamepad share one set of semantic actions.
- **Cheat page** — the preview schema builds one from the same primitives: a host-owned cheat file
  becomes a page with a file line and enabled badge, a re-import / disable / clear action bar,
  section notes and switches with a second line. Parsing and applying stay in the host.
- **Overlays** — confirmation modal and a read-only info modal with a scrollable body.
- **Toasts** — four tones (info, success, warn, error), six anchors, never focusable and drawn
  even while the menu is closed.
- **Controller test** — a read-only surface that shows every button, stick and trigger the host
  reports. Detection and the device name stay in the host; the library only labels and draws.
- **Chrome** — localized strings, controller-family hint labels, and sans/serif/mono font styles
  with no font file shipped by default.

## Status

**Pre-1.0.** SDK archives are published from `v*` tags on the
[Releases](https://github.com/mijuu/velum-ui/releases) page. The v1 shape is frozen and strictly append-only:
`VELUM_API_VERSION` is 1, new fields and entry points go at the end, and hosts rebuild against the
header to use them. Descriptors are copied field-wise, so an older host never reads past its own
struct and keeps working against a newer library.

| Target | Renderer | State |
|---|---|---|
| macOS | Metal | Verified: headless tests and the snapshot suite |
| Linux | Vulkan, host-supplied function pointers | Supported: `make` builds `libvelum.so` + `libvelum.a` |
| macOS | Vulkan through MoltenVK | Verified: `make snapshot-vk` renders the same scenarios |
| Android arm64 | Vulkan, host-supplied function pointers | Verified on device: interactive harness with a real swapchain |
| Windows x64 | Vulkan, host-supplied function pointers | Verified in CI on `windows-latest`: MSVC build, logic suite, examples and export audit |
| any (tests) | none (`VELUM_BACKEND_NULL`) | Logic and layout only |

## Layout

| Path | Contents |
|---|---|
| `include/velum.h` | The entire public C ABI (versioned, `dlopen`-able) |
| `include/velum_helpers.h` | Optional schema macros and a two-call loader; never part of the library |
| `extras/velum.hpp` | Optional header-only C++17 host wrapper; never built into the library |
| `src/` | Pure C11 core: springs, theme, input, focus stack, layout, draw list |
| `src/metal/` | Built-in Metal backend: cached blur, SDF shader, CoreText glyph atlas |
| `src/vk/` | Vulkan backend (host-supplied function pointers only, never links `libvulkan`) |
| `preview/` | macOS interactive previewer + headless PNG snapshot generator |
| `preview/android/` | On-device Vulkan harness (real swapchain, pointer/touch and gamepad) |
| `preview/windows/` | Win32 harness (Vulkan swapchain, mouse and XInput), same scenarios and host demo |
| `examples/` | Minimal standalone hosts: no renderer, Metal, and a Vulkan adapter template |
| `tests/` | Headless logic tests (no GPU required) |
| `docs/DESIGN_SPEC.md` | Source of truth: tokens, motion, chrome and the gamepad truth table |
| `docs/ARCHITECTURE.md` | Boundaries, GPU contract, text path and ABI rules |
| `docs/INTEGRATION.md` | Step-by-step host adapter with the frame loop and schema |
| `AGENTS.md` | Non-negotiable engineering rules |

## Build

```sh
make             # libvelum.dylib, libvelum.a, previewer (macOS); libvelum.so + .a (Linux)
make test        # headless logic tests + dlopen ABI smoke test
make pkgconfig   # build/velum.pc for `pkg-config --cflags --libs velum`
make snapshot    # offscreen Metal PNGs in build/snapshots/
make snapshot-vk # the same scenarios through Vulkan/MoltenVK in build/snapshots_vk/ (needs MoltenVK)
make preview     # interactive window (WASD/Enter/Esc/R/Q/E/Tab/T)
```

The Windows harness is a separate build and needs the Vulkan SDK headers (the DLL does not):

```sh
python tools\build_windows.py --harness --freetype C:\deps\freetype
build\windows\velumharness.exe
```

On Linux the default target builds the two libraries and nothing else: the previewer and the
snapshot sets are an Objective-C host. FreeType is found through `pkg-config` when present, and
`make VELUM_NO_FREETYPE=1` builds the FreeType-free variant. Nothing on either platform links
`libvulkan`. `tools/package_release.py` stages the headers, libraries, `.pc` file and docs into a
consumer SDK tree (optionally archived); `--dry-run` shows what it would copy, and on macOS it
refuses a dylib whose install names point at a host-local path.

The interactive previewer reads real controllers through `GameController.framework` (Xbox,
DualSense/DualShock, Switch Pro and other extended-gamepad profiles). Face buttons, shoulders,
analog triggers, the dpad, the left stick and Menu drive the menu; the right stick is still free.
Keyboard and controller input are merged. Press `` ` `` to open the preview hub: scene, theme,
layout, language, menu state, pad family, toast anchor, the quit rail action, and live theme
tokens (backdrop blur, radii, shadow, type size, row height, accent colour). Closing the menu
leaves a short `M / Menu to open` notice (the controller family's label is used instead of
`Menu`; the Android harness raises a native `轻触屏幕打开菜单` Toast) so a live preview never
strands you on the frozen frame. Useful flags:

```sh
make preview
build/velum_preview --pad-debug                       # log connect, buttons, triggers, sticks
build/velum_preview --edge --pad-type switch          # labels only; physical mapping stays auto
build/velum_preview --lang zh --pad-debug             # Chinese chrome + raw pad diagnostics
build/velum_preview --scene desert                    # test frame: castle|desert|volcano|orbit
build/velum_preview --list-states                     # every named menu state
```

`--pad-type auto|generic|xbox|playstation|switch` only overrides the hint-bar labels. The
physical-to-semantic mapping is still chosen from the detected controller family, and the
library always receives the same semantic bits. In headless mode the same flag is `--type`.

Integrating hosts choose the labels with `api->set_gamepad_type()` and replace localized chrome
at runtime with `api->set_strings()`; both are appended to `velum_api_t`, so `VELUM_API_VERSION`
stays 1. A host that maps physical buttons itself may ignore the type entirely.

### Android

The library builds as a standalone arm64 shared object with no Vulkan loader dependency:

```sh
python3 tools/build_android.py --ndk /path/to/android-ndk
```

On-device preview harness (arm64; FreeType enables text):

```sh
preview/android/build_android_harness.py --ndk /path/to/ndk --sdk /path/to/sdk \
    --freetype /path/to/freetype-arm64
adb install -r build/android-harness/velumharness.apk
adb shell am start -n org.nx2a.velumharness/android.app.NativeActivity
```

Tap a row or control to operate it; tap outside the panel to close; with the menu closed, a tap
cycles to the next preset and opens again. Back exits.

### Windows

From an x64 Developer Command Prompt. FreeType enables the text path; without it the DLL still
lays out correctly with the deterministic estimator but cannot rasterize glyphs:

```bat
python tools\build_windows.py --freetype C:\deps\freetype
python tools\build_windows.py --tests --freetype C:\deps\freetype
```

## Integrating a host

1. Load `libvelum` (`dlopen` or link) and call `velum_get_api(VELUM_API_VERSION)`.
2. Hand the GPU device/queue once; hand a command buffer and the target image each frame.
3. Register the settings schema.
4. Forward gamepad/pointer snapshots; call `api->want_frame()` every frame.
5. Present the target yourself — the library never owns the present path.

The library only records draws into the command buffer you give it, outside any active render
pass. The frame loop, Vulkan layout rules, schema example, callbacks and platform details are in
[docs/INTEGRATION.md](docs/INTEGRATION.md).

## Non-goals

- No text input, IME or on-screen keyboard.
- No on-screen virtual gamepad, remapping, calibration or rumble.
- No FPS/HUD counters, performance overlays or general layout/window management.
- No custom draw or custom element ABI, no accessibility tree and no scripting in v1.
- No host engine includes, host globals or host environment reads.
- No build-time feature flags and no plugin ABI: one full-featured library.

## Documentation

`docs/DESIGN_SPEC.md` is the source of truth for tokens, motion and the input truth table;
behavior changes update it in the same commit. `docs/ARCHITECTURE.md` explains the boundary and
the GPU contract. `docs/INTEGRATION.md` is the host walkthrough. `AGENTS.md` holds the rules a
change must satisfy.

## License

MIT — see [LICENSE](LICENSE). A build that links FreeType (Android, Windows, Linux with
`pkg-config`) also carries the FreeType License; the credit line and full FTL text are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).