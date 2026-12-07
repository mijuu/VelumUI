# Android preview harness

An on-screen host for the previewer: `NativeActivity` + a real `VkSwapchainKHR`
(`velum_android_window.c`), rendering the menu straight into an acquired swapchain image and
presenting it. It is a host, not part of the library, and it never links a Vulkan loader.

## Build

Text needs FreeType. Build an arm64 FreeType prefix (headers under `include/freetype2`, a
`libfreetype.a` under `lib/`), then:

```sh
preview/android/build_android_harness.py \
  --ndk "$ANDROID_NDK_HOME" --sdk "$ANDROID_SDK_ROOT" --freetype /path/to/freetype-arm64
```

`--lib /path/to/libvelum.so` reuses an existing arm64 library instead. The APK lands in
`build/android-harness/velumharness.apk`.

## Run

```sh
adb install -r build/android-harness/velumharness.apk
adb shell am start -n org.nx2a.velumharness/android.app.NativeActivity
```

- Tap a row or a control to operate it; drag sliders and scroll the list with a finger.
- Tap outside the panel to close.
- With the menu closed, a tap cycles to the next of the six presets and opens again.
- Back exits.

The package is `org.nx2a.velumharness`; remove it with
`adb uninstall org.nx2a.velumharness`.
