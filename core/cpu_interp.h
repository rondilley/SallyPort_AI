/*
 * cpu_interp.h - SallyPort 6502 interpreter (port tool and tests only).
 *
 * The interpreter must never link into an output executable (AR-07, OPR-06).
 * It is in the separate library sally_interp.
 */
#ifndef SALLY_CPU_INTERP_H
#define SALLY_CPU_INTERP_H

#include "bus.h"
#include "cpu.h"

/* Runs the 7-cycle reset sequence: three stack reads (no writes), I set,
 * then the vector at $FFFC. Clears the halt state of a KIL opcode. */
void sally_cpu_reset(sally_cpu *c, sally_bus *b);

/* Runs one instruction, or one interrupt sequence if an interrupt is
 * pending. If a KIL opcode stopped the CPU, one cycle goes by with no bus
 * access. */
void sally_cpu_step(sally_cpu *c, sally_bus *b);

/* One instruction at an instruction boundary with no interrupt check: the
 * opcode fetch at PC (a bus read, as usual), then the cycles of op in place
 * of the fetched opcode. For a trap that returns with an RTS at its entry
 * address (the SIO service, runtime/sp_sio.h). */
void sally_cpu_step_as(sally_cpu *c, sally_bus *b, uint8_t op);

/* The mnemonic and the micro-op text of an opcode (from cpu_ops.h). */
const char *sally_cpu_mnemonic(uint8_t opcode);
const char *sally_cpu_microops(uint8_t opcode);

#endif
