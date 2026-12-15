#!/usr/bin/env python3
"""altirra_compare.py - compares the SallyPort core with the Altirra oracle,
frame by frame, on the MVP reference cartridges (TC-03 arbiter). Windows only.

For each cartridge:
1. Altirra (built by tools/altirra_build.py) runs the cartridge with the
   input record and the .sp_run command. It writes 240 row hashes for each
   frame and a RANDOM log. The Altirra window opens minimized and without
   focus, and closes by itself at the end of the run. Do not close it.
2. sp_rows runs the core with the same OS, cartridge and input record, and
   takes each RANDOM value from the Altirra log.
3. The tool compares the row hashes over the TC-03 window (frame buffer
   columns 24-359). The raw frame index of Altirra is the core frame index
   plus 1.

Both sides use the AltirraOS 800 kernel from the Altirra build, because
Altirra runs its own kernel in this mode. With --xl (XL/XE 64K model,
FR-25b), both sides use the AltirraOS XL kernel of the Altirra build
(kernelxl.rom), with no BASIC.

The cartridge images stay on this computer. The output has file names and
numbers only.

With --xex (v0.3 P7), the tool compares the 5 MVP XEX titles. Both sides
load the XEX with the loader trap of the ports (runtime/sp_xex.c): sp_rows
directly, and Altirra through CPU hooks at the same instruction boundary
(harness/altirra/sp_hook.inc, SP_XEX and SP_XEX_TABLE). Altirra runs with
no cartridge and no disk. --roms is then the XEX folder of the corpus.

With --smc (v0.4), the tool compares the XEX titles with run-time code of
the v0.4 set in place of the 5 MVP XEX titles. --xl selects the titles that
the machine probe gives the XL; without --xl, the titles on the 800.

Usage: altirra_compare.py --build DIR --roms DIR [--frames N] [--only NAME]
                          [--altirra DIR] [--timeout S] [--xl] [--xex] [--smc]
Exit code: 0 if no frame differs, 1 if a frame differs or a run fails.
"""
import argparse
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from v01_gate import REFERENCE  # noqa: E402

sys.stdout.reconfigure(line_buffering=True)

ROW_COUNT = 240
MAPPER = {8192: 1, 16384: 2}  # Altirra /cartmapper: 8K and 16K standard

# The 5 MVP XEX titles (owner decisions, background/scope_decision.md), in
# the XEX folder of the corpus, and their recordings in tests/recordings/.
XEX_REFERENCE = [
    ("joust", "J/Joust (1983)(Atari).xex"),
    ("mspacman", "M/Ms. Pac-Man (1983)(Atari).xex"),
    ("starraiders", "S/Star Raiders (1979)(Atari).xex"),
    ("missilecommand", "M/Missile Command (1981)(Atari).xex"),
    ("boulderdash", "B/Boulder Dash (1984)(First Star Software).xex"),
]

# The v0.4 XEX titles with run-time code (code variants or code written after
# execution, TC-13), with the machine of the probe.
XEX_SMC_800 = [
    ("brucelee", "B/Bruce Lee (1984)(Datasoft).xex"),
    ("choplifter", "C/Choplifter (1982)(Broderbund).xex"),
    ("superzaxxon", "S/Super Zaxxon (1984)(Datasoft).xex"),
    ("miner2049er", "M/Miner 2049er (1982)(Big Five).xex"),
]
XEX_SMC_XL = [
    ("mercenary", "M/Mercenary - Escape From Targ (1985)(Novagen).xex"),
    ("spyvsspy", "S/Spy Vs Spy (1984)(First Star).xex"),
    ("zybex", "Z/Zybex (1988)(Zeppelin).xex"),
]


def load_rows(path):
    """Returns (header line, list of frames, each a tuple of 240 row hashes)."""
    with open(path, "rb") as f:
        head = f.readline().decode("ascii", "replace").strip()
        data = f.read()
    n = len(data) // (ROW_COUNT * 4)
    rows = struct.unpack("<%dI" % (n * ROW_COUNT), data[: n * ROW_COUNT * 4])
    return head, [rows[i * ROW_COUNT:(i + 1) * ROW_COUNT] for i in range(n)]


def compare(core, alt, offset=1):
    """Returns (frames compared, list of differing core frames)."""
    total = min(len(core), len(alt) - offset)
    diff = [f for f in range(total) if core[f] != alt[f + offset]]
    return total, diff


def runs(frames):
    out = []
    for f in frames:
        if out and f == out[-1][1] + 1:
            out[-1][1] = f
        else:
            out.append([f, f])
    return out


def run_altirra(exe, cart, mapper, rec, out, rnd_log, frames, timeout, xl=False, xex=None):
    """xex: None for a cartridge, else (xex file, segment table) for SP_XEX."""
    for p in (cart, rec, out):
        if '"' in p:
            raise ValueError("path with a quote character: " + p)
    if os.path.exists(out):
        os.remove(out)
    # Numbers in the Altirra debugger are hexadecimal.
    dbg = ".sp_run %s %s $%X" % (rec.replace("\\", "/"), out.replace("\\", "/"), frames)
    # /kernel:lle is the AltirraOS for the 800. The XL needs /kernel:llexl,
    # else Altirra runs the 800 kernel on the XL hardware (src/Altirra/source/
    # main.cpp, the "kernel" switch).
    hw = ("/hardware:800xl /memsize:64K /kernel:llexl" if xl
          else "/hardware:800 /memsize:48K /kernel:lle")
    media = "" if xex else '/cartmapper:%d /cart:"%s" ' % (mapper, cart)
    cmdline = ('"%s" /portabletemp /skipsetup /debug /autotest %s /ntsc '
               '/nobasic /nocheats %s/debugcmd:"%s"'
               % (exe, hw, media, dbg))
    env = dict(os.environ, SP_RND_LOG=rnd_log)
    if xex:
        env["SP_XEX"] = xex[0]
        env["SP_XEX_TABLE"] = xex[1]
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7  # SW_SHOWMINNOACTIVE: minimized, no focus
    try:
        subprocess.run(cmdline, timeout=timeout, startupinfo=si, env=env)
    except subprocess.TimeoutExpired:
        subprocess.run(["taskkill", "/IM", "Altirra64.exe", "/F"], capture_output=True)
        return "timeout"
    if not os.path.exists(out):
        return "no output (window closed?)"
    with open(out, "rb") as f:
        head = f.readline().decode("ascii", "replace").split()
    if len(head) != 4 or head[0] != "SPALT1" or head[3] != "ok":
        return "bad output: " + " ".join(head)
    return None


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True, help="CMake build folder with harness/sp_rows")
    ap.add_argument("--roms", required=True)
    ap.add_argument("--frames", type=int, default=18000)
    ap.add_argument("--only")
    ap.add_argument("--altirra", default=os.path.join(ROOT, "third_party", "cache", "altirra-4.40-sp"))
    ap.add_argument("--timeout", type=float, default=900.0, help="seconds for one Altirra run")
    ap.add_argument("--xl", action="store_true", help="XL/XE 64K model with the AltirraOS XL kernel")
    ap.add_argument("--xex", action="store_true", help="the 5 MVP XEX titles (--roms: the XEX folder)")
    ap.add_argument("--smc", action="store_true", help="the v0.4 XEX titles with run-time code (implies --xex)")
    a = ap.parse_args(argv)
    if a.smc:
        a.xex = True
    if os.name != "nt":
        print("altirra_compare: Windows only", file=sys.stderr)
        return 2

    exe = os.path.join(a.altirra, "out", "ReleaseAMD64", "Altirra64.exe")
    kernel = os.path.join(a.altirra, "out", "Release", "kernelxl.rom" if a.xl else "kernel.rom")
    sp_rows = os.path.join(a.build, "harness", "sp_rows.exe")
    for p in (exe, kernel, sp_rows):
        if not os.path.isfile(p):
            print("altirra_compare: not found: %s (run tools/altirra_build.py and the CMake build)" % p,
                  file=sys.stderr)
            return 2
    work = os.path.abspath(os.path.join(a.build, "altirra_compare" + ("_xl" if a.xl else "") + ("_xex" if a.xex else "") + ("_smc" if a.smc else "")))
    os.makedirs(work, exist_ok=True)

    fails = 0
    titles = (XEX_SMC_XL if a.xl else XEX_SMC_800) if a.smc else XEX_REFERENCE if a.xex else REFERENCE
    for name, fname in titles:
        if a.only and a.only != name:
            continue
        cart = os.path.abspath(os.path.join(a.roms, fname))
        if not os.path.isfile(cart):
            print("%s: image not found, skipped" % name)
            continue
        mapper = 0 if a.xex else MAPPER.get(os.path.getsize(cart))
        if mapper is None:
            print("%s: cartridge size %d not supported, skipped" % (name, os.path.getsize(cart)))
            continue
        rec = os.path.join(ROOT, "tests", "recordings", name + ".rec")
        alt_out = os.path.join(work, name + ".alt")
        core_out = os.path.join(work, name + ".core")
        rnd_log = os.path.join(work, name + ".rnd")

        xex = None
        if a.xex:
            table = os.path.join(work, name + ".seg")
            p = subprocess.run([sp_rows, "--xex", cart, "--seg-out", table],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if p.returncode != 0:
                print("%s: segment table failed: %s" % (name, p.stdout.strip()))
                fails += 1
                continue
            xex = (cart, table)
        err = run_altirra(exe, cart, mapper, rec, alt_out, rnd_log, a.frames + 1, a.timeout, a.xl, xex)
        if err:
            print("%s: Altirra run failed: %s" % (name, err))
            fails += 1
            continue
        p = subprocess.run([sp_rows, "--os", kernel, "--xex" if a.xex else "--cart", cart, "--rec", rec,
                            "--frames", str(a.frames),
                            "--out", core_out, "--rnd-feed", rnd_log] + (["--xl"] if a.xl else []),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if p.returncode != 0:
            print("%s: sp_rows failed: %s" % (name, p.stdout.strip()))
            fails += 1
            continue
        feed = p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ""
        _, core = load_rows(core_out)
        _, alt = load_rows(alt_out)
        total, diff = compare(core, alt)
        if total < a.frames:
            print("%s: only %d frames to compare" % (name, total))
            fails += 1
            continue
        line = "%s: %d of %d frames differ (%s)" % (name, len(diff), total, feed)
        if diff:
            fails += 1
            line += ", first frame %d, runs %s" % (diff[0], runs(diff)[:8])
        print(line)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
