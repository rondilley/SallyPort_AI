/*
 * sp_common.h - shared code of the SallyPort harness tools (sp_run,
 * sp_oracle): image loading, input recordings, hashes, and the core run.
 * No GPL code: sp_run links only this file, libsally, sally_interp and
 * sally_media.
 */
#ifndef SP_COMMON_H
#define SP_COMMON_H

#include <stddef.h>
#include <stdint.h>

#include "machine.h"
#include "media.h"
#include "sp_sio.h"
#include "sp_xex.h"

/* Compare window: columns 24 to 359 of the 384-column buffer. atari800 does
 * not draw columns 0 to 23 and 360 to 383 of a wide playfield. */
#define SP_COL_FIRST 24u
#define SP_COL_LAST 359u

#define SP_REC_MAX 8192u

/* Input recording: each event sets the input from its frame on. Text
 * format, one event on each line: "frame stick0 trig0 consol", with stick0
 * and consol in hexadecimal (machine.h bits). '#' starts a comment. */
typedef struct sp_rec {
    uint32_t n;
    uint32_t frame[SP_REC_MAX];
    sally_input in[SP_REC_MAX];
} sp_rec;

int sp_load_os(const char *path, uint8_t os[SALLY_OS_800_LEN]);
int sp_load_cart(const char *path, sally_cart *cart);
int sp_rec_load(const char *path, sp_rec *r);

/* A XEX image for the harness tools (v0.3 P7): the file, the parse
 * (media/xex.c) and the segment table of runtime/sp_xex.c. */
typedef struct sp_xex_img {
    uint8_t *data;
    size_t len;
    unsigned nseg;
    sp_xex_seg seg[SALLY_XEX_MAX_SEGS];
} sp_xex_img;

/* Loads and parses a XEX file. Returns 0, or -1 with a message. */
int sp_load_xex(const char *path, sp_xex_img *xi);

/* Writes the segment table as text, one line "start end offset" for each
 * segment (hexadecimal start and end, decimal offset), for the Altirra
 * hook (harness/altirra/sp_hook.inc, SP_XEX). Returns 0 or -1. */
int sp_write_xex_table(const sp_xex_img *xi, const char *path);

/* One CPU step with the XEX loader trap at the point of the translated
 * code and the port tool (after the WSYNC repoll and the interrupt checks,
 * before the opcode fetch). Use it as the step function of
 * sally_machine_run_frame after sp_xex_start. */
void sp_xex_step(sally_cpu *c, sally_bus *b);

/* An ATR disk image (v0.5, FR-13a). The image stays in a static buffer;
 * atr points into it. */
int sp_load_atr(const char *path, sally_atr *atr);
/* Input for frame f (events must be in frame order). */
void sp_rec_input(const sp_rec *r, uint32_t f, sally_input *in);

uint64_t sp_fnv(uint64_t h, const void *data, size_t n);
#define SP_FNV_INIT 0xcbf29ce484222325ull

/* Hash of the compare window of the frame buffer, and of RAM $0000-top. */
uint64_t sp_hash_frame(const sally_machine *m);
uint64_t sp_hash_ram(const sally_machine *m, unsigned top);

/* Highest RAM address + 1 that is not under the cartridge. */
unsigned sp_ram_top(size_t cart_len);

/* The interpreter as the CPU of the machine. */
void sp_cpu_step(sally_cpu *c, sally_bus *b);
void sp_cpu_reset(sally_cpu *c, sally_bus *b);

#endif
