#!/usr/bin/env python3
"""Widescreen / renderer regression checks (offscreen screenshots).

Verifies 16:9 and 21:9 scene framebuffer sizes with render_resolution=1x,
and that MSAA + the CRT upscale mode still render an offscreen frame.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys


def fail(message):
    print("verify_widescreen: " + message, file=sys.stderr)
    return 1


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 54 or data[0:2] != b"BM":
        raise ValueError("not a BMP")
    width, height = struct.unpack_from("<ii", data, 18)
    if width <= 0 or height == 0:
        raise ValueError("bad dimensions")
    if height < 0:
        height = -height
    # The port writes bottom-up 24-bit BMPs. Check the actual HUD artwork
    # stays at the same edge insets even when the scene widens.
    stride = (width * 3 + 3) & ~3
    def near(x, y, matches):
        for row in range(y - 2, y + 3):
            for col in range(x - 2, x + 3):
                off = 54 + (height - 1 - row) * stride + col * 3
                b, g, r = data[off:off + 3]
                if matches(r, g, b):
                    return True
        return False

    if height == 240 and width >= 320:
        for x in (32, 48, 64):
            if not near(x, 211, lambda r, g, b: r > 190 and g < 100 and b < 100):
                raise ValueError("missing bottom-left heart at x=%d" % x)
        if not near(width - 40, 207, lambda r, g, b: min(r, g, b) > 225):
            raise ValueError("missing bottom-right lives icon")
    probes = 0
    nonuniform = False
    first = None
    step = max(1, (len(data) - 54) // (64 * 3))
    for off in range(54, len(data) - 2, step * 3):
        px = data[off:off + 3]
        probes += 1
        if first is None:
            first = px
        elif px != first:
            nonuniform = True
    return width, height, nonuniform


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True)
    parser.add_argument("--rom", required=True)
    parser.add_argument("--workdir", required=True)
    args = parser.parse_args()
    shutil.rmtree(args.workdir, ignore_errors=True)
    os.makedirs(args.workdir, exist_ok=True)

    cases = [
        ("16x9", "1280x720", "widescreen = on\nrender_resolution = 1x\n",
         427, 240),
        ("21x9", "1680x720", "widescreen = on\nrender_resolution = 1x\n",
         560, 240),
        ("msaa_crt", "1280x720",
         "widescreen = on\nrender_resolution = 1x\nmsaa = 4x\nupscale_filter = crt\n",
         427, 240),
    ]
    for name, window, enh, want_w, want_h in cases:
        cfg = os.path.join(args.workdir, name + ".ini")
        with open(cfg, "w", encoding="ascii", newline="\n") as f:
            f.write("[enhancements]\n" + enh)
        shot = os.path.join(args.workdir, name + ".bmp")
        result = subprocess.run(
            [args.exe, "--rom", args.rom, "--game", "--host-input", "--mute",
             "--config", cfg,
             "--data-dir", os.path.join(args.workdir, name + "-data"),
             "--save-dir", os.path.join(args.workdir, name + "-save"),
             "--window-size", window, "--level", "12", "--frames", "120",
             "--screenshot", shot],
            capture_output=True, text=True)
        if result.returncode != 0 or "screenshot saved" not in result.stdout:
            return fail("%s run failed: %s%s" % (
                name, result.stdout, result.stderr))
        try:
            w, h, nonuniform = read_bmp(shot)
        except (OSError, ValueError) as exc:
            return fail("%s screenshot invalid: %s" % (name, exc))
        if (w, h) != (want_w, want_h):
            return fail("%s screenshot is %dx%d, expected %dx%d" % (
                name, w, h, want_w, want_h))
        if not nonuniform:
            return fail("%s screenshot is a uniform colour" % name)

    print("widescreen/renderer: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
