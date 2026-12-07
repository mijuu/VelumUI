#!/usr/bin/env python3
"""Compare two PNG sets pixel for pixel.

Purpose: prove that the Vulkan backend draws the same frame as Metal. Report mean absolute error
per channel and overall, plus the max channel difference and the fraction of pixels that differ at
all — a tiny MAE with a big "differing pixels" count usually means glyph hinting, while a small
differing count with a big max diff means one specific object is wrong.

Usage:
    tools/cmp_png.py A_DIR B_DIR [--pairs name1,name2,...] [--mae-limit 2.0]
    tools/cmp_png.py a.png b.png
"""

from __future__ import annotations

import argparse
import os
import sys

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    sys.exit("cmp_png.py: needs Pillow (pip install Pillow)")


def compare(a_path: str, b_path: str) -> dict:
    a = Image.open(a_path).convert("RGBA")
    b = Image.open(b_path).convert("RGBA")
    if a.size != b.size:
        return {"error": f"size mismatch {a.size} vs {b.size}"}

    pa, pb = a.tobytes(), b.tobytes()
    total = 0
    differing = 0
    worst = 0
    per_channel = [0, 0, 0, 0]

    for i in range(0, len(pa), 4):
        px_diff = False
        for c in range(4):
            d = pa[i + c] - pb[i + c]
            if d < 0:
                d = -d
            if d:
                px_diff = True
                if d > worst:
                    worst = d
                per_channel[c] += d
                total += d
        if px_diff:
            differing += 1

    pixels = a.size[0] * a.size[1]
    return {
        "pixels": pixels,
        "mae": total / (pixels * 4.0),          # mean absolute error per channel, in 0..255
        "mae_rgba": [v / float(pixels) for v in per_channel],
        "max_diff": worst,
        "differing": differing,
        "differing_pct": 100.0 * differing / float(pixels),
    }


def report(label: str, r: dict, limit: float | None) -> bool:
    if "error" in r:
        print(f"{label:<46} {r['error']}")
        return False
    ok = True
    verdict = ""
    if limit is not None:
        ok = r["mae"] < limit
        verdict = "  PASS" if ok else f"  FAIL (limit {limit:.2f})"
    print(f"{label:<46} MAE {r['mae']:7.4f}  max {r['max_diff']:3d}  "
          f"diff px {r['differing_pct']:6.2f}%  (r {r['mae_rgba'][0]:.3f} "
          f"g {r['mae_rgba'][1]:.3f} b {r['mae_rgba'][2]:.3f} a {r['mae_rgba'][3]:.3f})"
          f"{verdict}")
    return ok


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description="Pixel-compare two PNGs or two PNG directories.")
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--pairs", default=None,
                    help="comma-separated basenames to compare inside two directories")
    ap.add_argument("--mae-limit", type=float, default=None,
                    help="fail the run when any pair's MAE reaches this value (0..255)")
    args = ap.parse_args(argv)

    if os.path.isfile(args.a) and os.path.isfile(args.b):
        return 0 if report(f"{os.path.basename(args.a)} vs {os.path.basename(args.b)}",
                           compare(args.a, args.b), args.mae_limit) else 1

    if not (os.path.isdir(args.a) and os.path.isdir(args.b)):
        sys.exit(f"cmp_png.py: {args.a} / {args.b} must both be files or both directories")

    if args.pairs:
        names = [n.strip() for n in args.pairs.split(",") if n.strip()]
    else:
        names = sorted(set(os.listdir(args.a)) & set(os.listdir(args.b)))

    failures = 0
    for name in names:
        pa = os.path.join(args.a, name)
        pb = os.path.join(args.b, name)
        if not (os.path.isfile(pa) and os.path.isfile(pb)):
            print(f"{name:<46} MISSING on one side")
            failures += 1
            continue
        if not report(name, compare(pa, pb), args.mae_limit):
            failures += 1

    print()
    if failures:
        print(f"{failures} pair(s) failed")
    else:
        print(f"all {len(names)} pair(s) within tolerance")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))