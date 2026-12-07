#!/usr/bin/env python3
"""Prove that src/vk/velum_vk_abi.h is a binary match for the real Vulkan headers.

The Vulkan backend must never include <vulkan/vulkan.h>: a ported game may run behind
AdrenoTools / Turnip, whose loader lives in another linker namespace, so every entry point
arrives through the host's vkGetInstanceProcAddr / vkGetDeviceProcAddr. That leaves the library
with hand-written struct declarations, which are correct only if they are field-for-field
identical to Khronos'. A silent offset drift would corrupt every command recorded into the host's
command buffer, and it would fail on a driver, not in a test.

This script is the test. It parses velum_vk_abi.h, then compiles two tiny programs -- one against
our header, one against the real vulkan_core.h -- that print sizeof for every struct and the
offset and size of every field, and diffs the two tables.

Usage:
    tools/check_vk_abi.py                       # find a header under the usual locations
    tools/check_vk_abi.py --vulkan-include DIR  # a dir that contains vulkan/vulkan_core.h
    tools/check_vk_abi.py --keep                # keep the generated scratch sources

Exit status 0 means every struct and every field matches.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ABI_HEADER = os.path.join(ROOT, "src", "vk", "velum_vk_abi.h")

DEFAULT_CANDIDATES = (
    "/Users/raymond/Downloads/MoltenVK/MoltenVK/include",
    "/opt/homebrew/include",
    "/usr/local/include",
    "/usr/include",
    os.path.expanduser("~/VulkanSDK/1.3.296.0/macOS/include"),
)


def find_vulkan_include(explicit: str | None) -> str | None:
    if explicit:
        return explicit if os.path.isfile(os.path.join(explicit, "vulkan", "vulkan_core.h")) else None
    for base in DEFAULT_CANDIDATES:
        if os.path.isfile(os.path.join(base, "vulkan", "vulkan_core.h")):
            return base
    # Any Vulkan SDK under ~/VulkanSDK
    sdk = os.path.expanduser("~/VulkanSDK")
    if os.path.isdir(sdk):
        for entry in sorted(os.listdir(sdk)):
            base = os.path.join(sdk, entry, "macOS", "include")
            if os.path.isfile(os.path.join(base, "vulkan", "vulkan_core.h")):
                return base
    return None


def parse_structs(path: str) -> list[tuple[str, list[str]]]:
    """Return [(struct name, [top-level field names])] for every struct in our header."""
    text = open(path, encoding="utf-8").read()
    # Drop comments so a field list cannot be confused by prose.
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    out: list[tuple[str, list[str]]] = []
    for m in re.finditer(r"typedef\s+struct\s+(\w+)\s*\{(.*?)\}\s*(\w+)\s*;", text, re.S):
        fields = split_fields(m.group(2))
        out.append((m.group(3), fields))
    # The clear values are unions of arrays; check them by size only (no scalar fields).
    for m in re.finditer(r"typedef\s+union\s+(\w+)\s*\{(.*?)\}\s*(\w+)\s*;", text, re.S):
        out.append((m.group(3), []))
    return out


def split_fields(body: str) -> list[str]:
    """Top-level field declarators of a struct body, in declaration order."""
    names: list[str] = []
    depth = 0
    cur: list[str] = []
    for ch in body:
        if ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
        if ch == ";" and depth == 0:
            decl = "".join(cur).strip()
            cur = []
            if not decl:
                continue
            # Drop an array suffix, then take the last identifier.
            decl = re.sub(r"\[[^\]]*\]", "", decl).strip()
            # Drop a trailing function-pointer-ish form; none exist here.
            m = re.findall(r"[A-Za-z_]\w*", decl)
            if m:
                names.append(m[-1])
        else:
            cur.append(ch)
    return names


def gen_source(include: str, structs: list[tuple[str, list[str]]]) -> str:
    lines = [
        "#include <stdio.h>",
        "#include <stddef.h>",
        include,
        "int main(void) {",
    ]
    for name, fields in structs:
        lines.append(f'  printf("{name} sizeof %zu\\n", sizeof({name}));')
        for f in fields:
            lines.append(
                f'  printf("{name}.{f} offset %zu size %zu\\n", '
                f'offsetof({name}, {f}), sizeof((({name} *)0)->{f}));'
            )
    lines.append("  return 0;")
    lines.append("}")
    return "\n".join(lines)


def run(cc: str, source: str, out: str, extra: list[str]) -> tuple[int, str]:
    with open(out + ".c", "w", encoding="utf-8") as f:
        f.write(source)
    p = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", *extra, out + ".c", "-o", out],
                       capture_output=True, text=True)
    if p.returncode != 0:
        return 1, p.stderr
    r = subprocess.run([out], capture_output=True, text=True)
    return r.returncode, r.stdout


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Compare velum_vk_abi.h against the real Vulkan headers.")
    ap.add_argument("--vulkan-include", metavar="DIR",
                    help="directory containing vulkan/vulkan_core.h")
    ap.add_argument("--keep", action="store_true", help="keep generated sources")
    ap.add_argument("--cc", default=os.environ.get("CC", "clang"))
    args = ap.parse_args(argv)

    inc = find_vulkan_include(args.vulkan_include)
    if inc is None:
        print("check_vk_abi: no vulkan/vulkan_core.h found; pass --vulkan-include DIR", file=sys.stderr)
        return 2

    structs = parse_structs(ABI_HEADER)
    if not structs:
        print("check_vk_abi: parsed no structs out of velum_vk_abi.h", file=sys.stderr)
        return 2

    tmp = tempfile.mkdtemp(prefix="velum-vk-abi-")
    try:
        ours_src = gen_source(f'#include "{ABI_HEADER}"', structs)
        real_src = gen_source("#include <vulkan/vulkan_core.h>", structs)

        rc_a, ours = run(args.cc, ours_src, os.path.join(tmp, "ours"), ["-I", os.path.join(ROOT, "src")])
        if rc_a != 0:
            print("check_vk_abi: our header did not compile:\n" + ours, file=sys.stderr)
            return 2
        rc_b, real = run(args.cc, real_src, os.path.join(tmp, "real"), ["-I", inc])
        if rc_b != 0:
            print("check_vk_abi: the reference header did not compile:\n" + real, file=sys.stderr)
            return 2

        a = dict(line.rsplit(" ", 1) for line in ours.splitlines() if line)
        b = dict(line.rsplit(" ", 1) for line in real.splitlines() if line)

        bad = 0
        for key, val in a.items():
            if key not in b:
                print(f"MISSING in Khronos header: {key}")
                bad += 1
            elif b[key] != val:
                print(f"MISMATCH {key}: ours {val}, khronos {b[key]}")
                bad += 1
        for key in b:
            if key not in a:
                print(f"NOT CHECKED (present only in Khronos): {key}")

        if bad:
            print(f"\ncheck_vk_abi: {bad} mismatch(es) across {len(structs)} structs", file=sys.stderr)
            return 1
        print(f"check_vk_abi: OK — {len(structs)} structs, {len(a)} size/offset facts match "
              f"({inc})")
        return 0
    finally:
        if args.keep:
            print(f"check_vk_abi: sources kept in {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))