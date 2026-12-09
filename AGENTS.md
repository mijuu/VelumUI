# Rules for agents working in VelumUI

These hold in every session. Read them before writing code. They exist to stop the library from
drifting into a general UI framework or into a host-coupled hack.

## Scope — what this library is, and is not

Owns exactly: the **pause settings menu** (with its read-only detail/info modal and controller-test
surface), **confirmation modals**, and **non-blocking toasts**.

Never add: text input/IME, on-screen virtual gamepads, FPS/HUD counters, layout editors, free
window management, animation timelines, or a general layout engine. If a request needs one of
those, it belongs in the host, not here.

The widget set is closed at **eight**: `ROW`, `SWITCH`, `SEGMENTED`, `SLIDER`, `DROPDOWN`,
`PAGED_LIST`, `ACTION_BAR`, `PICKER`, plus a `CONFIRM_MODAL`, a `TOAST`, and the read-only
**controller test** surface (`open_gamepad_test`). Adding a ninth needs a design decision, not a
commit. Each verb widget has one job: `ACTION_BAR` is a horizontal strip of 1–4 verbs for
file-level actions; `PICKER` is a one-shot command list (import a save, choose a file), so it is a
verb list, not a stored value — the row is a plain button that opens its verb list, the list draws
no check, and choosing an option fires `on_action` with that option's id. `PICKER` reuses
`velum_action_btn_t`, so a strip and a picker are the same verbs laid out differently: few verbs
inline, many in a paged list.

The controller test is a display, not an input device: hardware detection, family classification
and the device name stay in the host, which pushes them with `set_gamepad_type` and
`set_gamepad_name`. The library draws them with the primitives it already has — no texture, no
glyph atlas of its own, no vendor artwork. Do not add remapping, calibration, rumble or a
per-button action to it.

## Language and build

- Core is **strict C11**: `-std=c11 -Wall -Wextra -Werror -fvisibility=hidden`.
- Objective-C (`.m`) is allowed **only** in `src/metal/` and `preview/`. Never in the core.
- **Zero C++** in the library or its build: not in `src/`, not in `include/`, not in `tests/`, not
  in `preview/`, and not in the `Makefile` or `tools/build_*.py`. Optional, opt-in host-side
  bindings (such as the header-only C++17 wrapper in `extras/`) live strictly outside the library,
  are never compiled into any library target, and are smoke-tested independently in CI.
- Build is a plain `Makefile` plus `tools/build_android.py` and `tools/build_windows.py`. Do not
  introduce CMake, Ninja, Meson, Bazel, package managers, or vendored third-party code without
  asking first.
- No third-party dependency may be added to the core. Text is CoreText on Apple and FreeType on
  the Vulkan builds (system `pkg-config` on Linux, a prebuilt prefix for the Android `.so` and the
  Windows DLL); no shaping library is linked.

## Host isolation

- Zero `#include` of any host engine's files. The only interface is `include/velum.h`.
- Never read host environment variables, host singletons, or global host state.
- `src/vk/` must **never** link `-lvulkan` or call `vk*` symbols directly. Every Vulkan entry
  point is resolved from the host's `vkGetInstanceProcAddr` / `vkGetDeviceProcAddr`. This is what
  keeps AdrenoTools / Turnip / custom driver namespaces working.
- The core never assumes a swapchain, a surface, a rotation strategy, or a pipeline cache. The
  host owns all of that.

## GPU contract

- The host hands a command buffer **outside** any active `vkCmdBeginRenderPass` /
  `vkCmdBeginRendering` scope. Never record inside the host's scope.
- Respect `target_is_srgb`. Compute and blend in linear light. For an sRGB target, write linear
  values and let the format encode; for a UNORM target, encode explicitly. A theme must look
  identical on both.
- The backdrop blur runs **once** per `backdrop_revision` (and on resize/rotation), into a cached
  texture. Never blur every frame.
- Pillarbox/letterbox areas must be filled by an aspect-cover ambient sample so a translucent
  panel never shows a black seam.
- Handle `backdrop_uv_rect` including a flipped V axis (bottom-up GLES-style frames).

## Visual and motion discipline

- **No magic numbers in layout or render code.** No literal hex colors, font sizes, radii,
  shadow blur values, durations or easing curves. Every visual value comes from `velum_theme_t`;
  every animation goes through `velum_spring_t` except the long-option ticker (§0.8), whose
  dwell, speed and gap are theme tokens.
- Motion is spring based, never `lerp(t/duration)`, except the long-option ticker (dwell, then a
  constant-speed wrap that restarts on selection) and the controller test's hold-to-exit bar
  (bounded linear progress over `padtest_exit_hold`, only while the button is held). Springs
  must be unconditionally stable at any `dt` and must snap to rest so `velum_want_frame()` can
  return false.
- Focus must never be lost, stranded on a hidden item, or left inside a popped overlay.
- Layout math uses display pixels derived from `dpi` and `safe_insets`, never raw guesses.
- Chrome checklist (the full rules are `docs/DESIGN_SPEC.md` §0):
  - State before decoration: badge/check/counter only while the state is true.
  - Reserve a fixed slot for state, measured in the current language; content may truncate, the
    marker may not move or disappear.
  - Never truncate widget options: a `SEGMENTED` control that does not fit becomes the
    list-backed stepper.
  - Any multi-page surface shows `‹ n / m ›` and a `← / →` paging hint (`L2`/`R2` still work).
  - Left/Right page a list overlay directly; the selection lands on the page's first row.
  - A long focused list-backed value, and a long selected overlay option, dwell then scroll
    horizontally at a constant speed with a wrap; any focus, value or page change restarts the
    dwell. This is the only non-spring motion in the menu itself; the controller test's
    hold-to-exit bar is the other, and exists only while the button is held.
  - One grammar: pills = all visible; `‹ ›` = step; `▾` = opens a list;
    check = current; `‹ n / m ›` = paging.
  - Focus uses emphasis: the list marker stays visible in its one slot and turns accent on focus;
    step arrows appear; never move the value. Hide an unavailable boundary arrow but reserve its
    slot; `L`/`R` step and `A` opens the list — no blind left/right.
  - No half-step font sizes or ad-hoc alphas; compose existing tokens.

## Internal contracts

- Localization is data, never control flow: the schema writes its source strings, and each
  language is one `velum_language_t` table of `source -> localized` pairs (plus optional
  `velum_strings_t` chrome) registered with `set_languages`. Adding a language adds a table;
  never add a per-feature `if (language)` branch, and never translate host-owned runtime text
  (toasts, a host confirmation) inside the library.
- Hit testing is a pure query: draw and hit share the same rectangles, and a hit test never
  changes page, focus, selection or ticker state.
- Pointer and gamepad call the same semantic actions. Never add a parallel pointer state machine
  or a pointer-only behavior that the gamepad truth table does not describe.
- A wheel or touch drag owns the root list until the next gamepad press or pointer DOWN; do not
  let focus-follow re-centre it mid-gesture. Both share the `scroll_over`/`scroll_resist` limit
  (wheel travel accumulates to it) and return through the separate slow band spring. A wheel
  band is debounced by `scroll_over_delay` and must never re-pull from momentum.
- Every clip push has a matching pop. Both backends keep an 8-deep intersection clip stack, so a
  nested clip pops back to its parent rather than to the whole target. Do not add a manual clip
  restoration to work around a pop.
- A new input path or interactive part ships with a truth-table entry and a unit test. Never add
  untested pointer semantics.
- Internal structures (context, hit zones, draw commands) never enter the public header. Public
  structs are append-only with `struct_size`, and hosts rebuild against a new header.

## Definition of done

A change is finished only when all of these hold:

1. `make test` passes (logic tests, no GPU).
2. `make` builds with zero warnings under `-Wall -Wextra -Werror`.
3. `make snapshot` succeeds, and any visual change was actually **looked at** in
   `build/snapshots/*.png` — not assumed.
4. Focus, modal, and key-release paths still behave per the truth table in `docs/DESIGN_SPEC.md`.
5. Chrome or state changes update `docs/DESIGN_SPEC.md` §0 and add or update the matching
   snapshot; a visual change without both is not done.

## Documentation

`docs/DESIGN_SPEC.md` is the source of truth for tokens, motion and the input truth table.
Changing behavior means changing that file in the same commit.

## Commit style

`type(scope): summary` — `feat`, `fix`, `refactor`, `test`, `docs`, `build`, `chore`.
One logical change per commit. No generated files, no build output.