/*
 * rec.h - the input recording format (DR-02, ARCHITECTURE section 10).
 *
 * A text file. Each line that is not empty or a comment ('#' starts a
 * comment) is one change of the full input state, from its frame on:
 *
 *   frame stick trig consol [reset keys mods]
 *
 *   frame   decimal, frames from power-on; not less than the frame before
 *   stick   joystick 0, hexadecimal 0 to F (bit 0 up, 1 down, 2 left, 3 right)
 *   trig    trigger 0, 0 or 1
 *   consol  console keys held, hexadecimal 0 to 7 (bit 0 START, 1 SELECT, 2 OPTION)
 *   reset   the System Reset key, 0 or 1
 *   keys    the Atari keys that are down, hexadecimal, bit n = key code n
 *   mods    hexadecimal 0 to 7: bit 0 Shift, bit 1 Control, bit 2 Break
 *
 * A line with 4 fields has reset, keys and mods 0 (the format of v0.1 and
 * v0.2). The development emulator, the executable and the harness use
 * this parser. The file is untrusted input (SR-01).
 */
#ifndef SALLY_REC_H
#define SALLY_REC_H

#include <stddef.h>
#include <stdint.h>

#include "media.h"

#define SALLY_REC_MAX 65536u
#define SALLY_QUOTA_REC ((size_t)8 << 20)

typedef struct sally_rec_state {
    uint64_t keys;
    uint8_t stick, trig, consol, reset, mods;
} sally_rec_state;

typedef struct sally_rec {
    uint32_t n;
    uint32_t frame[SALLY_REC_MAX];
    sally_rec_state st[SALLY_REC_MAX];
    uint32_t cursor; /* speed only: sally_rec_at continues from here */
} sally_rec;

/* Parses a recording in memory. On an error, *line_out (if not NULL) gets
 * the line number. */
sally_media_err sally_rec_parse(const char *text, size_t n, sally_rec *r, unsigned long *line_out);

/* The input state for frame f: the last change at or before f, or all 0.
 * Calls with frames in increasing order take constant time. */
void sally_rec_at(sally_rec *r, uint32_t f, sally_rec_state *out);

/* Writes one change as a line of 7 fields into buf (cap at least 64).
 * Returns the length. */
size_t sally_rec_format(uint32_t frame, const sally_rec_state *s, char *buf, size_t cap);

#endif
