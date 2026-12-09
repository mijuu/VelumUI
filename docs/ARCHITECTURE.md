# VelumUI architecture

VelumUI is an independent library. The host is any game or application that draws its own frames —
a different engine, a different graphics stack, a different platform — and it depends only on
`include/velum.h`.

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
       └─ backends: Metal (in-tree, Objective-C), Vulkan (loader-less, host function pointers)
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

That rules out `<vulkan/vulkan.h>` too — it would drag in the loader's headers and headers invite a
link. `src/vk/velum_vk_abi.h` is therefore a hand-written Vulkan 1.0 subset: dispatchable handles
are pointers, non-dispatchable handles are `uint64_t`, every enum is an `int32_t` alias, and the
`VKAPI_ATTR` / `VKAPI_CALL` macros mirror `vk_platform.h` including the 32-bit ARM
`pcs("aapcs-vfp")` attribute. `tools/check_vk_abi.py` proves it, by compiling one program against
that header and one against the real Khronos header and diffing `sizeof` per struct and
`offsetof`/`sizeof` per field — currently 74 structs and 508 facts.

The same rule shapes the shaders. They are ordinary GLSL in `src/vk/shaders/`, but they are
compiled ahead of time by `tools/compile_vk_shaders.py` (glslangValidator + spirv-val) into
`src/vk/velum_vk_spv.h` as `static const uint32_t` arrays. Nothing at runtime needs shaderc, so the
Android `.so` has no shader compiler, no C++, and no `-lvulkan`.

## 2. Frame contract

The host calls `api->want_frame()` every frame and `api->render()` when it returns true:

```c
if (api->want_frame(ui, now)) {
    velum_frame_t f;
    VELUM_INIT_STRUCT(&f);
    f.width = w; f.height = h; f.dpi = dpi; f.target_is_srgb = 1;
    f.safe_insets[0] = left; /* ... */
    f.backdrop_uv_rect[0] = u0; /* ... v1 < v0 for bottom-up frames */
    f.backdrop_revision = frame_serial;
    f.be.mtl.cmd_buffer = cb;
    f.be.mtl.target_texture = target;
    f.be.mtl.backdrop_texture = game_frame;
    api->render(ui, now, &f);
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

- Both the sharp frame and its cached blur use one aspect-cover sample, so pillarbox/letterbox
  columns receive real color instead of black and mixing between them never changes the frame's
  scale. (An aspect-fit sharp layer over a cover blur zooms as the menu opens whenever the target
  is not the game's aspect.)
- The blur is one shot per revision. A 60 fps menu over a frozen frame costs one texture sample
  per glass pixel, not four blur passes.
- Vignette is computed from normalized UV distance, so it is resolution independent.
- The chain is implemented twice, from the same MSL/GLSL source pair: Metal in
  `src/metal/velum_metal.m`, Vulkan in `src/vk/velum_vk.c`. `capture.frag` and `backdrop.frag`
  derive the game frame's size from `textureSize(uGame, 0)` because `velum_frame_t` carries no
  backdrop dimensions, which is also what keeps the two backends' aspect math identical.
- Vulkan specifics worth knowing: the five off-screen passes render `R16G16B16A16_SFLOAT` and the
  device is probed for colour-attachment + sampled support before attach commits; the blur targets
  are keyed on `backdrop_revision` and rebuilt on resize; a resize retires the old images for three
  frames rather than waiting on the device.

## 4. Text

- Glyphs are rasterized on demand by the backend (CoreText on Apple) at the exact pixel size and
  uploaded into a packed R8 atlas.
- CJK falls back through the platform's own chain (`CTFontCreateForString` on Apple; system font
  directories on Android), so the library ships no CJK font and no large atlas up front.
- The core measures text through a backend callback; when there is no backend (`VELUM_BACKEND_NULL`)
  it uses a deterministic width estimator so layout and unit tests agree exactly.

### The text path

One module produces glyph bytes and one module caches and draws them; both backends use both.

`src/velum_font.c` is one rasterizer interface with three builds, selected by a single define:

| Build | Used by | Rasterizer |
|---|---|---|
| `VELUM_FONT_CORETEXT` | `libvelum.dylib` (Metal, and MoltenVK snapshots) | CoreText/CoreGraphics, pure C |
| `VELUM_FONT_FREETYPE` | the Android `.so` (`tools/build_android.py --freetype`), and the Linux / Windows builds | FreeType over a prioritized system-font chain |
| neither | `libvelum.a` and `build/test_core` | the stub: measures, never draws |

The FreeType branch is not a naive "open one font" fallback. `font_add_selected()` scores each
candidate file for a family match and a `Regular` style and opens exactly one face per file, so a
`.ttc` holding a dozen weights cannot fill the face array before the symbol font carrying
`‹ › ▾ ← → ✕ △ □ ○ ✦` is reached. That bug was real: the first draft added up to eight faces per
collection, and on macOS `HelveticaNeue.ttc` + `Helvetica.ttc` + `PingFang.ttc` took every slot
before `Apple Symbols.ttf` was ever opened.

`make snapshot-vk-ft` is the guard. It links a second `libvelum.dylib` whose only difference is
`-DVELUM_FONT_FREETYPE`, renders the same scenarios, and lets the two PNG sets be compared — which
is the only honest way to claim the Android text path is right on a machine with no Android device
attached.

`src/velum_atlas.c` is the other half: a shelf packer, a hash-probed glyph cache, the ellipsis
truncation and the quad emitter. It takes two callbacks, and those are the entire difference
between the renderers:

| Callback | Metal | Vulkan |
|---|---|---|
| `upload(user, x, y, w, h, px)` | `replaceRegion` straight into an `R8Unorm` texture | parks the row in the frame's staging ring; drained by `vk_atlas_flush` |
| `push_quad(user, …)` | converts display px to NDC | stores display px; `text.vert` converts |

Because the hash probe, the shelf cursor, the advance fallback and the style key are one copy of
the code, the two backends cannot drift on a bearing or an advance, and a golden-image comparison
measures the renderers rather than a duplicated text path.

## 5. Schema

The schema is the single source of the menu. The host registers pages and items; the library owns
ordering, visibility, focus and editing.

- `visible_if_id` / `visible_if_int` express a declarative dependency (a setting hidden unless
  another has a given value). Focus is re-clamped whenever visibility changes, so a hidden item can
  never strand the cursor.
- `apply_mode` distinguishes a live setting from one that needs a restart;
  `velum_needs_restart()` reports whether any restart-required item changed.
- `has_default` + `default_value` give `X` a meaning and give the UI a "modified" marker.
- A `ROW` may carry `confirm_title` / `confirm_body` / `confirm_destructive` to raise a modal
  before its action fires.

## 6. Distribution

| Platform | Artifact | Notes |
|---|---|---|
| Android | `libvelum.so` per ABI, in the APK's `jniLibs`, `dlopen`ed | built once, shipped in the payload or APK |
| macOS / iOS | `VelumUI.xcframework` or `libvelum.dylib` | `dlopen` or link |
| Windows | `velum.dll` | `tools/build_windows.py`, with `--freetype` for text |

The Android build (`tools/build_android.py`) compiles only `src/*.c` + `src/vk/*.c` — no host
includes, no per-game flags — and emits a single stripped shared object with
`-fvisibility=hidden` and only `velum_get_api` exported. It refuses `-lvulkan`, `-lc++` and
`-lstdc++` by scanning its own command line before running it.

`tools/build_windows.py` is the same shape for MSVC or clang-cl (`/LD`, `VELUM_BUILD`, only
`velum_get_api` exported): it compiles the core and the Vulkan backend, links no Vulkan loader,
and can build and run `test_core.exe` with `--tests`. FreeType is optional; without
`--freetype` the DLL has no glyph rasterizer and lays out with the deterministic estimator.

### Two frame contracts, one draw list

`velum_frame_t` carries a union, and the two members are not symmetrical:

```c
f.be.mtl.cmd_buffer / target_texture / backdrop_texture      /* Objective-C objects */
f.be.vk.cmd_buffer / target_image / target_view / target_format /
       target_current_layout / target_final_layout / backdrop_image / backdrop_view
```

The Vulkan side is explicit about layouts because the backend must transition the target itself,
and because a host may hand it an image that is already in `GENERAL` or
`COLOR_ATTACHMENT_OPTIMAL`. Two rules make it safe:

1. `cmd_buffer` arrives begun and **outside** any `vkCmdBeginRenderPass` / `vkCmdBeginRendering`.
   The backend records the atlas upload and the cached blur there, which is illegal inside a pass.
2. The backend returns the image in `target_final_layout`. Pass `TRANSFER_SRC_OPTIMAL` if you intend
   to read it back, `PRESENT_SRC_KHR` if it is going straight to a swapchain.

`velum_vk_attach()` returns an error and leaves the context with no backend when the host omits
`instance`, `physical_device`, `device` or `get_instance_proc_addr` — and the unwind after a
*partly* resolved entry-point table is NULL-safe on purpose. `test_vk_attach_guards` covers exactly
that, because it is the failure a host actually hits (one forgotten field) and the one that would
otherwise be reported as a startup crash.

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
| `velum_core.c` | context, lifecycle, focus/value motion and the exported table | know draw commands, geometry or backend state |
| `velum_schema.c` | owned copies of the host's schema, page replacement, per-item state | know draw commands, geometry or a surface |
| `velum_input.c` | gamepad and pointer queues, root semantics, slider drag, touch/wheel scroll | re-derive geometry, or name a surface |
| `velum_layout.c` | hit zones, row planning, the two presets, the page-transition transform, hit testing | change page/focus/selection, or emit a primitive inline |
| `velum_canvas.c` | the draw primitives: rects, shadows, borders, text runs, clip push/pop, paragraphs, measure, the panel chrome | plan a row, decide focus, or know a widget kind |
| `velum_widgets.c` | the closed set `ROW`/`SWITCH`/`SEGMENTED`/`SLIDER`/`DROPDOWN`/`PAGED_LIST`/`ACTION_BAR`/`PICKER` paints | be extendable from the host |
| `velum_overlay.c` | the option list (a value's options or a picker's verbs), the confirm modal, the surface registry | know the root list's geometry |
| `velum_toast.c` | the non-blocking notice channel: ring queue, dwell clock, push-up springs, the four tone badges and the anchored pill layout | add a hit zone, take focus, or be reachable from the surface registry |
| `velum_padtest.c` | the controller test surface, start to finish | mutate the schema |
| `velum_info.c` | the read-only scrollable info modal surface, start to finish | mutate the schema |
| `velum_theme.c` | colors, text utilities, presets, `struct_size`-safe copies, chrome strings | know geometry |
| `velum_spring.c` | the damped spring | invent a frame clock anywhere else |
| `velum_font.c` | glyph rasterization (CoreText / FreeType / stub) | know about draw commands, layout or a backend |
| `velum_atlas.c` | the shelf packer, the glyph cache and the text emitter both backends share | name a Metal or Vulkan type |
| `src/metal/velum_metal.m` | the Metal backend: pipelines, blur cache, atlas upload | be reachable from the core |
| `src/vk/velum_vk.c` | the Vulkan frame: the command walk, batching, clipping, attach/destroy | resolve a `vk*` symbol at link time |
| `src/vk/velum_vk_res.c` | Vulkan memory, buffers, textures, barriers, deferred destruction, atlas drain | record a draw |
| `src/vk/velum_vk_pipe.c` | Vulkan modules, layouts, render passes, pipelines, framebuffers, the blur chain | know the command list |

`src/velum_internal.h` is the shared state and the cross-module contracts;
`src/velum_draw.h` is layout-private (draw list, zones, widgets, surfaces) and is included only
by `velum_layout.c`, `velum_canvas.c`, `velum_widgets.c`, `velum_overlay.c`, `velum_toast.c`,
`velum_padtest.c` and `velum_info.c`. Core and input therefore cannot emit a draw command, and
layout cannot mutate state. `velum_canvas.c` is the only producer of a `velum_cmd_t`; layout
holds the geometry and asks for it.

The headless suite mirrors that split: `tests/test_harness.{h,c}` holds the fixtures more than
one suite needs (the check macro, `render_null`, the shared schema, the draw-list probes), and
there is one file per concern — `test_motion.c`, `test_input.c`, `test_layout.c`,
`test_surfaces.c`, `test_schema_abi.c` — plus `test_main.c`, which runs the five suites in a
fixed order. A fixture only one suite uses stays static in that file, so the harness header is
the whole cross-suite dependency.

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

Every clip push has a matching pop, and both backends keep a real clip stack: a push intersects
with the current scissor and a pop restores the previous intersection instead of the whole target.
The stack is fixed at 8 entries (`CLIP_STACK_MAX` in `src/metal/velum_metal.m`, `VK_CLIP_STACK_MAX`
in `src/vk/velum_vk.c`); entry 0 is the whole target, a push beyond the cap is swallowed and its
pop matched, so an over-deep list can never underflow. An empty intersection is applied as a legal
`{0,0,0,0}` scissor, which is what both validation layers accept and what draws nothing.

Consequences worth knowing:

- The row ticker's nested value window now pops back to the content viewport on its own, so there
  is no manual `clip_content_push()` after it. Do not add one back.
- A surface that emits one clip (the info modal's body) still emits exactly one, and nothing in
  this surface pushes another: one clip, one pop.
- The two renderers must emit the same pixels, so any clip change lands in **both** at once.
- `tests/test_layout.c`'s `test_clip_stack_balance` asserts, for both presets, that pushes equal
  pops, that the depth returns to 0, and that an underflow never happens.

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
  tab; root row-label focus (A semantics only for a plain ROW, which has no control column);
  overlay row commit; modal buttons.
- A vertical root drag beyond `button_gap` scrolls the list and cancels the tap. The drag starts
  from a row, a control or blank content, but not from the rail tab or a slider drag.
- Independent controls (tab, row, switch, overlay row, pager arrow, modal button) carry at
  least 44 dp zones even when the visual is smaller; segmented cells get 44 dp of height and keep
  their equal cell width. The dense stepper keeps its 24 dp arrow targets and uses the value
  window plus list opener as the primary touch target; expanded zones never overlap in a way that
  changes the resolved control.
- The DESIGN_SPEC §8 pointer table is the normative behavior, covered by unit tests.

### 8.6 ABI compatibility

The rules below apply from the canonical pre-1.0 v1 baseline: `VELUM_API_VERSION` is 1, no v1
binary has ever been published, and the layout described in this section is the frozen starting
point. A prototype host built against an earlier draft of v1 (with `velum_item_t::focusable`, an
embedded `velum_config_t::strings`, or no `on_change`) must be recompiled against this header;
swapping only the library would have it read the old field meanings. There is nothing to support
in the field, so this is a one-way door closed behind us: from here v1 is strictly append-only,
and a change that cannot be expressed as an append needs version 2 rather than a new shape at
version 1.

- Public structs are append-only: new fields go at the end, `struct_size` records the host's
  struct, and hosts rebuild against a new header.
- Every descriptor that crosses the boundary is copied with `velum_copy_struct`, which reads only
  the bytes the host declared and leaves the rest zero: `velum_config_t`, `velum_theme_t` (both
  `cfg.custom_theme` and `set_theme`), `velum_item_t`, `velum_gamepad_t`, `velum_pointer_t` and
  `velum_frame_t`. An appended field therefore reads as "not provided" instead of as garbage past
  the host's struct. `struct_size == 0` keeps meaning "the whole struct", so a zero-initialized
  custom theme is still completed from the defaults.
- `velum_strings_t` is deep-copied (`velum_strings_dup`), and `velum_config_t::strings` is a
  **pointer** to it rather than an embedded member. Both choices exist for the same reason: a
  struct embedded in the middle of `velum_config_t` shifts every callback and `be` below it the
  moment it grows, which breaks "swap the `.so`, do not rebuild the host". As a pointer, growing
  `velum_strings_t` cannot move anything after `strings` in the config. As a deep copy, the host
  may free or reuse its struct and its strings as soon as `create` returns. An old host that ends
  its config before the pointer has no chrome at all and falls back to the family defaults, which
  is the same answer as passing `NULL`.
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
- The toast channel is the most recent append. `velum_toast_icon_t` (`INFO`/`SUCCESS`/`WARN`/`ERROR`)
  and `post_toast_ex` were added at the end of `velum_api_t`, and `velum_toast_anchor_t`
  (`TOP_CENTER` default, `TOP_LEFT`/`TOP_RIGHT`/`BOTTOM_CENTER`/`BOTTOM_LEFT`/`BOTTOM_RIGHT`) and
  `set_toast_anchor` after it; the legacy `post_toast` keeps its position and is implemented in
  terms of the new call, so a host built against the old header still links and still gets a toast.
  Nothing else in the ABI moved — the queue lives in the internal context only.
- The closed-menu toast frame leans on the backend contract in §6. With no `VELUM_CMD_BACKDROP`
  in the draw list, both renderers must **load** the target instead of clearing it
  (`MTLLoadActionLoad`; `VK_ATTACHMENT_LOAD_OP_LOAD` through the second legacy render pass
  `rp_load`, or `loadOp` under dynamic rendering) so the host's own render stays underneath, and
  both skip the blur chain because there is no frozen frame to blur. A host that passes a game
  texture rather than a pre-rendered target gets it drawn sharp and un-dimmed on top of that load.
  `load_target` is false when `target_current_layout` is `VK_IMAGE_LAYOUT_UNDEFINED`, because there
  are no defined contents to preserve.
- The action strip follows the same rule. `velum_item_t` then grew `actions` (an array of
  `velum_action_btn_t`) and `action_count`; a host built against the older header reads them as
  `NULL` and `0`, which is exactly "no strip", so an item that names `VELUM_ITEM_ACTION_BAR`
  without declaring buttons degrades to an inert empty row instead of walking garbage. Each
  button carries its own `struct_size`, copied through `velum_copy_struct`, so a host may append
  fields to one button without upgrading the whole array. `VELUM_STATIC_SUMMARY` was appended to
  `velum_static_style_t`, so an old host's `static_style` values keep their old meaning and a
  summary only appears when a host asks for one.
- The picker is the same rule again. `VELUM_ITEM_PICKER` was appended to `velum_item_kind_t`
  (value 7, so every existing kind keeps its number), reuses `actions`/`action_count` with the
  same `velum_action_btn_t` descriptors a strip uses, and adds no field to `velum_item_t`. Unlike
  a strip it is paged and keeps every button the host supplies (the four-button cap is a strip
  layout rule, never a picker limit). `velum_strings_t` grew `pick` at the end (reserved
  now that the row is a plain button), completed from the locale preset when a host leaves it
  NULL, and `set_item_state` can
  now patch a picker's verbs by button id exactly as it patches a strip's.
- Language packs are the latest append. `velum_translation_t` and `velum_language_t` are new,
  `struct_size`-guarded structs (pairs strided by the first pair's size), and `set_languages` is
  the last entry point in `velum_api_t`. The context keeps the host's source strings beside the
  resolved display strings (`item_src`/`page_src`, the title/subtitle and the rail sources), so
  `set_locale` re-resolves content in place without a new schema and without touching
  `velum_item_t`; the active pack's `velum_strings_t` becomes a chrome layer under the host's
  own `set_strings`. A language is therefore data end to end — a table, not a code path.
- Host **arrays** are strided by each element's own `struct_size`, not by the size this library
  was built with (`velum_elem_stride`): `velum_schema_t::pages`, `velum_page_t::items` and
  `velum_item_t::actions`. A host compiled against an older, shorter descriptor is therefore read
  at the right offset from element 1 on, and one compiled against a newer, longer descriptor is
  safe too, because only its declared prefix is ever copied. Elements are cloned through
  `velum_copy_struct` and `struct_size` is read with `memcpy`, so an unaligned host array is fine.
- `velum_item_t::focusable` became `is_static`, with the opposite sense: `0` (a zero-initialized
  descriptor) is an ordinary focusable control, and `1` marks a presentation item. A zeroed
  descriptor being usable is the whole point; the old polarity made every hand-written schema
  silently unfocusable if it forgot one field. This is part of the canonical v1 shape above, not a
  compatibility shim: a host that declares `focusable = 1` against the current header does not
  compile, and one that compiled against the draft is recompiled, not hot-swapped. `is_static`
  stays where the draft put it and is never renamed or re-sensed again.
- `VELUM_API_HAS(api, field)` answers "does the loaded library have this entry point" from the
  table's own `struct_size`, so a host built against a newer header can degrade gracefully against
  an older `.so` instead of calling through a NULL.
- Diagnostics are a config field, not an API append: `velum_log_fn on_log` is a member of
  `velum_config_t` (appended at the time, with `on_open` and `disable_stick_nav` after it since),
  so a host built against an older header simply declares nothing and stays silent. `velum_log`
  is an internal funnel — one `vsnprintf` into a 256-byte stack buffer, routed
  to the callback when there is one, and to `stderr` for ERROR only when there is not. Every
  backend already reports its attach failures through it, which is why `src/vk/` no longer touches
  `stdio` at all.
- The single full-featured library is a deliberate boundary: there are no build-time feature
  flags and no plugin ABI. A capability that a host does not use costs a few KB of text and zero
  frames while idle (`want_frame` is a spring check, not a timer), which is far cheaper than
  shipping several ABI-compatible variants of one `.so`.
- Internal structs (context, hit zones, draw commands, surface ops) never appear in
  `include/velum.h`.

### 8.7 How the two backends are proven equal

The `VELUM_FONT_*` defines above are a rasterizer selection inside one build, not a feature flag:
the public header, the ABI and the call surface are identical in all three, and a host never knows
which was linked. That is why they do not contradict 8.6.

The proof that the backends agree is mechanical, not a promise:

| Command | What it shows |
|---|---|
| `make test` | logic, hit testing, springs and the attach-failure paths; no GPU, no font framework |
| `make snapshot` | every row of `preview/shots.txt` through Metal, in `build/snapshots/` |
| `make snapshot-vk` | the same scenarios through Vulkan/MoltenVK, in `build/snapshots_vk/` |
| `make snapshot-vk-ft` | four of them again with FreeType instead of CoreText |
| `preview/android/` | the same Vulkan host in a NativeActivity, presented on the device; touch drives the real hit zones |

`01_ps5_drawer_zh.png` is rendered twice in the Vulkan set — once with `VK_KHR_dynamic_rendering`
and once through a classic render pass (`01_ps5_drawer_zh_rp.png`) — because there are two recording
paths in one backend and they have to agree with each other before either can be compared with
Metal. The harness itself (`preview/vk_host.[ch]`) is preview-only and never enters `libvelum`: it
owns the device, the target and a readback buffer, exactly the ~200-line adapter a real host writes.
`preview/android/velum_android_harness.c` puts a NativeActivity in front of a real
`VkSwapchainKHR` (`preview/android/velum_android_window.c`): the menu renders straight into the
acquired image, so a device exercises the same path a shipping host uses. A readback presentation
costs ~20 ms per frame at tablet resolution and is not used.

One environmental hazard is worth recording because it looks exactly like a renderer bug: a
`libMoltenVK.dylib` copied out of a browser download still has `com.apple.quarantine` set, and
`dlopen` can block for minutes inside dyld's Gatekeeper check. `preview/vk_host.c` therefore tries
`/opt/homebrew/lib` and `/usr/local/lib` before the `~/Downloads` copy, and `VELUM_VULKAN_LIB`
overrides the whole list.
