#!/usr/bin/env python3
"""Cross-compile the VelumUI core for Android.

VelumUI's Vulkan backend resolves every Vulkan entry point through the host's
vkGetInstanceProcAddr / vkGetDeviceProcAddr, so the library must never link
libvulkan. That is what lets it run behind AdrenoTools / Turnip / a custom
driver, where the loader is not the system one. Keep it that way: never add
-lvulkan here.

Usage:
    tools/build_android.py                       # arm64-v8a, API 29
    tools/build_android.py --abi x86_64 --api 31
    tools/build_android.py --ndk /opt/ndk --out out/android
    tools/build_android.py --freetype /opt/ft-android   # the Android text path
    tools/build_android.py --dry-run             # print the command, build nothing
"""

from __future__ import annotations

import argparse
import os
import platform
import shutil
import subprocess
import sys

# Sources that make up libvelum.so. The Metal backend is Objective-C and Apple-only;
# the Vulkan backend is loader-less (it resolves every entry point through the host)
# and carries its own glyph rasterizer.
CORE_SOURCES = (
    "src/velum_spring.c",
    "src/velum_theme.c",
    "src/velum_core.c",
    "src/velum_input.c",
    "src/velum_layout.c",
    "src/velum_widgets.c",
    "src/velum_overlay.c",
    "src/velum_toast.c",
    "src/velum_padtest.c",
    "src/velum_info.c",
    "src/velum_atlas.c",
    "src/velum_schema.c",
    "src/velum_canvas.c",
    "src/velum_font.c",
    "src/vk/velum_vk.c",
    "src/vk/velum_vk_res.c",
    "src/vk/velum_vk_pipe.c",
)

ABI_TRIPLES = {
    "arm64-v8a": "aarch64-linux-android",
    "armeabi-v7a": "armv7a-linux-androideabi",
    "x86_64": "x86_64-linux-android",
}

CFLAGS = (
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-O2",
    "-fPIC",
    "-fvisibility=hidden",
    "-D_GNU_SOURCE",
    "-Iinclude",
    "-Isrc",
)

LDFLAGS = (
    "-shared",
    "-Wl,-soname,libvelum.so",
    "-Wl,--no-undefined",
)

# liblog is the only Android-specific dependency: -lm for math, -ldl for dlopen.
LIBS = ("-lm", "-ldl", "-llog")

FORBIDDEN = ("-lvulkan", "-lc++", "-lstdc++", "-static-libstdc++")


def host_tag() -> str:
    system = platform.system()
    if system == "Darwin":
        return "darwin-x86_64"
    if system == "Linux":
        return "linux-x86_64"
    raise SystemExit(f"build_android.py: unsupported host {system!r}")


def resolve_ndk(explicit: str | None) -> str | None:
    if explicit:
        return os.path.abspath(os.path.expanduser(explicit))
    for var in ("ANDROID_NDK_HOME", "ANDROID_NDK_ROOT", "NDK_HOME"):
        value = os.environ.get(var)
        if value:
            return os.path.abspath(os.path.expanduser(value))
    return None


def compiler_for(ndk: str, abi: str, api: int) -> str:
    triple = ABI_TRIPLES[abi]
    tag = host_tag()
    name = f"{triple}{api}-clang"
    path = os.path.join(ndk, "toolchains", "llvm", "prebuilt", tag, "bin", name)
    return path


def build_command(cc: str, abi: str, api: int, out_dir: str,
                  freetype: str | None = None) -> list[str]:
    target_dir = os.path.join(out_dir, abi)
    so = os.path.join(target_dir, "libvelum.so")
    cflags = list(CFLAGS)
    libs = list(LIBS)
    if freetype:
        # Android has no system font API, so the .so must carry its own rasterizer.
        # Point --freetype at an NDK-built FreeType: <PREFIX>/include/freetype2 and
        # <PREFIX>/lib/libfreetype.a. It is a static archive on purpose — one self-contained
        # .so is the whole distribution story (docs/ARCHITECTURE.md section 6).
        cflags += ["-DVELUM_FONT_FREETYPE", f"-I{freetype}/include/freetype2"]
        libs = [f"{freetype}/lib/libfreetype.a"] + libs + ["-lz"]
    cmd = [cc, *cflags, f"-DVELUM_ANDROID_API={api}", *CORE_SOURCES,
           "-o", so, *LDFLAGS, *libs]
    return cmd


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description="Cross-compile libvelum.so for Android. Never links libvulkan.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--ndk", metavar="PATH",
                    help="NDK root (default: $ANDROID_NDK_HOME, $ANDROID_NDK_ROOT, $NDK_HOME)")
    ap.add_argument("--abi", default="arm64-v8a", choices=sorted(ABI_TRIPLES),
                    help="target ABI (default: arm64-v8a)")
    ap.add_argument("--api", type=int, default=29,
                    help="minimum Android API level (default: 29)")
    ap.add_argument("--out", default="build/android",
                    help="output root; the .so lands in <out>/<abi>/ (default: build/android)")
    ap.add_argument("--freetype", metavar="PATH", default=None,
                    help="NDK-built FreeType prefix; enables the Android glyph rasterizer "
                         "(<PATH>/include/freetype2 and <PATH>/lib/libfreetype.a). "
                         "Without it the build has no text path at all.")
    ap.add_argument("--dry-run", action="store_true",
                    help="print the compiler command and exit without building")
    args = ap.parse_args(argv)

    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.chdir(repo)

    ndk = resolve_ndk(args.ndk)
    if ndk is None:
        if args.dry_run:
            # A dry run is useful on a machine that has no NDK: show the shape of
            # the command with a plausible root instead of failing.
            ndk = "/path/to/android-ndk"
        else:
            ap.error("no NDK found: pass --ndk or set ANDROID_NDK_HOME")

    cc = compiler_for(ndk, args.abi, args.api)
    freetype = os.path.abspath(os.path.expanduser(args.freetype)) if args.freetype else None
    cmd = build_command(cc, args.abi, args.api, args.out, freetype)

    for token in cmd:
        if token in FORBIDDEN or any(token.startswith(f) for f in FORBIDDEN):
            print(f"build_android.py: refusing forbidden flag {token!r}", file=sys.stderr)
            return 2

    if args.dry_run:
        print(" ".join(cmd))
        return 0

    if not os.path.isfile(cc):
        print(f"build_android.py: no compiler at {cc}\n"
              f"  check --ndk (got {ndk}) and that this NDK ships {host_tag()} prebuilts",
              file=sys.stderr)
        return 2

    os.makedirs(os.path.join(args.out, args.abi), exist_ok=True)
    if freetype and not os.path.isdir(os.path.join(freetype, "include", "freetype2")):
        print(f"build_android.py: no FreeType headers under {freetype}\n"
              f"  pass --freetype a prefix that has include/freetype2 and lib/libfreetype.a",
              file=sys.stderr)
        return 2
    print(" ".join(cmd), flush=True)
    result = subprocess.run(cmd)
    if result.returncode == 0:
        so = os.path.join(args.out, args.abi, "libvelum.so")
        size = os.path.getsize(so) if os.path.exists(so) else 0
        print(f"built {so} ({size} bytes) for {args.abi}, API {args.api}")
    return result.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))