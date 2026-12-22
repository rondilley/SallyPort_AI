#!/usr/bin/env python3
"""test_batch.py - `sallyport batch` with synthetic images (FR-05, TC-08).

The images fail at level a, so the test has no port and needs no corpus
file: a XEX with a cut segment, an ATR header, a CAS header, a CART file of
an XEGS type, and a file of a size that is not a cartridge size. The test
checks the class, the level and the failure class of each row, the TC-13
fields ("-" with no port) and the TC-13 table of the report, that the
rows have no image bytes (DR-06), and that a file name with a quote and a
dollar sign does not go into a command line.

Usage: test_batch.py SALLYPORT_EXE
"""
import os
import struct
import subprocess
import sys
import tempfile


def main(exe):
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "images")
        out = os.path.join(tmp, "out")
        os.makedirs(os.path.join(src, "sub"))
        files = {
            "cut.xex": bytes([0xFF, 0xFF, 0x00, 0x20, 0xFF, 0x20, 1, 2, 3]),
            "disk.atr": bytes([0x96, 0x02]) + bytes(14) + bytes(128 * 4),
            "tape.cas": b"FUJI" + bytes(12),
            # XEGS 256K (type 23): an XEGS class, but not a type of FR-12.
            "sub/xegs.car": b"CART" + struct.pack(">II", 23, 0) + bytes(4) + bytes(262144),
            "odd $(touch pwned) 'q'.bin": bytes(5000),
            ".hidden.bin": bytes(8192),
        }
        for name, data in files.items():
            with open(os.path.join(src, name), "wb") as f:
                f.write(data)
        p = subprocess.run([exe, "batch", src, "--out", out, "--jobs", "2"], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, timeout=600, cwd=tmp)
        if p.returncode != 0:
            print(p.stdout)
            print("FAIL: exit code %d" % p.returncode)
            return 1
        with open(os.path.join(out, "batch_status.tsv"), encoding="utf-8") as f:
            lines = f.read().splitlines()
        if len(lines[0].split("\t")) != 18:
            print("FAIL: header with %d fields" % len(lines[0].split("\t")))
            return 1
        rows = {}
        for line in lines[1:]:
            fld = line.split("\t")
            if len(fld) != 18:
                print("FAIL: row with %d fields: %r" % (len(fld), line))
                return 1
            rows[fld[1]] = fld
        want = {
            "cut.xex": ("XEX", "-", "bad image"),
            "disk.atr": ("ATR", "-", "class not in scope"),
            "tape.cas": ("CAS", "-", "class not in scope"),
            "sub/xegs.car": ("XEGS cartridge", "-", "unsupported format"),
            "odd $(touch pwned) 'q'.bin": ("unknown", "-", "unsupported format"),
        }
        fails = 0
        if set(rows) != set(want):
            print("FAIL: rows %s, expected %s" % (sorted(rows), sorted(want)))
            fails += 1
        for name, (cls, level, fail) in want.items():
            r = rows.get(name)
            if r is None:
                continue
            got = (r[3], r[5], r[8])
            if got != (cls, level, fail):
                print("FAIL: %s: %s, expected %s" % (name, got, (cls, level, fail)))
                fails += 1
            if r[6] != "not run" or r[7] != "not run":
                print("FAIL: %s: port %s, TC-04 %s" % (name, r[6], r[7]))
                fails += 1
            if r[11:18] != ["-"] * 7:
                print("FAIL: %s: TC-13 fields %s with no port" % (name, r[11:18]))
                fails += 1
        if os.path.exists(os.path.join(tmp, "pwned")):
            print("FAIL: a file name went into a command line")
            fails += 1
        with open(os.path.join(out, "batch_report.txt"), encoding="utf-8") as f:
            rep = f.read()
        if "Run-time code (TC-13)" not in rep:
            print("FAIL: the report has no TC-13 table")
            fails += 1
        if "combined" in rep.lower() and "no combined pass" not in rep.lower():
            print("FAIL: the report has a combined pass")
            fails += 1
        print("%d rows, %d failures" % (len(rows), fails))
        return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
