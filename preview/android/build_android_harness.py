#!/usr/bin/env python3
"""Build the on-screen Android preview harness APK.

The harness is a host, not the library: it renders through the real Vulkan backend into an
offscreen target and presents it with ANativeWindow, so a device can exercise the menu with a
finger. Text needs FreeType; pass --freetype to build libvelum.so through tools/build_android.py,
or --lib to reuse an existing arm64 libvelum.so.

Usage:
    preview/android/build_android_harness.py --ndk /path/ndk --sdk /path/sdk \
        --freetype /path/freetype-arm64
    preview/android/build_android_harness.py --ndk ... --sdk ... --lib build/android/libvelum.so
    adb install -r build/android-harness/velumharness.apk
    adb shell am start -n org.nx2a.velumharness/android.app.NativeActivity
"""
from __future__ import annotations

import argparse
import glob
import os
import platform
import re
import shutil
import subprocess
import sys
import zipfile

HARNESS = "preview/android/velum_android_harness.c"
HARNESS_EXTRA = ("preview/scenarios.c", "preview/demo_host.c", "preview/frame.c",
                 "preview/vk_window_host.c")
PACKAGE = "org.nx2a.velumharness"


def host_tag() -> str:
    system = platform.system()
    if system == "Darwin":
        return "darwin-x86_64"
    if system == "Linux":
        return "linux-x86_64"
    raise SystemExit(f"build_android_harness.py: unsupported host {system!r}")


def pick_build_tools(sdk: str) -> str:
    roots = glob.glob(os.path.join(sdk, "build-tools", "*"))
    if not roots:
        raise SystemExit(f"no build-tools under {sdk}")
    def key(p):
        return [int(x) for x in re.findall(r"\d+", os.path.basename(p))]
    return sorted(roots, key=key)[-1]


def pick_android_jar(sdk: str) -> str:
    jars = glob.glob(os.path.join(sdk, "platforms", "android-*", "android.jar"))
    if not jars:
        raise SystemExit(f"no platforms/android-*/android.jar under {sdk}")
    def key(p):
        m = re.search(r"android-(\d+)", p)
        return int(m.group(1)) if m else 0
    return sorted(jars, key=key)[-1]


def which_tool(name: str, build_tools: str) -> str:
    path = os.path.join(build_tools, name)
    if os.path.isfile(path):
        return path
    found = shutil.which(name)
    if not found:
        raise SystemExit(f"no {name}: put the Android build-tools first, or install the JDK")
    return found


def run(cmd: list[str], dry: bool) -> None:
    print(" ".join(cmd), flush=True)
    if not dry:
        subprocess.run(cmd, check=True)


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Build the Android preview harness APK.")
    ap.add_argument("--ndk", default=os.environ.get("ANDROID_NDK_HOME") or
                    os.environ.get("ANDROID_NDK_ROOT") or os.environ.get("NDK_HOME"))
    ap.add_argument("--sdk", default=os.environ.get("ANDROID_HOME") or
                    os.environ.get("ANDROID_SDK_ROOT"))
    ap.add_argument("--api", type=int, default=29, help="minimum Android API (default 29)")
    ap.add_argument("--freetype", help="arm64 FreeType prefix; builds libvelum.so with it")
    ap.add_argument("--lib", help="existing arm64 libvelum.so (skips tools/build_android.py)")
    ap.add_argument("--out", default="build/android-harness")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args(argv)

    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    os.chdir(repo)
    if not args.ndk:
        ap.error("--ndk or ANDROID_NDK_HOME is required")
    if not args.sdk:
        ap.error("--sdk or ANDROID_HOME is required")
    ndk = os.path.abspath(os.path.expanduser(args.ndk))
    sdk = os.path.abspath(os.path.expanduser(args.sdk))
    out = os.path.abspath(os.path.expanduser(args.out))
    lib_dir = os.path.join(out, "lib", "arm64-v8a")
    os.makedirs(lib_dir, exist_ok=True)

    lib = os.path.abspath(os.path.expanduser(args.lib)) if args.lib else None
    if not lib:
        if not args.freetype:
            ap.error("text needs FreeType: pass --freetype, or point --lib at an arm64 libvelum.so")
        velum_out = os.path.join(out, "velum")
        cmd = [sys.executable, "tools/build_android.py", "--ndk", ndk,
               "--freetype", os.path.abspath(os.path.expanduser(args.freetype)),
               "--out", velum_out, "--api", str(args.api)]
        run(cmd, args.dry_run)
        lib = os.path.join(velum_out, "arm64-v8a", "libvelum.so")
    if not os.path.isfile(lib) and not args.dry_run:
        raise SystemExit(f"no libvelum.so at {lib}")

    build_tools = pick_build_tools(sdk)
    android_jar = pick_android_jar(sdk)
    clang = os.path.join(ndk, "toolchains", "llvm", "prebuilt", host_tag(), "bin",
                         f"aarch64-linux-android{args.api}-clang")
    glue = os.path.join(ndk, "sources", "android", "native_app_glue")

    harness_so = os.path.join(lib_dir, "libvelumharness.so")
    cflags = ["-std=c11", "-O2", "-fPIC", "-shared", "-Wall", "-Wextra",
              "-Iinclude", "-Ipreview", f"-I{glue}"]
    cmd = [clang, *cflags, HARNESS, *HARNESS_EXTRA,
           os.path.join(glue, "android_native_app_glue.c"),
           lib, "-llog", "-landroid", "-ldl", "-lm", "-o", harness_so]
    run(cmd, args.dry_run)

    if args.dry_run:
        print(f"build-tools: {build_tools}")
        print(f"android.jar: {android_jar}")
        return 0

    shutil.copy2(lib, os.path.join(lib_dir, "libvelum.so"))
    base = os.path.join(out, "base.apk")
    aligned = os.path.join(out, "aligned.apk")
    final = os.path.join(out, "velumharness.apk")
    aapt2 = which_tool("aapt2", build_tools)
    run([aapt2, "link", "-o", base, "-I", android_jar,
         "--manifest", "preview/android/AndroidManifest.xml",
         "--min-sdk-version", str(args.api), "--target-sdk-version", "34",
         "--version-code", "1", "--version-name", "1"], False)

    with zipfile.ZipFile(base, "a") as z:
        for name in ("libvelumharness.so", "libvelum.so"):
            z.write(os.path.join(lib_dir, name), f"lib/arm64-v8a/{name}")

    run([which_tool("zipalign", build_tools), "-f", "4", base, aligned], False)
    keystore = os.path.join(out, "debug.keystore")
    if not os.path.isfile(keystore):
        keytool = shutil.which("keytool")
        if not keytool and os.environ.get("JAVA_HOME"):
            keytool = os.path.join(os.environ["JAVA_HOME"], "bin", "keytool")
        if not keytool:
            raise SystemExit("no keytool: put the JDK on PATH or set JAVA_HOME")
        run([keytool, "-genkeypair", "-keystore", keystore, "-storepass", "android",
             "-keypass", "android", "-alias", "androiddebugkey", "-keyalg", "RSA",
             "-keysize", "2048", "-validity", "10000",
             "-dname", "CN=Android Debug,O=Android,C=US"], False)
    run([which_tool("apksigner", build_tools), "sign", "--ks", keystore,
         "--ks-pass", "pass:android", "--key-pass", "pass:android",
         "--out", final, aligned], False)
    print(f"APK: {final}")
    print("install: adb install -r " + final)
    print("launch:  adb shell am start -n " + PACKAGE + "/android.app.NativeActivity")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
