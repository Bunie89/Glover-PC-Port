#!/usr/bin/env python3
"""Integration check for new-game name entry and save/continue round-trip.

The name-entry OK cell is the byte 0xA3 in namescr.c's char table.  With a
signed host char the comparison against 0xA3 fails and pressing A on OK does
nothing, so this test creates a new game through the scripted menus, checks
the saved EEPROM slot, then reloads it through CONTINUE.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import zlib

SAVE_OFFSET_SLOTS = 0x1F * 8


def fail(message):
    print("verify_newgame_save: " + message, file=sys.stderr)
    return 1


def read_save(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) != 16 + 4096:
        raise ValueError("wrong save size %d" % len(data))
    magic, version, length, crc = struct.unpack_from("<4sIII", data, 0)
    if magic != b"GVR8" or version != 1 or length != 4096:
        raise ValueError("bad save header")
    if crc != zlib.crc32(data[:12]) & 0xFFFFFFFF:
        raise ValueError("bad save header CRC")
    return data[16:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", required=True)
    parser.add_argument("--rom", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--workdir", required=True)
    args = parser.parse_args()

    save_dir = os.path.join(args.workdir, "save")
    data_dir = os.path.join(args.workdir, "data")
    shutil.rmtree(save_dir, ignore_errors=True)
    shutil.rmtree(data_dir, ignore_errors=True)
    os.makedirs(save_dir, exist_ok=True)
    os.makedirs(data_dir, exist_ok=True)

    inputs = os.path.join(args.root, "port", "tests", "inputs")
    create = subprocess.run(
        [args.exe, "--rom", args.rom, "--game", "--frames", "700",
         "--input", os.path.join(inputs, "new_game.frames"),
         "--data-dir", data_dir, "--save-dir", save_dir],
        capture_output=True, text=True)
    if create.returncode != 0 or "headless boot ok" not in create.stdout:
        return fail("new-game run failed: %s%s" % (create.stdout, create.stderr))

    save_path = os.path.join(save_dir, "glover.sav")
    if not os.path.isfile(save_path):
        return fail("new-game run did not write glover.sav")
    try:
        image = read_save(save_path)
    except (OSError, ValueError) as exc:
        return fail(str(exc))

    slot = image[SAVE_OFFSET_SLOTS:SAVE_OFFSET_SLOTS + 0x1C]
    if slot[0:4] != b"AAA\x00":
        return fail("slot 0 name is %r, expected b'AAA\\x00'" % slot[0:4])
    if slot[0x11] != 1:
        return fail("slot 0 difficulty is %d, expected NORMAL (1)" % slot[0x11])

    cont = subprocess.run(
        [args.exe, "--rom", args.rom, "--game", "--frames", "500",
         "--input", os.path.join(inputs, "continue.frames"),
         "--data-dir", data_dir, "--save-dir", save_dir],
        capture_output=True, text=True)
    if cont.returncode != 0 or "headless boot ok" not in cont.stdout:
        return fail("continue run failed: %s%s" % (cont.stdout, cont.stderr))
    if "mode=4" not in cont.stdout or "level=0" not in cont.stdout:
        return fail("continue did not enter the saved hub level: %s" % cont.stdout)

    return 0


if __name__ == "__main__":
    sys.exit(main())
