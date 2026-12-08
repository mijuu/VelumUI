# Examples

Three hosts, smallest first. Each one is a single file you can read in a sitting, and each one
compiles against `include/` alone: nothing here is part of the library, and nothing here is a
dependency of it.

| File | What it shows | Needs |
|---|---|---|
| `minimal_null.c` | The whole contract with no GPU: schema, input, values, callbacks | Nothing but a C11 compiler |
| `minimal_metal.m` | Metal: an offscreen target, one encoded frame, the frame loop | macOS, `Id<MTLDevice>` |
| `minimal_vk.c` | Vulkan: the host-supplied function pointers, layouts, backdrop revision | Nothing (compiles without the Vulkan SDK) |

Build the library first (`make`), then from the repository root:

## `minimal_null.c` — no renderer

```sh
cc -std=c11 -Wall -Wextra -Werror -Iinclude examples/minimal_null.c -o minimal_null
./minimal_null                       # build/libvelum.dylib on macOS, build/libvelum.so on Linux
./minimal_null /path/to/libvelum.so  # or the library you shipped
```

It loads the library at runtime (`VELUM_ENABLE_LOADER`), describes a two-page menu with the schema
macros, opens it, pushes a stick and a button, raises a confirmation for a verb with no schema row,
prints every value back through `for_each_value`, and closes. `VELUM_BACKEND_NULL` means nothing is
drawn, so it runs on a machine with no display — which is why it is also the example a test rig or
a CI job can execute.

## `minimal_metal.m` — Metal, offscreen

```sh
cc -fobjc-arc -Wall -Wextra -Werror -Iinclude examples/minimal_metal.m \
   -Lbuild -lvelum -Wl,-rpath,$(pwd)/build \
   -framework Metal -framework Foundation -framework CoreGraphics -framework CoreText \
   -o minimal_metal
./minimal_metal
```

No window, no AppKit: a device, a command queue, two textures and a frame loop. The important part
is what the host does **not** do — it never opens a render pass, and `velum_frame_t` carries the
command buffer, the target and the frozen game frame. Drop the same call into a game's own frame
and the library records into the command buffer it was already going to submit.

Objective-C appears here only because Metal is an Objective-C API. This is a host, not the library.

## `minimal_vk.c` — Vulkan, as a template

```sh
cc -std=c11 -Wall -Wextra -Werror -Iinclude -c examples/minimal_vk.c -o minimal_vk.o
```

It is a compile-checked adapter, not a program to run: it declares the five Vulkan types and the
two proc-addr prototypes it needs instead of including `<vulkan/vulkan.h>`, which is exactly the
point. The library links no loader and includes no Vulkan header; every entry point arrives through
`vkGetInstanceProcAddr` / `vkGetDeviceProcAddr`, so a host with a custom driver namespace
(AdrenoTools, Turnip) can hand over its own. If your engine already includes the Vulkan SDK, delete
the declaration block at the top and keep the three functions.

## Where the details live

- [`../docs/INTEGRATION.md`](../docs/INTEGRATION.md) — the step-by-step host adapter.
- [`../docs/DESIGN_SPEC.md`](../docs/DESIGN_SPEC.md) — tokens, motion, chrome and the input truth
  table.
- [`../include/velum.h`](../include/velum.h) — the ABI, with a contract comment on every field.
- [`../include/velum_helpers.h`](../include/velum_helpers.h) — the schema macros used above, and
  the two-call loader.