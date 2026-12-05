# VelumUI

**A native, console-grade in-game overlay menu library for ported games.**

VelumUI draws a controller-first settings menu natively over a frozen game frame — no engine
dependency, no HTML/CSS runtime, no C++ ABI surface. One C header, one prebuilt shared library,
one thin host adapter.

```c
#include <velum.h>

static velum_context_t *g_ui;

void host_init(void) {
  velum_config_t cfg = {0};
  VELUM_INIT_STRUCT(&cfg);            // struct_size, for forward compatibility
  cfg.backend        = VELUM_BACKEND_METAL;
  cfg.layout_preset  = VELUM_LAYOUT_DRAWER_LEFT;
  cfg.theme_preset   = VELUM_THEME_CONSOLE_OBSIDIAN;
  cfg.mtl.device     = (__bridge void *)mtl_device;
  g_ui = velum_create(&cfg);
}
```

## Why another menu library

Existing options are either a debug tool (Dear ImGui), a whole browser engine (CEF/Gameface), a
closed commercial product (NoesisGUI), or they cannot be reused across engines at all (RetroArch's
hand-drawn menu). VelumUI is deliberately narrow:

- **Schema driven** — a settings schema produces the whole menu; a new page or item is data.
- **Six widgets + modal + toast** — row, switch, segmented, slider, dropdown, paged list.
- **Design-token themed** — colors, radii, type, blur, shadow and motion are theme data.
- **SDF rendered** — crisp rounded geometry, analytic soft shadows and frosted glass in one pass.
- **Spring motion** — interruptible, frame-rate independent, settles to 0 fps when idle.
- **Zero C++** — pure C11 core; Objective-C only inside the Metal backend.

## Status

**M0** — specification and vertical-slice skeleton. Nothing is released; the ABI is not frozen.

## Layout

| Path | Contents |
|---|---|
| `include/velum.h` | The entire public C ABI (versioned, `dlopen`-able) |
| `src/` | Pure C11 core: springs, theme, input, focus stack, layout, draw list |
| `src/metal/` | Built-in Metal backend: cached blur, SDF shader, CoreText glyph atlas |
| `src/vk/` | Vulkan backend (host-supplied function pointers only, never links `libvulkan`) |
| `preview/` | macOS interactive previewer + headless PNG snapshot generator |
| `tests/` | Headless logic tests (no GPU required) |
| `docs/DESIGN_SPEC.md` | Tokens, motion, lifecycle and the gamepad truth table |
| `docs/ARCHITECTURE.md` | Boundaries, GPU contract, distribution |
| `AGENTS.md` | Non-negotiable engineering rules |

## Build

```sh
make            # libvelum.dylib, libvelum.a, previewer
make test       # headless logic tests + dlopen ABI smoke test
make snapshot   # offscreen Metal PNGs in build/snapshots/
make preview    # interactive window (WASD/Enter/Esc/R/Q/E/Tab/T)
```

Android (arm64, standalone shared library):

```sh
python3 tools/build_android.py --ndk /path/to/android-ndk
```

## Integrating a host

1. Load `libvelum` (`dlopen` or link) and call `velum_get_api(1)`.
2. Hand the GPU device/queue once; hand a command buffer and the target image each frame.
3. Register the settings schema.
4. Forward input; call `velum_want_frame()` to decide whether to present again.

The library never takes over the present path: it only records draws into the command buffer you
give it, outside any active render pass.

## License

MIT — see [LICENSE](LICENSE).