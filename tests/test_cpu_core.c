/*
 * test_cpu_core.c - CPU tests that the TC-02 test set does not cover:
 * reset, KIL, the ANE and LXA formulas, the micro-op table, and the interrupt
 * rules CPU-07 to CPU-14 of docs/timing_contract.md (Altirra HRM 3.4, 4.8).
 *
 * Each test runs real 6502 code in the interpreter on the flat 64 KB bus.
 * Usage: test_cpu_core [--list]   (--list prints the micro-ops of each opcode)
 */
#include <stdio.h>
#include <string.h>

#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

enum { PROG = 0x0200, NMI_H = 0x0300, IRQ_H = 0x0400, RESET_H = 0x0500 };

static sally_bus bus;
static sally_cpu cpu;

/* Memory: NOPs everywhere in the program and handler pages, vectors set,
 * registers cleared, I clear, S = $FF, PC = PROG, cycle 0. */
static void setup(void)
{
    sally_bus_init(&bus);
    bus.trace = NULL;
    memset(bus.ram + PROG, 0xEA, 0x400);
    bus.ram[0xFFFA] = NMI_H & 0xFF;
    bus.ram[0xFFFB] = NMI_H >> 8;
    bus.ram[0xFFFC] = RESET_H & 0xFF;
    bus.ram[0xFFFD] = RESET_H >> 8;
    bus.ram[0xFFFE] = IRQ_H & 0xFF;
    bus.ram[0xFFFF] = IRQ_H >> 8;
    memset(&cpu, 0, sizeof cpu);
    cpu.pc = PROG;
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U;
}

static void put(uint16_t addr, const uint8_t *code, size_t n)
{
    memcpy(bus.ram + addr, code, n);
}

/* Steps until PC is in the handler page h, at most n steps. Returns the cycle
 * at which the step that entered the handler started, or -1. */
static long run_until_handler(uint16_t h, int n)
{
    while (n-- > 0) {
        uint64_t start = bus.cycle;
        sally_cpu_step(&cpu, &bus);
        if ((cpu.pc & 0xFF00) == h)
            return (long)start;
    }
    return -1;
}

/* ---- Reset, KIL, formulas, table ------------------------------------------ */

static void test_reset(void)
{
    sally_bus_cycle tr[16];
    setup();
    cpu.s = 0x00;
    cpu.p = SP_FLAG_U | SP_FLAG_D;
    bus.trace = tr;
    bus.trace_cap = 16;
    sally_cpu_reset(&cpu, &bus);
    CHECK(bus.cycle == 7);
    CHECK(cpu.pc == RESET_H);
    CHECK(cpu.s == 0xFD);
    CHECK(cpu.p & SP_FLAG_I);
    CHECK(cpu.p & SP_FLAG_D); /* the NMOS 6502 does not clear D on reset */
    CHECK(tr[2].addr == 0x0100 && tr[3].addr == 0x01FF && tr[4].addr == 0x01FE);
    for (int i = 0; i < 7; i++)
        CHECK(tr[i].write == 0); /* reads only, no stack writes */
    CHECK(tr[5].addr == 0xFFFC && tr[6].addr == 0xFFFD);
}

/* HWREF: docs/cpu_test_set.md section 2, Altirra HRM 3.5 (KIL locks the CPU
 * until reset; it does not respond to interrupts). */
static void test_kil(void)
{
    setup();
    bus.ram[PROG] = 0x02;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    bus.nmi_edge = 0;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.halted);
    CHECK(cpu.pc == PROG + 1);
    for (int i = 0; i < 20; i++) {
        uint64_t before = bus.cycle;
        sally_cpu_step(&cpu, &bus);
        CHECK(bus.cycle == before + 1);
        CHECK(cpu.pc == PROG + 1);
    }
    sally_cpu_reset(&cpu, &bus);
    CHECK(!cpu.halted);
    CHECK(cpu.pc == RESET_H);
}

/* ANE and LXA follow Altirra 4.40 (no constant). HWREF: docs/cpu_test_set.md
 * section 2. */
static void test_ane_lxa(void)
{
    static const uint8_t ane[] = {0x8B, 0xFF};
    static const uint8_t lxa[] = {0xAB, 0x3C};
    setup();
    put(PROG, ane, sizeof ane);
    cpu.a = 0xF0;
    cpu.x = 0x3C;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.a == 0x30);
    CHECK(!(cpu.p & SP_FLAG_Z) && !(cpu.p & SP_FLAG_N));

    setup();
    put(PROG, lxa, sizeof lxa);
    cpu.a = 0xF0;
    cpu.x = 0x99;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.a == 0x30 && cpu.x == 0x30);

    setup();
    put(PROG, ane, sizeof ane);
    cpu.a = 0x0F;
    cpu.x = 0xF0;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.a == 0x00 && (cpu.p & SP_FLAG_Z));
}

/* SHA, SHX, SHY and TAS follow Altirra 4.40 where the TC-02 test data
 * differs: the dummy cycle reads at PC, and TAS on a page cross writes
 * S and (indexed high byte + 1) to the indexed address.
 * HWREF: docs/cpu_test_set.md section 2, Altirra HRM 3.5. */
static void test_sh_altirra(void)
{
    sally_bus_cycle tr[8];
    static const uint8_t tas[] = {0x9B, 0xF0, 0x30}; /* TAS $30F0,Y */
    static const uint8_t sha[] = {0x9F, 0xF0, 0x30}; /* SHA $30F0,Y */

    setup();
    put(PROG, tas, sizeof tas);
    cpu.a = 0xFF;
    cpu.x = 0xF7;
    cpu.y = 0x20; /* $30F0 + $20 = $3110: page cross */
    bus.trace = tr;
    bus.trace_cap = 8;
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.trace_len == 5);
    CHECK(tr[3].addr == PROG + 3 && !tr[3].write); /* dummy read at PC */
    CHECK(cpu.s == 0xF7);
    CHECK(tr[4].addr == 0x3110 && tr[4].write);
    CHECK(tr[4].value == (0xF7 & 0x32)); /* high byte $31 + 1 */

    setup();
    put(PROG, sha, sizeof sha);
    cpu.a = 0xFF;
    cpu.x = 0xFF;
    cpu.y = 0x20;
    bus.trace = tr;
    bus.trace_cap = 8;
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.trace_len == 5);
    CHECK(tr[3].addr == PROG + 3 && !tr[3].write);
    CHECK(tr[4].value == 0x31); /* $FF and ($30 + 1) */
    CHECK(tr[4].addr == 0x3110); /* value $31 replaces the high byte */
}

/* Each opcode has a mnemonic and a micro-op list (MR-01, TC-32 inspection). */
static void test_table(int list)
{
    for (int op = 0; op < 256; op++) {
        const char *m = sally_cpu_mnemonic((uint8_t)op);
        const char *u = sally_cpu_microops((uint8_t)op);
        CHECK(m != NULL && strlen(m) == 3);
        CHECK(u != NULL && u[0] != '\0');
        if (list && m != NULL && u != NULL)
            printf("%02X %s  SP_C_OPCODE; %s\n", op, m, u);
    }
}

/* ---- Interrupts ---------------------------------------------------------- */

/* IRQ entry: 7 cycles, B clear in the pushed byte, I set, IRQ vector.
 * HWREF: docs/timing_contract.md CPU-06, CPU-08. */
static void test_irq_entry(void)
{
    setup();
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* NOP, cycles 0 and 1 */
    CHECK(cpu.irq_pend);
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == 9);
    CHECK(cpu.pc == IRQ_H);
    CHECK(cpu.p & SP_FLAG_I);
    CHECK(bus.ram[0x01FF] == 0x02 && bus.ram[0x01FE] == 0x01);
    CHECK(bus.ram[0x01FD] == SP_FLAG_U); /* B clear */
    CHECK(cpu.s == 0xFC);
    /* The line stays asserted, but I is set: the handler runs. */
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H + 1);
}

/* NMI at cycle 8 gives the earliest entry at cycle 10. NMI at cycle 9 with
 * 2-cycle instructions gives entry at cycle 12.
 * HWREF: docs/timing_contract.md CPU-14, Altirra HRM 4.8 "Interrupt dispatch
 * timing", "DLI timing". */
static void test_nmi_latency(void)
{
    setup();
    bus.nmi_edge = 8;
    CHECK(run_until_handler(NMI_H, 20) == 10);
    CHECK(bus.ram[0x01FD] == SP_FLAG_U);

    setup();
    bus.nmi_edge = 9;
    CHECK(run_until_handler(NMI_H, 20) == 12);
}

/* An NMI edge is taken one time only. HWREF: CPU-08. */
static void test_nmi_edge_once(void)
{
    setup();
    bus.nmi_edge = 0;
    CHECK(run_until_handler(NMI_H, 5) == 2);
    for (int i = 0; i < 20; i++)
        sally_cpu_step(&cpu, &bus);
    CHECK((cpu.pc & 0xFF00) == NMI_H && cpu.pc == NMI_H + 20);
}

/* CLI: the pending IRQ comes after the next instruction.
 * HWREF: CPU-09, Altirra HRM 3.4 "Clearing I with an interrupt pending". */
static void test_cli_delay(void)
{
    static const uint8_t code[] = {0x58, 0xEA, 0xEA}; /* CLI NOP NOP */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* CLI */
    CHECK(!cpu.irq_pend);
    sally_cpu_step(&cpu, &bus); /* NOP */
    CHECK(cpu.pc == PROG + 2);
    sally_cpu_step(&cpu, &bus); /* IRQ */
    CHECK(cpu.pc == IRQ_H);
    CHECK(bus.ram[0x01FE] == ((PROG + 2) & 0xFF)); /* return after the NOP */
}

/* PLP that clears I: the same one-instruction delay. HWREF: CPU-09. */
static void test_plp_delay(void)
{
    static const uint8_t code[] = {0x28, 0xEA, 0xEA}; /* PLP NOP NOP */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    cpu.s = 0xFE;
    bus.ram[0x01FF] = SP_FLAG_U; /* pulled: I clear */
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* PLP */
    CHECK(!(cpu.p & SP_FLAG_I));
    sally_cpu_step(&cpu, &bus); /* NOP */
    CHECK(cpu.pc == PROG + 2);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
}

/* CLI + SEI: the IRQ comes after SEI, and the pushed byte has I set.
 * HWREF: CPU-10, Altirra HRM 3.4 "Setting the I flag with an interrupt pending". */
static void test_cli_sei(void)
{
    static const uint8_t code[] = {0x58, 0x78, 0xEA}; /* CLI SEI NOP */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* CLI */
    sally_cpu_step(&cpu, &bus); /* SEI */
    sally_cpu_step(&cpu, &bus); /* IRQ */
    CHECK(cpu.pc == IRQ_H);
    CHECK(bus.ram[0x01FD] & SP_FLAG_I);
    CHECK(bus.ram[0x01FE] == ((PROG + 2) & 0xFF));
}

/* CLI + RTI that sets I: no IRQ. HWREF: CPU-10. */
static void test_cli_rti_sets_i(void)
{
    static const uint8_t code[] = {0x58, 0x40}; /* CLI RTI */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    cpu.s = 0xFC;
    bus.ram[0x01FD] = SP_FLAG_U | SP_FLAG_I; /* pulled P: I set */
    bus.ram[0x01FE] = 0x80;                  /* return to $0280 */
    bus.ram[0x01FF] = 0x02;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* CLI */
    sally_cpu_step(&cpu, &bus); /* RTI */
    CHECK(cpu.pc == 0x0280);
    for (int i = 0; i < 5; i++)
        sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == 0x0285); /* no IRQ */
}

/* RTI that clears I: the IRQ comes directly after RTI.
 * HWREF: CPU-09, Altirra HRM 3.4 "Clearing I with an interrupt pending". */
static void test_rti_immediate(void)
{
    static const uint8_t code[] = {0x40}; /* RTI */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    cpu.s = 0xFC;
    bus.ram[0x01FD] = SP_FLAG_U; /* pulled P: I clear */
    bus.ram[0x01FE] = 0x80;
    bus.ram[0x01FF] = 0x02;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* RTI */
    CHECK(cpu.pc == 0x0280);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
    CHECK(bus.ram[0x01FE] == 0x80); /* pushed return address $0280 */
}

/* PLP that clears I, then SEI: the HRM text says no IRQ. Altirra 4.40 (the
 * arbiter) gives the IRQ after SEI, with I set in the pushed byte. This test
 * records the Altirra behavior (docs/cpu_test_set.md section 2). */
static void test_plp_sei_altirra(void)
{
    static const uint8_t code[] = {0x28, 0x78, 0xEA}; /* PLP SEI NOP */
    setup();
    put(PROG, code, sizeof code);
    cpu.p |= SP_FLAG_I;
    cpu.s = 0xFE;
    bus.ram[0x01FF] = SP_FLAG_U;
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    sally_cpu_step(&cpu, &bus); /* PLP */
    sally_cpu_step(&cpu, &bus); /* SEI */
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
    CHECK(bus.ram[0x01FD] & SP_FLAG_I);
}

/* A taken branch with no page cross delays the interrupt by one instruction.
 * A taken branch that crosses a page does not.
 * HWREF: CPU-11, Altirra HRM 3.4 "Taken branch delay". */
static void test_branch_delay(void)
{
    /* At cycle 0: BNE +0 (taken, no page cross, cycles 0 to 2). NMI at
     * cycle 1: a 3-cycle instruction with a normal poll would see it. */
    static const uint8_t bne0[] = {0xD0, 0x00};
    setup();
    put(PROG, bne0, sizeof bne0);
    bus.nmi_edge = 1;
    sally_cpu_step(&cpu, &bus); /* BNE */
    CHECK(bus.cycle == 3);
    CHECK(!cpu.nmi_pend);
    sally_cpu_step(&cpu, &bus); /* NOP at $0202 runs first */
    CHECK(cpu.pc == PROG + 3);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == NMI_H);

    /* BNE at $02FD to $0300 (+1 from $02FF): taken, page cross, 4 cycles. */
    setup();
    bus.ram[0x02FD] = 0xD0;
    bus.ram[0x02FE] = 0x01;
    cpu.pc = 0x02FD;
    bus.nmi_edge = 1;
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == 4);
    CHECK(cpu.pc == 0x0300);
    CHECK(cpu.nmi_pend);
}

/* Poll point of each opcode: after the second-to-last cycle. An instruction
 * of n cycles (cycles 0 to n - 1) sees an NMI edge on cycle n - 2, and does
 * not see an edge on cycle n - 1. Not checked: KIL (no poll), BRK (an
 * interrupt sequence) and a taken branch with no page cross (CPU-11, see
 * test_branch_delay). The operand bytes are the $EA fill, so a taken branch
 * crosses a page here.
 * HWREF: docs/timing_contract.md CPU-07, CPU-14, Altirra HRM 3.4 "Interrupt
 * timing". */
static int is_branch(unsigned op)
{
    return (op & 0x1Fu) == 0x10u;
}

static void test_poll_points(void)
{
    unsigned op, checked = 0;
    for (op = 0; op < 256; op++) {
        uint64_t n;
        if (op == 0x00 || strcmp(sally_cpu_mnemonic((uint8_t)op), "KIL") == 0)
            continue;
        setup();
        bus.ram[PROG] = (uint8_t)op;
        sally_cpu_step(&cpu, &bus);
        n = bus.cycle;
        if (n < 2 || (is_branch(op) && n == 3))
            continue;

        setup();
        bus.ram[PROG] = (uint8_t)op;
        bus.nmi_edge = n - 2;
        sally_cpu_step(&cpu, &bus);
        if (!cpu.nmi_pend) {
            printf("FAIL poll point: opcode $%02X (%s, %u cycles): NMI on cycle %u not seen\n", op,
                   sally_cpu_mnemonic((uint8_t)op), (unsigned)n, (unsigned)(n - 2));
            failures++;
        }

        setup();
        bus.ram[PROG] = (uint8_t)op;
        bus.nmi_edge = n - 1;
        sally_cpu_step(&cpu, &bus);
        if (cpu.nmi_pend) {
            printf("FAIL poll point: opcode $%02X (%s, %u cycles): NMI on cycle %u seen\n", op,
                   sally_cpu_mnemonic((uint8_t)op), (unsigned)n, (unsigned)(n - 1));
            failures++;
        }
        checked++;
    }
    CHECK(checked > 200);
}

/* IRQ sequence from cycle s = 2. NMI at s + 3: the NMI takes over the
 * sequence. NMI at s + 4: the NMI is lost. NMI at s + 5: the IRQ handler's
 * first instruction runs, then the NMI.
 * HWREF: CPU-12, CPU-13, Altirra HRM 3.4 "Overlapping interrupts" (Figure 2),
 * 4.8 "Interrupt dispatch timing" (IRQ at cycles 5 to 9, NMI at cycle 8). */
static void test_irq_nmi_overlap(void)
{
    /* takeover */
    setup();
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    bus.nmi_edge = 5;
    sally_cpu_step(&cpu, &bus); /* NOP 0 to 1 */
    sally_cpu_step(&cpu, &bus); /* sequence 2 to 8 */
    CHECK(bus.cycle == 9);
    CHECK(cpu.pc == NMI_H);
    CHECK(!(bus.ram[0x01FD] & SP_FLAG_B));

    /* lost */
    setup();
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    bus.nmi_edge = 6;
    sally_cpu_step(&cpu, &bus);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
    for (int i = 0; i < 20; i++)
        sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H + 20); /* no NMI */

    /* after the first handler instruction */
    setup();
    bus.irq_on = 0;
    bus.irq_off = SALLY_NEVER;
    bus.nmi_edge = 7;
    sally_cpu_step(&cpu, &bus);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H + 1);
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == NMI_H);
}

/* BRK at cycle 0, NMI at cycle 3: the NMI vector, with B set in the pushed
 * byte. HWREF: CPU-12, Altirra HRM 3.4 "Overlapping interrupts". */
static void test_brk_hijack(void)
{
    static const uint8_t code[] = {0x00, 0x00};
    setup();
    put(PROG, code, sizeof code);
    bus.nmi_edge = 3;
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == 7);
    CHECK(cpu.pc == NMI_H);
    CHECK(bus.ram[0x01FD] & SP_FLAG_B);
    CHECK(bus.ram[0x01FE] == ((PROG + 2) & 0xFF));

    setup();
    put(PROG, code, sizeof code);
    bus.nmi_edge = 4; /* too late: lost */
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H);
    for (int i = 0; i < 10; i++)
        sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == IRQ_H + 10);
}

/* After an NMI sequence, the first handler instruction always runs, also if
 * a second NMI edge came during the sequence.
 * HWREF: CPU-13, Altirra HRM 3.4 "Consecutive interrupts". */
static void test_consecutive(void)
{
    setup();
    bus.nmi_edge = 0;
    sally_cpu_step(&cpu, &bus); /* NOP 0 to 1 */
    sally_cpu_step(&cpu, &bus); /* NMI sequence 2 to 8 */
    CHECK(cpu.pc == NMI_H);
    bus.nmi_edge = 6; /* a second edge during the sequence */
    bus.nmi_taken = 0;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == NMI_H + 1); /* the first handler instruction ran */
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.pc == NMI_H);
    CHECK(bus.ram[0x01FB] == ((NMI_H + 1) & 0xFF)); /* second PCL push */
}

int main(int argc, char **argv)
{
    int list = argc > 1 && strcmp(argv[1], "--list") == 0;
    test_table(list);
    if (list)
        return failures ? 1 : 0;
    test_reset();
    test_kil();
    test_ane_lxa();
    test_sh_altirra();
    test_irq_entry();
    test_nmi_latency();
    test_nmi_edge_once();
    test_cli_delay();
    test_plp_delay();
    test_cli_sei();
    test_cli_rti_sets_i();
    test_rti_immediate();
    test_plp_sei_altirra();
    test_branch_delay();
    test_poll_points();
    test_irq_nmi_overlap();
    test_brk_hijack();
    test_consecutive();
    printf("test_cpu_core: %d failures\n", failures);
    return failures ? 1 : 0;
}
