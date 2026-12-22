/*
 * cpu_interp.c - SallyPort 6502 interpreter over the micro-op definition.
 *
 * Port tool and tests only. Never in an output executable (AR-07, OPR-06).
 * All instruction behavior comes from cpu_ops.h (MR-01). This file only
 * selects the next sequence.
 */
#include "cpu_interp.h"

#include "cpu_ops.h"

/* HWREF: Altirra HRM 3.4 "Overlapping interrupts" (SP_RESET in cpu_ops.h). */
void sally_cpu_reset(sally_cpu *c, sally_bus *b)
{
    SP_RESET;
}

static void exec_op(sally_cpu *c, sally_bus *b);

void sally_cpu_step(sally_cpu *c, sally_bus *b)
{
    if (c->halted) {
        sally_bus_idle(b);
        return;
    }
    SP_REPOLL;
    /* HWREF: Altirra HRM 3.4 "Interrupt
     * timing": interrupts only at an instruction boundary, NMI first. */
    if (c->nmi_pend) {
        c->nmi_pend = 0;
        c->irq_pend = 0;
        SP_INTERRUPT(SP_VEC_NMI);
        return;
    }
    if (c->irq_pend) {
        c->irq_pend = 0;
        SP_INTERRUPT(SP_VEC_IRQ);
        return;
    }
    SP_C_OPCODE;
    exec_op(c, b);
}

void sally_cpu_step_as(sally_cpu *c, sally_bus *b, uint8_t op)
{
    SP_C_OPCODE;
    c->op = op;
    exec_op(c, b);
}

static void exec_op(sally_cpu *c, sally_bus *b)
{
    switch (c->op) {
#define SP_CASE(code, mnemonic, body)                                          \
    case code: {                                                               \
        body;                                                                  \
        break;                                                                 \
    }
        SALLY_OPCODES(SP_CASE)
#undef SP_CASE
    default:
        break;
    }
}

#define SP_NAME(code, mnemonic, body) [code] = mnemonic,
static const char *const mnemonics[256] = {SALLY_OPCODES(SP_NAME)};
#undef SP_NAME

#define SP_TEXT(code, mnemonic, body) [code] = #body,
static const char *const microops[256] = {SALLY_OPCODES(SP_TEXT)};
#undef SP_TEXT

const char *sally_cpu_mnemonic(uint8_t opcode)
{
    return mnemonics[opcode];
}

const char *sally_cpu_microops(uint8_t opcode)
{
    return microops[opcode];
}
