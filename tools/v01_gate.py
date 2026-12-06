#!/usr/bin/env python3
"""v01_gate.py - runs the v0.1 gate measurements on the MVP reference
cartridges (REQUIREMENTS 11.1): TC-01 (two runs of sp_run give the same
hashes), TC-10 (sp_run speed, optimized build) and TC-03 (sp_oracle against
libatari800). It prints one result line for each cartridge and test.

The cartridge images stay on this computer (CLAUDE.md ROM hygiene). The
output has file names and numbers only.

Usage: v01_gate.py --build DIR --os FILE --roms DIR [--frames N] [--only NAME]
"""
import argparse
import os
import re
import statistics
import subprocess
import sys

REFERENCE = [
    ("asteroids", "Asteroids (1981)(Atari).bin"),
    ("galaxian", "Galaxian (1982)(Atari).bin"),
    ("gridrunner", "Gridrunner (1983)(Human Engineered).bin"),
    ("anteater", "Ant-Eater (1982)(Romox).bin"),
    ("defender", "Defender (1982)(Atari).bin"),
]
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    return p.returncode, p.stdout


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    ap.add_argument("--os", required=True)
    ap.add_argument("--roms", required=True)
    ap.add_argument("--frames", type=int, default=18000)
    ap.add_argument("--only")
    a = ap.parse_args(argv)
    exe = ".exe" if os.name == "nt" else ""
    sp_run = os.path.join(a.build, "harness", "sp_run" + exe)
    sp_oracle = os.path.join(a.build, "harness", "oracle", "sp_oracle" + exe)
    speeds = []
    fails = 0
    for name, fname in REFERENCE:
        if a.only and a.only != name:
            continue
        cart = os.path.join(a.roms, fname)
        rec = os.path.join(ROOT, "tests", "recordings", name + ".rec")
        if not os.path.isfile(cart):
            print("%s: cartridge image not found, skipped" % name)
            continue
        base = [sp_run, "--os", a.os, "--cart", cart, "--frames", str(a.frames), "--rec", rec]
        r1, o1 = run(base)
        r2, o2 = run(base)
        h1 = re.search(r"all_hash (\w+) audio_hash (\w+)", o1)
        h2 = re.search(r"all_hash (\w+) audio_hash (\w+)", o2)
        same = r1 == 0 and r2 == 0 and h1 and h2 and h1.groups() == h2.groups()
        sp = re.search(r"speed ([\d.]+) x", o1)
        if sp:
            speeds.append(float(sp.group(1)))
        print("%s TC-01 %s frames %d hashes %s" % (name, "same" if same else "DIFFERENT", a.frames,
                                                   " ".join(h1.groups()) if h1 else "none"))
        print("%s TC-10 speed %s x NTSC" % (name, sp.group(1) if sp else "none"))
        if not same:
            fails += 1
        if os.path.isfile(sp_oracle):
            r3, o3 = run([sp_oracle, "--os", a.os, "--cart", cart, "--frames", str(a.frames), "--rec", rec, "--ram", "0"])
            m = re.search(r"frames that differ (\d+) \(first (\d+)\)", o3)
            first = re.search(r"first frame difference: (.*)", o3)
            rq = re.search(r"RANDOM reads: (.*)", o3)
            print("%s TC-03 frames %d differ %s first %s%s%s" % (
                name, a.frames, m.group(1) if m else "?", m.group(2) if m else "?",
                (" (" + first.group(1) + ")") if first else "", (" RANDOM " + rq.group(1)) if rq else ""))
        else:
            print("%s TC-03 sp_oracle not built" % name)
    if speeds:
        print("TC-10 median %.2f x NTSC (target 20)" % statistics.median(speeds))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
