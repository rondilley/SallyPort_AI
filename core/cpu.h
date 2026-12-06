/*
 * cpu.h - SallyPort 6502 (SALLY) CPU state.
 *
 * The Atari CPU is an NMOS 6502 core with decimal mode.
 * HWREF: docs/cpu_test_set.md section 1, Altirra HRM 2.1 and 3.2.
 *
 * The registers and the temporaries below are the complete CPU state. The
 * micro-op definition (cpu_ops.h) uses only this state and the bus, so the
 * interpreter and the translated code share it (MR-01, AR-07).
 */
#ifndef SALLY_CPU_H
#define SALLY_CPU_H

#include <stdint.h>

/* Status register bits. B and bit 5 (U) are not storage bits in the 6502:
 * they show only in the byte that PHP and BRK push ($30 set) and that an IRQ
 * or NMI pushes (B clear). After PLP and RTI, this register has B clear and
 * U set, as the TC-02 test data gives it. (Altirra 4.40 keeps B set. No
 * program can see the difference.) */
enum {
    SP_FLAG_C = 0x01,
    SP_FLAG_Z = 0x02,
    SP_FLAG_I = 0x04,
    SP_FLAG_D = 0x08,
    SP_FLAG_B = 0x10,
    SP_FLAG_U = 0x20,
    SP_FLAG_V = 0x40,
    SP_FLAG_N = 0x80
};

typedef struct sally_cpu {
    /* Registers */
    uint16_t pc;
    uint8_t a, x, y, s, p;

    /* Temporaries of the current instruction */
    uint8_t op;      /* opcode */
    uint8_t data;    /* data byte of a read-modify-write */
    uint8_t ptr;     /* zero-page pointer of (zp,X) and (zp),Y */
    uint8_t crossed; /* 1 if the index moved the address to a different page */
    uint16_t ea;     /* effective address */
    uint16_t base;   /* address before the index */

    /* Interrupt state */
    uint8_t irq_pend; /* IRQ seen at the last poll, with I clear */
    uint8_t nmi_pend; /* NMI edge seen at a poll, not yet taken */
    uint8_t poll_iok; /* I was clear at the last poll (for the RDY repoll) */
    uint8_t halted;   /* a KIL opcode stopped the CPU; only reset starts it */
} sally_cpu;

#endif
