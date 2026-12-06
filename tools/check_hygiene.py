#!/usr/bin/env python3
"""check_hygiene.py - TC-22 key and ROM hygiene check (SallyPort, REQUIREMENTS SR-04).

Fails (exit 1) if a file that git tracks or has staged is:
  - an API key file (*.key.txt), or contains the text of a local key file;
  - an Atari image or ROM by name (extension) or by content (CART, XEX, ATR
    signatures, or the size of an OS, BASIC or cartridge ROM with binary data);
  - byte-identical to a file in the local corpus folder background/ROMs/.

The script prints only file names and reasons. It never prints file contents.

Usage: check_hygiene.py [--root DIR] [--files F ...]
  --files  check these paths instead of `git ls-files` (used by the tests).
"""
import argparse
import hashlib
import os
import subprocess
import sys

IMAGE_EXTENSIONS = {
    ".atr", ".xex", ".cas", ".car", ".rom", ".bin", ".atx", ".pro", ".dcm",
    ".xfd", ".a52", ".5200",
}
# Binary files of these sizes look like Atari OS, BASIC or cartridge ROMs.
ROM_SIZES = {2048, 4096, 8192, 10240, 16384, 32768, 65536, 131072}
CORPUS_DIR = os.path.join("background", "ROMs")
MAX_HASH_BYTES = 64 * 1024 * 1024


def git_files(root):
    """Tracked and staged files (index), relative to root."""
    out = subprocess.run(
        ["git", "ls-files", "-z", "--cached"],
        cwd=root, capture_output=True, check=True,
    ).stdout
    return [p for p in out.decode("utf-8", "surrogateescape").split("\0") if p]


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def corpus_hashes(root):
    """SHA-256 of each file in the local corpus. Empty if the folder is not there (CI)."""
    hashes = set()
    base = os.path.join(root, CORPUS_DIR)
    if not os.path.isdir(base):
        return hashes
    for dirpath, _dirs, names in os.walk(base):
        for name in names:
            path = os.path.join(dirpath, name)
            try:
                if os.path.getsize(path) <= MAX_HASH_BYTES:
                    hashes.add(sha256_file(path))
            except OSError:
                continue
    return hashes


def key_texts(root):
    """Contents of local *.key.txt files (kept in memory only, never printed)."""
    texts = []
    for name in os.listdir(root):
        if name.endswith(".key.txt"):
            try:
                with open(os.path.join(root, name), "rb") as f:
                    t = f.read().strip()
            except OSError:
                continue
            if len(t) >= 16:
                texts.append(t)
    return texts


def looks_binary(data):
    if not data:
        return False
    if b"\0" in data[:4096]:
        return True
    text = sum(1 for b in data[:4096] if b in b"\t\n\r" or 32 <= b < 127)
    return text < 0.85 * min(len(data), 4096)


def image_signature(data):
    """Reason string if the content has an Atari image signature, else None."""
    if len(data) >= 16 and data[:4] == b"CART" and (len(data) - 16) % 1024 == 0:
        return "CART cartridge header"
    if len(data) >= 6 and data[:2] == b"\xff\xff":
        start = data[2] | (data[3] << 8)
        end = data[4] | (data[5] << 8)
        if end >= start:
            return "XEX header ($FFFF)"
    if len(data) >= 16 and data[:2] == b"\x96\x02":
        return "ATR header ($0296)"
    if len(data) in ROM_SIZES and looks_binary(data):
        return "binary file with an Atari ROM size (%d bytes)" % len(data)
    return None


def check(root, files):
    problems = []
    corpus = corpus_hashes(root)
    keys = key_texts(root)
    for rel in files:
        norm = rel.replace("\\", "/")
        name = os.path.basename(norm)
        ext = os.path.splitext(name)[1].lower()
        if name.endswith(".key.txt"):
            problems.append((rel, "API key file"))
            continue
        if norm.startswith("background/ROMs/"):
            problems.append((rel, "file in the corpus folder"))
            continue
        if ext in IMAGE_EXTENSIONS:
            problems.append((rel, "Atari image extension %s" % ext))
            continue
        path = os.path.join(root, rel)
        try:
            size = os.path.getsize(path)
            if size > MAX_HASH_BYTES:
                continue
            with open(path, "rb") as f:
                data = f.read()
        except OSError:
            continue  # deleted in the work tree; git keeps the index copy
        reason = image_signature(data)
        if reason:
            problems.append((rel, reason))
            continue
        if corpus and hashlib.sha256(data).hexdigest() in corpus:
            problems.append((rel, "same bytes as a corpus file"))
            continue
        for k in keys:
            if k in data:
                problems.append((rel, "contains the text of a local key file"))
                break
    return problems


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=".")
    ap.add_argument("--files", nargs="*")
    args = ap.parse_args(argv)
    root = os.path.abspath(args.root)
    files = args.files if args.files is not None else git_files(root)
    problems = check(root, files)
    for rel, reason in problems:
        print("HYGIENE FAIL: %s: %s" % (rel, reason))
    print("hygiene: %d files checked, %d problems" % (len(files), len(problems)))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
