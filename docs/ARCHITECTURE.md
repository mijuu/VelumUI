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
       ├─ core (C11): schema, focus stack, springs, input, draw list
       ├─ layout: DRAWER_LEFT / CARD_CENTER, dpi + safe area, hit testing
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

## 8. Internal contracts and current gaps

### 8.1 Module responsibilities and dependency direction

| Module | Owns | Must not |
|---|---|---|
| core | schema copy, lifecycle, focus/overlay state, semantic actions (gamepad and pointer dispatch), ticker state, `want_frame` | know draw commands or backend state |
| layout | one pass over state + theme + viewport that emits the draw list and hit zones; text measurement via a read-only oracle | change page/focus/selection, or call the backend draw path |
| input | gamepad and pointer events → semantic actions; pointer reads the last layout's zones | re-derive geometry |
| widgets | the closed set `ROW`/`SWITCH`/`SEGMENTED`/`SLIDER`/`DROPDOWN`/`PAGED_LIST`, modal and toast, internal to layout | be extendable from the host |
| motion | springs, the ticker, toast timing and the unified `want_frame` | invent a frame clock anywhere else |
| backend | consumes the draw list; owns GPU state, its clip strategy and text rasterization/measure | mutate context state or read the schema |

Dependency order: layout depends on state, theme and a text-measure oracle — never on input events
or backend draw state. Pointer input consumes the layout result; gamepad input is declarative and
does not. The backend only consumes the draw list.
Core owns the semantic actions and is the only writer of page, focus and selection.

### 8.2 Hit testing

- `velum_hit_test()` is a pure query over the zones of the last layout. It never changes page,
  focus, overlay selection or ticker state.
- The layout registers each zone from the same rect it draws: row band, tab, switch pill,
  segmented cell, stepper arrow/value/list-opener, slider track/knob, overlay row, pager arrow and
  modal button.
- A zone carries its surface, part, raw item index, visible focus index, part-specific index and a
  priority. The active surface filters first (root vs overlay vs modal), so a root zone can never
  leak through a scrim; within a surface a sub-control beats its row.
- Pointer DOWN may act on the result (Phase 1 keeps tab switching and row focus); UP outside the
  active panel still requests close. The query itself is side-effect free.

### 8.3 Clip

Target: every clip push has a matching pop, and the backend keeps a real clip stack so a pop
restores the previous intersection rather than the whole target. Current gap: the Metal backend
has one scissor and a pop resets to the full target. The row ticker therefore calls a manual
`clip_content_push()` after its nested value-window pop. That is a known workaround, not a
contract; the stack is Phase 3, and no new manual restores should be added.

### 8.4 Current input gaps

- Pointer/touch: only wheel scrolling and "UP outside the panel closes" exist. There is no tap
  activation, drag, hover, sub-control action, overlay/modal pointer interaction or
  pager/stepper pointer action.
- The preview forwards only `mouseDown`; it does not forward mouse-up or scroll events.
- The gamepad is the only fully implemented input path.

### 8.5 Target input contracts (planned — Phase 2)

Not in the truth table or tests yet:

- DOWN targets the zone under the point and focuses it; UP activates only if it resolves to the
  same target (a drag cancels activation).
- Overlay and modal surfaces take priority over root zones for both DOWN and UP.
- Slider: DOWN on the track/knob starts a drag, MOVE updates the value continuously, UP ends it.
- Pager arrows, stepper arrows, the list opener, the switch pill and segmented cells each get a
  tap action.
- A tap outside the panel closes the top surface; closing an overlay returns to the root without
  closing the menu.
- Minimum touch target 44 dp, even where the visual glyph is smaller.

### 8.6 ABI compatibility

- Public structs are append-only: new fields go at the end, `struct_size` records the host's
  struct, and hosts rebuild against a new header.
- Known gap: `velum_strings()` falls back wholesale when `struct_size` is smaller than the current
  struct, so an old host loses every localized string rather than only the appended field.
  Per-field fallback is the target.
- Internal structs (context, hit zones, draw commands) never appear in `include/velum.h`.
