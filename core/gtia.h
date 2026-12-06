/*
 * gtia.h - SallyPort GTIA: playfield colors, players and missiles,
 * priority, collisions, GTIA modes 9 to 11, triggers, CONSOL, and the
 * frame buffer (ARCHITECTURE sections 4 and 5, docs/timing_contract.md
 * GTI-01 to GTI-11, docs/frame_contract.md).
 *
 * Model. GTIA works one color clock at a time on the line that ANTIC does.
 * ANTIC gives the playfield code of each color clock (sally_antic.pf_out).
 * A register write does not change GTIA at once: it goes in a queue with
 * the color clock where it has its effect (delay table GTI-04). GTIA does
 * the color clocks of a line ("catch-up"):
 *   - at the end of the line (ANTIC line_end),
 *   - before a collision read, up to the current position.
 * A queued change for a color clock that GTIA already did has its effect
 * on the next color clock that GTIA does.
 *
 * Position of a write (open item 7, measured in slice S5). A write on cycle
 * C of a line has its effect at position 2 * C + SALLY_GTIA_WRITE_BASE +
 * delay, with SALLY_GTIA_WRITE_BASE = 0. Altirra 4.40 source gives this
 * (gtia.cpp: beam X * 2 + delay). For the oracle test program
 * harness/probe/delay/delay.asm, the core puts the COLBK write on cycle 59,
 * and atari800 shows the change at $77 = 2 * 59 + 1. The HRM anchor (GTI-03:
 * cycle 65 at $81) is 2 color clocks earlier.
 *
 * Not in this model:
 *   - the GTIA mode change artifacts (HRM 6.10 "GTIA mode changes"),
 *   - the size change irregularity between double and quadruple width
 *     (HRM 6.10), other than the state machine of HRM 6.5,
 *   - player loads from the data bus when ANTIC does no P/M DMA (HRM 6.5),
 *   - the FGTIA (SECAM) trigger and mode 9 differences, the CTIA,
 *   - pictures on lines 0 to 7 and 248 and after (the ANTIC hires bug).
 */
#ifndef SALLY_GTIA_H
#define SALLY_GTIA_H

#include <stdint.h>

#include "antic.h"
#include "bus.h"
#include "reglog.h"

#define SALLY_GTIA_WRITE_BASE 0

/* Frame buffer (docs/frame_contract.md section 3): row r is scan line
 * r + 8, column c is horizontal position $20 + c / 2. Each byte is a GTIA
 * color index (hue in bits 4 to 7, luminance in bits 0 to 3). */
#define SALLY_FB_W 384u
#define SALLY_FB_H 240u

/* Queue size. One line has at most 57 CPU writes and 5 DMA loads. */
#define SALLY_GTIA_QUEUE 256u

typedef struct sally_gtia_event {
    int64_t pos;   /* absolute color clock: 2 * bus cycle + offset */
    uint8_t kind;  /* register $00-$1E, or an internal kind (gtia.c) */
    uint8_t value;
    uint8_t mask;
} sally_gtia_event;

typedef struct sally_gtia {
    /* Values in effect at the color clock that GTIA does */
    uint8_t hpos[8];  /* players 0-3, missiles 0-3 */
    uint8_t size[8];  /* 0 to 3 */
    uint8_t latch[8]; /* graphics data (missiles in bits 6 and 7) */
    uint8_t colpm[4], colpf[4], colbk;
    uint8_t pri;      /* PRIOR bits 0 to 3 and 5 */
    uint8_t p5;       /* PRIOR bit 4 */
    uint8_t mode;     /* PRIOR bits 6 and 7 */
    uint8_t hires;    /* the hires flip-flop (HRM 6.8) */

    /* Values in effect at once */
    uint8_t vdelay, gractl;
    uint8_t consol_out, consol_in;
    uint8_t trig[4], trig_latch[4];
    uint8_t pal;

    /* Collision latches: bit i is PF i, or player i */
    uint8_t mpf[4], ppf[4], mpl[4], ppl[4];

    /* Shift registers and their state machines (HRM 6.5) */
    uint8_t shift[8], state[8];

    /* Speed only (no effect on the output). hmatch[h]: the objects with
     * HPOS h. active: the objects with a shift register that is not 0
     * (the state of an object with an empty register has no effect).
     * pcache: priority() for each input value (players | playfield << 4),
     * valid if pgen[k] == gen. */
    uint8_t hmatch[256];
    uint8_t active;
    uint8_t pcache[256];
    uint32_t pgen[256];
    uint32_t gen;

    /* Catch-up position */
    int64_t line_base; /* absolute color clock of position 0 of the line */
    uint32_t cursor;   /* next position to do, 0 to 228 */

    sally_gtia_event queue[SALLY_GTIA_QUEUE];
    uint32_t q_head, q_count;
    uint64_t q_overflow;

    sally_antic *antic;
    sally_reglog *log;
    uint64_t frames; /* frames that GTIA completed (the last line ended) */
    uint8_t fb[SALLY_FB_H][SALLY_FB_W];
} sally_gtia;

/* Power-on state (HRM 6.1 Table 13). pal: 0 for NTSC, 1 for PAL. */
void sally_gtia_power_on(sally_gtia *g, sally_bus *b, int pal);

/* Attaches GTIA to page $D0 and connects it to ANTIC. Call it after
 * sally_antic_power_on. Returns 0, or -1 if the bus refuses the page. */
int sally_gtia_attach(sally_gtia *g, sally_bus *b, sally_antic *a);

uint8_t sally_gtia_read(void *ctx, sally_bus *b, uint16_t addr);
void sally_gtia_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value);

/* Inputs. pressed: 1 for a pressed trigger or console key. */
void sally_gtia_set_trigger(sally_gtia *g, unsigned index, int pressed);
void sally_gtia_set_console(sally_gtia *g, unsigned bit, int pressed);

#endif
