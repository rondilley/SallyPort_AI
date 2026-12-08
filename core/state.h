/*
 * state.h - save and load of the full machine state (FR-47, FR-48,
 * ARCHITECTURE section 6 "Missed-code stop"). The missed-code report of an
 * executable holds a snapshot, and `sallyport port --resume-capture` loads
 * it into the development emulator.
 *
 * Format (little-endian):
 *   "SALLYST1"  8-byte magic
 *   u32 version (SALLY_STATE_VERSION), u32 block count
 *   blocks: 4-byte tag, u32 length, data
 * The blocks are MACH (image check and layout check), CPU_, BUS_, ANTC,
 * GTIA, POKY and PIA_. A chip block is a copy of the chip struct of this
 * build, with each pointer set to 0. The load keeps the pointers of the
 * live machine. Thus a snapshot loads only into a build of the same
 * SallyPort version on an x86-64 host, and into a machine that was powered
 * on with the same OS and cartridge images.
 *
 * The file comes from outside the port tool, so the load examines each
 * length and each field that the core uses as an array index, before it
 * changes the machine (invariant 6).
 */
#ifndef SALLY_STATE_H
#define SALLY_STATE_H

#include <stddef.h>
#include <stdint.h>

#include "machine.h"

#define SALLY_STATE_VERSION 1u

/* Size of the snapshot of one machine, in bytes. */
size_t sally_state_size(void);

/* Writes the snapshot of m into buf. Returns the length, or 0 if cap is
 * less than sally_state_size(). */
size_t sally_state_save(const sally_machine *m, uint8_t *buf, size_t cap);

/* Loads a snapshot into m. m must be powered on with the same OS and
 * cartridge images (sally_machine_power_on). Returns 0, or -1 with no
 * change to m; then *err (if not NULL) gets a fixed text. */
int sally_state_load(sally_machine *m, const uint8_t *buf, size_t len, const char **err);

#endif
