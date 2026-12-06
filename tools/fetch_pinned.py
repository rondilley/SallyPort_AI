#!/usr/bin/env python3
"""fetch_pinned.py - download one pinned item from third_party/manifest.toml (SR-08).

Downloads the URL of the entry into third_party/cache/, checks the SHA-256,
and extracts .zip and .tar.xz archives. A file that is already there with the
correct hash is not downloaded again. A hash difference deletes the file and
fails (exit 1).

Usage: fetch_pinned.py ENTRY        for example: zig.linux_x86_64
Prints the folder of the extracted archive (or the file path) on the last line.
"""
import hashlib
import os
import sys
import tarfile
import tomllib
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(ROOT, "third_party", "cache")


def entry(manifest, dotted):
    node = manifest
    for part in dotted.split("."):
        if not isinstance(node, dict) or part not in node:
            raise KeyError(dotted)
        node = node[part]
    if "url" not in node or "sha256" not in node:
        raise KeyError(dotted + " has no url and sha256")
    return node


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def safe_extract(archive, dest):
    """Extract with a check that no member goes outside dest."""
    dest_abs = os.path.abspath(dest)
    if archive.endswith(".zip"):
        with zipfile.ZipFile(archive) as z:
            for name in z.namelist():
                target = os.path.abspath(os.path.join(dest, name))
                if not target.startswith(dest_abs + os.sep):
                    raise ValueError("unsafe path in archive: " + name)
            z.extractall(dest)
            top = z.namelist()[0].split("/")[0]
    else:
        with tarfile.open(archive) as t:
            t.extractall(dest, filter="data")
            top = t.getnames()[0].split("/")[0]
    return os.path.join(dest, top)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    with open(os.path.join(ROOT, "third_party", "manifest.toml"), "rb") as f:
        manifest = tomllib.load(f)
    e = entry(manifest, argv[0])
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, e["url"].rsplit("/", 1)[1])
    if not (os.path.exists(path) and sha256_file(path) == e["sha256"]):
        print("download " + e["url"])
        with urllib.request.urlopen(e["url"], timeout=300) as r, open(path, "wb") as out:
            while True:
                chunk = r.read(1 << 20)
                if not chunk:
                    break
                out.write(chunk)
        got = sha256_file(path)
        if got != e["sha256"]:
            os.remove(path)
            print("SHA-256 FAIL for %s: got %s, manifest %s" % (argv[0], got, e["sha256"]), file=sys.stderr)
            return 1
    print("sha256 ok " + e["sha256"])
    if path.endswith((".zip", ".tar.xz", ".tar.gz", ".tgz")):
        print(safe_extract(path, CACHE))
    else:
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
