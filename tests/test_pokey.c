/*
 * test_pokey.c - slice S6: POKEY timers, timer IRQs, IRQEN timing, STIMER,
 * linked timers, the 15 kHz and 64 kHz clocks, initialization mode, the
 * polynomial counters and RANDOM, the keyboard scan, the pot scan, and the
 * audio level. Each test names its rule by the HRM chapter 5 section. The expected cycles are the HRM examples.
 *
 * The machine is the flat 64K RAM map with POKEY on page $D2. Most tests
 * set the bus cycle and access the registers directly. One test runs the
 * CPU.
 */
#include <stdio.h>
#include <string.h>

#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"
#include "antic.h"
#include "pokey.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                         \
    do {                                                                       \
        unsigned long long va_ = (unsigned long long)(a),                      \
                           vb_ = (unsigned long long)(b);                      \
        if (va_ != vb_) {                                                      \
            printf("FAIL %s:%d: %s == %llu ($%llX), expected %llu ($%llX)\n",  \
                   __func__, __LINE__, #a, va_, va_, vb_, vb_);                \
            failures++;                                                        \
        }                                                                      \
    } while (0)

enum {
    AUDF1 = 0x0, AUDC1 = 0x1, AUDF2 = 0x2, AUDC2 = 0x3, AUDF3 = 0x4, AUDC3 = 0x5, AUDCTL = 0x8,
    STIMER = 0x9, SKRES = 0xA, POTGO = 0xB, IRQEN = 0xE, SKCTL = 0xF,
    POT0 = 0x0, ALLPOT = 0x8, KBCODE = 0x9, RANDOM = 0xA, IRQST = 0xE, SKSTAT = 0xF
};

static sally_bus bus;
static sally_pokey pk;
static sally_cpu cpu;

static void boot(void)
{
    sally_bus_init(&bus);
    bus.trace = NULL;
    bus.page_kind[0xD2] = SALLY_PAGE_IO;
    pk.audio = NULL;
    sally_pokey_power_on(&pk, &bus);
    CHECK(sally_pokey_attach(&pk, &bus) == 0);
}

static void pw(uint64_t c, unsigned r, uint8_t v)
{
    bus.cycle = c;
    sally_bus_write(&bus, (uint16_t)(0xD200u + r), v);
}

static uint8_t pr(uint64_t c, unsigned r)
{
    bus.cycle = c;
    return sally_bus_read(&bus, (uint16_t)(0xD200u + r));
}

/* First cycle in [from, to) where IRQST shows bit (0 = pending), or 0. */
static uint64_t first_irq(uint64_t from, uint64_t to, uint8_t bit)
{
    uint64_t c;
    for (c = from; c < to; c++)
        if (!(pr(c, IRQST) & bit))
            return c;
    return 0;
}

/* HRM 5.5 and chapter 14 RANDOM. */
static void test_random(void)
{
    static const uint8_t after00[5] = {0x80, 0x40, 0x20, 0x10, 0x88};
    static const uint8_t wsync[5] = {0x00, 0xDF, 0xEE, 0x16, 0xB9};
    uint64_t c, z = 0;
    unsigned i;

    boot();
    CHECK_EQ(pr(10, RANDOM), 0xFF); /* initialization mode at power-on */
    pw(20, AUDCTL, 0x80);           /* 9-bit */
    pw(30, SKCTL, 0x03);
    /* HRM 5.5: STA SKCTL then LDA RANDOM (read 4 cycles after) gives $1F */
    CHECK_EQ(pr(34, RANDOM), 0x1F);

    for (c = 35; c < 35 + 511; c++)
        if (pr(c, RANDOM) == 0x00) {
            z = c;
            break;
        }
    CHECK(z != 0);
    for (i = 0; i < 5; i++)
        CHECK_EQ(pr(z + 1 + i, RANDOM), after00[i]);
    /* HRM 5.5: one sample each scan line (114 cycles) */
    for (i = 0; i < 5; i++) /* two periods later (reads go forward only) */
        CHECK_EQ(pr(z + 511u * 2u + 114u * i, RANDOM), wsync[i]);
    CHECK_EQ(pr(z + 511u * 5u, RANDOM), 0x00); /* period 511 */

    /* 17-bit: period 131071, and not 511 */
    boot();
    pw(30, SKCTL, 0x03);
    {
        uint8_t a[24], same = 1;
        for (i = 0; i < 24; i++)
            a[i] = pr(1000 + i, RANDOM);
        for (i = 0; i < 24; i++)
            same = (uint8_t)(same && pr(1000 + 131071u + i, RANDOM) == a[i]);
        CHECK(same);
        same = 1;
        for (i = 0; i < 24; i++)
            same = (uint8_t)(same && pr(1000 + 131071u + 511u + i, RANDOM) == a[i]);
        CHECK(!same);
    }

    /* HRM 5.5 "Initialization behavior": from 9 cycles after the write
     * that starts initialization mode, RANDOM is $FF. */
    {
        uint8_t r2;
        pw(200000, SKCTL, 0x00);
        r2 = pr(200001, RANDOM); /* cycle 200000 shifts normally */
        CHECK_EQ(pr(200002, RANDOM), (r2 >> 1) | 0x80); /* first forced 1 */
    }
    CHECK_EQ(pr(200009, RANDOM), 0xFF);
    CHECK_EQ(pr(200100, RANDOM), 0xFF);
}

/* HRM 5.5: the 4-bit and 5-bit patterns from the reset state. */
static void test_noise_patterns(void)
{
    static const char p4[] = "000011101100101";
    static const char p5[] = "0000011100100010101111011010011";
    char s4[16], s5[32];
    uint64_t c;
    unsigned i;
    boot();
    pw(10, SKCTL, 0x03);
    for (i = 0; i < 31; i++) {
        c = 11 + i; /* cycle 10 (the write) holds the reset state */
        bus.cycle = c;
        sally_pokey_sync(&pk); /* cycles before c done */
        if (i < 15)
            s4[i] = (char)('0' + (pk.p4 & 1u));
        s5[i] = (char)('0' + (pk.p5 & 1u));
    }
    s4[15] = 0;
    s5[31] = 0;
    CHECK(strcmp(s4, p4) == 0);
    CHECK(strcmp(s5, p5) == 0);
}

/* All timers to period $FF (no signal for 256 or more cycles). */
static void quiet(uint64_t c)
{
    pw(c, AUDF1, 0xFF);
    pw(c + 1, AUDF2, 0xFF);
    pw(c + 2, 0x4, 0xFF);
    pw(c + 3, 0x6, 0xFF);
    pw(c + 4, STIMER, 0);
}

/* Machine clock timer on channel 1, AUDF1 = n, IRQEN bit 0, STIMER on t. */
static void fast_timer(uint8_t n, uint64_t t)
{
    boot();
    pw(10, SKCTL, 0x03);
    quiet(11);
    pw(20, AUDCTL, 0x40);
    pw(21, AUDF1, n);
    pw(22, IRQEN, 0x01);
    pw(t, STIMER, 0);
}

/* HRM 5.3 "Timer period", "Reload timing", "STIMER preemption",
 * Figure 8. */
static void test_timer_fast(void)
{
    const uint64_t T = 100;

    fast_timer(0, T);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 8);

    fast_timer(5, T);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 13);

    /* Period 4 with AUDF1 = 0, and the 4-cycle enable rule (HRM 5.7):
     * an enable on T + 9 is too late for the IRQ on T + 12, an enable on
     * T + 8 is in time. */
    fast_timer(0, T);
    pw(23, IRQEN, 0x00);
    pw(T + 9, IRQEN, 0x01);
    CHECK_EQ(first_irq(T + 10, T + 40, 0x01), T + 16);
    fast_timer(0, T);
    pw(23, IRQEN, 0x00);
    pw(T + 8, IRQEN, 0x01);
    CHECK_EQ(first_irq(T + 9, T + 40, 0x01), T + 12);

    /* Disable rule (HRM 5.7): a disable 1 cycle before the IRQ is too late,
     * a disable 2 cycles before is in time. */
    fast_timer(0, T);
    pw(T + 7, IRQEN, 0x00);
    CHECK_EQ(first_irq(T + 8, T + 12, 0x01), T + 8);
    fast_timer(0, T);
    pw(T + 6, IRQEN, 0x00);
    CHECK_EQ(first_irq(T + 7, T + 40, 0x01), 0);

    /* STIMER preemption: a second STIMER 4 cycles before the IRQ stops it. */
    fast_timer(0, T);
    pw(T + 4, STIMER, 0);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 12);
    fast_timer(0, T);
    pw(T + 5, STIMER, 0);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 8);

    /* AUDF deadline: 1 cycle before the reload on T + 3. */
    fast_timer(0, T);
    pw(T + 2, AUDF1, 5);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 13);
    fast_timer(0, T);
    pw(T + 3, AUDF1, 5);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 8);
}

/* HRM 5.3 "Linked timers", "Linked timer fire timing", Figure 8. */
static void test_timer_linked(void)
{
    const uint64_t T = 100;

    boot();
    pw(10, SKCTL, 0x03);
    quiet(11);
    pw(20, AUDCTL, 0x50);
    pw(21, AUDF1, 0);
    pw(22, AUDF2, 0);
    pw(23, IRQEN, 0x03);
    pw(T, STIMER, 0);
    CHECK_EQ(first_irq(T, T + 40, 0x01), T + 8);
    CHECK_EQ(first_irq(T, T + 40, 0x02), T + 11);
    pw(T + 12, IRQEN, 0x00);
    pw(T + 13, IRQEN, 0x03);
    CHECK_EQ(first_irq(T + 14, T + 40, 0x01), T + 15); /* period N + 7 */
    CHECK_EQ(first_irq(T + 16, T + 40, 0x02), T + 18);

    /* N = $0140: period N + 7; timer 1 fires AUDF2 + 1 times. */
    boot();
    pw(10, SKCTL, 0x03);
    quiet(11);
    pw(20, AUDCTL, 0x50);
    pw(21, AUDF1, 0x40);
    pw(22, AUDF2, 0x01);
    pw(23, IRQEN, 0x03);
    pw(T, STIMER, 0);
    CHECK_EQ(first_irq(T, T + 400, 0x01), T + 3 + 0x41 + 4);
    pw(T + 80, IRQEN, 0x02);
    pw(T + 81, IRQEN, 0x03);
    CHECK_EQ(first_irq(T + 82, T + 400, 0x01), T + 3 + 0x41 + 256 + 4);
    CHECK_EQ(first_irq(T + 329, T + 400, 0x02), T + 4 + 0x140 + 7);
}

/* HRM 5.2 "Clock reset timing" (IRQ 24 and 83 cycles after
 * the SKCTL write), 5.3 "Timer period" ((N + 1) x 28 and x 114). */
static void test_timer_slow(void)
{
    const uint64_t W = 200;

    boot();
    pw(10, IRQEN, 0x01);
    pw(W, SKCTL, 0x03);
    CHECK_EQ(first_irq(W, W + 200, 0x01), W + 24);
    pw(W + 30, IRQEN, 0x00);
    pw(W + 31, IRQEN, 0x01);
    CHECK_EQ(first_irq(W + 32, W + 200, 0x01), W + 52);

    boot();
    pw(10, IRQEN, 0x01);
    pw(11, AUDCTL, 0x01);
    pw(W, SKCTL, 0x03);
    CHECK_EQ(first_irq(W, W + 400, 0x01), W + 83);

    /* AUDF1 = 2 on 15 kHz: period 3 x 114. STIMER does not move the
     * clock phase: the IRQs stay on W + 83 + 114k. */
    boot();
    pw(11, AUDCTL, 0x01);
    pw(12, AUDF1, 2);
    pw(W, SKCTL, 0x03);
    pw(W + 100, STIMER, 0);
    pw(W + 101, IRQEN, 0x01);
    CHECK_EQ(first_irq(W + 102, W + 1000, 0x01), W + 83 + 114 * 3);

    /* Initialization mode stops the slow clocks. */
    boot();
    pw(10, IRQEN, 0x01);
    CHECK_EQ(first_irq(20, 1000, 0x01), 0);
}

/* HRM 5.7, chapter 14 IRQEN and IRQST; the bus line and the sync
 * hook (ARCHITECTURE catch-up invariant 2). */
static void test_irq_line(void)
{
    const uint64_t T = 100;
    fast_timer(0, T);
    /* No POKEY access after STIMER: the poll itself brings POKEY up. */
    CHECK(!sally_bus_irq_at(&bus, T + 8));
    CHECK(sally_bus_irq_at(&bus, T + 9));
    CHECK_EQ(bus.irq_on, T + 8);
    /* The line stays asserted until IRQEN clears the bit. */
    CHECK(sally_bus_irq_at(&bus, T + 30));
    /* A disable 1 cycle before the IRQ on T + 32 is too late (HRM 5.7
     * "Enable/disable timing": the one-cycle window). */
    pw(T + 31, IRQEN, 0x00);
    CHECK_EQ(pr(T + 32, IRQST), 0xF6);
    pw(T + 33, IRQEN, 0x00);
    CHECK_EQ(pr(T + 34, IRQST), 0xF7);
    CHECK(!sally_bus_irq_at(&bus, T + 35));
    CHECK_EQ(pr(T + 60, IRQST), 0xF7);

    /* A sync device can give a cycle before a later source: the line
     * starts on the earlier cycle. */
    boot();
    bus.cycle = 100;
    sally_bus_set_irq(&bus, SALLY_IRQ_PIA_A, 1);
    sally_bus_set_irq_at(&bus, SALLY_IRQ_POKEY, 1, 90);
    CHECK_EQ(bus.irq_on, 90);

    /* Bit 3 (serial output idle) asserts the line at once. */
    boot();
    CHECK_EQ(pr(5, IRQST), 0xF7);
    pw(10, IRQEN, 0x08);
    CHECK(sally_bus_irq_at(&bus, 11));
    pw(12, IRQEN, 0x00);
    CHECK(!sally_bus_irq_at(&bus, 13));
}

/* A CPU program: CLI, then NOP. The timer IRQ shows on cycle F. The CPU
 * takes it after an instruction if F is on or before the second-to-last
 * cycle. HRM 5.7 gives 2 to 3 cycles from the IRQ to the sequence; the core
 * uses 2, the atari800 value (src/cpu.c). */
static void test_cpu_irq(void)
{
    uint16_t a = 0x2000;
    uint64_t F;
    boot();
    /* LDA #$40 STA AUDCTL LDA #3 STA SKCTL LDA #1 STA STIMER STA IRQEN CLI
     * then NOP forever */
    static const uint8_t prog[] = {0xA9, 0x40, 0x8D, 0x08, 0xD2, 0xA9, 0x03, 0x8D, 0x0F, 0xD2,
                                   0xA9, 0x01, 0x8D, 0x09, 0xD2, 0x8D, 0x0E, 0xD2, 0x58};
    memcpy(&bus.ram[a], prog, sizeof prog);
    memset(&bus.ram[a + sizeof prog], 0xEA, 64);
    bus.ram[0xFFFE] = 0x00;
    bus.ram[0xFFFF] = 0x30;
    bus.ram[0x3000] = 0xEA;
    memset(&cpu, 0, sizeof cpu);
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U | SP_FLAG_I;
    cpu.pc = a;
    while (cpu.pc != 0x3000 && bus.cycle < 200)
        sally_cpu_step(&cpu, &bus);
    CHECK_EQ(cpu.pc, 0x3000);
    /* STA STIMER writes on cycle 17, STA IRQEN on cycle 21 (in time for an
     * IRQ on 25, HRM 5.7). CLI is cycles 22-23. F = 17 + 8 = 25. The NOP on
     * 24-25 polls on 25: F is not before it. The NOP on 26-27 is the first
     * with F on or before its second-to-last cycle. The 7-cycle sequence
     * is cycles 28 to 34. */
    F = 25;
    CHECK_EQ(bus.irq_on, F);
    CHECK_EQ(bus.cycle, 35);
}

/* HRM 5.8 "Scan algorithm", "Key press detection", "Keyboard
 * overruns", "Control/Shift/Break scan", "Keyboard debounce". */
static void test_keyboard(void)
{
    const uint64_t W = 1000;
    const uint64_t K0 = W + 81; /* first scan: counter 0 */
    uint64_t press;

    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3F, 1); /* A */
    pw(W, SKCTL, 0x03);
    /* code $3F is scanned on tick 63, again on tick 127 */
    press = K0 + 114u * 127u;
    CHECK_EQ(first_irq(W, press + 200, 0x40), press + 1);
    CHECK_EQ(pr(press + 2, KBCODE), 0x3F);
    CHECK_EQ(pr(press + 2, SKSTAT) & 0x04, 0x00);
    /* Release: two scans with the key up, on ticks 191 and 255 */
    bus.cycle = press + 10;
    sally_pokey_set_key(&pk, 0x3F, 0);
    CHECK_EQ(pr(K0 + 114u * 255u, SKSTAT) & 0x04, 0x00);
    CHECK_EQ(pr(K0 + 114u * 255u + 1u, SKSTAT) & 0x04, 0x04);

    /* Shift and Control are latched on codes $10 and $00. */
    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3F, 1);
    sally_pokey_set_shift(&pk, 1);
    sally_pokey_set_ctrl(&pk, 1);
    pw(W, SKCTL, 0x03);
    CHECK_EQ(pr(press + 2, KBCODE), 0xFF);
    CHECK_EQ(pr(press + 2, SKSTAT) & 0x08, 0x00);

    /* Overrun: a new key while the keyboard IRQ is pending. */
    bus.cycle = press + 10;
    sally_pokey_set_key(&pk, 0x3F, 0);
    sally_pokey_set_key(&pk, 0x00, 1); /* L */
    CHECK_EQ(pr(press + 10, SKSTAT) & 0x40, 0x40);
    CHECK_EQ(pr(press + 114u * 300u, SKSTAT) & 0x40, 0x00);
    CHECK_EQ(pr(press + 114u * 300u, KBCODE) & 0x3F, 0x00);
    pw(press + 114u * 300u + 1u, SKRES, 0);
    CHECK_EQ(pr(press + 114u * 300u + 2u, SKSTAT) & 0x40, 0x40);

    /* Debounce on: two keys down never register. */
    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3F, 1);
    sally_pokey_set_key(&pk, 0x00, 1);
    pw(W, SKCTL, 0x03);
    CHECK_EQ(first_irq(W, W + 114u * 1000u, 0x40), 0);

    /* Break: IRQST bit 7 on the scan of code $30, one time for each press. */
    boot();
    pw(10, IRQEN, 0x80);
    sally_pokey_set_break(&pk, 1);
    pw(W, SKCTL, 0x03);
    CHECK_EQ(first_irq(W, W + 114u * 100u, 0x80), K0 + 114u * 0x30u + 1u);
    pw(K0 + 114u * 0x31u, IRQEN, 0x00);
    pw(K0 + 114u * 0x31u + 1u, IRQEN, 0x80);
    CHECK_EQ(first_irq(K0 + 114u * 0x31u + 2u, K0 + 114u * 200u, 0x80), 0);

    /* Debounce off: the compare always passes, so two keys with
     * consecutive codes register (HRM 5.8 "Keyboard debounce"); one key
     * alone does not. */
    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3E, 1);
    sally_pokey_set_key(&pk, 0x3F, 1);
    pw(W, SKCTL, 0x02);
    CHECK_EQ(first_irq(W, W + 114u * 100u, 0x40), K0 + 114u * 63u + 1u);
    CHECK_EQ(pr(K0 + 114u * 64u, KBCODE), 0x3F);
    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3F, 1);
    pw(W, SKCTL, 0x02);
    CHECK_EQ(first_irq(W, W + 114u * 300u, 0x40), 0);

    /* Scan off (SKCTL bit 1 = 0): no key, SKSTAT bit 2 = 1. */
    boot();
    pw(10, IRQEN, 0x40);
    sally_pokey_set_key(&pk, 0x3F, 1);
    pw(W, SKCTL, 0x01);
    CHECK_EQ(first_irq(W, W + 114u * 300u, 0x40), 0);
    CHECK_EQ(pr(W + 114u * 300u, SKSTAT) & 0x04, 0x04);
}

/* HRM 5.9, chapter 14 POTGO, POT0-POT7, ALLPOT. */
static void test_pots(void)
{
    const uint64_t W = 1000, K0 = W + 81;
    boot();
    sally_pokey_set_pot(&pk, 0, 10);
    pw(W, SKCTL, 0x03);
    pw(W + 10, POTGO, 0);
    CHECK_EQ(pr(W + 11, ALLPOT), 0xFF);
    CHECK_EQ(pr(K0 + 114u * 9u + 1u, POT0), 10);
    CHECK_EQ(pr(K0 + 114u * 9u + 1u, ALLPOT), 0xFE);
    CHECK_EQ(pr(K0 + 114u * 227u + 1u, POT0 + 1), 228);
    CHECK_EQ(pr(K0 + 114u * 227u + 1u, ALLPOT), 0x00);
    CHECK_EQ(pr(K0 + 114u * 300u, POT0), 10);
}

/* HRM 5.3 "Distortion", "Volume-only mode", "Resetting the timers": the
 * fixed-point audio level. */
static void test_audio(void)
{
    static sally_audio_step steps[64];
    static sally_audio_log log;
    const uint64_t T = 100;
    log.steps = steps;
    log.cap = 64;
    log.count = 0;
    log.lost = 0;

    /* Pure tone on channel 1 at the machine clock, AUDF1 = 0: the output
     * changes on each signal (each 4 cycles). After STIMER, channel 1 is
     * off (the high-pass XOR inverts it). */
    boot();
    pw(10, SKCTL, 0x03);
    quiet(11);
    pw(20, AUDCTL, 0x40);
    pw(21, AUDF1, 0);
    pw(22, AUDC1, 0xAF);
    pw(T, STIMER, 0);
    pk.audio = &log;
    bus.cycle = T + 30;
    sally_pokey_sync(&pk);
    CHECK(log.count >= 4);
    if (log.count >= 4) {
        CHECK_EQ(steps[0].level, 15);
        CHECK_EQ(steps[1].cycle - steps[0].cycle, 4);
        CHECK_EQ(steps[1].level, 0);
        CHECK_EQ(steps[2].level, 15);
        CHECK_EQ(steps[3].cycle - steps[2].cycle, 4);
    }
    /* STIMER turns channel 1 off: the last level on T + 4 is 0. */
    log.count = 0;
    pw(T + 40, STIMER, 0);
    bus.cycle = T + 44;
    sally_pokey_sync(&pk);
    CHECK_EQ(pk.level, 0);

    /* Channel 3 pure tone: on after STIMER. Volume-only: always on. */
    boot();
    pw(10, SKCTL, 0x03);
    pw(11, AUDC3, 0xA5);
    pw(12, AUDC2, 0x13);
    pw(T, STIMER, 0);
    bus.cycle = T + 4;
    sally_pokey_sync(&pk);
    CHECK_EQ(pk.level, 5 + 3);

    /* Determinism: the same writes give the same steps. */
    {
        static sally_audio_step s2[64];
        static sally_audio_log l2;
        size_t n, i;
        int same = 1;
        log.count = 0;
        boot();
        pk.audio = &log;
        pw(10, SKCTL, 0x03);
        pw(11, AUDCTL, 0x40);
        pw(12, AUDC1, 0x0F); /* poly-5 clocked noise */
        pw(13, AUDF1, 3);
        pw(T, STIMER, 0);
        bus.cycle = 4000;
        sally_pokey_sync(&pk);
        n = log.count;
        l2.steps = s2;
        l2.cap = 64;
        l2.count = 0;
        l2.lost = 0;
        boot();
        pk.audio = &l2;
        pw(10, SKCTL, 0x03);
        pw(11, AUDCTL, 0x40);
        pw(12, AUDC1, 0x0F);
        pw(13, AUDF1, 3);
        pw(T, STIMER, 0);
        for (i = 200; i <= 4000; i += 37) { /* catch up in different steps */
            bus.cycle = i;
            sally_pokey_sync(&pk);
        }
        bus.cycle = 4000;
        sally_pokey_sync(&pk);
        CHECK(n > 4);
        CHECK_EQ(l2.count, n);
        for (i = 0; i < n && i < l2.count; i++)
            same = same && s2[i].cycle == steps[i].cycle && s2[i].level == steps[i].level;
        CHECK(same);
    }
    pk.audio = NULL;
}

/* HRM 5.1 (mirrors, $FF for no register) and the fixed power-on state
 * (sally_pokey_power_on in core/pokey.h). */
static void test_registers(void)
{
    boot();
    CHECK_EQ(pr(5, IRQST), 0xF7);
    CHECK_EQ(pr(6, SKSTAT), 0xFF);
    CHECK_EQ(pr(7, KBCODE), 0x00);
    CHECK_EQ(pr(8, 0x0B), 0xFF);
    CHECK_EQ(pr(9, 0x0C), 0xFF);
    bus.cycle = 10;
    CHECK_EQ(sally_bus_read(&bus, 0xD21E), 0xF7); /* mirror of IRQST */
}

/* FR-69: the level log of each channel, and the POKEY audio registers in
 * the register log. */
static void test_channel_logs(void)
{
    static sally_audio_step s1[64], s3[64];
    static sally_audio_log l1, l3;
    static sally_reglog_entry entries[16];
    static sally_reglog rlog;
    static sally_antic antic;
    const uint64_t T = 100;
    l1.steps = s1;
    l1.cap = 64;
    l3.steps = s3;
    l3.cap = 64;
    l1.count = l3.count = 0;
    sally_reglog_init(&rlog, entries, 16);

    boot();
    memset(&antic, 0, sizeof antic);
    antic.frame = 7;
    antic.y = 30;
    antic.x = 40;
    pk.antic = &antic;
    pk.log = &rlog;
    pk.chan_audio[2] = &l3;
    pw(10, SKCTL, 0x03);
    pw(11, AUDC3, 0x15); /* channel 3 volume-only, volume 5 */
    pw(12, AUDCTL, 0x40);
    pw(13, AUDF1, 0);
    pw(14, AUDC1, 0xAF); /* channel 1 pure tone, volume 15 */
    pw(T, STIMER, 0);
    pk.chan_audio[0] = &l1; /* channel 1 from STIMER on */
    bus.cycle = T + 30;
    sally_pokey_sync(&pk);
    /* Channel 3 is on with level 5 and stays on. */
    CHECK_EQ(l3.count, 1);
    if (l3.count >= 1)
        CHECK_EQ(s3[0].level, 5);
    /* Channel 1 changes between 15 and 0 each 4 cycles. */
    CHECK(l1.count >= 4);
    if (l1.count >= 4) {
        unsigned k;
        for (k = 1; k < 4; k++) {
            CHECK_EQ(s1[k].level, s1[k - 1].level == 15 ? 0 : 15);
            CHECK_EQ(s1[k].cycle - s1[k - 1].cycle, 4);
        }
    }
    /* The mixed level is the sum of the channel levels. */
    CHECK_EQ(pk.level, pk.chan_level[0] + 5);
    /* Register log: SKCTL, AUDC3, AUDCTL, AUDF1, AUDC1, STIMER (6 writes),
     * with the ANTIC position. */
    CHECK_EQ(rlog.count, 6);
    if (rlog.count == 6) {
        CHECK_EQ(entries[0].addr, 0xD20F);
        CHECK_EQ(entries[1].addr, 0xD205);
        CHECK_EQ(entries[1].value, 0x15);
        CHECK_EQ(entries[5].addr, 0xD209);
        CHECK_EQ(entries[5].frame, 7);
        CHECK_EQ(entries[5].line, 30);
        CHECK_EQ(entries[5].cycle, 40);
    }
    /* IRQEN is not an audio register: not in the log. */
    pw(T + 40, IRQEN, 0x00);
    CHECK_EQ(rlog.count, 6);
    pk.log = NULL;
    pk.antic = NULL;
    pk.chan_audio[0] = pk.chan_audio[2] = NULL;
}

int main(void)
{
    test_random();
    test_noise_patterns();
    test_timer_fast();
    test_timer_linked();
    test_timer_slow();
    test_irq_line();
    test_cpu_irq();
    test_keyboard();
    test_pots();
    test_audio();
    test_channel_logs();
    test_registers();
    if (failures) {
        printf("test_pokey: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_pokey: all tests passed\n");
    return 0;
}
