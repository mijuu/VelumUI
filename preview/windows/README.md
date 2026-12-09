# Windows preview harness

The Windows counterpart of `preview/android/`: an on-screen host that renders the menu through a
real `VkSwapchainKHR`, with the same scenario tree, six themes and shared host demo. It is a
host, not part of the library, and it never links the Vulkan loader (the swapchain host opens
`vulkan-1.dll` by name and resolves every entry point through `vkGetInstanceProcAddr`).

## Build

The harness needs the **Vulkan SDK headers** (`VULKAN_SDK`, or `--vulkan <sdk root>`); the
library DLL never does. Build the DLL with FreeType for text:

```bat
python tools\build_windows.py --harness --freetype C:\deps\freetype
build\windows\velumharness.exe
```

`velumharness.exe` must sit beside `velum.dll`; both land in `build\windows`.

## Run

- Click a row or a control; drag sliders; scroll with the wheel. Click outside the panel to close.
- With the menu closed, a click cycles to the next of the six presets and opens again.
- Esc closes the menu (and quits when the menu is already closed). The window close button quits.
- XInput pad 0 maps by position: A confirms, B backs out, X resets, Y opens the row's detail,
  LB/RB switch category, LT/RT page, Start opens/closes, D-pad and left stick navigate.
- The Cheats page is a real host demo: importing swaps the page and updates the "N of 6 active"
  badge; the strip's verbs and the picker's choices fire `preview/demo_host.c`, shared with the
  macOS previewer and the Android harness.

Text comes from FreeType inside the DLL, which finds the Windows system fonts itself
(`Microsoft YaHei` for Chinese); no font path has to be passed.