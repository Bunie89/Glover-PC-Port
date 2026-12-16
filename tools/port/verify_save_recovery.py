#!/usr/bin/env python3
"""Integration check for the save backup/recovery path.

Creates a real save through the scripted new-game flow, boots once so the
backend refreshes glover.sav.bak, corrupts the live save header, and checks
that the next boot recovers the backup instead of silently starting fresh.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import zlib


def fail(message):
    print("verify_save_recovery: " + message, file=sys.stderr)
    return 1


def read_container(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) != 16 + 4096:
        raise ValueError("wrong save size %d" % len(data))
    magic, version, length, crc = struct.unpack_from("<4sIII", data, 0)
    if magic != b"GVR8" or version != 1 or length != 4096:
        raise ValueError("bad save header")
    if crc != zlib.crc32(data[:12]) & 0xFFFFFFFF:
        raise ValueError("bad save header CRC")
    return data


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

    common = [args.exe, "--rom", args.rom, "--game", "--data-dir", data_dir,
              "--save-dir", save_dir]
    inputs = os.path.join(args.root, "port", "tests", "inputs")
    create = subprocess.run(
        common + ["--frames", "700", "--input",
                  os.path.join(inputs, "new_game.frames")],
        capture_output=True, text=True)
    if create.returncode != 0 or "headless boot ok" not in create.stdout:
        return fail("new-game run failed: %s%s" % (create.stdout, create.stderr))

    save_path = os.path.join(save_dir, "glover.sav")
    backup_path = save_path + ".bak"
    if not os.path.isfile(save_path):
        return fail("new-game run did not write glover.sav")
    try:
        read_container(save_path)
    except (OSError, ValueError) as exc:
        return fail("created save invalid: %s" % exc)

    # A normal boot reads the save and refreshes the backup beside it.
    boot = subprocess.run(common + ["--frames", "30"],
                          capture_output=True, text=True)
    if boot.returncode != 0 or "headless boot ok" not in boot.stdout:
        return fail("normal boot failed: %s%s" % (boot.stdout, boot.stderr))
    if not os.path.isfile(backup_path):
        return fail("boot did not create glover.sav.bak")
    try:
        backup = read_container(backup_path)
    except (OSError, ValueError) as exc:
        return fail("backup invalid: %s" % exc)

    # Corrupt the live save's header CRC; the backup must win over zeroes.
    with open(save_path, "r+b") as f:
        f.seek(12)
        byte = f.read(1)
        f.seek(12)
        f.write(bytes([byte[0] ^ 0xFF]))

    recover = subprocess.run(common + ["--frames", "30"],
                             capture_output=True, text=True)
    if recover.returncode != 0 or "headless boot ok" not in recover.stdout:
        return fail("recovery boot failed: %s%s" % (
            recover.stdout, recover.stderr))
    if "restored" not in recover.stderr or ".bak" not in recover.stderr:
        return fail("recovery warning missing: %s" % recover.stderr)
    if not os.path.isfile(backup_path):
        return fail("recovery removed the backup")

    # The backup remains a valid container after recovery.
    try:
        if read_container(backup_path) != backup:
            return fail("backup changed during recovery")
    except (OSError, ValueError) as exc:
        return fail("backup invalid after recovery: %s" % exc)

    print("save recovery: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
