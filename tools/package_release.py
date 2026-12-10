#!/usr/bin/env python3
"""Stage a consumer SDK tree for VelumUI, and optionally archive it.

The library is meant to be dropped into someone else's game, so "release" is not
a tarball of this repository: it is the four things a host actually needs.

    include/velum.h            the whole ABI
    include/velum_helpers.h    optional macros and the dlopen loader
    lib/                       the built library for one platform
    lib/pkgconfig/velum.pc     so `pkg-config --cflags --libs velum` works
    docs/                      INTEGRATION.md and DESIGN_SPEC.md
    extras/velum.hpp           optional C++17 wrapper, never part of the library
    LICENSE, THIRD_PARTY_NOTICES.md

Nothing is compiled here. Run `make` (or tools/build_android.py /
tools/build_windows.py) first, then point this at the build directory it
produced. A missing library is an error unless --dry-run is given, because a
release without a library is a patch set pretending to be a release.

On macOS every dylib's install names are checked, and one that points outside the
OS (a Homebrew or /usr/local prefix) is refused: it would load only on the machine
that built it. `--allow-host-deps` downgrades that to a warning for local testing.

Usage:
    tools/package_release.py
    tools/package_release.py --platform linux --version 0.2.0
    tools/package_release.py --out dist --archive zip
    tools/package_release.py --dry-run
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tarfile
import zipfile

# What each platform's build produces, in the order a host is most likely to want it: the shared
# library first, then the static archive. A platform missing from this table fails loudly rather
# than quietly shipping an empty lib/.
PLATFORM_LIBS = {
    "macos": ("libvelum.dylib", "libvelum.a"),
    "linux": ("libvelum.so", "libvelum.a"),
    "windows": ("velum.dll", "velum.lib"),
    "android": ("libvelum.so",),
}

# What a static link needs beyond `-lvelum`, per platform. The shared library needs none of it.
PLATFORM_PRIVATE_LIBS = {
    "macos": ("-lpthread -framework Metal -framework Foundation -framework CoreFoundation "
              "-framework CoreText -framework CoreGraphics"),
    "linux": "-lpthread -lm",
    "windows": "",
    "android": "-lpthread -llog -landroid -lm -ldl",
}

HEADERS = ("include/velum.h", "include/velum_helpers.h")
# Optional, header-only, and never linked into the library; shipped so a C++ host needs nothing
# beyond the SDK tree it just unpacked.
EXTRAS = (("extras/velum.hpp", "extras"),)
# Documentation that explains how to adopt the library, staged beside the headers.
DOCS = ("docs/INTEGRATION.md", "docs/DESIGN_SPEC.md", "README.md")
# Provenance, staged at the root of the tree where a licence is normally looked for. The notices
# file carries the FreeType FTL credit, which the Android and Windows builds owe because they link
# FreeType statically; shipping LICENSE alone silently under-licenses those two SDKs.
LONE_FILES = ("LICENSE", "THIRD_PARTY_NOTICES.md")

# A dylib may only depend on the OS or on something that travels with it. An absolute path into a
# developer's Homebrew prefix is the failure mode this guards: it builds and runs on the machine
# that made it, then fails to load anywhere else.
DYLIB_ALLOWED_DEP_PREFIXES = (
    "/System/Library/",
    "/usr/lib/",
    "@rpath/",
    "@loader_path/",
    "@executable_path/",
)


def host_platform() -> str:
    """The name this script uses for the machine it is running on."""
    if sys.platform.startswith("darwin"):
        return "macos"
    if sys.platform.startswith("linux"):
        return "linux"
    if sys.platform.startswith("win"):
        return "windows"
    return sys.platform


def pc_file(prefix: str, version: str, platform: str) -> str:
    """The pkg-config descriptor, spelled exactly as `make pkgconfig` spells it."""
    return "\n".join([
        f"prefix={prefix}",
        "exec_prefix=${prefix}",
        "libdir=${exec_prefix}/lib",
        "includedir=${prefix}/include",
        "",
        "Name: velum",
        "Description: Native in-game pause menu, confirmation modals and toasts",
        f"Version: {version}",
        "Libs: -L${libdir} -lvelum",
        f"Libs.private: {PLATFORM_PRIVATE_LIBS.get(platform, '')}".rstrip(),
        "Cflags: -I${includedir}",
        "",
    ])


def find_libs(build_dir: str, platform: str) -> list[str]:
    """Every library for this platform that actually exists in the build directory."""
    found = []
    for name in PLATFORM_LIBS.get(platform, ()):
        path = os.path.join(build_dir, name)
        if os.path.isfile(path):
            found.append(path)
    return found


def dylib_deps(path: str) -> list[str]:
    """The install names `path` records, via `otool -L`, or [] if otool is unavailable.

    Every line after the header is an install name — first the dylib's own `LC_ID_DYLIB` name,
    then one per linked `LC_LOAD_DYLIB`. Both are subject to the same rule: a distribution
    library must not name an absolute path outside the OS, because a consumer does not have it.
    """
    otool = shutil.which("otool")
    if not otool:
        return []
    try:
        out = subprocess.run([otool, "-L", path], capture_output=True, text=True,
                             check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return []
    deps = []
    for line in out.splitlines()[1:]:          # line 0 is the "<path>:" header
        name = line.strip().split(" (")[0]
        if name:
            deps.append(name)
    return deps


def check_macos_dylib_deps(path: str) -> list[str]:
    """Install names in `path` that are neither the OS nor relative to the SDK tree.

    A dynamic library that points at an absolute path outside the OS — typically a Homebrew or
    /usr/local prefix on the machine that built it — cannot load on a consumer's machine, so it
    must be refused rather than shipped. Returns the offending install names; the caller decides
    whether that is fatal (it is, unless --allow-host-deps was passed).
    """
    return [dep for dep in dylib_deps(path)
            if not dep.startswith(DYLIB_ALLOWED_DEP_PREFIXES)]


def stage(args: argparse.Namespace) -> str:
    root = os.path.join(args.out, f"velum-{args.version}-{args.platform}")
    if os.path.isdir(root):
        shutil.rmtree(root)
    os.makedirs(os.path.join(root, "lib", "pkgconfig"), exist_ok=True)
    os.makedirs(os.path.join(root, "docs"), exist_ok=True)

    for rel in HEADERS:
        shutil.copy2(rel, _mk(root, "include", rel))
    for rel, sub in EXTRAS:
        if os.path.isfile(rel):
            shutil.copy2(rel, _mk(root, sub, rel))

    staged_libs = find_libs(args.build_dir, args.platform)
    for path in staged_libs:
        shutil.copy2(path, os.path.join(root, "lib", os.path.basename(path)))

    # A .pc the build already generated is preferred: it carries the paths the host chose. The
    # fallback keeps the release usable straight out of `make` with no extra step.
    built_pc = os.path.join(args.build_dir, "velum.pc")
    if os.path.isfile(built_pc):
        shutil.copy2(built_pc, os.path.join(root, "lib", "pkgconfig", "velum.pc"))
    else:
        with open(os.path.join(root, "lib", "pkgconfig", "velum.pc"), "w",
                  encoding="utf-8") as f:
            f.write(pc_file("/usr/local", args.version, args.platform))

    for rel in DOCS:
        if os.path.isfile(rel):
            shutil.copy2(rel, os.path.join(root, "docs", os.path.basename(rel)))
    # A licence belongs where a reader looks for it: the root of the SDK tree, not inside docs/.
    for rel in LONE_FILES:
        if os.path.isfile(rel):
            shutil.copy2(rel, os.path.join(root, os.path.basename(rel)))

    return root, staged_libs


def _mk(root: str, sub: str, rel: str) -> str:
    """Create `root/sub` and return the destination path for `rel` (basename kept)."""
    os.makedirs(os.path.join(root, sub), exist_ok=True)
    return os.path.join(root, sub, os.path.basename(rel))


def default_version() -> str:
    """The one version number this project has: the VERSION file at the repo root.

    A release tree whose name disagrees with `make pkgconfig`'s Version line is a support ticket
    waiting to happen, so both read the same file. The fallback keeps this script usable from an
    unpacked source snapshot that somehow lost the file.
    """
    path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "VERSION")
    try:
        with open(path, encoding="utf-8") as f:
            version = f.read().strip()
    except OSError:
        return "0.1.1"
    return version or "0.1.1"


def archive(root: str, kind: str) -> str | None:
    if kind == "none":
        return None
    out = root + (".tar.gz" if kind == "tar.gz" else ".zip")
    if kind == "tar.gz":
        with tarfile.open(out, "w:gz") as tf:
            tf.add(root, arcname=os.path.basename(root))
    else:
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as zf:
            for base, _dirs, files in os.walk(root):
                for name in files:
                    full = os.path.join(base, name)
                    zf.write(full, os.path.relpath(full, os.path.dirname(root)))
    return out


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Stage a VelumUI consumer SDK tree.")
    ap.add_argument("--platform", default=host_platform(),
                    choices=sorted(PLATFORM_LIBS),
                    help="which platform's libraries to stage (default: this machine)")
    ap.add_argument("--build-dir", default="build",
                    help="where the built libraries live (default: build)")
    ap.add_argument("--out", default=os.path.join("build", "dist"),
                    help="where to stage the tree (default: build/dist)")
    ap.add_argument("--version", default=default_version(),
                    help="version string (default: contents of VERSION)")
    ap.add_argument("--archive", default="tar.gz", choices=("tar.gz", "zip", "none"),
                    help="also produce an archive (default: tar.gz)")
    ap.add_argument("--allow-host-deps", action="store_true",
                    help="package a macOS dylib that links a host-local path (dev only)")
    ap.add_argument("--dry-run", action="store_true",
                    help="report what would be staged, and stage nothing")
    args = ap.parse_args(argv)

    libs = find_libs(args.build_dir, args.platform)
    dylibs = [p for p in libs if p.endswith(".dylib")]
    bad_deps = {p: check_macos_dylib_deps(p) for p in dylibs} if args.platform == "macos" else {}
    bad_deps = {p: d for p, d in bad_deps.items() if d}

    if args.dry_run:
        print(f"platform: {args.platform}")
        print(f"headers:  {', '.join(HEADERS)}")
        print(f"extras:   {', '.join(rel for rel, _ in EXTRAS if os.path.isfile(rel)) or '(none)'}")
        print(f"notices:  {', '.join(f for f in LONE_FILES if os.path.isfile(f)) or '(none)'}")
        print(f"libs:     {', '.join(libs) if libs else '(none found)'}")
        print(f"docs:     {', '.join(d for d in DOCS if os.path.isfile(d))}")
        for path, deps in bad_deps.items():
            print(f"host deps: {path} links {', '.join(deps)}")
        print(f"would stage into {os.path.join(args.out, f'velum-{args.version}-{args.platform}')}")
        return 0

    if not libs:
        names = ", ".join(PLATFORM_LIBS.get(args.platform, ()))
        print(f"error: no library for {args.platform} in {args.build_dir} "
              f"(expected one of: {names})", file=sys.stderr)
        print("       build it first, or pass --build-dir / --dry-run", file=sys.stderr)
        return 1
    # The shared library is what makes this a release for that platform: a stale libvelum.a left
    # by another platform's build must not pass as a Linux SDK.
    primary = PLATFORM_LIBS[args.platform][0]
    if not any(os.path.basename(p) == primary for p in libs):
        print(f"error: {args.build_dir} has no {primary}, so this is not a {args.platform} "
              f"build", file=sys.stderr)
        return 1

    # A dylib that names a path outside the OS cannot load on the consumer's machine, so refuse it
    # rather than hand out an SDK that only works on the machine that built it. The local FreeType
    # parity build (build/ft/) is exactly this case: it is for comparison, never for distribution.
    if bad_deps and not args.allow_host_deps:
        for path, deps in bad_deps.items():
            print(f"error: {path} links host-local dependencies:", file=sys.stderr)
            for dep in deps:
                print(f"         {dep}", file=sys.stderr)
        print("       this library only loads on the machine that built it. Package the CoreText",
              file=sys.stderr)
        print("       build (build/libvelum.dylib) instead, or pass --allow-host-deps for a",
              file=sys.stderr)
        print("       local test tree.", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    root, staged = stage(args)
    out = archive(root, args.archive)

    print(f"staged {len(staged)} library file(s) into {root}")
    for path in staged:
        print(f"  lib/{os.path.basename(path)}")
    if out:
        print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))