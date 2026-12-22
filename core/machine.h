/*
 * machine.h - SallyPort machine model: the 800 with 48K, NTSC or PAL
 * (FR-25a, ARCHITECTURE section 15 "machine.c").
 *
 * The machine owns the bus, the CPU state and the chips, and copies of the
 * OS image and the cartridge image (the bus page table points into these
 * copies). The CPU is not in libsally: the caller gives the function that
 * runs one CPU step (the interpreter in the port tool and the tests, the
 * translated code in an output), so libsally never links the interpreter
 * (AR-07).
 *
 * Frame (the same boundary as the atari800 oracle): a frame runs from scan line 0,
 * cycle 0, to the end of the last scan line. sally_machine_run_frame runs
 * CPU steps until GTIA counts the end of the frame. The last CPU step can
 * go a few cycles into the next frame.
 */
#ifndef SALLY_MACHINE_H
#define SALLY_MACHINE_H

#include <stddef.h>
#include <stdint.h>

#include "antic.h"
#include "bus.h"
#include "cpu.h"
#include "gtia.h"
#include "pia.h"
#include "pokey.h"

typedef void (*sally_cpu_fn)(sally_cpu *c, sally_bus *b);

/* One frame of input. Joystick bits: 1 = pressed (bit 0 up, 1 down, 2 left,
 * 3 right). Console bits: 1 = pressed (bit 0 START, 1 SELECT, 2 OPTION). */
typedef struct sally_input {
    uint8_t stick[4];
    uint8_t trig[4];
    uint8_t consol;
    uint8_t reset; /* 1 = System Reset key held (400/800 Reset NMI) */
} sally_input;

typedef struct sally_machine {
    sally_bus bus;
    sally_cpu cpu;
    sally_antic antic;
    sally_gtia gtia;
    sally_pokey pokey;
    sally_pia pia;
    uint8_t os[SALLY_OS_XL_LEN]; /* 800: the first SALLY_OS_800_LEN bytes */
    size_t os_len;
    uint8_t basic[SALLY_BASIC_LEN];
    size_t basic_len;           /* XL: 0 (no BASIC) or SALLY_BASIC_LEN */
    uint8_t cart[SALLY_XEGS_MAX_LEN];
    size_t cart_len;
    unsigned cart_type;         /* 0: standard 8K or 16K, else the CART type (sally_machine_cfg) */
    int pal;
    int xl;                     /* 0: 800 48K, 1: XL/XE 64K (FR-25b) */
    int xe;                     /* 1: 130XE, 64K of extended memory (FR-25c) */
    sally_cpu_fn reset_fn;      /* the CPU reset of the XL Reset key */
} sally_machine;

/* Power-on of the 800 48K: clears the machine, maps the OS and the optional
 * cartridge (cart_len 0, 8192 or 16384), attaches the chips and runs the
 * CPU reset sequence with reset_fn. Returns 0, or -1 if an image size is
 * not correct. m is large (about 250 KB): do not put it on the stack. */
int sally_machine_power_on(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *cart,
                           size_t cart_len, int pal, sally_cpu_fn reset_fn);

/* The XL/XE 64K machine (FR-25b): os has SALLY_OS_XL_LEN bytes, basic is
 * NULL or SALLY_BASIC_LEN bytes. */
int sally_machine_power_on_xl(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *basic,
                              size_t basic_len, const uint8_t *cart, size_t cart_len, int pal, sally_cpu_fn reset_fn);

/* All machine choices in one struct (v0.5). cart_type 0: a standard
 * cartridge of cart_len 0, 8192 or 16384. cart_type 12, 13, 14: an XEGS
 * cartridge of 32K, 64K or 128K; 33, 34, 35: the switchable XEGS
 * cartridges of the same sizes (CART types, FR-12). xe 1: the 130XE
 * (needs xl 1). */
typedef struct sally_machine_cfg {
    const uint8_t *os;
    size_t os_len;
    const uint8_t *basic;
    size_t basic_len;
    const uint8_t *cart;
    size_t cart_len;
    unsigned cart_type;
    int pal;
    int xl;
    int xe;
} sally_machine_cfg;

/* Power-on from a configuration. Returns 0, or -1 if a choice or an image
 * size is not correct. */
int sally_machine_power_on_cfg(sally_machine *m, const sally_machine_cfg *cfg, sally_cpu_fn reset_fn);

/* The cartridge length of an XEGS CART type, or 0 if the type is not an
 * XEGS type of FR-12. *switchable gets 1 for types 33 to 35. */
size_t sally_xegs_len(unsigned cart_type, int *switchable);

/* Runs CPU steps until the end of the current frame. */
void sally_machine_run_frame(sally_machine *m, sally_cpu_fn step_fn);

/* Sets the joystick, trigger and console inputs from the current cycle. */
void sally_machine_set_input(sally_machine *m, const sally_input *in);

#endif
