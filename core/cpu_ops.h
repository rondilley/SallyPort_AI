/*
 * cpu_ops.h - SallyPort 6502 micro-op definition (MR-01, ARCHITECTURE section 3).
 *
 * This header is the one definition of the 6502 instructions. The interpreter
 * (cpu_interp.c, port tool and tests only) and the translator (generated C in
 * the outputs) both expand the same macros in the same sequence. The header
 * uses only the CPU state (cpu.h) and the bus (bus.h), never interpreter
 * state (AR-07).
 *
 * Rules for the code that expands these macros:
 *   - Two variables must be in scope: sally_cpu *c and sally_bus *b.
 *   - Each SP_C_* macro does exactly one bus access: one cycle.
 *     HWREF: Altirra HRM 3.3 "Dead memory cycles".
 *   - SP_POLL marks the interrupt poll point: after the second-to-last cycle.
 *     HWREF: Altirra HRM 3.4
 *     "Interrupt timing", 4.8 "Interrupt dispatch timing".
 *   - The opcode fetch (SP_C_OPCODE) is cycle 1 of each instruction. The
 *     table entries give cycles 2 to n.
 *
 * Interrupt rules that follow from the poll point:
 *   - CLI, SEI and PLP change I in their last cycle, after the poll. Thus an
 *     IRQ after CLI or PLP waits one instruction, and CLI + SEI gives an IRQ
 *     with I set in the pushed status byte. RTI pulls P before its poll, so
 *     an IRQ can come directly after RTI.
 *     HWREF: Altirra HRM 3.4
 *     "Clearing I with an interrupt pending", "Setting the I flag with an
 *     interrupt pending". This agrees with Altirra 4.40 (src/Altirra/h/
 *     cpumachine.inl, kIntFlag_IRQReleasePending and kIntFlag_IRQSetPending).
 *     The HRM text says that PLP + SEI and PLP + PLP give no IRQ. Altirra
 *     gives an IRQ, and Altirra is the arbiter when the sources disagree.
 *   - A branch polls before its second cycle, and again before the fourth
 *     cycle only if it crosses a page. Thus a taken branch with no page cross
 *     delays the interrupt by one instruction.
 *     HWREF: Altirra HRM 3.4 "Taken branch delay".
 */
#ifndef SALLY_CPU_OPS_H
#define SALLY_CPU_OPS_H

#include <stdint.h>

#include "bus.h"
#include "cpu.h"

/* ---- Bus access ---------------------------------------------------------- */

#define SP_RD(a) sally_bus_read(b, (uint16_t)(a))
#define SP_WR(a, v) sally_bus_write(b, (uint16_t)(a), (uint8_t)(v))
#define SP_STACK(s) ((uint16_t)(0x0100u | (s)))

/* ---- ALU operations (no bus access) -------------------------------------- */

static inline void sp_nz(sally_cpu *c, uint8_t v)
{
    c->p = (uint8_t)((c->p & ~(SP_FLAG_N | SP_FLAG_Z)) | (v & SP_FLAG_N) | (v ? 0 : SP_FLAG_Z));
}

static inline void sp_setc(sally_cpu *c, unsigned on)
{
    c->p = (uint8_t)(on ? (c->p | SP_FLAG_C) : (c->p & ~SP_FLAG_C));
}

static inline void sp_setv(sally_cpu *c, unsigned on)
{
    c->p = (uint8_t)(on ? (c->p | SP_FLAG_V) : (c->p & ~SP_FLAG_V));
}

/* ADC with the NMOS decimal mode: N and V come from the value before the
 * high-digit adjust, Z comes from the binary sum.
 * HWREF: Altirra HRM 3.2 (SALLY has decimal mode); TC-02 test data. */
static inline void sp_adc(sally_cpu *c, uint8_t v)
{
    unsigned a = c->a;
    unsigned ci = c->p & SP_FLAG_C;
    unsigned bin = a + v + ci;
    if (c->p & SP_FLAG_D) {
        unsigned lo = (a & 0x0Fu) + (v & 0x0Fu) + ci;
        unsigned r;
        if (lo >= 0x0Au)
            lo = ((lo + 0x06u) & 0x0Fu) + 0x10u;
        r = (a & 0xF0u) + (v & 0xF0u) + lo;
        c->p = (uint8_t)(c->p & ~(SP_FLAG_N | SP_FLAG_V | SP_FLAG_Z | SP_FLAG_C));
        if ((bin & 0xFFu) == 0)
            c->p |= SP_FLAG_Z;
        if (r & 0x80u)
            c->p |= SP_FLAG_N;
        if (~(a ^ v) & (a ^ r) & 0x80u)
            c->p |= SP_FLAG_V;
        if (r >= 0xA0u)
            r += 0x60u;
        if (r >= 0x100u)
            c->p |= SP_FLAG_C;
        c->a = (uint8_t)r;
    } else {
        sp_setv(c, ~(a ^ v) & (a ^ bin) & 0x80u);
        sp_setc(c, bin > 0xFFu);
        c->a = (uint8_t)bin;
        sp_nz(c, c->a);
    }
}

/* SBC with the NMOS decimal mode: all flags come from the binary result. */
static inline void sp_sbc(sally_cpu *c, uint8_t v)
{
    int a = c->a;
    int borrow = (c->p & SP_FLAG_C) ? 0 : 1;
    int d = a - (int)v - borrow;
    uint8_t bin = (uint8_t)(d & 0xFF);
    sp_setc(c, d >= 0);
    sp_setv(c, (unsigned)((a ^ v) & (a ^ bin) & 0x80));
    sp_nz(c, bin);
    if (c->p & SP_FLAG_D) {
        int lo = (a & 0x0F) - (int)(v & 0x0F) - borrow;
        int r;
        if (lo < 0)
            lo = ((lo - 0x06) & 0x0F) - 0x10;
        r = (a & 0xF0) - (int)(v & 0xF0) + lo;
        if (r < 0)
            r -= 0x60;
        c->a = (uint8_t)(r & 0xFF);
    } else {
        c->a = bin;
    }
}

static inline void sp_cmp(sally_cpu *c, uint8_t reg, uint8_t v)
{
    sp_setc(c, reg >= v);
    sp_nz(c, (uint8_t)(reg - v));
}

static inline void sp_bit(sally_cpu *c, uint8_t v)
{
    c->p = (uint8_t)((c->p & ~(SP_FLAG_N | SP_FLAG_V | SP_FLAG_Z)) | (v & (SP_FLAG_N | SP_FLAG_V)) |
                     ((c->a & v) ? 0 : SP_FLAG_Z));
}

static inline uint8_t sp_asl(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v << 1);
    sp_setc(c, v & 0x80u);
    sp_nz(c, r);
    return r;
}

static inline uint8_t sp_lsr(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v >> 1);
    sp_setc(c, v & 0x01u);
    sp_nz(c, r);
    return r;
}

static inline uint8_t sp_rol(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)((v << 1) | (c->p & SP_FLAG_C));
    sp_setc(c, v & 0x80u);
    sp_nz(c, r);
    return r;
}

static inline uint8_t sp_ror(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)((v >> 1) | ((c->p & SP_FLAG_C) << 7));
    sp_setc(c, v & 0x01u);
    sp_nz(c, r);
    return r;
}

static inline uint8_t sp_inc(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v + 1);
    sp_nz(c, r);
    return r;
}

static inline uint8_t sp_dec(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v - 1);
    sp_nz(c, r);
    return r;
}

/* Undocumented read-modify-write plus ALU (HWREF: Altirra HRM 3.5, Table 2). */
static inline uint8_t sp_slo(sally_cpu *c, uint8_t v)
{
    uint8_t r = sp_asl(c, v);
    c->a = (uint8_t)(c->a | r);
    sp_nz(c, c->a);
    return r;
}

static inline uint8_t sp_rla(sally_cpu *c, uint8_t v)
{
    uint8_t r = sp_rol(c, v);
    c->a = (uint8_t)(c->a & r);
    sp_nz(c, c->a);
    return r;
}

static inline uint8_t sp_sre(sally_cpu *c, uint8_t v)
{
    uint8_t r = sp_lsr(c, v);
    c->a = (uint8_t)(c->a ^ r);
    sp_nz(c, c->a);
    return r;
}

static inline uint8_t sp_rra(sally_cpu *c, uint8_t v)
{
    uint8_t r = sp_ror(c, v);
    sp_adc(c, r);
    return r;
}

static inline uint8_t sp_dcp(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v - 1);
    sp_cmp(c, c->a, r);
    return r;
}

static inline uint8_t sp_isc(sally_cpu *c, uint8_t v)
{
    uint8_t r = (uint8_t)(v + 1);
    sp_sbc(c, r);
    return r;
}

/* Undocumented immediate operations (HWREF: Altirra HRM 3.5, Table 2). */
static inline void sp_anc(sally_cpu *c, uint8_t v)
{
    c->a = (uint8_t)(c->a & v);
    sp_nz(c, c->a);
    sp_setc(c, c->a & 0x80u);
}

static inline void sp_alr(sally_cpu *c, uint8_t v)
{
    c->a = sp_lsr(c, (uint8_t)(c->a & v));
}

/* ARR: AND then ROR, with its own flags and decimal adjust. */
static inline void sp_arr(sally_cpu *c, uint8_t v)
{
    uint8_t t = (uint8_t)(c->a & v);
    uint8_t r = (uint8_t)((t >> 1) | ((c->p & SP_FLAG_C) << 7));
    sp_nz(c, r);
    if (c->p & SP_FLAG_D) {
        sp_setv(c, (t ^ r) & 0x40u);
        if ((t & 0x0Fu) + (t & 0x01u) > 0x05u)
            r = (uint8_t)((r & 0xF0u) | ((r + 0x06u) & 0x0Fu));
        if ((unsigned)(t & 0xF0u) + (t & 0x10u) > 0x50u) {
            r = (uint8_t)(r + 0x60u);
            sp_setc(c, 1);
        } else {
            sp_setc(c, 0);
        }
    } else {
        sp_setc(c, r & 0x40u);
        sp_setv(c, ((r >> 6) ^ (r >> 5)) & 0x01u);
    }
    c->a = r;
}

/* SBX: X = (A and X) - imm, carry as CMP. */
static inline void sp_sbx(sally_cpu *c, uint8_t v)
{
    uint8_t t = (uint8_t)(c->a & c->x);
    sp_setc(c, t >= v);
    c->x = (uint8_t)(t - v);
    sp_nz(c, c->x);
}

/* ANE and LXA are unstable. SallyPort follows Altirra 4.40 (no constant).
 * HWREF: Altirra HRM 3.5. */
static inline void sp_ane(sally_cpu *c, uint8_t v)
{
    c->a = (uint8_t)(c->a & c->x & v);
    sp_nz(c, c->a);
}

static inline void sp_lxa(sally_cpu *c, uint8_t v)
{
    c->a = c->x = (uint8_t)(c->a & v);
    sp_nz(c, c->a);
}

static inline void sp_las(sally_cpu *c, uint8_t v)
{
    c->a = c->x = c->s = (uint8_t)(v & c->s);
    sp_nz(c, c->a);
}

/* Read operations: OP(v) uses the value. */
#define SP_ADC(v) sp_adc(c, (v))
#define SP_SBC(v) sp_sbc(c, (v))
#define SP_AND(v) (c->a = (uint8_t)(c->a & (v)), sp_nz(c, c->a))
#define SP_ORA(v) (c->a = (uint8_t)(c->a | (v)), sp_nz(c, c->a))
#define SP_EOR(v) (c->a = (uint8_t)(c->a ^ (v)), sp_nz(c, c->a))
#define SP_CMP(v) sp_cmp(c, c->a, (v))
#define SP_CPX(v) sp_cmp(c, c->x, (v))
#define SP_CPY(v) sp_cmp(c, c->y, (v))
#define SP_BIT(v) sp_bit(c, (v))
#define SP_LDA(v) (c->a = (v), sp_nz(c, c->a))
#define SP_LDX(v) (c->x = (v), sp_nz(c, c->x))
#define SP_LDY(v) (c->y = (v), sp_nz(c, c->y))
#define SP_LAX(v) (c->a = c->x = (v), sp_nz(c, c->a))
#define SP_LAS(v) sp_las(c, (v))
#define SP_NOPR(v) ((void)(v))
#define SP_ANC(v) sp_anc(c, (v))
#define SP_ALR(v) sp_alr(c, (v))
#define SP_ARR(v) sp_arr(c, (v))
#define SP_SBX(v) sp_sbx(c, (v))
#define SP_ANE(v) sp_ane(c, (v))
#define SP_LXA(v) sp_lxa(c, (v))

/* Read-modify-write operations: OP(v) gives the new value. */
#define SP_ASL(v) sp_asl(c, (v))
#define SP_LSR(v) sp_lsr(c, (v))
#define SP_ROL(v) sp_rol(c, (v))
#define SP_ROR(v) sp_ror(c, (v))
#define SP_INC(v) sp_inc(c, (v))
#define SP_DEC(v) sp_dec(c, (v))
#define SP_SLO(v) sp_slo(c, (v))
#define SP_RLA(v) sp_rla(c, (v))
#define SP_SRE(v) sp_sre(c, (v))
#define SP_RRA(v) sp_rra(c, (v))
#define SP_DCP(v) sp_dcp(c, (v))
#define SP_ISC(v) sp_isc(c, (v))

/* ---- Interrupt poll ------------------------------------------------------ */

/* The last poll of an instruction decides the IRQ. An NMI edge stays pending
 * until the CPU takes it. */
#define SP_POLL                                                                \
    do {                                                                       \
        b->poll_cycle = b->cycle;                                              \
        c->poll_iok = (uint8_t)!(c->p & SP_FLAG_I);                            \
        c->irq_pend = (uint8_t)(sally_bus_irq(b) && c->poll_iok);              \
        if (sally_bus_nmi(b))                                                  \
            c->nmi_pend = 1;                                                   \
    } while (0)

/* The RDY repoll, at each instruction boundary before the interrupt check.
 * If WSYNC held the CPU access directly after the poll (the last cycle of a
 * 2-cycle instruction, or cycle 2 of a branch), the CPU polls again on the
 * cycle of that access. The I flag is the value at the first poll. Thus the
 * CPU takes an interrupt that came during the WSYNC wait after the
 * instruction that follows the WSYNC write.
 * HWREF: Altirra HRM 4.9 "Interrupt delays
 * due to WSYNC". Altirra 4.40 gets the same result in a different way:
 * NegateRDY moves the NMI assert time (src/Altirra/source/cpu.cpp). */
#define SP_REPOLL                                                              \
    do {                                                                       \
        if (b->repoll_at != SALLY_NEVER) {                                     \
            uint64_t t_ = b->repoll_at;                                        \
            b->repoll_at = SALLY_NEVER;                                        \
            if (sally_bus_irq_at(b, t_) && c->poll_iok)                        \
                c->irq_pend = 1;                                               \
            if (sally_bus_nmi_at(b, t_))                                       \
                c->nmi_pend = 1;                                               \
        }                                                                      \
    } while (0)

/* ---- Micro-ops: each one does one bus access ----------------------------- */

#define SP_PC_INC (c->pc = (uint16_t)(c->pc + 1))

/* Cycle 1: opcode fetch. */
#define SP_C_OPCODE do { c->op = SP_RD(c->pc); SP_PC_INC; } while (0)
/* Read of the next byte with no PC increment (implied, stack and branch dummies). */
#define SP_C_DUMMY_PC do { (void)SP_RD(c->pc); } while (0)
/* Immediate operand. */
#define SP_C_IMM(OP) do { uint8_t v_ = SP_RD(c->pc); SP_PC_INC; OP(v_); } while (0)
/* Address byte from the instruction stream. */
#define SP_C_ADDR_LO do { c->ea = SP_RD(c->pc); SP_PC_INC; } while (0)
#define SP_C_ADDR_HI do { c->ea = (uint16_t)(c->ea | (SP_RD(c->pc) << 8)); SP_PC_INC; } while (0)
/* High address byte plus index. The low byte carries into the high byte
 * only in a later cycle (HWREF: Altirra HRM
 * 3.3 "Crossing page boundaries"). */
#define SP_C_ADDR_HI_IDX(R)                                                    \
    do {                                                                       \
        c->base = (uint16_t)(c->ea | (SP_RD(c->pc) << 8));                     \
        SP_PC_INC;                                                             \
        c->ea = (uint16_t)(c->base + (R));                                     \
        c->crossed = (uint8_t)(((c->ea ^ c->base) & 0xFF00u) != 0);            \
    } while (0)
/* Read at the address without the carry: the dummy read of indexed modes. */
#define SP_UNFIXED ((uint16_t)((c->base & 0xFF00u) | (c->ea & 0x00FFu)))
#define SP_C_FIX_IF_CROSSED do { if (c->crossed) (void)SP_RD(SP_UNFIXED); } while (0)
#define SP_C_FIX do { (void)SP_RD(SP_UNFIXED); } while (0)
/* zp,X and zp,Y: dummy read of the base address, then the index wraps in
 * page zero (HWREF: Altirra HRM 3.3 "Crossing page boundaries"). */
#define SP_C_ZP_IDX(R) do { (void)SP_RD(c->ea); c->ea = (uint8_t)(c->ea + (R)); } while (0)
/* Pointer modes. */
#define SP_C_PTR do { c->ptr = SP_RD(c->pc); SP_PC_INC; } while (0)
#define SP_C_PTR_IDX_X do { (void)SP_RD(c->ptr); c->ptr = (uint8_t)(c->ptr + c->x); } while (0)
#define SP_C_PTR_LO do { c->ea = SP_RD(c->ptr); } while (0)
#define SP_C_PTR_HI do { c->ea = (uint16_t)(c->ea | (SP_RD((uint8_t)(c->ptr + 1)) << 8)); } while (0)
#define SP_C_PTR_HI_IDX_Y                                                      \
    do {                                                                       \
        c->base = (uint16_t)(c->ea | (SP_RD((uint8_t)(c->ptr + 1)) << 8));     \
        c->ea = (uint16_t)(c->base + c->y);                                    \
        c->crossed = (uint8_t)(((c->ea ^ c->base) & 0xFF00u) != 0);            \
    } while (0)
/* Data access at the effective address. */
#define SP_C_READ(OP) do { uint8_t v_ = SP_RD(c->ea); OP(v_); } while (0)
#define SP_C_WRITE(VAL) do { SP_WR(c->ea, (VAL)); } while (0)
/* Read-modify-write: read, write the old value (the dummy cycle is a write),
 * write the new value.
 * HWREF: Altirra HRM 3.3 "Dead memory cycles". */
#define SP_C_RMW_READ do { c->data = SP_RD(c->ea); } while (0)
#define SP_C_RMW_DUMMY(OP) do { SP_WR(c->ea, c->data); c->data = OP(c->data); } while (0)
#define SP_C_RMW_WRITE do { SP_WR(c->ea, c->data); } while (0)
/* SHA, SHX, SHY: the value is ANDed with the high base byte + 1. If the
 * index crossed a page, the value also replaces the high address byte.
 * HWREF: Altirra HRM 3.5, Altirra 4.40
 * cpumachine.inl kStateReadAddrHY_SHA, kStateReadAddrHY_SHX,
 * kStateReadAddrHX_SHY, kStateReadIndYAddr_SHA. */
#define SP_C_WRITE_SH(VAL)                                                     \
    do {                                                                       \
        uint8_t v_ = (uint8_t)((VAL) & (uint8_t)((c->base >> 8) + 1));         \
        if (c->crossed)                                                        \
            c->ea = (uint16_t)(((unsigned)v_ << 8) | (c->ea & 0x00FFu));       \
        SP_WR(c->ea, v_);                                                      \
    } while (0)
/* Stack. */
#define SP_C_DUMMY_STACK do { (void)SP_RD(SP_STACK(c->s)); } while (0)
#define SP_C_DUMMY_STACK_INC do { (void)SP_RD(SP_STACK(c->s)); c->s = (uint8_t)(c->s + 1); } while (0)
#define SP_C_PUSH(VAL) do { SP_WR(SP_STACK(c->s), (VAL)); c->s = (uint8_t)(c->s - 1); } while (0)
#define SP_C_PULL_INC(DST) do { (DST) = SP_RD(SP_STACK(c->s)); c->s = (uint8_t)(c->s + 1); } while (0)
#define SP_C_PULL(DST) do { (DST) = SP_RD(SP_STACK(c->s)); } while (0)

/* ---- Addressing-mode templates ------------------------------------------- */
/* Suffix R: read operation OP(v). W: write of VAL. M: read-modify-write OP. */

#define SP_IMP(STMT) SP_POLL; SP_C_DUMMY_PC; STMT
#define SP_IMM(OP) SP_POLL; SP_C_IMM(OP)

#define SP_ZP_R(OP) SP_C_ADDR_LO; SP_POLL; SP_C_READ(OP)
#define SP_ZP_W(VAL) SP_C_ADDR_LO; SP_POLL; SP_C_WRITE(VAL)
#define SP_ZP_M(OP) SP_C_ADDR_LO; SP_C_RMW_READ; SP_C_RMW_DUMMY(OP); SP_POLL; SP_C_RMW_WRITE

#define SP_ZPI_R(OP, R) SP_C_ADDR_LO; SP_C_ZP_IDX(R); SP_POLL; SP_C_READ(OP)
#define SP_ZPI_W(VAL, R) SP_C_ADDR_LO; SP_C_ZP_IDX(R); SP_POLL; SP_C_WRITE(VAL)
#define SP_ZPI_M(OP, R)                                                        \
    SP_C_ADDR_LO; SP_C_ZP_IDX(R); SP_C_RMW_READ; SP_C_RMW_DUMMY(OP); SP_POLL; SP_C_RMW_WRITE

#define SP_ABS_R(OP) SP_C_ADDR_LO; SP_C_ADDR_HI; SP_POLL; SP_C_READ(OP)
#define SP_ABS_W(VAL) SP_C_ADDR_LO; SP_C_ADDR_HI; SP_POLL; SP_C_WRITE(VAL)
#define SP_ABS_M(OP)                                                           \
    SP_C_ADDR_LO; SP_C_ADDR_HI; SP_C_RMW_READ; SP_C_RMW_DUMMY(OP); SP_POLL; SP_C_RMW_WRITE

#define SP_ABI_R(OP, R) SP_C_ADDR_LO; SP_C_ADDR_HI_IDX(R); SP_C_FIX_IF_CROSSED; SP_POLL; SP_C_READ(OP)
#define SP_ABI_W(VAL, R) SP_C_ADDR_LO; SP_C_ADDR_HI_IDX(R); SP_C_FIX; SP_POLL; SP_C_WRITE(VAL)
#define SP_ABI_M(OP, R)                                                        \
    SP_C_ADDR_LO; SP_C_ADDR_HI_IDX(R); SP_C_FIX; SP_C_RMW_READ; SP_C_RMW_DUMMY(OP);   \
    SP_POLL; SP_C_RMW_WRITE
/* SHA, SHX, SHY and TAS: the dummy cycle is a read at PC, as in Altirra 4.40
 * (kStateWait). The TC-02 test data has the read at the address without the
 * carry. Altirra is the arbiter when the sources disagree. */
#define SP_ABI_SH(VAL, R) SP_C_ADDR_LO; SP_C_ADDR_HI_IDX(R); SP_C_DUMMY_PC; SP_POLL; SP_C_WRITE_SH(VAL)
/* TAS (SHS): S = A and X. The value written is S and (the high byte of the
 * indexed address + 1), at the indexed address. Altirra 4.40 kStateXas. The
 * TC-02 test data differs on a page cross; Altirra is the arbiter.
 * HWREF: Altirra HRM 3.5 "SHS". */
#define SP_TAS                                                                 \
    SP_C_ADDR_LO; SP_C_ADDR_HI_IDX(SP_Y_); SP_C_DUMMY_PC; SP_POLL;             \
    c->s = (uint8_t)(c->a & c->x);                                             \
    SP_C_WRITE((uint8_t)(c->s & (uint8_t)((c->ea >> 8) + 1u)))

#define SP_IZX_R(OP) SP_C_PTR; SP_C_PTR_IDX_X; SP_C_PTR_LO; SP_C_PTR_HI; SP_POLL; SP_C_READ(OP)
#define SP_IZX_W(VAL) SP_C_PTR; SP_C_PTR_IDX_X; SP_C_PTR_LO; SP_C_PTR_HI; SP_POLL; SP_C_WRITE(VAL)
#define SP_IZX_M(OP)                                                           \
    SP_C_PTR; SP_C_PTR_IDX_X; SP_C_PTR_LO; SP_C_PTR_HI; SP_C_RMW_READ;             \
    SP_C_RMW_DUMMY(OP); SP_POLL; SP_C_RMW_WRITE

#define SP_IZY_R(OP) SP_C_PTR; SP_C_PTR_LO; SP_C_PTR_HI_IDX_Y; SP_C_FIX_IF_CROSSED; SP_POLL; SP_C_READ(OP)
#define SP_IZY_W(VAL) SP_C_PTR; SP_C_PTR_LO; SP_C_PTR_HI_IDX_Y; SP_C_FIX; SP_POLL; SP_C_WRITE(VAL)
#define SP_IZY_M(OP)                                                           \
    SP_C_PTR; SP_C_PTR_LO; SP_C_PTR_HI_IDX_Y; SP_C_FIX; SP_C_RMW_READ;             \
    SP_C_RMW_DUMMY(OP); SP_POLL; SP_C_RMW_WRITE
#define SP_IZY_SH(VAL) SP_C_PTR; SP_C_PTR_LO; SP_C_PTR_HI_IDX_Y; SP_C_DUMMY_PC; SP_POLL; SP_C_WRITE_SH(VAL)

/* Relative branch. The page cross is from the address of the next
 * instruction to the target (HWREF: Altirra HRM 3.3 "Crossing page
 * boundaries", 3.4 "Taken branch delay"). */
#define SP_BRANCH(COND)                                                        \
    SP_POLL;                                                                   \
    do {                                                                       \
        uint8_t off_ = SP_RD(c->pc);                                           \
        SP_PC_INC;                                                             \
        if (COND) {                                                            \
            uint16_t to_ = (uint16_t)(c->pc + (uint16_t)(int8_t)off_);         \
            SP_C_DUMMY_PC;                                                     \
            if ((to_ ^ c->pc) & 0xFF00u) {                                     \
                SP_POLL;                                                       \
                (void)SP_RD((c->pc & 0xFF00u) | (to_ & 0x00FFu));              \
            }                                                                  \
            c->pc = to_;                                                       \
        }                                                                      \
    } while (0)

/* Status byte as PHP and BRK push it (B and bit 5 set). */
#define SP_P_PUSHED ((uint8_t)(c->p | SP_FLAG_B | SP_FLAG_U))
/* Status from the stack (PLP, RTI): B clear and bit 5 set in the register,
 * as the TC-02 test data gives it. */
#define SP_P_PULLED(v) ((uint8_t)(((v) & ~SP_FLAG_B) | SP_FLAG_U))

/* PHP and PHA: 3 cycles, poll after cycle 2 (the second-to-last cycle). */
#define SP_PHP SP_C_DUMMY_PC; SP_POLL; SP_C_PUSH(SP_P_PUSHED)
#define SP_PHA SP_C_DUMMY_PC; SP_POLL; SP_C_PUSH(c->a)
#define SP_PLA                                                                 \
    SP_C_DUMMY_PC; SP_C_DUMMY_STACK_INC; SP_POLL; SP_C_PULL(c->a); sp_nz(c, c->a)
#define SP_PLP                                                                 \
    SP_C_DUMMY_PC; SP_C_DUMMY_STACK_INC; SP_POLL;                              \
    do { uint8_t v_; SP_C_PULL(v_); c->p = SP_P_PULLED(v_); } while (0)

#define SP_JSR                                                                 \
    SP_C_ADDR_LO; SP_C_DUMMY_STACK; SP_C_PUSH(c->pc >> 8); SP_C_PUSH(c->pc & 0xFFu);  \
    SP_POLL;                                                                   \
    do { c->pc = (uint16_t)(c->ea | (SP_RD(c->pc) << 8)); } while (0)

#define SP_RTS                                                                 \
    SP_C_DUMMY_PC; SP_C_DUMMY_STACK_INC;                                       \
    do {                                                                       \
        uint8_t lo_, hi_;                                                      \
        SP_C_PULL_INC(lo_);                                                    \
        SP_C_PULL(hi_);                                                        \
        c->pc = (uint16_t)(lo_ | (hi_ << 8));                                  \
    } while (0);                                                               \
    SP_POLL; SP_C_DUMMY_PC; SP_PC_INC

#define SP_RTI                                                                 \
    SP_C_DUMMY_PC; SP_C_DUMMY_STACK_INC;                                       \
    do {                                                                       \
        uint8_t v_, lo_, hi_;                                                  \
        SP_C_PULL_INC(v_);                                                     \
        c->p = SP_P_PULLED(v_);                                                \
        SP_C_PULL_INC(lo_);                                                    \
        SP_POLL;                                                               \
        SP_C_PULL(hi_);                                                        \
        c->pc = (uint16_t)(lo_ | (hi_ << 8));                                  \
    } while (0)

#define SP_JMP_ABS SP_C_ADDR_LO; SP_POLL; do { c->pc = (uint16_t)(c->ea | (SP_RD(c->pc) << 8)); } while (0)
/* JMP (abs) does not carry into the high byte of the pointer ($xxFF then $xx00).
 * HWREF: Altirra HRM 3.3. */
#define SP_JMP_IND                                                             \
    SP_C_ADDR_LO; SP_C_ADDR_HI;                                                \
    do {                                                                       \
        uint8_t lo_ = SP_RD(c->ea);                                            \
        SP_POLL;                                                               \
        c->pc = (uint16_t)(lo_ | (SP_RD((c->ea & 0xFF00u) | ((c->ea + 1) & 0x00FFu)) << 8));  \
    } while (0)

/*
 * The 7-cycle interrupt sequence (IRQ, NMI, BRK) after cycle 2.
 * After the PCL push, an NMI asserted 2 or more cycles before takes over the
 * sequence (NMI vector). An NMI asserted on the next cycle (the status push)
 * is lost. The sequence has no poll, so the first instruction of the handler
 * always runs.
 * HWREF: Altirra HRM 3.4
 * "Overlapping interrupts" (Figure 2), "Consecutive interrupts", 4.8
 * "Interrupt dispatch timing". Altirra 4.40: kStateCheckNMIBlocked after
 * kStatePushPCL (src/Altirra/source/cpu.cpp).
 */
#define SP_VEC_NMI 0xFFFAu
#define SP_VEC_RESET 0xFFFCu
#define SP_VEC_IRQ 0xFFFEu

#define SP_INT_TAIL(PUSHED, VEC)                                               \
    do {                                                                       \
        uint16_t vec_ = (VEC);                                                 \
        uint8_t lo_;                                                           \
        SP_C_PUSH(c->pc >> 8);                                                 \
        SP_C_PUSH(c->pc & 0xFFu);                                              \
        if (vec_ == SP_VEC_IRQ && sally_bus_nmi(b))                            \
            vec_ = SP_VEC_NMI;                                                 \
        SP_C_PUSH(PUSHED);                                                     \
        c->p |= SP_FLAG_I;                                                     \
        if ((VEC) == SP_VEC_IRQ)                                               \
            (void)sally_bus_nmi(b);                                            \
        lo_ = SP_RD(vec_);                                                     \
        c->pc = (uint16_t)(lo_ | (SP_RD(vec_ + 1u) << 8));                     \
    } while (0)

/* BRK: cycle 2 reads the byte after the opcode and increments PC. */
#define SP_BRK do { (void)SP_RD(c->pc); SP_PC_INC; } while (0); SP_INT_TAIL(SP_P_PUSHED, SP_VEC_IRQ)

/* Hardware IRQ or NMI: two dummy reads at PC (no increment), then the tail.
 * The pushed status byte has B clear. */
#define SP_INTERRUPT(VEC)                                                      \
    SP_C_DUMMY_PC; SP_C_DUMMY_PC;                                              \
    SP_INT_TAIL((uint8_t)((c->p & ~SP_FLAG_B) | SP_FLAG_U), (VEC))

/* KIL stops the CPU. Only a reset starts it again (Altirra HRM 3.5).
 * The TC-02 run skips the 12 KIL opcodes; tests/test_cpu_core.c covers them. */
#define SP_KIL do { c->halted = 1; } while (0)

/* The 7-cycle reset sequence: the interrupt sequence with reads in place of
 * the three stack writes, then I set and the vector at $FFFC. Clears the halt
 * state of a KIL opcode.
 * HWREF: Altirra HRM 3.4 "Overlapping interrupts". */
#define SP_RESET                                                               \
    do {                                                                       \
        uint8_t lo_;                                                           \
        c->halted = 0;                                                         \
        c->irq_pend = 0;                                                       \
        c->nmi_pend = 0;                                                       \
        b->repoll_at = SALLY_NEVER;                                            \
        SP_C_DUMMY_PC;                                                         \
        SP_C_DUMMY_PC;                                                         \
        SP_C_DUMMY_STACK;                                                      \
        c->s = (uint8_t)(c->s - 1);                                            \
        SP_C_DUMMY_STACK;                                                      \
        c->s = (uint8_t)(c->s - 1);                                            \
        SP_C_DUMMY_STACK;                                                      \
        c->s = (uint8_t)(c->s - 1);                                            \
        c->p |= SP_FLAG_I;                                                     \
        lo_ = SP_RD(SP_VEC_RESET);                                             \
        c->pc = (uint16_t)(lo_ | (SP_RD(SP_VEC_RESET + 1u) << 8));             \
    } while (0)

/* ---- The opcode table ------------------------------------------------------ */
/* X(opcode, mnemonic, cycles 2 to n). The translator stringifies the third
 * argument and emits it after SP_C_OPCODE. */

#define SP_X_ c->x
#define SP_Y_ c->y

#define SALLY_OPCODES(X)                                                       \
    X(0x00, "BRK", SP_BRK)                                                     \
    X(0x01, "ORA", SP_IZX_R(SP_ORA))                                           \
    X(0x02, "KIL", SP_KIL)                                                     \
    X(0x03, "SLO", SP_IZX_M(SP_SLO))                                           \
    X(0x04, "NOP", SP_ZP_R(SP_NOPR))                                           \
    X(0x05, "ORA", SP_ZP_R(SP_ORA))                                            \
    X(0x06, "ASL", SP_ZP_M(SP_ASL))                                            \
    X(0x07, "SLO", SP_ZP_M(SP_SLO))                                            \
    X(0x08, "PHP", SP_PHP)                                                     \
    X(0x09, "ORA", SP_IMM(SP_ORA))                                             \
    X(0x0A, "ASL", SP_IMP(c->a = sp_asl(c, c->a)))                             \
    X(0x0B, "ANC", SP_IMM(SP_ANC))                                             \
    X(0x0C, "NOP", SP_ABS_R(SP_NOPR))                                          \
    X(0x0D, "ORA", SP_ABS_R(SP_ORA))                                           \
    X(0x0E, "ASL", SP_ABS_M(SP_ASL))                                           \
    X(0x0F, "SLO", SP_ABS_M(SP_SLO))                                           \
    X(0x10, "BPL", SP_BRANCH(!(c->p & SP_FLAG_N)))                             \
    X(0x11, "ORA", SP_IZY_R(SP_ORA))                                           \
    X(0x12, "KIL", SP_KIL)                                                     \
    X(0x13, "SLO", SP_IZY_M(SP_SLO))                                           \
    X(0x14, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0x15, "ORA", SP_ZPI_R(SP_ORA, SP_X_))                                    \
    X(0x16, "ASL", SP_ZPI_M(SP_ASL, SP_X_))                                    \
    X(0x17, "SLO", SP_ZPI_M(SP_SLO, SP_X_))                                    \
    X(0x18, "CLC", SP_IMP(c->p &= (uint8_t)~SP_FLAG_C))                        \
    X(0x19, "ORA", SP_ABI_R(SP_ORA, SP_Y_))                                    \
    X(0x1A, "NOP", SP_IMP((void)0))                                            \
    X(0x1B, "SLO", SP_ABI_M(SP_SLO, SP_Y_))                                    \
    X(0x1C, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0x1D, "ORA", SP_ABI_R(SP_ORA, SP_X_))                                    \
    X(0x1E, "ASL", SP_ABI_M(SP_ASL, SP_X_))                                    \
    X(0x1F, "SLO", SP_ABI_M(SP_SLO, SP_X_))                                    \
    X(0x20, "JSR", SP_JSR)                                                     \
    X(0x21, "AND", SP_IZX_R(SP_AND))                                           \
    X(0x22, "KIL", SP_KIL)                                                     \
    X(0x23, "RLA", SP_IZX_M(SP_RLA))                                           \
    X(0x24, "BIT", SP_ZP_R(SP_BIT))                                            \
    X(0x25, "AND", SP_ZP_R(SP_AND))                                            \
    X(0x26, "ROL", SP_ZP_M(SP_ROL))                                            \
    X(0x27, "RLA", SP_ZP_M(SP_RLA))                                            \
    X(0x28, "PLP", SP_PLP)                                                     \
    X(0x29, "AND", SP_IMM(SP_AND))                                             \
    X(0x2A, "ROL", SP_IMP(c->a = sp_rol(c, c->a)))                             \
    X(0x2B, "ANC", SP_IMM(SP_ANC))                                             \
    X(0x2C, "BIT", SP_ABS_R(SP_BIT))                                           \
    X(0x2D, "AND", SP_ABS_R(SP_AND))                                           \
    X(0x2E, "ROL", SP_ABS_M(SP_ROL))                                           \
    X(0x2F, "RLA", SP_ABS_M(SP_RLA))                                           \
    X(0x30, "BMI", SP_BRANCH(c->p & SP_FLAG_N))                                \
    X(0x31, "AND", SP_IZY_R(SP_AND))                                           \
    X(0x32, "KIL", SP_KIL)                                                     \
    X(0x33, "RLA", SP_IZY_M(SP_RLA))                                           \
    X(0x34, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0x35, "AND", SP_ZPI_R(SP_AND, SP_X_))                                    \
    X(0x36, "ROL", SP_ZPI_M(SP_ROL, SP_X_))                                    \
    X(0x37, "RLA", SP_ZPI_M(SP_RLA, SP_X_))                                    \
    X(0x38, "SEC", SP_IMP(c->p |= SP_FLAG_C))                                  \
    X(0x39, "AND", SP_ABI_R(SP_AND, SP_Y_))                                    \
    X(0x3A, "NOP", SP_IMP((void)0))                                            \
    X(0x3B, "RLA", SP_ABI_M(SP_RLA, SP_Y_))                                    \
    X(0x3C, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0x3D, "AND", SP_ABI_R(SP_AND, SP_X_))                                    \
    X(0x3E, "ROL", SP_ABI_M(SP_ROL, SP_X_))                                    \
    X(0x3F, "RLA", SP_ABI_M(SP_RLA, SP_X_))                                    \
    X(0x40, "RTI", SP_RTI)                                                     \
    X(0x41, "EOR", SP_IZX_R(SP_EOR))                                           \
    X(0x42, "KIL", SP_KIL)                                                     \
    X(0x43, "SRE", SP_IZX_M(SP_SRE))                                           \
    X(0x44, "NOP", SP_ZP_R(SP_NOPR))                                           \
    X(0x45, "EOR", SP_ZP_R(SP_EOR))                                            \
    X(0x46, "LSR", SP_ZP_M(SP_LSR))                                            \
    X(0x47, "SRE", SP_ZP_M(SP_SRE))                                            \
    X(0x48, "PHA", SP_PHA)                                                     \
    X(0x49, "EOR", SP_IMM(SP_EOR))                                             \
    X(0x4A, "LSR", SP_IMP(c->a = sp_lsr(c, c->a)))                             \
    X(0x4B, "ALR", SP_IMM(SP_ALR))                                             \
    X(0x4C, "JMP", SP_JMP_ABS)                                                 \
    X(0x4D, "EOR", SP_ABS_R(SP_EOR))                                           \
    X(0x4E, "LSR", SP_ABS_M(SP_LSR))                                           \
    X(0x4F, "SRE", SP_ABS_M(SP_SRE))                                           \
    X(0x50, "BVC", SP_BRANCH(!(c->p & SP_FLAG_V)))                             \
    X(0x51, "EOR", SP_IZY_R(SP_EOR))                                           \
    X(0x52, "KIL", SP_KIL)                                                     \
    X(0x53, "SRE", SP_IZY_M(SP_SRE))                                           \
    X(0x54, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0x55, "EOR", SP_ZPI_R(SP_EOR, SP_X_))                                    \
    X(0x56, "LSR", SP_ZPI_M(SP_LSR, SP_X_))                                    \
    X(0x57, "SRE", SP_ZPI_M(SP_SRE, SP_X_))                                    \
    X(0x58, "CLI", SP_IMP(c->p &= (uint8_t)~SP_FLAG_I))                        \
    X(0x59, "EOR", SP_ABI_R(SP_EOR, SP_Y_))                                    \
    X(0x5A, "NOP", SP_IMP((void)0))                                            \
    X(0x5B, "SRE", SP_ABI_M(SP_SRE, SP_Y_))                                    \
    X(0x5C, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0x5D, "EOR", SP_ABI_R(SP_EOR, SP_X_))                                    \
    X(0x5E, "LSR", SP_ABI_M(SP_LSR, SP_X_))                                    \
    X(0x5F, "SRE", SP_ABI_M(SP_SRE, SP_X_))                                    \
    X(0x60, "RTS", SP_RTS)                                                     \
    X(0x61, "ADC", SP_IZX_R(SP_ADC))                                           \
    X(0x62, "KIL", SP_KIL)                                                     \
    X(0x63, "RRA", SP_IZX_M(SP_RRA))                                           \
    X(0x64, "NOP", SP_ZP_R(SP_NOPR))                                           \
    X(0x65, "ADC", SP_ZP_R(SP_ADC))                                            \
    X(0x66, "ROR", SP_ZP_M(SP_ROR))                                            \
    X(0x67, "RRA", SP_ZP_M(SP_RRA))                                            \
    X(0x68, "PLA", SP_PLA)                                                     \
    X(0x69, "ADC", SP_IMM(SP_ADC))                                             \
    X(0x6A, "ROR", SP_IMP(c->a = sp_ror(c, c->a)))                             \
    X(0x6B, "ARR", SP_IMM(SP_ARR))                                             \
    X(0x6C, "JMP", SP_JMP_IND)                                                 \
    X(0x6D, "ADC", SP_ABS_R(SP_ADC))                                           \
    X(0x6E, "ROR", SP_ABS_M(SP_ROR))                                           \
    X(0x6F, "RRA", SP_ABS_M(SP_RRA))                                           \
    X(0x70, "BVS", SP_BRANCH(c->p & SP_FLAG_V))                                \
    X(0x71, "ADC", SP_IZY_R(SP_ADC))                                           \
    X(0x72, "KIL", SP_KIL)                                                     \
    X(0x73, "RRA", SP_IZY_M(SP_RRA))                                           \
    X(0x74, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0x75, "ADC", SP_ZPI_R(SP_ADC, SP_X_))                                    \
    X(0x76, "ROR", SP_ZPI_M(SP_ROR, SP_X_))                                    \
    X(0x77, "RRA", SP_ZPI_M(SP_RRA, SP_X_))                                    \
    X(0x78, "SEI", SP_IMP(c->p |= SP_FLAG_I))                                  \
    X(0x79, "ADC", SP_ABI_R(SP_ADC, SP_Y_))                                    \
    X(0x7A, "NOP", SP_IMP((void)0))                                            \
    X(0x7B, "RRA", SP_ABI_M(SP_RRA, SP_Y_))                                    \
    X(0x7C, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0x7D, "ADC", SP_ABI_R(SP_ADC, SP_X_))                                    \
    X(0x7E, "ROR", SP_ABI_M(SP_ROR, SP_X_))                                    \
    X(0x7F, "RRA", SP_ABI_M(SP_RRA, SP_X_))                                    \
    X(0x80, "NOP", SP_IMM(SP_NOPR))                                            \
    X(0x81, "STA", SP_IZX_W(c->a))                                             \
    X(0x82, "NOP", SP_IMM(SP_NOPR))                                            \
    X(0x83, "SAX", SP_IZX_W(c->a & c->x))                                      \
    X(0x84, "STY", SP_ZP_W(c->y))                                              \
    X(0x85, "STA", SP_ZP_W(c->a))                                              \
    X(0x86, "STX", SP_ZP_W(c->x))                                              \
    X(0x87, "SAX", SP_ZP_W(c->a & c->x))                                       \
    X(0x88, "DEY", SP_IMP((c->y = (uint8_t)(c->y - 1), sp_nz(c, c->y))))       \
    X(0x89, "NOP", SP_IMM(SP_NOPR))                                            \
    X(0x8A, "TXA", SP_IMP((c->a = c->x, sp_nz(c, c->a))))                      \
    X(0x8B, "ANE", SP_IMM(SP_ANE))                                             \
    X(0x8C, "STY", SP_ABS_W(c->y))                                             \
    X(0x8D, "STA", SP_ABS_W(c->a))                                             \
    X(0x8E, "STX", SP_ABS_W(c->x))                                             \
    X(0x8F, "SAX", SP_ABS_W(c->a & c->x))                                      \
    X(0x90, "BCC", SP_BRANCH(!(c->p & SP_FLAG_C)))                             \
    X(0x91, "STA", SP_IZY_W(c->a))                                             \
    X(0x92, "KIL", SP_KIL)                                                     \
    X(0x93, "SHA", SP_IZY_SH(c->a & c->x))                                     \
    X(0x94, "STY", SP_ZPI_W(c->y, SP_X_))                                      \
    X(0x95, "STA", SP_ZPI_W(c->a, SP_X_))                                      \
    X(0x96, "STX", SP_ZPI_W(c->x, SP_Y_))                                      \
    X(0x97, "SAX", SP_ZPI_W(c->a & c->x, SP_Y_))                               \
    X(0x98, "TYA", SP_IMP((c->a = c->y, sp_nz(c, c->a))))                      \
    X(0x99, "STA", SP_ABI_W(c->a, SP_Y_))                                      \
    X(0x9A, "TXS", SP_IMP(c->s = c->x))                                        \
    X(0x9B, "TAS", SP_TAS)                                                     \
    X(0x9C, "SHY", SP_ABI_SH(c->y, SP_X_))                                     \
    X(0x9D, "STA", SP_ABI_W(c->a, SP_X_))                                      \
    X(0x9E, "SHX", SP_ABI_SH(c->x, SP_Y_))                                     \
    X(0x9F, "SHA", SP_ABI_SH(c->a & c->x, SP_Y_))                              \
    X(0xA0, "LDY", SP_IMM(SP_LDY))                                             \
    X(0xA1, "LDA", SP_IZX_R(SP_LDA))                                           \
    X(0xA2, "LDX", SP_IMM(SP_LDX))                                             \
    X(0xA3, "LAX", SP_IZX_R(SP_LAX))                                           \
    X(0xA4, "LDY", SP_ZP_R(SP_LDY))                                            \
    X(0xA5, "LDA", SP_ZP_R(SP_LDA))                                            \
    X(0xA6, "LDX", SP_ZP_R(SP_LDX))                                            \
    X(0xA7, "LAX", SP_ZP_R(SP_LAX))                                            \
    X(0xA8, "TAY", SP_IMP((c->y = c->a, sp_nz(c, c->y))))                      \
    X(0xA9, "LDA", SP_IMM(SP_LDA))                                             \
    X(0xAA, "TAX", SP_IMP((c->x = c->a, sp_nz(c, c->x))))                      \
    X(0xAB, "LXA", SP_IMM(SP_LXA))                                             \
    X(0xAC, "LDY", SP_ABS_R(SP_LDY))                                           \
    X(0xAD, "LDA", SP_ABS_R(SP_LDA))                                           \
    X(0xAE, "LDX", SP_ABS_R(SP_LDX))                                           \
    X(0xAF, "LAX", SP_ABS_R(SP_LAX))                                           \
    X(0xB0, "BCS", SP_BRANCH(c->p & SP_FLAG_C))                                \
    X(0xB1, "LDA", SP_IZY_R(SP_LDA))                                           \
    X(0xB2, "KIL", SP_KIL)                                                     \
    X(0xB3, "LAX", SP_IZY_R(SP_LAX))                                           \
    X(0xB4, "LDY", SP_ZPI_R(SP_LDY, SP_X_))                                    \
    X(0xB5, "LDA", SP_ZPI_R(SP_LDA, SP_X_))                                    \
    X(0xB6, "LDX", SP_ZPI_R(SP_LDX, SP_Y_))                                    \
    X(0xB7, "LAX", SP_ZPI_R(SP_LAX, SP_Y_))                                    \
    X(0xB8, "CLV", SP_IMP(c->p &= (uint8_t)~SP_FLAG_V))                        \
    X(0xB9, "LDA", SP_ABI_R(SP_LDA, SP_Y_))                                    \
    X(0xBA, "TSX", SP_IMP((c->x = c->s, sp_nz(c, c->x))))                      \
    X(0xBB, "LAS", SP_ABI_R(SP_LAS, SP_Y_))                                    \
    X(0xBC, "LDY", SP_ABI_R(SP_LDY, SP_X_))                                    \
    X(0xBD, "LDA", SP_ABI_R(SP_LDA, SP_X_))                                    \
    X(0xBE, "LDX", SP_ABI_R(SP_LDX, SP_Y_))                                    \
    X(0xBF, "LAX", SP_ABI_R(SP_LAX, SP_Y_))                                    \
    X(0xC0, "CPY", SP_IMM(SP_CPY))                                             \
    X(0xC1, "CMP", SP_IZX_R(SP_CMP))                                           \
    X(0xC2, "NOP", SP_IMM(SP_NOPR))                                            \
    X(0xC3, "DCP", SP_IZX_M(SP_DCP))                                           \
    X(0xC4, "CPY", SP_ZP_R(SP_CPY))                                            \
    X(0xC5, "CMP", SP_ZP_R(SP_CMP))                                            \
    X(0xC6, "DEC", SP_ZP_M(SP_DEC))                                            \
    X(0xC7, "DCP", SP_ZP_M(SP_DCP))                                            \
    X(0xC8, "INY", SP_IMP((c->y = (uint8_t)(c->y + 1), sp_nz(c, c->y))))       \
    X(0xC9, "CMP", SP_IMM(SP_CMP))                                             \
    X(0xCA, "DEX", SP_IMP((c->x = (uint8_t)(c->x - 1), sp_nz(c, c->x))))       \
    X(0xCB, "SBX", SP_IMM(SP_SBX))                                             \
    X(0xCC, "CPY", SP_ABS_R(SP_CPY))                                           \
    X(0xCD, "CMP", SP_ABS_R(SP_CMP))                                           \
    X(0xCE, "DEC", SP_ABS_M(SP_DEC))                                           \
    X(0xCF, "DCP", SP_ABS_M(SP_DCP))                                           \
    X(0xD0, "BNE", SP_BRANCH(!(c->p & SP_FLAG_Z)))                             \
    X(0xD1, "CMP", SP_IZY_R(SP_CMP))                                           \
    X(0xD2, "KIL", SP_KIL)                                                     \
    X(0xD3, "DCP", SP_IZY_M(SP_DCP))                                           \
    X(0xD4, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0xD5, "CMP", SP_ZPI_R(SP_CMP, SP_X_))                                    \
    X(0xD6, "DEC", SP_ZPI_M(SP_DEC, SP_X_))                                    \
    X(0xD7, "DCP", SP_ZPI_M(SP_DCP, SP_X_))                                    \
    X(0xD8, "CLD", SP_IMP(c->p &= (uint8_t)~SP_FLAG_D))                        \
    X(0xD9, "CMP", SP_ABI_R(SP_CMP, SP_Y_))                                    \
    X(0xDA, "NOP", SP_IMP((void)0))                                            \
    X(0xDB, "DCP", SP_ABI_M(SP_DCP, SP_Y_))                                    \
    X(0xDC, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0xDD, "CMP", SP_ABI_R(SP_CMP, SP_X_))                                    \
    X(0xDE, "DEC", SP_ABI_M(SP_DEC, SP_X_))                                    \
    X(0xDF, "DCP", SP_ABI_M(SP_DCP, SP_X_))                                    \
    X(0xE0, "CPX", SP_IMM(SP_CPX))                                             \
    X(0xE1, "SBC", SP_IZX_R(SP_SBC))                                           \
    X(0xE2, "NOP", SP_IMM(SP_NOPR))                                            \
    X(0xE3, "ISC", SP_IZX_M(SP_ISC))                                           \
    X(0xE4, "CPX", SP_ZP_R(SP_CPX))                                            \
    X(0xE5, "SBC", SP_ZP_R(SP_SBC))                                            \
    X(0xE6, "INC", SP_ZP_M(SP_INC))                                            \
    X(0xE7, "ISC", SP_ZP_M(SP_ISC))                                            \
    X(0xE8, "INX", SP_IMP((c->x = (uint8_t)(c->x + 1), sp_nz(c, c->x))))       \
    X(0xE9, "SBC", SP_IMM(SP_SBC))                                             \
    X(0xEA, "NOP", SP_IMP((void)0))                                            \
    X(0xEB, "SBC", SP_IMM(SP_SBC))                                             \
    X(0xEC, "CPX", SP_ABS_R(SP_CPX))                                           \
    X(0xED, "SBC", SP_ABS_R(SP_SBC))                                           \
    X(0xEE, "INC", SP_ABS_M(SP_INC))                                           \
    X(0xEF, "ISC", SP_ABS_M(SP_ISC))                                           \
    X(0xF0, "BEQ", SP_BRANCH(c->p & SP_FLAG_Z))                                \
    X(0xF1, "SBC", SP_IZY_R(SP_SBC))                                           \
    X(0xF2, "KIL", SP_KIL)                                                     \
    X(0xF3, "ISC", SP_IZY_M(SP_ISC))                                           \
    X(0xF4, "NOP", SP_ZPI_R(SP_NOPR, SP_X_))                                   \
    X(0xF5, "SBC", SP_ZPI_R(SP_SBC, SP_X_))                                    \
    X(0xF6, "INC", SP_ZPI_M(SP_INC, SP_X_))                                    \
    X(0xF7, "ISC", SP_ZPI_M(SP_ISC, SP_X_))                                    \
    X(0xF8, "SED", SP_IMP(c->p |= SP_FLAG_D))                                  \
    X(0xF9, "SBC", SP_ABI_R(SP_SBC, SP_Y_))                                    \
    X(0xFA, "NOP", SP_IMP((void)0))                                            \
    X(0xFB, "ISC", SP_ABI_M(SP_ISC, SP_Y_))                                    \
    X(0xFC, "NOP", SP_ABI_R(SP_NOPR, SP_X_))                                   \
    X(0xFD, "SBC", SP_ABI_R(SP_SBC, SP_X_))                                    \
    X(0xFE, "INC", SP_ABI_M(SP_INC, SP_X_))                                    \
    X(0xFF, "ISC", SP_ABI_M(SP_ISC, SP_X_))

#endif
