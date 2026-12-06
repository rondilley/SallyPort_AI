"""Scan an Atari 8-bit image corpus and report format statistics.

Read-only. Detects each format from file content first (REQUIREMENTS FR-02),
and uses the file extension only to tell raw cartridge dumps from unknown data.
Prints a summary to stdout and optionally writes JSON.
"""
import argparse
import collections
import json
import os
import re
import struct
import sys

MAX_FILE = 16 * 1024 * 1024  # largest image the scanner reads (bytes)

CART_TYPES = {1: "std8k", 2: "std16k", 3: "oss034m", 8: "williams64", 9: "express64",
              10: "diamond64", 11: "sdx64", 12: "xegs32", 13: "xegs64", 14: "xegs128",
              15: "oss_m091", 21: "right8k", 22: "williams32", 23: "xegs256",
              33: "swxegs32", 34: "swxegs64", 35: "swxegs128", 39: "phoenix8",
              40: "blizzard16", 41: "atarimax128", 42: "atarimax1m", 43: "sdx128"}

ATR_KINDS = {92160: "SD90K", 133120: "ED130K", 183936: "DD180K", 184320: "DD180K"}

TAG_RE = re.compile(r"\[([^\]]+)\]|\(([^)]+)\)")
SQ_RE = re.compile(r"\[[^\]]*\]")
MEDIA_RE = re.compile(r"\((side|disk)[^)]*\)", re.I)


def title_key(name):
    """Unique-title key: file name without extension, square-bracket tags
    (alternates, cracks, hacks, trainers, bad dumps) and side or disk tags."""
    base = name.rsplit(".", 1)[0]
    base = SQ_RE.sub("", base)
    base = MEDIA_RE.sub("", base)
    return re.sub(r"\s+", " ", base).strip().lower()


def detect(data, ext):
    """Return the format name from the content, then from the extension."""
    if data[:4] == b"CART" and len(data) >= 16:
        return "cart"
    if data[:2] == b"\x96\x02" and len(data) >= 16:
        return "atr"
    if data[:4] == b"FUJI":
        return "cas"
    if data[:2] == b"\xff\xff" and len(data) >= 6:
        return "xex"
    if ext in ("bin", "car") and len(data) in (2048, 4096, 8192, 16384, 32768,
                                                      65536, 131072, 262144, 524288, 1048576):
        return "rawcart"
    return "unknown"


def scan_cart(data):
    t = struct.unpack(">I", data[4:8])[0]
    return {"kind": "cart:" + CART_TYPES.get(t, "type%d" % t), "carttype": t}


def scan_xex(data):
    """Walk the segment list. Truncation marks the file bad. 1 to 3 bytes after
    the last full segment are a warning only (the DOS loader stops at end of file)."""
    segs, i, init, run = 0, 0, False, False
    n = len(data)
    while i < n:
        if i + 2 <= n and data[i:i + 2] == b"\xff\xff":
            i += 2
        if i + 4 > n:
            # 1 to 3 bytes after the last full segment: the DOS loader stops at
            # end of file and runs the program, so this is a warning only.
            if segs > 0 and n - i < 4:
                return {"segs": segs, "init": init, "run": run, "bad": False, "warn": "trailing bytes"}
            return {"segs": segs, "init": init, "run": run, "bad": True, "why": "truncated header"}
        s, e = struct.unpack("<HH", data[i:i + 4])
        i += 4
        if e < s:
            return {"segs": segs, "init": init, "run": run, "bad": True, "why": "end before start"}
        if i + (e - s + 1) > n:
            return {"segs": segs, "init": init, "run": run, "bad": True, "why": "truncated segment"}
        if s <= 0x2E0 <= e:
            run = True
        if s <= 0x2E2 <= e:
            init = True
        i += e - s + 1
        segs += 1
    return {"segs": segs, "init": init, "run": run, "bad": False}


def scan_atr(data):
    paras = data[2] | (data[3] << 8) | (data[6] << 16) | (data[7] << 24)
    secsize = data[4] | (data[5] << 8)
    size = paras * 16
    body = len(data) - 16
    rec = {"secsize": secsize, "declared": size, "body": body,
           "kind": ATR_KINDS.get(size, "other"), "bad": False}
    if secsize not in (128, 256, 512):
        rec["bad"], rec["why"] = True, "sector size"
        return rec
    # k-file images are often shorter than declared; a longer body is suspect.
    rec["short"] = body < size
    if body > size:
        rec["bad"], rec["why"] = True, "body longer than declared"
    boot = data[16:16 + 128]
    rec["bootsecs"] = boot[1] if len(boot) > 1 else 0
    dos = False
    if secsize == 128:
        off = 16 + 360 * 128
        if off + 16 <= len(data):
            dos = data[off] in (0x42, 0x46, 0x62, 0x03)
    rec["dos_dir"] = dos
    return rec


def name_tags(name):
    """Return the lower-case bracket and parenthesis tags of a TOSEC-style name."""
    out = []
    for sq, par in TAG_RE.findall(name):
        out.append((sq or par).strip().lower())
    return out


def classify_tags(tags):
    flags = set()
    for t in tags:
        if t == "basic":
            flags.add("basic")
        elif t == "osb":
            flags.add("osb")
        elif t == "osa":
            flags.add("osa")
        elif t in ("xe", "130xe", "xl"):
            flags.add("xl_xe")
        elif t == "pal":
            flags.add("pal")
        elif t == "k-file":
            flags.add("k-file")
        elif t == "lightgun":
            flags.add("lightgun")
        elif t.startswith("side") or t.startswith("disk "):
            flags.add("multi_media")
        elif re.fullmatch(r"b\d*", t):
            flags.add("bad_dump")
        elif re.fullmatch(r"a\d*", t):
            flags.add("alternate")
        elif t.startswith("cr "):
            flags.add("cracked")
        elif re.fullmatch(r"h\d*( .*)?", t):
            flags.add("hacked")
        elif re.fullmatch(r"t\d*( .*)?", t):
            flags.add("trained")
        elif re.fullmatch(r"m\d*( .*)?", t):
            flags.add("modified")
    return flags


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("root")
    ap.add_argument("--json")
    a = ap.parse_args()
    stats, flags, mismatch = collections.Counter(), collections.Counter(), collections.Counter()
    out = []
    for dp, _, fs in os.walk(a.root):
        for f in fs:
            if f.startswith("._") or f == ".DS_Store":
                continue
            p = os.path.join(dp, f)
            ext = f.rsplit(".", 1)[-1].lower() if "." in f else ""
            try:
                if os.path.getsize(p) > MAX_FILE:
                    print("WARNING skip large file", p, file=sys.stderr)
                    continue
                with open(p, "rb") as fh:
                    data = fh.read()
            except OSError as e:
                print("ERROR read", p, e, file=sys.stderr)
                continue
            fmt = detect(data, ext)
            rec = {"file": os.path.relpath(p, a.root), "ext": ext, "size": len(data), "format": fmt}
            if fmt == "cart":
                rec.update(scan_cart(data))
            elif fmt == "rawcart":
                rec["kind"] = "cart:raw%dk" % (len(data) // 1024)
            elif fmt == "xex":
                rec.update(scan_xex(data))
                rec["kind"] = "xex:bad" if rec["bad"] else "xex:ok"
            elif fmt == "atr":
                rec.update(scan_atr(data))
                rec["kind"] = "atr:bad" if rec["bad"] else "atr:%s:%s" % (
                    rec["kind"], "dos" if rec["dos_dir"] else "boot")
            elif fmt == "cas":
                rec["kind"] = "cas:fuji"
            else:
                rec["kind"] = "unknown:" + ext
            expected = {"atr": "atr", "xex": "xex", "cas": "cas", "bin": "cart", "car": "cart"}.get(ext)
            got = "cart" if fmt in ("cart", "rawcart") else fmt
            if expected and expected != got:
                mismatch["%s file detected as %s" % (ext, fmt)] += 1
            rec["flags"] = sorted(classify_tags(name_tags(f)))
            rec["title"] = title_key(f)
            for fl in rec["flags"]:
                flags[fl] += 1
            stats[rec["kind"]] += 1
            out.append(rec)
    print("== kinds ==")
    for k, v in sorted(stats.items(), key=lambda x: -x[1]):
        print("%6d %s" % (v, k))
    print("== extension does not agree with content ==")
    for k, v in mismatch.most_common():
        print("%6d %s" % (v, k))
    print("== name flags ==")
    for k, v in flags.most_common():
        print("%6d %s" % (v, k))
    titles = collections.defaultdict(set)
    for r in out:
        titles[r["format"]].add(r["title"])
    alltitles = set().union(*titles.values()) if titles else set()
    print("== unique titles (title_key rules) ==")
    for k in sorted(titles):
        print("%6d %s" % (len(titles[k]), k))
    print("%6d all formats" % len(alltitles))
    print("%6d xex titles that also exist as atr" % len(titles.get("xex", set()) & titles.get("atr", set())))
    if a.json:
        with open(a.json, "w") as fh:
            json.dump(out, fh, indent=0)


if __name__ == "__main__":
    main()
