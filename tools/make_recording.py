#!/usr/bin/env python3
"""make_recording.py - writes a scripted input recording (DR-02 format of
harness/sp_common.h) for an oracle or determinism run.

The script holds START for 30 frames, then changes the joystick and the trigger at
pseudo-random frames (xorshift32, fixed seed). The same arguments give the
same file. This is a synthetic session, not an owner play session.

Usage: make_recording.py --frames N --seed S --out FILE [--start-frame F]
"""
import argparse
import sys

STICKS = [0x0, 0x1, 0x2, 0x4, 0x8, 0x5, 0x9, 0x6, 0xA]  # bit 0 up, 1 down, 2 left, 3 right


def xorshift(state):
    state ^= (state << 13) & 0xFFFFFFFF
    state ^= state >> 17
    state ^= (state << 5) & 0xFFFFFFFF
    return state & 0xFFFFFFFF


START_HOLD = 30


def events(frames, seed, start_frame):
    """Yields (frame, stick, trig, consol) in frame order."""
    s = seed or 1
    yield (0, 0, 0, 0)
    yield (start_frame, 0, 0, 1)        # START down
    # Hold START for 30 frames. Asteroids reads START only after about 9
    # frames; a 6-frame press did not start its game (2026-12-06).
    yield (start_frame + START_HOLD, 0, 0, 0)    # START up
    f = start_frame + 60
    while f < frames:
        s = xorshift(s)
        stick = STICKS[s % len(STICKS)]
        s = xorshift(s)
        trig = 1 if s % 3 == 0 else 0
        yield (f, stick, trig, 0)
        s = xorshift(s)
        f += 8 + s % 83


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, required=True)
    ap.add_argument("--seed", type=int, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--start-frame", type=int, default=150)
    a = ap.parse_args(argv)
    if a.frames < 1 or a.start_frame < 1:
        print("frames and start frame must be 1 or more", file=sys.stderr)
        return 2
    with open(a.out, "w", newline="\n") as f:
        f.write("# SallyPort input recording (harness/sp_common.h): frame stick0 trig0 consol\n")
        f.write("# made by tools/make_recording.py --frames %d --seed %d --start-frame %d\n"
                % (a.frames, a.seed, a.start_frame))
        n = 0
        for fr, st, tr, co in events(a.frames, a.seed, a.start_frame):
            f.write("%d %X %d %X\n" % (fr, st, tr, co))
            n += 1
    print("%s: %d events" % (a.out, n))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
