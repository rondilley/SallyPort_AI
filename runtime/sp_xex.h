/*
 * sp_xex.h - the XEX loader trap (FR-33, ARCHITECTURE section 7 "XEX
 * loader"). The port tool (with the interpreter) and each output executable
 * (with translated code) use this same file, so that the two load the same
 * way (TC-04).
 *
 * The machine boots the OS with no cartridge. When the OS starts the disk
 * boot (the CPU gets to DSKINV), the trap first sets the OS variables of a
 * disk boot that worked (BOOT?, COLDST, DOSINI). Then it loads the XEX
 * segments into RAM,
 * with no DOS disk and no bus cycles. After a segment that writes INITAD
 * ($02E2), the trap pushes a return address to SP_XEX_TRAP_INIT and starts
 * the INIT code. When the INIT code returns there, the trap continues the
 * load. After the last segment, it jumps to RUNAD ($02E0), or to the start
 * of the first segment if no segment wrote RUNAD. This is the segment and
 * INITAD behavior of the Atari DOS 2 loader.
 *
 * The trap runs at an instruction boundary, after the interrupt checks and
 * before the opcode fetch.
 */
#ifndef SP_XEX_H
#define SP_XEX_H

#include <stdint.h>

#include "bus.h"
#include "cpu.h"

/* DSKINV, the OS disk entry. The AltirraOS 800 cold start gets to it first
 * at frame 21, for the disk boot. */
#define SP_XEX_TRAP_BOOT 0xE453u
/* The return address of each INIT call: the OS character set, never code. */
#define SP_XEX_TRAP_INIT 0xE000u

/* The segment table that the port tool writes (numbers only, from the
 * parse of the image at port time, ARCHITECTURE section 8). */
typedef struct sp_xex_seg {
    uint16_t start, end; /* end included */
    uint32_t offset;     /* offset of the first data byte in the image */
} sp_xex_seg;

enum { SP_XEX_OFF = 0, SP_XEX_BOOT, SP_XEX_INIT, SP_XEX_DONE };

typedef struct sp_xex {
    const uint8_t *img;
    const sp_xex_seg *seg;
    unsigned nseg, next;
    int state;
    int run_set; /* a segment wrote RUNAD */
} sp_xex;

/* The loader of this process. */
extern sp_xex sp_xex_state;

/* Starts the loader after a power-on. nseg 0: no XEX, the trap stays off. */
void sp_xex_start(sp_xex *x, const uint8_t *img, const sp_xex_seg *seg, unsigned nseg);

/* 1 if the trap applies at this PC. */
static inline int sp_xex_at(const sp_xex *x, uint16_t pc)
{
    return (x->state == SP_XEX_BOOT && pc == SP_XEX_TRAP_BOOT) ||
           (x->state == SP_XEX_INIT && pc == SP_XEX_TRAP_INIT);
}

/* Runs the trap: loads segments until a segment sets INITAD or the file
 * ends, and sets the PC. No bus cycles. */
void sp_xex_trap(sp_xex *x, sally_cpu *c, sally_bus *b);

#endif
