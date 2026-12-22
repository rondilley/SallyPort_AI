/*
 * sp_gen.h - interface between the translated game code (C that the port
 * tool generates) and the runtime (ARCHITECTURE section 6).
 *
 * The port tool writes one C file for each port. That file defines the
 * symbols below. It contains the images as data and the translation of each
 * captured 6502 instruction. It contains no interpreter (AR-07).
 */
#ifndef SP_GEN_H
#define SP_GEN_H

#include <stddef.h>
#include <stdint.h>

#include "machine.h"
#include "sp_xex.h"

/* The images, unchanged, as data. */
extern const uint8_t sp_gen_os[];
extern const size_t sp_gen_os_len; /* SALLY_OS_800_LEN, or SALLY_OS_XL_LEN on the XL */
/* 1: the XL/XE 64K machine (FR-25b), 0: the 800 48K. */
extern const int sp_gen_xl;
extern const int sp_gen_os_altirra; /* 1: sp_gen_os is the pinned AltirraOS image */
extern const uint8_t sp_gen_cart[];
extern const size_t sp_gen_cart_len;
/* 0: a standard cartridge, else the CART type of an XEGS cartridge
 * (sally_machine_cfg, FR-12). */
extern const unsigned sp_gen_cart_type;
/* 1: the 130XE with 64K of extended memory (FR-25c). */
extern const int sp_gen_xe;
/* A disk port (FR-13a): the unchanged ATR file for the SIO service
 * (FR-31). sp_gen_disk_len 0: no disk. */
extern const uint8_t sp_gen_disk[];
extern const size_t sp_gen_disk_len;

/* A XEX port: the unchanged XEX file and its segment table (FR-33). For a
 * cartridge port, sp_gen_xex_nseg is 0 and sp_gen_cart_len is not 0. */
extern const uint8_t sp_gen_xex[];
extern const sp_xex_seg sp_gen_xex_seg[];
extern const unsigned sp_gen_xex_nseg;

/* 1: the port uses a PAL machine (FR-06 override), 0: NTSC. */
extern const int sp_gen_pal;

/* SHA-256 of the image file, as lowercase hexadecimal digits (DR-01). */
extern const char sp_gen_image_sha256[65];

/* Runs translated code until GTIA completes the current frame, with the
 * same CPU steps and bus cycles as sally_machine_run_frame with the
 * interpreter. Returns 0, or -1 if the CPU got to code that the port tool
 * did not capture (m->cpu.pc is that address, m->cpu.op the byte there). */
int sp_gen_run_frame(sally_machine *m);

/* Statistics of the port, for the about text. */
extern const unsigned sp_gen_instructions;

#endif
