#!/usr/bin/env python3
"""extract_roms.py - make the pinned AltirraOS and Altirra BASIC images (IR-05).

Reads the C arrays in third_party/cache/atari800-7.2.1/src/roms/ (get the
source with fetch_pinned.py atari800) and writes the images into
third_party/cache/roms_from_atari800/. Each image must have the size and the
SHA-256 of its [rom.*] entry in third_party/manifest.toml. If not, the script
does not write it and fails (exit 1).

Usage: extract_roms.py
"""
import hashlib
import os
import re
import sys
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(ROOT, "third_party", "cache")
SRC = os.path.join(CACHE, "atari800-7.2.1", "src", "roms")
DEST = os.path.join(CACHE, "roms_from_atari800")


def array_bytes(text):
    """The bytes of the one initialized C array in text."""
    m = re.search(r"\]\s*=\s*\{(.*?)\}", text, re.DOTALL)
    if m is None:
        raise ValueError("no array")
    body = re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(1), flags=re.DOTALL)
    return bytes(int(v, 0) for v in body.replace(",", " ").split())


def main():
    with open(os.path.join(ROOT, "third_party", "manifest.toml"), "rb") as f:
        roms = tomllib.load(f)["rom"]
    os.makedirs(DEST, exist_ok=True)
    fails = 0
    for name, e in roms.items():
        try:
            with open(os.path.join(SRC, name + ".c"), encoding="latin-1") as f:
                data = array_bytes(f.read())
        except (OSError, ValueError) as err:
            print("%s: %s" % (name, err), file=sys.stderr)
            fails += 1
            continue
        if len(data) != e["size"] or hashlib.sha256(data).hexdigest() != e["sha256"]:
            print("%s: the size or the SHA-256 is not the manifest value" % name, file=sys.stderr)
            fails += 1
            continue
        path = os.path.join(DEST, name + ".rom")
        with open(path, "wb") as f:
            f.write(data)
        print("sha256 ok " + path)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
