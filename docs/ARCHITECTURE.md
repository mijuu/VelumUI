# VelumUI architecture

VelumUI is an independent library. The host is any ported game — a different engine, a different
graphics stack, a different platform — and it depends only on `include/velum.h`.

## 1. Boundary

```
Host game process
  ├─ game frame ................ the frozen last frame (a texture)
  ├─ present hook .............. a command buffer + target image, outside any render scope
  ├─ host adapter (~200-400 lines)
  │    ├─ GPU: device/queue handles once; command buffer + target each frame
  │    ├─ input: gamepad/touch/keyboard → thread-safe queue
  │    ├─ audio: on_sfx(id) → host plays a short cue
  │    └─ system: monotonic time, theme package files, OS font discovery
  ├─ C ABI (include/velum.h, versioned, dlopen-able via velum_get_api)
  └─ libvelum (prebuilt)
       ├─ core: schema, focus stack, springs, input, lifecycle (velum_core.c, velum_input.c)
       ├─ layout: DRAWER_LEFT / CARD_CENTER, dpi + safe area, hit testing (velum_layout.c)
       ├─ widgets: the closed control set (velum_widgets.c)
       ├─ surfaces: option list, confirm modal, controller test (velum_overlay.c, velum_padtest.c)
       └─ backends: Metal (in-tree), Vulkan (host function pointers)
```

### Why a shared library and not a static archive

The first host builds one runtime per game **on the device** and an app update never rebuilds it.
A statically linked menu library would therefore:

- add link time and 4–6 MB to every per-game build;
- make menu fixes require rebuilding every installed game;
- pull C++ (or C-with-a-compiler-flag-mismatch) into a pure-C `.so` built with host-specific flags.

A prebuilt `libvelum.so` loaded with `dlopen` fixes all three: per-game cost is a `dlsym`, and
updating it upgrades the menu for every installed game at once.

### Why no Vulkan linkage

`src/vk/` resolves every entry point through the host's `vkGetInstanceProcAddr` /
`vkGetDeviceProcAddr`. Linking `libvulkan.so` directly would pin the library to the system loader
and break custom drivers loaded through AdrenoTools or Turnip, which live in a different linker
namespace. The library also never assumes a swapchain, a surface transform, or a device extension
beyond what the host reports.

## 2. Frame contract

The host calls, once per menu frame:

```c
if (velum_want_frame(ui, now)) {
    velum_frame_desc_t f = {0};
    VELUM_INIT_STRUCT(&f);
    f.width = w; f.height = h; f.dpi = dpi; f.target_is_srgb = 1;
    f.safe_insets[0] = left; /* ... */
    f.backdrop_uv_rect[0] = u0; /* ... v1 < v0 for bottom-up frames */
    f.backdrop_revision = frame_serial;
    f.mtl.cmd_buffer = cb;
    f.mtl.target_texture = target;
    f.mtl.backdrop_texture = game_frame;
    velum_render(ui, now, &f);
}
```

Requirements on the caller:

1. The command buffer is **not** inside `vkCmdBeginRenderPass` / `vkCmdBeginRendering`.
2. The target image is in a layout the descriptor's `target_current_layout` reports; the library
   restores `target_final_layout` before returning.
3. `backdrop_revision` changes only when the game frame actually changed. The library caches the
   blurred backdrop against it and skips the blur passes when it matches.
4. `backdrop_uv_rect` carries any dynamic-resolution crop and a flipped V axis for bottom-up
   frames.

## 3. Backdrop pipeline

```
game frame ──▶ [ cover-fill + downsample ½ ] ──▶ [ Dual-Kawase ↓¼ ] ──▶ [ ↑½ ]
                          │                              │
                          └──── cached per revision ─────┘
                                        │
target ──▶ [ composite: dim + vignette + mix(sharp, blurred, open_t) ]
                                        │
                          [ SDF rects + glyphs, premultiplied ]
                                        ▼
                                     target
```

- The cover-fill step samples the frame with aspect-cover so pillarbox/letterbox columns receive
  real blurred color instead of black, then mixes back to aspect-fit for the sharp layer.
- The blur is one shot per revision. A 60 fps menu over a frozen frame costs one texture sample
  per glass pixel, not four blur passes.
- Vignette is computed from normalized UV distance, so it is resolution independent.

## 4. Text

- Glyphs are rasterized on demand by the backend (CoreText on Apple) at the exact pixel size and
  uploaded into a packed R8 atlas.
- CJK falls back through the platform's own chain (`CTFontCreateForString` on Apple; system font
  directories on Android), so the library ships no CJK font and no large atlas up front.
- The core measures text through a backend callback; when there is no backend (`VELUM_BACKEND_NULL`)
  it uses a deterministic width estimator so layout and unit tests agree exactly.

## 5. Schema

The schema is the single source of the menu. The host registers pages and items; the library owns
ordering, visibility, focus and editing.

- `visible_if_id` / `visible_if_int` express a declarative dependency (a setting hidden unless
  another has a given value). Focus is re-clamped whenever visibility changes, so a hidden item can
  never strand the cursor.
- `apply_mode` distinguishes a live setting from one that needs a restart;
  `velum_needs_restart()` reports whether any restart-required item changed.
- `has_default` + `default_val` give `X` a meaning and give the UI a "modified" marker.
- A `ROW` may carry `confirm_title` / `confirm_body` / `confirm_destructive` to raise a modal
  before its action fires.

## 6. Distribution

| Platform | Artifact | Notes |
|---|---|---|
| Android | `libvelum.so` per ABI, in the APK's `jniLibs`, `dlopen`ed | built once, shipped in the payload or APK |
| macOS / iOS | `VelumUI.xcframework` or `libvelum.dylib` | `dlopen` or link |
| Linux / Windows | `libvelum.so` / `velum.dll` | as a prebuilt alongside the game |

The Android build (`tools/build_android.py`) compiles only `src/*.c` + `src/vk/` — no host
includes, no per-game flags — and emits a single stripped shared object with
`-fvisibility=hidden` and only `velum_get_api` exported.

## 7. What is deliberately absent

- No text input, IME, or on-screen keyboard.
- No custom-element or custom-draw C ABI in v1 (deferred until tokens and preset layouts prove
  insufficient).
- No accessibility tree (screen readers) in v1.
- No window management, no arbitrary DOM, no scripting.
- No host engine includes, no host globals, no host environment reads.
- No build-time feature flags and no plugin ABI: one full-featured library. An unused surface
  costs a few KB of text and nothing per frame, so a second ABI-compatible variant would be a
  worse trade than carrying it (see 8.6).

## 8. Internal contracts and current gaps

### 8.1 Module responsibilities and dependency direction

One compilation unit each, all inside the single `libvelum`:

| File | Owns | Must not |
|---|---|---|
| `velum_core.c` | context, schema copy, lifecycle, focus/value motion and the exported table | know draw commands, geometry or backend state |
| `velum_input.c` | gamepad and pointer queues, root semantics, slider drag, touch/wheel scroll | re-derive geometry, or name a surface |
| `velum_layout.c` | draw primitives, hit zones, paragraphs, panels, the two presets, hit testing | change page/focus/selection |
| `velum_widgets.c` | the closed set `ROW`/`SWITCH`/`SEGMENTED`/`SLIDER`/`DROPDOWN`/`PAGED_LIST`/`ACTION_BAR` paints | be extendable from the host |
| `velum_overlay.c` | the option list, the confirm modal, the surface registry | know the root list's geometry |
| `velum_padtest.c` | the controller test surface, start to finish | mutate the schema |
| `velum_info.c` | the read-only scrollable info modal surface, start to finish | mutate the schema |
| `velum_theme.c` | colors, text utilities, presets, `struct_size`-safe copies, chrome strings | know geometry |
| `velum_spring.c` | the damped spring | invent a frame clock anywhere else |

`src/velum_internal.h` is the shared state and the cross-module contracts;
`src/velum_draw.h` is layout-private (draw list, zones, widgets, surfaces) and is included only
by `velum_layout.c`, `velum_widgets.c`, `velum_overlay.c`, `velum_padtest.c` and
`velum_info.c`. Core and input therefore cannot emit a draw command, and layout cannot mutate
state.

### 8.1a Surfaces

An overlay is not a schema item and not a widget: it is a surface that answers the same five
questions through `velum_surface_ops_t` (`on_gamepad`, `on_pointer_*`, `on_pad_state`,
`on_scroll`, `want_frame`, `hint_strings`, `layout`). `velum_overlay_ops(kind)` is the only place
that maps an overlay kind to behavior, so `core`, `input` and `layout` never switch on a numeric
overlay and adding a surface is one file plus one registry row. `captures_menu` says whether a surface
owns the Menu button (the controller test does: showing every button is its whole job).

Dependency order: layout depends on state, theme and a text-measure oracle — never on input
events or backend draw state. Pointer input consumes the layout result; gamepad input is
declarative and does not. The backend only consumes the draw list. Core owns the semantic
actions and is the only writer of page, focus and selection.

### 8.2 Hit testing

- `velum_hit_test()` is a pure query over the zones of the last layout. It never changes page,
  focus, overlay selection or ticker state.
- The layout registers each zone from the same rect it draws: row band, tab, switch pill,
  segmented cell, stepper arrow/value/list-opener, slider track/knob, detail cue, action button,
  overlay row, pager arrow, modal button and the info modal's Close button.
- A zone carries its surface, part, raw item index, visible focus index, part-specific index and a
  priority. The active surface filters first (root vs overlay vs modal), so a root zone can never
  leak through a scrim; within a surface a sub-control beats its row.
- Zones may be larger than the visual rect to reach a 44 dp touch target. Priority makes any
  overlap deterministic (a sub-control beats its row; the slider knob beats its track).
- Pointer input consumes the result: DOWN records the zone and focuses, UP on the same tuple
  activates, and UP outside the active panel requests close. The query itself is side-effect free.

### 8.3 Clip

Target: every clip push has a matching pop, and the backend keeps a real clip stack so a pop
restores the previous intersection rather than the whole target. Current gap: the Metal backend
has one scissor and a pop resets to the full target. The row ticker therefore calls a manual
`clip_content_push()` after its nested value-window pop. That is a known workaround, not a
contract; the stack is Phase 3, and no new manual restores should be added.

### 8.4 Input state

- Pointer/touch is implemented: DOWN locates and focuses, UP on the same
  surface+part+item+index activates, a drag or mismatch cancels, overlay/modal surfaces take
  priority over root zones, and an outside tap closes the top surface (at the root it closes the
  menu).
- Slider: DOWN on the track/knob starts a drag, MOVE sets the value (clamped and quantized by
  `step_f`), UP ends the drag without activating.
- Scrolling only moves the root list; list overlays and the confirm modal ignore it. The info
  modal is the one surface that consumes a wheel event, through `ops->on_scroll`: an active
  surface is asked first, so a wheel over the modal never reaches the list underneath it.
  Wheel and touch drags share
  the same clamped target and bounded band, and wheel travel accumulates so repeated notches
  reach the same limit as a drag. A touch drag follows the finger; both release the band to its
  own slow spring (`omega_scroll_band`/`zeta_scroll_band`). A wheel band is held while events
  keep arriving, released after `scroll_over_delay`, and same-direction momentum after the
  release stays hard-clamped (a longer pause re-arms it). The gesture owns the list until the
  next gamepad press or pointer DOWN, so focus-follow cannot pull it back mid-gesture.
- The preview forwards `mouseDown`, `mouseUp`, `mouseDragged` and `scrollWheel`; it does not wire
  hover/`mouseMoved`.
- The preview also links `GameController.framework`: it observes connect/disconnect/become-current,
  installs one main-queue `valueChangedHandler` on `extendedGamepad`, and maps face buttons,
  shoulders, analog triggers (0.50 press / 0.35 release) and the dpad to `VELUM_BTN_*`. The
  Switch A/B and X/Y swap lives only in the previewer, because the library receives semantic
  bits and never a physical layout. Keyboard and controller bits are OR-ed and submitted once
  per frame; on disconnect the held bits are cleared and a zero snapshot is submitted, so
  `CLOSING_WAIT_RELEASE` cannot wait for a button that is gone. The controller array is filled
  asynchronously after the run loop starts, so a pad connected before launch never emits a
  connect notification: the preview retries attach every frame until one appears, then lets
  the notifications own attach/disconnect. Left/right sticks are not mapped.
- Remaining gaps: no hover, no multi-touch or gesture handling, no keyboard/IME, no touch
  gestures such as long press or swipe, no left-stick navigation, and no in-library button
  rebinding (`set_gamepad_type` only changes hint labels).

### 8.5 Pointer/touch contracts (implemented)

- Zones are resolved in surface order: modal/overlay first. Root zones are unreachable while a
  scrim is up.
- DOWN records `surface + part + item + index` and focuses the root row it hits. UP activates only
  when it resolves to the same tuple; a drag or mismatch cancels without closing anything.
- Slider track/knob drag; pager and stepper arrows; list opener; switch pill; segmented cells;
  tab; root row-label A semantics; overlay row commit; modal buttons.
- A vertical root drag beyond `button_gap` scrolls the list and cancels the tap. The drag starts
  from a row, a control or blank content, but not from the rail tab or a slider drag.
- Independent controls (tab, row, switch, overlay row, pager arrow, modal button) carry at
  least 44 dp zones even when the visual is smaller; segmented cells get 44 dp of height and keep
  their equal cell width. The dense stepper keeps its 24 dp arrow targets and uses the value
  window plus list opener as the primary touch target; expanded zones never overlap in a way that
  changes the resolved control.
- The DESIGN_SPEC §8 pointer table is the normative behavior, covered by unit tests.

### 8.6 ABI compatibility

- Public structs are append-only: new fields go at the end, `struct_size` records the host's
  struct, and hosts rebuild against a new header.
- Every descriptor that crosses the boundary is copied with `velum_copy_struct`, which reads only
  the bytes the host declared and leaves the rest zero: `velum_config_t`, `velum_theme_t` (both
  `cfg.custom_theme` and `set_theme`), `velum_item_t`, `velum_gamepad_t`, `velum_pointer_t` and
  `velum_frame_t`. An appended field therefore reads as "not provided" instead of as garbage past
  the host's struct. `struct_size == 0` keeps meaning "the whole struct", so a zero-initialized
  custom theme is still completed from the defaults.
- `velum_strings_t` is copied per field (`velum_copy_strings`): an old host keeps every string it
  did declare and falls back per field for everything it did not, including under the configured
  struct's own `strings` member. This replaces the former all-or-nothing fallback.
- Runtime chrome control is added by appending function pointers to `velum_api_t`
  (`set_gamepad_type`, `set_strings`, `open_gamepad_test`, `set_gamepad_name`), not by growing
  `velum_config_t`; `VELUM_API_VERSION` stays 1.
- Dynamic pages are the same rule, appended after those four: `set_on_change` (a
  `velum_change_fn` reported only for user-driven changes, never from `set_value`),
  `set_page` (replace one page in place, keeping every other page's values and restart
  baseline, restoring focus by id and dropping a stale option overlay), `set_item_state` (patch
  one row's `disabled`/`right_badge` without touching focus) and `open_info_modal` (push the
  read-only reading pane). `velum_item_t` grew `static_style` and `detail_text`; a host built
  against the old header reads them as `VELUM_STATIC_SECTION` and `NULL`, which is the inert
  pair. The theme grew `section_h`, `info_modal_w` and `info_modal_max_h`, and the strings grew
  `hint_detail`, `hint_section`, `info_close` and `info_scroll_hint`; all seven are completed from
  the defaults when a host leaves them zero, and both hint strings follow `gamepad_type` when
  left NULL.
- The action strip follows the same rule. `velum_item_t` then grew `actions` (an array of
  `velum_action_btn_t`) and `action_count`; a host built against the older header reads them as
  `NULL` and `0`, which is exactly "no strip", so an item that names `VELUM_ITEM_ACTION_BAR`
  without declaring buttons degrades to an inert empty row instead of walking garbage. Each
  button carries its own `struct_size`, copied through `velum_copy_struct`, so a host may append
  fields to one button without upgrading the whole array. `VELUM_STATIC_SUMMARY` was appended to
  `velum_static_style_t`, so an old host's `static_style` values keep their old meaning and a
  summary only appears when a host asks for one.
- The single full-featured library is a deliberate boundary: there are no build-time feature
  flags and no plugin ABI. A capability that a host does not use costs a few KB of text and zero
  frames while idle (`want_frame` is a spring check, not a timer), which is far cheaper than
  shipping several ABI-compatible variants of one `.so`.
- Internal structs (context, hit zones, draw commands, surface ops) never appear in
  `include/velum.h`.
