/*
 * antic.h - SallyPort ANTIC: display list, DMA, NMI, WSYNC, VCOUNT
 * (ARCHITECTURE section 4, Altirra HRM chapter 4).
 *
 * ANTIC is the clock device of the bus (bus.h). Before each CPU access, the
 * bus calls sally_antic_clock. ANTIC then does its work for each cycle up to
 * and including the current cycle, in sequence:
 *   - the work at the start of the cycle (display list, P/M DMA, NMI),
 *   - a DMA fetch, if the steal map gives one for the cycle.
 * A DMA cycle halts the CPU, and the CPU access moves to the next cycle.
 * A virtual fetch (cycle 106 and after) does not halt the CPU. ANTIC reads
 * the data bus value of that cycle, so it does the fetch at the start of the
 * next cycle, after the CPU access.
 *
 * Model: Altirra 4.40 (src/Altirra/source/antic.cpp, the arbiter for timing
 * when the sources disagree), for normal DMA. Not in this model:
 *   - "abnormal DMA" (HRM 4.12: a stop that HSCROL misses, extra DMA clock bits),
 *   - phantom P/M DMA (HRM 4.13, P/M DMA with DMACTL bit 5 only),
 *   - light pen input, vertical sync to GTIA,
 *   - the "hires bug" in vertical blank (HRM 6.2 "Opening the vertical
 *     border"): GTIA gets no picture on lines 0 to 7 and 248 and after.
 *
 * Playfield output to GTIA (HRM 6.9 Table 17, the ANx bus): ANTIC decodes
 * each playfield slot into pf_dec, then "pushes" each display cycle into
 * pf_out (one code for each color clock of the line). ANTIC does this at
 * the start of each cycle, before the CPU access of the cycle, so a CPU
 * write to DMACTL or CHACTL changes only the color clocks after it.
 *
 * Beam position: line 0, cycle 0 is the first cycle after power-on. Thus
 * for a machine that starts at bus cycle 0, line L, cycle X is the bus cycle
 * L * 114 + X of frame 0.
 */
#ifndef SALLY_ANTIC_H
#define SALLY_ANTIC_H

#include <stdint.h>

#include "bus.h"
#include "reglog.h"

#define SALLY_ANTIC_CYCLES 114u
#define SALLY_ANTIC_LINES_NTSC 262u
#define SALLY_ANTIC_LINES_PAL 312u
#define SALLY_ANTIC_BUF 64u
#define SALLY_ANTIC_CC 228u /* color clocks in a line */

/* pf_out codes for one color clock (HRM 6.9 Table 17):
 *   0                      background (no playfield, or blank)
 *   1, 2, 4, 8             lores PF0, PF1, PF2, PF3
 *   SALLY_ANX_HIRES | d    hires pixel pair d (bit 1 = left, bit 0 = right) */
#define SALLY_ANX_HIRES 0x10u

struct sally_antic;

/* Connection to the video chip (GTIA). ANTIC calls:
 *   line_end: after the last cycle of line a->y, before line a->y + 1.
 *             next_cycle is the bus cycle of cycle 0 of the next line.
 *   pm_dma:   after a P/M DMA fetch on bus cycle "cycle". obj 0 to 3 is
 *             player 0 to 3, obj 4 is the missiles. */
typedef struct sally_antic_video {
    void (*line_end)(void *ctx, struct sally_antic *a, uint64_t next_cycle);
    void (*pm_dma)(void *ctx, struct sally_antic *a, unsigned obj, uint8_t value, uint64_t cycle);
    void *ctx;
} sally_antic_video;

/* Steal map entry bits (one entry for each cycle of the line). */
enum {
    SALLY_DMA_HALT = 0x01,    /* the CPU does not get the cycle */
    SALLY_DMA_PF = 0x02,      /* bitmap data or character name fetch */
    SALLY_DMA_CHAR = 0x04,    /* character data fetch */
    SALLY_DMA_VIRTUAL = 0x10, /* the fetch is virtual: no halt, bus value */
    SALLY_DMA_REFRESH = 0x20  /* memory refresh */
};

typedef struct sally_antic {
    /* Registers */
    uint8_t dmactl, chactl, hscrol, vscrol, pmbase, chbase, nmien, nmist;
    uint8_t penh, penv;
    uint16_t dlist; /* display list counter */

    /* Beam: the line and cycle of the last cycle that ANTIC did. */
    uint32_t lines; /* 262 (NTSC) or 312 (PAL) */
    uint32_t x, y;
    uint64_t frame; /* frame counter; the first frame is 0 */
    uint64_t next;  /* bus cycle index of the next cycle to do */
    uint8_t halt;   /* 1 if the last cycle that ANTIC did was a DMA cycle */
    uint8_t post;   /* virtual fetch to do at the start of the next cycle */

    /* Display list */
    uint8_t ir, ir_prev;      /* instruction byte, and the byte before */
    uint8_t row, row_count;   /* row counter, rows in the mode line */
    uint8_t row_stop_vscroll; /* the mode line ends at row VSCROL */
    uint8_t vscroll_latch;    /* VSCROL for the end row (cycles 1 to 108) */
    uint8_t vscroll_latch2;   /* VSCROL at cycle 6, for the DLI */
    uint8_t dl_active;        /* the display list runs (lines 8 to 247) */
    uint8_t dl_extra;         /* an LMS or jump address fetch is pending */
    uint8_t dl_dma_in_time;   /* DMACTL bit 5 at cycle 0 */
    uint8_t dl_next;          /* low byte of the address of an LMS or jump */
    uint16_t dlist_latch;     /* display list counter at cycle 0 */
    uint8_t missile_late;     /* missile DMA disabled on cycle 113 (HRM 4.13) */
    /* GTIA loads with no P/M DMA (HRM 6.5, see special() in antic.c) */
    uint8_t phantom_pm;       /* DL DMA on, P/M DMA off at cycle 0 */
    uint8_t phantom_on;       /* phantom_pm and a DL fetch at cycle 1 */
    uint8_t phantom_pl;       /* missile DMA on, player DMA off at cycle 0 */

    /* Playfield */
    uint16_t scan_base;  /* memory scan counter, bits 12 to 15 */
    uint16_t scan_off;   /* memory scan counter, bits 0 to 11 */
    uint8_t hscroll_en;  /* the mode line has horizontal scroll */
    uint8_t hscroll_dma; /* DMA delay for HSCROL: (HSCROL & 14) / 2 */
    uint8_t pf_enabled;  /* bitmap or name fetches on this line */
    uint8_t pf_active;   /* playfield DMA on this line */
    int pf_start, pf_end, pf_vend;
    int latch_start, latch_end, latch_vend, last_check;
    uint16_t char_base128, char_base64, char_row_addr;
    uint8_t char_mask;
    uint8_t chbase_q_val[2];
    uint64_t chbase_q_at[2]; /* a CHBASE write has its effect 2 cycles later */

    /* Steal map of the current line (index 114 is not a cycle). */
    uint8_t pat[SALLY_ANTIC_CYCLES + 1];

    /* Line buffers (outputs for GTIA). pf_data keeps the names or the bitmap
     * data of the mode line (HRM 4.11 "Line buffering": never cleared).
     * pf_char gets the character data of each line. */
    uint8_t pf_data[SALLY_ANTIC_BUF];
    uint8_t pf_char[SALLY_ANTIC_BUF];
    uint8_t pf_w, pf_r, pf_c;
    uint8_t missile;   /* missile DMA byte of this line */
    uint8_t player[4]; /* player DMA bytes of this line */

    /* Playfield output to GTIA (see the top of this file) */
    uint8_t pf_hires;      /* the mode line is mode 2, 3 or F */
    uint8_t pf_blank;      /* the mode line is mode 0 or 1 (no playfield) */
    uint8_t hscroll_delay; /* odd HSCROL: the picture moves 1 color clock */
    uint8_t chr_invert, chr_blink; /* CHACTL bits 1 and 0 as masks */
    uint8_t pf_dec[SALLY_ANTIC_CYCLES + 8]; /* decoded slot for each display cycle */
    uint8_t pf_out[SALLY_ANTIC_CC];          /* code for each color clock */
    uint64_t line_start;   /* bus cycle of cycle 0 of this line */
    sally_antic_video video;
    sally_reglog *log;     /* register log (FR-62), or NULL */

    /* NMI */
    uint8_t nmi_pending; /* $80 DLI or $40 VBI on this line, from cycle 7 */
    uint8_t nmien_early, nmien_early2, nmi_late;
    uint8_t rnmi;        /* the System Reset key holds /RNMI (400/800), host input */
} sally_antic;

/* Power-on state (HRM 4.2: on the 800, only power-on resets ANTIC).
 * pal: 0 for NTSC, 1 for PAL. The first cycle that ANTIC does is the bus
 * cycle b->cycle, at line 0, cycle 0. */
void sally_antic_power_on(sally_antic *a, sally_bus *b, int pal);

/* Attaches ANTIC to page $D4 and makes it the clock device of the bus.
 * Returns 0, or -1 if the bus refuses the page. */
int sally_antic_attach(sally_antic *a, sally_bus *b);

/* The clock function (bus.h). ctx is the sally_antic. */
int sally_antic_clock(void *ctx, sally_bus *b);

/* Runs ANTIC (with no CPU) up to and including the cycle before b->cycle.
 * For tests and for a frame end. */
void sally_antic_sync(sally_antic *a, sally_bus *b);

/* Sets the video chip connection (GTIA). */
void sally_antic_set_video(sally_antic *a, sally_antic_video video);

uint8_t sally_antic_read(void *ctx, sally_bus *b, uint16_t addr);
void sally_antic_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value);

/* The 400/800 System Reset key (/RNMI): held or not. Held across the start
 * of vertical blank, it gives the Reset NMI. HWREF: HRM 2.4, 4.8 "System
 * Reset NMI". */
void sally_antic_set_reset_key(sally_antic *a, int held);

#endif
