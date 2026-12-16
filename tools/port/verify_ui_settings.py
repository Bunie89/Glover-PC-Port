#!/usr/bin/env python3
"""Scripted Enhancements menu regression test.

Navigates from the title screen through Options > Enhancements to the
Display and Camera pages using the same hold/tap input stream the demotest
harness uses, changes values (including a scrolled row), and checks that the
new settings are written to config.ini beside glover.sav.
"""

import argparse
import os
import shutil
import subprocess
import sys


def fail(message):
    print("verify_ui_settings: " + message, file=sys.stderr)
    return 1


def down_tap(lines):
    lines += ["10 - 0 -80", "80 -"]


def select_tap(lines):
    lines += ["10 A", "400 -"]


def nav_lines():
    lines = ["800 -"]
    # Title -> Options (two rows down, A).
    down_tap(lines)
    down_tap(lines)
    select_tap(lines)
    # Options -> Enhancements (two rows down, A).
    down_tap(lines)
    down_tap(lines)
    select_tap(lines)
    return lines


def run_menu_case(args, name, steps):
    save_dir = os.path.join(args.workdir, name, "save")
    data_dir = os.path.join(args.workdir, name, "data")
    os.makedirs(save_dir, exist_ok=True)
    os.makedirs(data_dir, exist_ok=True)
    lines = nav_lines()
    for step in steps:
        if step == "d":
            down_tap(lines)
        elif step == "a":
            select_tap(lines)
        elif step == "l":
            lines += ["10 - -80 0", "80 -"]
    lines.append("100 -")
    script = os.path.join(args.workdir, name + ".txt")
    with open(script, "w", encoding="ascii", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    result = subprocess.run(
        [args.exe, "--rom", args.rom, "--game", "--host-input", "--mute",
         "--data-dir", data_dir, "--save-dir", save_dir,
         "--input", script, "--frames", "2400"],
        capture_output=True, text=True)
    if result.returncode != 0 or "headless boot ok" not in result.stdout:
        return fail("%s run failed: %s%s" % (
            name, result.stdout, result.stderr))
    cfg_path = os.path.join(save_dir, "config.ini")
    if not os.path.isfile(cfg_path):
        return fail("%s run did not write config.ini" % name)
    with open(cfg_path, "r", encoding="utf-8") as f:
        return f.read()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True)
    parser.add_argument("--rom", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--workdir", required=True)
    args = parser.parse_args()
    shutil.rmtree(args.workdir, ignore_errors=True)
    os.makedirs(args.workdir, exist_ok=True)

    # Enhancements root rows: Display, Camera, Controls, Audio, System.
    # Display page: scroll five rows to Anti-Aliasing and cycle OFF -> 2X.
    display = run_menu_case(args, "display",
                            ["a", "d", "d", "d", "d", "d", "a"])
    if not isinstance(display, str):
        return display
    if "msaa = 2x" not in display:
        return fail("Display page did not persist msaa = 2x")

    # Camera page row 1 = Field of View; A cycles DEFAULT -> 55.
    camera = run_menu_case(args, "camera", ["d", "a", "d", "a"])
    if not isinstance(camera, str):
        return camera
    if "camera_fov = 55" not in camera:
        return fail("Camera page did not persist camera_fov = 55")

    # Audio page row 0 = Master Volume; left stick lowers 100 -> 95.
    audio = run_menu_case(args, "audio", ["d", "d", "d", "a", "l"])
    if not isinstance(audio, str):
        return audio
    if "master_volume = 95" not in audio:
        return fail("Audio page did not persist master_volume = 95")

    print("ui settings: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
