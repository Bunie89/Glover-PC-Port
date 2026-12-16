#!/usr/bin/env python3
"""Cross-check the native port's per-bank asset counts against gloverassets.

Runs the port executable with --check-assets --verbose and independently
parses the same ROM in Python, comparing every texture and object bank's
entry/node/animation counts.  This catches a native parser drifting from the
reference format code even when the aggregate totals still happen to match.
"""
import argparse
import pathlib
import re
import struct
import subprocess
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", required=True)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--root", default=str(pathlib.Path(__file__).resolve().parents[2]))
    args = ap.parse_args()
    root = pathlib.Path(args.root).resolve()
    sys.path.insert(0, str(root / "tools" / "gloverassets"))
    from gloverassets import archive, fla2, model, texture

    rom = pathlib.Path(args.rom).read_bytes()
    try:
        proc = subprocess.run(
            [args.exe, "--rom", args.rom, "--check-assets", "--verbose"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=False)
    except OSError as exc:
        print("parity: cannot run %s: %s" % (args.exe, exc), file=sys.stderr)
        return 1
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        print("parity: port asset check exited %d" % proc.returncode, file=sys.stderr)
        return 1

    got_tex = {}
    got_obj = {}
    for line in proc.stdout.splitlines():
        m = re.match(r"\s+texture bank (\S+)\s+id=(-?\d+)\s+(\d+) textures", line)
        if m:
            got_tex[m.group(1)] = int(m.group(3))
            continue
        m = re.match(
            r"\s+object bank\s+(\S+)\s+id=(-?\d+)\s+(\d+) objects,\s+(\d+) nodes,\s+(\d+) anims",
            line)
        if m:
            got_obj[m.group(1)] = (int(m.group(3)), int(m.group(4)), int(m.group(5)))

    want_tex = {}
    want_obj = {}
    for entry in archive.plan():
        blob = rom[entry["start"]:entry["end"]]
        if entry["storage"] != "fla2":
            continue
        data, _ = fla2.decompress(blob)
        name = entry["name"]
        if entry["kind"] == "texbank":
            want_tex[name] = len(texture.parse_bank(data))
        elif entry["kind"] == "objbank":
            objs = model.parse_bank(data)
            seen = set()
            anims = set()

            def walk(node):
                if node.offset in seen:
                    return
                seen.add(node.offset)
                for child in node.children:
                    walk(child)

            for obj in objs:
                walk(obj.root)
                anims.add(struct.unpack_from(">I", data, obj.offset + 0x18)[0])
            want_obj[name] = (len(objs), len(seen), len(anims))

    bad = 0
    if got_tex != want_tex:
        for name in sorted(set(got_tex) | set(want_tex)):
            if got_tex.get(name) != want_tex.get(name):
                print("texture bank %s: port=%r python=%r" %
                      (name, got_tex.get(name), want_tex.get(name)))
                bad += 1
    if got_obj != want_obj:
        for name in sorted(set(got_obj) | set(want_obj)):
            if got_obj.get(name) != want_obj.get(name):
                print("object bank %s: port=%r python=%r" %
                      (name, got_obj.get(name), want_obj.get(name)))
                bad += 1
    if bad:
        print("parity: %d per-bank mismatch(es)" % bad, file=sys.stderr)
        return 1
    print("parity OK: %d texture banks and %d object banks match gloverassets" %
          (len(want_tex), len(want_obj)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
