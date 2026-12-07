/*
 * pokey.h - SallyPort POKEY: timers, timer IRQs, polynomial counters and
 * RANDOM, initialization mode, keyboard scan, pot scan, and the fixed-point
 * audio level (ARCHITECTURE sections 4 and 10, Altirra HRM chapter 5).
 *
 * Model. POKEY keeps its own cycle count (done) and does its cycles on
 * demand, one machine cycle at a time:
 *   - before each register access (up to the access cycle),
 *   - before each CPU interrupt poll (the bus sync hook),
 *   - when the host calls sally_pokey_sync or changes an input.
 * The cycle step depends only on the register values and the inputs, so
 * the result does not depend on when the catch-up occurs.
 *
 * Timer pipeline (HRM 5.3 "Timer period", "Reload timing", Figure 8). A
 * timer counts on each enabled clock cycle. When it counts at 0 ("borrow",
 * cycle B), it reloads AUDF on cycle B + 3, and its IRQST bit and audio
 * pulse show from cycle B + 4. Thus the 1.79 MHz period is N + 4 and the
 * linked period is N + 7. STIMER on cycle W reloads all timers on W + 3 and
 * stops each borrow on W to W + 2.
 *
 * Not in this model:
 *   - the serial port (SEROUT is ignored, the output is always idle, thus
 *     IRQST bit 3 is 0), two-tone mode and asynchronous receive,
 *   - the 1.5 cycle high-pass delay, the DAC and mixer non-linearity,
 *   - phantom keys of the key matrix (HRM 5.8 "Key conflicts"),
 *   - the stereo POKEY.
 */
#ifndef SALLY_POKEY_H
#define SALLY_POKEY_H

#include <stddef.h>
#include <stdint.h>

#include "bus.h"
#include "reglog.h"

struct sally_antic;

/* One change of the mixed audio level. level: the sum of the volumes of
 * the channels with output 1, 0 to 60. It is in effect from cycle on. */
typedef struct sally_audio_step {
    uint64_t cycle;
    uint8_t level;
} sally_audio_step;

/* Audio step log. The host empties it (count = 0). Steps after cap are
 * lost and counted in lost. */
typedef struct sally_audio_log {
    sally_audio_step *steps;
    size_t cap;
    size_t count;
    uint64_t lost;
} sally_audio_log;

typedef struct sally_pokey {
    /* Registers */
    uint8_t audf[4], audc[4], audctl, skctl;
    uint8_t audf_old[4];  /* AUDF before the last write (reload deadline) */
    uint64_t audf_at[4];  /* cycle of the last AUDF write */
    uint8_t irqen;
    uint8_t irqen_base;      /* IRQEN before the writes in irqen_hist */
    uint8_t irqen_val[4];    /* the last IRQEN writes, oldest first */
    uint64_t irqen_cyc[4];
    uint8_t irqen_n;
    uint8_t pending;      /* latched interrupts, 1 = pending (IRQST bits) */
    uint8_t kbcode;
    uint8_t skstat_err;   /* SKSTAT bits 7, 6 and 5 (0 = error) */
    uint8_t serin;

    /* Timers */
    uint8_t cnt[4];
    uint8_t busy[4];      /* borrow done, reload not yet */
    uint8_t skip[4];      /* reloaded on this cycle: no count */
    uint64_t sig_at[4];   /* cycle of the reload and the signal */
    uint8_t sig_reload[4];/* 0: signal with no reload (linked low timer) */
    uint64_t clk_at[4];   /* linked high timer: count on this cycle */
    uint64_t lo_reload_at[2]; /* linked pair: low timer reload */
    uint64_t stimer_at;   /* STIMER reload cycle, or SALLY_NEVER */

    /* Clocks. SALLY_NEVER while in initialization mode. */
    uint64_t next64;      /* next 64 kHz timer clock */
    uint64_t next15;      /* next 15 kHz timer clock */
    uint64_t next_scan;   /* next keyboard and pot scan (15 kHz) */
    uint64_t poly_from;   /* first cycle of the next counter mode */
    uint8_t poly_init, poly_init_next; /* 1: counters held (init mode) */

    /* Polynomial counters (HRM 5.5) */
    uint32_t p17;         /* RANDOM view: RANDOM = bits 8 to 1 */
    uint8_t p4, p5;
    uint8_t h4, h5, h17;  /* last 4 audio noise bits (channel delays) */

    /* Audio */
    uint8_t ff[4];        /* output flip-flops */
    uint8_t hp[2];        /* high-pass flip-flops of channels 1 and 2 */
    uint8_t level;
    uint8_t level_dirty;
    sally_audio_log *audio;
    /* FR-69: the output level of each channel (volume when its output is 1,
     * else 0), each change with its cycle. NULL: no log. Set after power-on. */
    sally_audio_log *chan_audio[4];
    uint8_t chan_level[4];
    /* FR-69: writes to AUDF1-4, AUDC1-4, AUDCTL, STIMER and SKCTL go in the
     * register log, with the ANTIC scan position. NULL: no log. */
    sally_reglog *log;
    const struct sally_antic *antic;

    /* Keyboard (HRM 5.8) */
    uint64_t keys;        /* bit n: key with scan code n is down */
    uint8_t shift, ctrl, brk;
    uint8_t shift_latch, ctrl_latch, brk_latch;
    uint8_t scan_ctr, scan_cmp, scan_state, key_down;

    /* Pots (HRM 5.9) */
    uint8_t pot_in[8], pot[8], allpot, pot_ctr;

    uint64_t done;        /* next cycle to do */
    /* Speed only: the cycles cheap_done to done - 1 have no event (see
     * next_event in pokey.c). Their polynomial counter shifts and 1.79 MHz
     * counts are not done yet (settle). ev_at: the next event cycle. */
    uint64_t cheap_done;
    uint64_t ev_at;
    uint8_t irq_line;
    sally_bus *bus;
} sally_pokey;

/* Fixed power-on state (the HRM gives none; POKEY has no reset pin, and
 * atari800 and Altirra disagree): initialization mode (SKCTL $00), all
 * registers 0, IRQST $F7, KBCODE $00, the counters reset. */
void sally_pokey_power_on(sally_pokey *p, sally_bus *b);

/* Attaches POKEY to page $D2 and sets the bus sync hook. Returns 0, or -1
 * if the bus refuses the page. */
int sally_pokey_attach(sally_pokey *p, sally_bus *b);

uint8_t sally_pokey_read(void *ctx, sally_bus *b, uint16_t addr);
void sally_pokey_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value);

/* Does all cycles before b->cycle. */
void sally_pokey_sync(sally_pokey *p);

/* Inputs. Each change has its effect from the current bus cycle. */
void sally_pokey_set_key(sally_pokey *p, unsigned code, int pressed); /* code $00-$3F */
void sally_pokey_set_shift(sally_pokey *p, int pressed);
void sally_pokey_set_ctrl(sally_pokey *p, int pressed);
void sally_pokey_set_break(sally_pokey *p, int pressed);
void sally_pokey_set_pot(sally_pokey *p, unsigned index, uint8_t value); /* 0-228 */

#endif
