#!/usr/bin/env python3
"""make_recording.py - writes a scripted input recording (DR-02 format of
harness/sp_common.h) for an oracle or determinism run.

The script holds START for 30 frames, then changes the joystick and the trigger at
pseudo-random frames (xorshift32, fixed seed). The same arguments give the
same file. This is a synthetic session, not an owner play session.

With --keys, the script also presses Atari keys at pseudo-random frames, and
START again each 4000 frames. KEYS is "all" or a string of key labels, for
example "0123456789FALGTSHMP". The lines then have the 7 fields of media/rec.h.

Usage: make_recording.py --frames N --seed S --out FILE [--start-frame F]
                         [--keys KEYS]
"""
import argparse
import sys

STICKS = [0x0, 0x1, 0x2, 0x4, 0x8, 0x5, 0x9, 0x6, 0xA]  # bit 0 up, 1 down, 2 left, 3 right


# Atari 400/800 key codes. HWREF: HRM 5.8 "Key codes", Table 11 (the same
# codes as platform/sp_touch.c).
KEY_CODES = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                     [0x3F, 0x15, 0x12, 0x3A, 0x2A, 0x38, 0x3D, 0x39, 0x0D, 0x01, 0x05, 0x00, 0x25,
                      0x23, 0x08, 0x0A, 0x2F, 0x28, 0x3E, 0x2D, 0x0B, 0x10, 0x2E, 0x16, 0x2B, 0x17]))
KEY_CODES.update(zip("1234567890", [0x1F, 0x1E, 0x1A, 0x18, 0x1D, 0x1B, 0x33, 0x35, 0x30, 0x32]))
KEY_CODES.update({"<": 0x36, ">": 0x37, "-": 0x0E, "=": 0x0F, ";": 0x02, "+": 0x06, "*": 0x07,
                  ",": 0x20, ".": 0x22, "/": 0x26, " ": 0x21})
# Esc, Backspace, Tab, Return, Caps, the inverse video key.
OTHER_CODES = [0x1C, 0x34, 0x2C, 0x0C, 0x3C, 0x27]
MOD_SHIFT, MOD_CTRL, MOD_BREAK = 1, 2, 4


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


def key_events(frames, seed, start_frame, codes, with_break):
    """Yields (frame, key mask, mods, consol) in frame order: keys of 4 to 11
    frames, and START again each 4000 frames."""
    s = (seed ^ 0x5A5A5A5A) or 1
    f = start_frame + 90
    next_start = start_frame + 4000
    while f < frames:
        if f >= next_start:
            yield (f, 0, 0, 1)
            yield (f + START_HOLD, 0, 0, 0)
            f += START_HOLD + 30
            next_start += 4000
            continue
        s = xorshift(s)
        pick = s % (len(codes) + (1 if with_break else 0))
        s = xorshift(s)
        mods = {0: MOD_SHIFT, 1: MOD_CTRL}.get(s % 12, 0)
        s = xorshift(s)
        hold = 4 + s % 8
        if pick == len(codes):
            yield (f, 0, MOD_BREAK, 0)
        else:
            yield (f, 1 << codes[pick], mods, 0)
        yield (f + hold, 0, 0, 0)
        s = xorshift(s)
        f += hold + 6 + s % 50


def merged(sticks, keys):
    """Merges the joystick and key events into full input states."""
    ev = [(e[0], 0, e) for e in sticks] + [(e[0], 1, e) for e in keys]
    st = [0, 0, 0]
    ks = [0, 0, 0]
    out = {}
    for fr, kind, e in sorted(ev, key=lambda x: (x[0], x[1])):
        if kind == 0:
            st = list(e[1:])
        else:
            ks = list(e[1:])
        out[fr] = (st[0], st[1], st[2] | ks[2], ks[0], ks[1])
    return sorted(out.items())


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, required=True)
    ap.add_argument("--seed", type=int, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--start-frame", type=int, default=150)
    ap.add_argument("--keys")
    a = ap.parse_args(argv)
    if a.frames < 1 or a.start_frame < 1:
        print("frames and start frame must be 1 or more", file=sys.stderr)
        return 2
    if a.keys is not None:
        if a.keys == "all":
            codes = sorted(KEY_CODES.values()) + OTHER_CODES
        elif a.keys and all(c in KEY_CODES for c in a.keys):
            codes = [KEY_CODES[c] for c in a.keys]
        else:
            print("--keys: \"all\" or a string of %s" % "".join(KEY_CODES), file=sys.stderr)
            return 2
        rows = merged(events(a.frames, a.seed, a.start_frame),
                      key_events(a.frames, a.seed, a.start_frame, codes, a.keys == "all"))
        with open(a.out, "w", newline="\n") as f:
            f.write("# SallyPort input recording (media/rec.h): frame stick trig consol reset keys mods\n")
            f.write("# made by tools/make_recording.py --frames %d --seed %d --start-frame %d --keys \"%s\"\n"
                    % (a.frames, a.seed, a.start_frame, a.keys))
            for fr, (stick, trig, consol, key, mods) in rows:
                f.write("%d %X %d %X 0 %X %X\n" % (fr, stick, trig, consol, key, mods))
        print("%s: %d events" % (a.out, len(rows)))
        return 0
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
