#!/usr/bin/env python3
"""missed_code_check.py - long headless runs of output executables, to find
code that the port tool did not capture (FR-47).

Each executable runs in its --verify mode once for each seed, with seeded
random input. The executable stops with exit code 3 at missed code. No window
opens, and the run does not compare hashes with the development emulator
(the port command does that, TC-04).

The input generator is the same as write_rec() kind 1 in tool/sallyport.c:
the same LCG, 9 joystick values, fire about half of the time, and START at
frames 30-59 and at each 2400 frames (a new game after a game over). The one
difference: a new joystick value each HOLD frames (the tool uses 8), so that
a long run stays below the REC_MAX limit of the executable (8192 entries).
With --hold 8, seed 1 and 18000 frames, the input lines are the same as
random_1.rec of a port. tools/make_recording.py is a different generator
(START only one time), for the reference recordings.

The input has only joystick, fire and START. Code that only a keyboard key
starts does not run.

Usage:
  missed_code_check.py [GAME ...] [--ports DIR] [--frames N] [--seeds S,S,...]
                       [--hold H] [--jobs J] [--work DIR]

GAME is the name of an executable in the ports folder (default: all).
Exit code: 0 if all runs pass, 1 if a run fails, 2 for a usage error.
"""
import argparse
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIRS = [0, 1, 2, 4, 8, 5, 6, 9, 10]
REC_MAX = 8192
# Seeds that the port tool does not use (it uses SEED + i * 7919 for
# i < 8, and SEED + 1000003, with SEED = 1 by default).
DEFAULT_SEEDS = (5000011, 5000012, 5000013)
NAME_RE = re.compile(r"^[A-Za-z0-9_-]+$")
RESULT_RE = re.compile(r"^frames (\d+) all_hash ([0-9a-f]{16}) audio_hash ([0-9a-f]{16})$")


def rec_events(seed, frames, hold):
    """Returns the recording entries (frame, stick, trig, consol)."""
    s = seed & 0xFFFFFFFF
    out = []
    prev = None
    st = tr = 0
    for fr in range(frames):
        co = 1 if (30 <= fr < 60) or (1800 <= fr % 2400 < 1830) else 0
        if fr % hold == 0:
            s = (s * 1664525 + 1013904223) & 0xFFFFFFFF
            st = DIRS[(s >> 8) % 9]
            s = (s * 1664525 + 1013904223) & 0xFFFFFFFF
            tr = (s >> 8) & 1
        cur = st | (tr << 4) | (co << 5)
        if cur != prev:
            out.append((fr, st, tr, co))
        prev = cur
    return out


def write_rec(path, seed, frames, hold):
    ev = rec_events(seed, frames, hold)
    if len(ev) > REC_MAX:
        raise ValueError("%d entries, more than %d: use a larger --hold" % (len(ev), REC_MAX))
    with open(path, "w", newline="\n") as f:
        f.write("# SallyPort input recording (harness/sp_common.h): frame stick0 trig0 consol\n")
        f.write("# made by tools/missed_code_check.py: seeded random input, seed %d, hold %d\n" % (seed, hold))
        for fr, st, tr, co in ev:
            f.write("%d %X %d %X\n" % (fr, st, tr, co))
    return len(ev)


def default_ports():
    name = "ports" if os.name == "nt" else "ports-macos" if sys.platform == "darwin" else "ports-linux"
    return os.path.join(ROOT, "build", name)


def find_games(ports):
    """Returns {name: path} of the executables in the ports folder."""
    games = {}
    for entry in sorted(os.listdir(ports)):
        path = os.path.join(ports, entry)
        if not os.path.isfile(path):
            continue
        if os.name == "nt":
            if not entry.lower().endswith(".exe"):
                continue
            name = entry[:-4]
        else:
            if "." in entry or not os.access(path, os.X_OK):
                continue
            name = entry
        if NAME_RE.match(name):
            games[name] = path
    return games


def classify(rc, output, frames):
    """Returns (ok, text) for one run."""
    lines = [l.strip() for l in output.splitlines() if l.strip()]
    for l in lines:
        if l.startswith("missed code"):
            return False, l
    if rc == 0:
        for l in lines:
            m = RESULT_RE.match(l)
            if m and int(m.group(1)) == frames:
                return True, "pass, all_hash %s audio_hash %s" % (m.group(2), m.group(3))
        return False, "exit code 0 but no result line"
    return False, "exit code %d: %s" % (rc, lines[-1] if lines else "no output")


def run_one(exe, rec, frames):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
    t0 = time.monotonic()
    p = subprocess.run([exe, "--verify", "--frames", str(frames), "--rec", rec],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env,
                       universal_newlines=True)
    ok, text = classify(p.returncode, p.stdout, frames)
    return ok, text, time.monotonic() - t0


def main(argv):
    ap = argparse.ArgumentParser(description="Long headless runs to find missed code.")
    ap.add_argument("games", nargs="*", help="executable names (default: all in the ports folder)")
    ap.add_argument("--ports", default=default_ports(), help="folder of the executables")
    ap.add_argument("--frames", type=int, default=108000, help="frames for each run (108000 = 30 minutes NTSC)")
    ap.add_argument("--seeds", default=",".join(str(s) for s in DEFAULT_SEEDS))
    ap.add_argument("--hold", type=int, default=24, help="frames between two joystick values")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--work", default=os.path.join(ROOT, "build", "missed_code_check"),
                    help="folder for the recordings")
    a = ap.parse_args(argv)

    try:
        seeds = [int(s) for s in a.seeds.split(",") if s.strip()]
    except ValueError:
        print("--seeds: give numbers with commas between them", file=sys.stderr)
        return 2
    if not seeds or a.frames < 1 or a.hold < 1 or a.jobs < 1:
        print("frames, hold, jobs and the seed count must be 1 or more", file=sys.stderr)
        return 2
    if not os.path.isdir(a.ports):
        print("no ports folder %s" % a.ports, file=sys.stderr)
        return 2
    found = find_games(a.ports)
    if a.games:
        bad = [g for g in a.games if not NAME_RE.match(g) or g not in found]
        if bad:
            print("not found in %s: %s" % (a.ports, ", ".join(bad)), file=sys.stderr)
            print("games: %s" % ", ".join(found) if found else "no games", file=sys.stderr)
            return 2
        games = a.games
    else:
        games = list(found)
    if not games:
        print("no executables in %s" % a.ports, file=sys.stderr)
        return 2

    os.makedirs(a.work, exist_ok=True)
    recs = {}
    for s in seeds:
        path = os.path.join(a.work, "seed_%d_hold_%d_frames_%d.rec" % (s, a.hold, a.frames))
        try:
            n = write_rec(path, s, a.frames, a.hold)
        except ValueError as e:
            print("seed %d: %s" % (s, e), file=sys.stderr)
            return 2
        recs[s] = path
        print("recording seed %d: %d entries" % (s, n))

    jobs = [(g, s) for g in games for s in seeds]
    print("%d runs of %d frames, %d at a time" % (len(jobs), a.frames, a.jobs))
    sys.stdout.flush()
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        futs = [pool.submit(run_one, found[g], recs[s], a.frames) for g, s in jobs]
        results = [f.result() for f in futs]

    fails = 0
    width = max(len(g) for g in games)
    for (g, s), (ok, text, secs) in zip(jobs, results):
        print("%-*s  seed %-8d %5.0f s  %s" % (width, g, s, secs, text))
        fails += 0 if ok else 1
    print("missed-code check: %d of %d runs pass" % (len(jobs) - fails, len(jobs)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
