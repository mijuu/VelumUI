#!/usr/bin/env python3
"""Build VelumUI as velum.dll with MSVC or clang-cl.

Run this from an "x64 Native Tools Command Prompt for VS 2019 16.8+" (or after
vcvars64.bat), so cl.exe is on PATH, or pass --cc / clang-cl. Like the Android build, the Vulkan backend
never links a Vulkan loader or SDK: the host passes vkGetInstanceProcAddr /
vkGetDeviceProcAddr and the command buffer. The Metal backend is not compiled.

FreeType is optional but without it the DLL has no text path at all (it still
lays out with the deterministic estimator). Point --freetype at a prefix that has
include/freetype2 and lib/freetype.lib (or lib/freetype-static.lib).

Usage:
    tools/build_windows.py
    tools/build_windows.py --freetype C:\\deps\\freetype
    tools/build_windows.py --tests --freetype C:\\deps\\freetype
    tools/build_windows.py --dry-run
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys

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

TEST_SOURCES = (
    "tests/test_main.c",
    "tests/test_harness.c",
    "tests/test_motion.c",
    "tests/test_input.c",
    "tests/test_layout.c",
    "tests/test_surfaces.c",
    "tests/test_schema_abi.c",
)

FLAGS = (
    "/nologo",
    "/std:c11",
    "/O2",
    "/W4",
    "/WX",
    "/utf-8",
    "/D_CRT_SECURE_NO_WARNINGS",
    "/DVELUM_BUILD",
    "/Iinclude",
    "/Isrc",
)


def freetype_lib(prefix: str) -> str | None:
    for name in ("freetype.lib", "freetype-static.lib"):
        path = os.path.join(prefix, "lib", name)
        if os.path.isfile(path):
            return path
    return None


def build_flags(freetype: str | None) -> list[str]:
    flags = list(FLAGS)
    if freetype:
        flags += ["/DVELUM_FONT_FREETYPE",
                  f"/I{os.path.join(freetype, 'include', 'freetype2')}"]
    return flags


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description="Build velum.dll for Windows. Never links a Vulkan loader.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--cc", metavar="PATH",
                    help="cl.exe (or clang-cl) path; default: first one on PATH")
    ap.add_argument("--out", default="build/windows",
                    help="output directory (default: build/windows)")
    ap.add_argument("--freetype", metavar="PREFIX", default=None,
                    help="FreeType prefix with include/freetype2 and lib/freetype*.lib; "
                         "enables the Windows glyph rasterizer")
    ap.add_argument("--tests", action="store_true",
                    help="also build and run test_core.exe (the logic suite, no GPU)")
    ap.add_argument("--dry-run", action="store_true",
                    help="print the commands and exit without building")
    args = ap.parse_args(argv)

    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.chdir(repo)

    cc = args.cc or shutil.which("cl") or shutil.which("clang-cl")
    if not cc:
        if args.dry_run:
            cc = "cl.exe"
        else:
            ap.error("no cl.exe on PATH: run from a Developer Command Prompt, or pass --cc")

    out = os.path.abspath(os.path.expanduser(args.out))
    obj = os.path.join(out, "obj")
    freetype = os.path.abspath(os.path.expanduser(args.freetype)) if args.freetype else None
    ft_lib = None
    if freetype:
        if args.dry_run:
            ft_lib = os.path.join(freetype, "lib", "freetype.lib")
        else:
            if not os.path.isdir(os.path.join(freetype, "include", "freetype2")):
                ap.error(f"no FreeType headers under {freetype}: expected include/freetype2")
            ft_lib = freetype_lib(freetype)
            if not ft_lib:
                ap.error(f"no freetype.lib or freetype-static.lib under {freetype}/lib")

    flags = build_flags(freetype)
    dll = os.path.join(out, "velum.dll")
    implib = os.path.join(out, "velum.lib")
    dll_cmd = [cc, *flags, "/LD", f"/Fe{dll}", f"/Fo{os.path.join(obj, '')}",
               f"/Fd{os.path.join(obj, 'velum.pdb')}", *CORE_SOURCES,
               "/link", f"/IMPLIB:{implib}"]
    if ft_lib:
        dll_cmd.append(ft_lib)

    tests_exe = os.path.join(out, "test_core.exe")
    tests_obj = os.path.join(obj, "tests", "")
    # The logic suite is written against the deterministic width estimator (the Makefile links
    # the null font on purpose), so --tests never takes FreeType even when the DLL does.
    tests_flags = [f for f in build_flags(None) if f != "/DVELUM_BUILD"]
    tests_cmd = [cc, *tests_flags, f"/Fe{tests_exe}", f"/Fo{tests_obj}",
                 f"/Fd{os.path.join(obj, 'tests.pdb')}",
                 *TEST_SOURCES, *CORE_SOURCES, "/link"]

    if args.dry_run:
        print(" ".join(dll_cmd))
        if args.tests:
            print(" ".join(tests_cmd))
        return 0

    os.makedirs(obj, exist_ok=True)
    if args.tests:
        os.makedirs(os.path.join(obj, "tests"), exist_ok=True)

    print(" ".join(dll_cmd), flush=True)
    result = subprocess.run(dll_cmd)
    if result.returncode != 0:
        return result.returncode
    size = os.path.getsize(dll) if os.path.exists(dll) else 0
    print(f"built {dll} ({size} bytes), no Vulkan loader linked")

    if args.tests:
        print(" ".join(tests_cmd), flush=True)
        result = subprocess.run(tests_cmd)
        if result.returncode != 0:
            return result.returncode
        result = subprocess.run([tests_exe])
    return result.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))