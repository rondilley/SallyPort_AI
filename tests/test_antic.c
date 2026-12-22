/*
 * test_antic.c - slice S4: ANTIC display list, DMA steal map, DMA halts,
 * NMI (DLI, VBI), WSYNC and VCOUNT. Each test names its rule and the
 * HRM chapter 4 section.
 *
 * The machine is the flat 64K RAM map with ANTIC on page $D4. A wrapper
 * around the ANTIC clock function records the cycles where the CPU does not
 * get the bus.
 */
#include <stdio.h>
#include <string.h>

#include "antic.h"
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

#define LINE 114u
#define FRAME (262u * LINE)
#define CYC(l, x) ((uint64_t)(l) * LINE + (uint64_t)(x))

static sally_bus bus;
static sally_antic an;
static sally_cpu cpu;
static uint8_t halted[2u * FRAME];

static int log_clock(void *ctx, sally_bus *b)
{
    int h = sally_antic_clock(ctx, b);
    if (b->cycle < sizeof halted)
        halted[b->cycle] = (uint8_t)h;
    return h;
}

static int boot_pal; /* 1: the next boot() is a PAL ANTIC */

static void boot(void)
{
    sally_bus_init(&bus);
    bus.trace = NULL;
    bus.page_kind[0xD4] = SALLY_PAGE_IO;
    memset(halted, 0, sizeof halted);
    sally_antic_power_on(&an, &bus, boot_pal);
    CHECK(sally_antic_attach(&an, &bus) == 0);
    sally_bus_set_clock(&bus, log_clock, &an);
    memset(&cpu, 0, sizeof cpu);
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U | SP_FLAG_I;
    bus.ram[0xFFFA] = 0x00; /* NMI vector $0700 */
    bus.ram[0xFFFB] = 0x07;
}

/* ANTIC alone up to and including cycle c, one cycle at a time. */
static void run_to(uint64_t c)
{
    uint64_t t;
    for (t = an.next; t <= c; t++) {
        bus.cycle = t;
        (void)log_clock(&an, &bus);
    }
    bus.cycle = c;
}

/* A CPU write to an ANTIC register on cycle c (no CPU). */
static void wreg(uint64_t c, unsigned reg, uint8_t v)
{
    run_to(c);
    sally_antic_write(&an, &bus, (uint16_t)(0xD400u + reg), v);
}

static uint8_t rreg(uint64_t c, unsigned reg)
{
    run_to(c);
    return sally_antic_read(&an, &bus, (uint16_t)(0xD400u + reg));
}

static unsigned halts(uint64_t from, uint64_t to)
{
    unsigned n = 0;
    uint64_t c;
    for (c = from; c < to; c++)
        n += halted[c];
    return n;
}

/* Display list at $1000. Registers are set on cycle 0. */
static void dlist(const uint8_t *dl, size_t n, uint8_t dmactl)
{
    memcpy(&bus.ram[0x1000], dl, n);
    sally_antic_write(&an, &bus, 0xD402, 0x00);
    sally_antic_write(&an, &bus, 0xD403, 0x10);
    sally_antic_write(&an, &bus, 0xD400, dmactl);
}

static const uint8_t dl_mode2[] = {0x42, 0x00, 0x20, 0x41, 0x00, 0x10};

/* ---- Steal map ------------------------------------------------------------ */

/* HRM 4.11, 4.13, 4.14: refresh, P/M, display list and playfield fetch
 * cycles, virtual fetches. Mode 2, wide, P/M on. */
static void test_steal_mode2_wide(void)
{
    unsigned x;
    boot();
    dlist(dl_mode2, sizeof dl_mode2, 0x3F);
    run_to(CYC(10, 0));
    for (x = 0; x < 8; x++)
        CHECK(halted[CYC(8, x)] == 1);
    CHECK(halted[CYC(8, 8)] == 0 && halted[CYC(8, 9)] == 0 && halted[CYC(8, 11)] == 0);
    for (x = 10; x <= 104; x += 2)
        CHECK(halted[CYC(8, x)] == 1); /* names */
    for (x = 13; x <= 105; x += 2)
        CHECK(halted[CYC(8, x)] == 1); /* character data */
    CHECK(halted[CYC(8, 106)] == 1);   /* the only refresh */
    for (x = 107; x < LINE; x++)
        CHECK(halted[CYC(8, x)] == 0); /* 107 is a virtual fetch */
    CHECK(halts(CYC(8, 0), CYC(9, 0)) == 8u + 48u + 47u + 1u);

    /* Line 9: no display list fetch, character data only, 9 refreshes. */
    CHECK(halted[CYC(9, 1)] == 0 && halted[CYC(9, 6)] == 0 && halted[CYC(9, 7)] == 0);
    for (x = 26; x <= 58; x += 4)
        CHECK(halted[CYC(9, x)] == 1);
    CHECK(halts(CYC(9, 0), CYC(10, 0)) == 5u + 47u + 9u);
}

/* HRM 4.14 "Memory refresh DMA": a blocked refresh waits; the next
 * requests are dropped. */
static void test_refresh_blocked(void)
{
    static const uint8_t dl_n[] = {0x42, 0x00, 0x20, 0x41, 0x00, 0x10};
    unsigned x, n;
    boot();
    dlist(dl_n, sizeof dl_n, 0x22); /* normal width */
    run_to(CYC(8, 113));
    for (x = 0, n = 0; x < LINE; x++)
        n += (an.pat[x] & SALLY_DMA_REFRESH) ? 1u : 0u;
    CHECK(n == 1 && (an.pat[98] & SALLY_DMA_REFRESH));

    boot();
    dlist(dl_n, sizeof dl_n, 0x21); /* narrow width */
    run_to(CYC(8, 113));
    for (x = 0, n = 0; x < LINE; x++)
        n += (an.pat[x] & SALLY_DMA_REFRESH) ? 1u : 0u;
    CHECK(n == 2 && (an.pat[25] & SALLY_DMA_REFRESH) && (an.pat[90] & SALLY_DMA_REFRESH));

    /* Vertical blank: 9 refreshes at 25 to 57. */
    run_to(CYC(250, 113));
    for (x = 25; x <= 57; x += 4)
        CHECK(halted[CYC(250, x)] == 1);
    CHECK(halts(CYC(250, 0), CYC(251, 0)) == 9);
}

/* The CPU gets exactly the cycles that ANTIC does not use. */
static void test_cpu_gets_free_cycles(void)
{
    uint64_t start = CYC(8, 0), end;
    unsigned nops = 0;
    boot();
    dlist(dl_mode2, sizeof dl_mode2, 0x3F);
    memset(&bus.ram[0x0600], 0xEA, 0x200); /* NOP */
    cpu.pc = 0x0600;
    bus.cycle = start;
    while (bus.cycle < CYC(10, 0)) {
        sally_cpu_step(&cpu, &bus);
        nops++;
    }
    end = bus.cycle;
    CHECK(end - start == 2u * nops + halts(start, end));
}

/* HRM 2.3 "Floating data bus" (the core follows Altirra): a DMA cycle puts
 * its byte on the data bus. A refresh cycle does not change the bus (HRM 4.14). */
static void test_dma_bus_value(void)
{
    boot();
    bus.ram[0x2000] = 0x5A;
    bus.ram[0xE000 + 0x5A * 8] = 0xC3;
    dlist(dl_mode2, sizeof dl_mode2, 0x23);
    wreg(CYC(0, 50), 0x09, 0xE0); /* CHBASE */
    run_to(CYC(8, 10));
    CHECK(halted[CYC(8, 10)] == 1 && bus.data == 0x5A);
    run_to(CYC(8, 13));
    CHECK(halted[CYC(8, 13)] == 1 && bus.data == 0xC3);
    CHECK(an.pf_data[0] == 0x5A && an.pf_char[0] == 0xC3);

    run_to(CYC(250, 24));
    bus.data = 0x33;
    run_to(CYC(250, 25));
    CHECK(halted[CYC(250, 25)] == 1 && bus.data == 0x33);
}

/* HRM 4.11 "Character sets": a CHBASE write has its effect 2 cycles later. */
static void test_chbase_delay(void)
{
    boot();
    wreg(CYC(0, 50), 0x09, 0xE0);
    run_to(CYC(0, 51));
    CHECK(an.char_base128 == 0x0000);
    run_to(CYC(0, 52));
    CHECK(an.char_base128 == 0xE000);
}

/* HRM 4.13: P/M DMA addresses and lines. A disable on cycle 113 is
 * too late for the missile DMA at cycle 0. */
static void test_pm_dma(void)
{
    unsigned i;
    boot();
    bus.ram[0x4300 + 20] = 0x11;
    for (i = 0; i < 4; i++)
        bus.ram[0x4400 + 0x100 * i + 20] = (uint8_t)(0x22 + 0x11 * i);
    wreg(0, 0x07, 0x40); /* PMBASE */
    wreg(0, 0x00, 0x18); /* players, one-line resolution */
    run_to(CYC(20, 6));
    CHECK(an.missile == 0x11);
    CHECK(an.player[0] == 0x22 && an.player[3] == 0x55);
    CHECK(halted[CYC(20, 0)] && halted[CYC(20, 2)] && halted[CYC(20, 5)]);
    CHECK(!halted[CYC(20, 1)] && !halted[CYC(20, 6)]);
    CHECK(!halted[CYC(7, 0)] && !halted[CYC(7, 2)]);

    boot();
    bus.ram[0x4000 + 0x180 + 10] = 0x66;
    bus.ram[0x4200 + 0x80 * 2 + 10] = 0x77;
    wreg(0, 0x07, 0x40);
    wreg(0, 0x00, 0x0C); /* two-line resolution */
    run_to(CYC(20, 6));
    CHECK(an.missile == 0x66 && an.player[2] == 0x77);
    run_to(CYC(248, 6));
    CHECK(!halted[CYC(248, 0)] && !halted[CYC(248, 2)]);

    boot();
    wreg(0, 0x00, 0x04); /* missiles only */
    wreg(CYC(19, 113), 0x00, 0x00);
    run_to(CYC(21, 1));
    CHECK(halted[CYC(20, 0)] == 1);
    CHECK(halted[CYC(21, 0)] == 0);
}

/* HRM 4.11 "Dynamic changes to playfield width": a width change that comes before the start or stop has an
 * effect. A change after it does not. Mode F, normal width. */
static void test_width_change(void)
{
    static const uint8_t dl_f[] = {0x4F, 0x00, 0x20, 0x41, 0x00, 0x10};
    boot();
    dlist(dl_f, sizeof dl_f, 0x22);
    wreg(CYC(8, 16), 0x00, 0x21); /* narrow: first fetch 28 */
    run_to(CYC(8, 40));
    CHECK(halted[CYC(8, 20)] == 0 && halted[CYC(8, 28)] == 1);

    boot();
    dlist(dl_f, sizeof dl_f, 0x22);
    wreg(CYC(8, 17), 0x00, 0x21); /* too late: the start stays at 20 */
    run_to(CYC(8, 40));
    CHECK(halted[CYC(8, 20)] == 1);

    boot();
    dlist(dl_f, sizeof dl_f, 0x22);
    wreg(CYC(8, 96), 0x00, 0x21); /* stop moves to 92: no fetch at 98 */
    run_to(CYC(8, 113));
    CHECK(halted[CYC(8, 98)] == 0);

    boot();
    dlist(dl_f, sizeof dl_f, 0x22);
    wreg(CYC(8, 97), 0x00, 0x21); /* too late: the stop stays at 100 */
    run_to(CYC(8, 113));
    CHECK(halted[CYC(8, 98)] == 1);
}

/* HRM 4.7, 4.14 "Virtual DMA cycles": HSCROL moves DMA; fetches at 106 and after are virtual
 * but load the bus value and increment the memory scan counter. */
static void test_hscroll_virtual(void)
{
    static const uint8_t dl_fh[] = {0x5F, 0x00, 0x20, 0x41, 0x00, 0x10};
    unsigned i;
    boot();
    for (i = 0; i < 64; i++)
        bus.ram[0x2000 + i] = (uint8_t)(0x80 + i);
    dlist(dl_fh, sizeof dl_fh, 0x22); /* normal + HSCROL = wide */
    wreg(0, 0x04, 14);
    run_to(CYC(8, 113));
    run_to(CYC(9, 0));
    CHECK(halted[CYC(8, 12)] == 0 && halted[CYC(8, 19)] == 1);
    CHECK(halted[CYC(8, 105)] == 1);
    CHECK(halted[CYC(8, 107)] == 0 && halted[CYC(8, 113)] == 0);
    CHECK(an.pat[107] & SALLY_DMA_VIRTUAL);
    CHECK(an.scan_off == 48);
    CHECK(an.pf_data[43] == 0x80 + 43);
    CHECK(an.pf_data[44] == 0x80 + 43); /* the bus value, not memory */

    /* HSCROL 12: fetches on even cycles from 18. The fetch on 106 is the
     * first virtual fetch. */
    boot();
    dlist(dl_fh, sizeof dl_fh, 0x22);
    wreg(0, 0x04, 12);
    run_to(CYC(9, 0));
    CHECK(halted[CYC(8, 18)] == 1 && halted[CYC(8, 104)] == 1);
    CHECK(halted[CYC(8, 106)] == 0 && (an.pat[106] & SALLY_DMA_VIRTUAL));
    CHECK(an.scan_off == 48);
}

/* ---- Display list ---------------------------------------------------------- */

/* HRM 4.6: the display list counter wraps in its 1K block. */
static void test_dl_wrap(void)
{
    boot();
    bus.ram[0x13FF] = 0x00;
    sally_antic_write(&an, &bus, 0xD402, 0xFF);
    sally_antic_write(&an, &bus, 0xD403, 0x13);
    sally_antic_write(&an, &bus, 0xD400, 0x20);
    run_to(CYC(8, 2));
    CHECK(an.dlist == 0x1000);
}

/* HRM 4.6, 4.14: the memory scan counter wraps in its 4K block. */
static void test_scan_wrap(void)
{
    static const uint8_t dl[] = {0x4F, 0xF8, 0x2F, 0x41, 0x00, 0x10};
    boot();
    bus.ram[0x2FFF] = 0xA7;
    bus.ram[0x2000] = 0xB8;
    bus.ram[0x3000] = 0xC9;
    dlist(dl, sizeof dl, 0x22);
    run_to(CYC(9, 0));
    CHECK(an.pf_data[7] == 0xA7 && an.pf_data[8] == 0xB8);
    CHECK(an.scan_base == 0x2000 && an.scan_off == 0x020);
}

/* HRM 4.8, 4.14: JVB is fetched one time; $C1 gives a DLI on each line. */
static void test_jvb(void)
{
    static const uint8_t dl[] = {0x00, 0xC1, 0x00, 0x10};
    unsigned l;
    boot();
    dlist(dl, sizeof dl, 0x20);
    wreg(0, 0x0E, 0x80);
    run_to(CYC(8, 9));
    CHECK(bus.nmi_edge == SALLY_NEVER); /* no DLI on line 8 */
    for (l = 9; l < 248; l++) {
        run_to(CYC(l, 9));
        CHECK(bus.nmi_edge == CYC(l, 8));
        bus.nmi_taken = 1;
    }
    run_to(CYC(250, 0));
    CHECK(halted[CYC(9, 1)] == 1 && halted[CYC(9, 6)] == 1 && halted[CYC(9, 7)] == 1);
    CHECK(halts(CYC(10, 0), CYC(248, 0)) == 238u * 9u); /* refresh only */
    CHECK(an.dlist == 0x1000);
}

/* HRM 4.6: with DMACTL bit 5 off, ANTIC uses the last instruction again, with
 * no fetch and no LMS. */
static void test_dl_dma_off(void)
{
    static const uint8_t dl[] = {0x42, 0x00, 0x20, 0x02, 0x41, 0x00, 0x10};
    boot();
    dlist(dl, sizeof dl, 0x22);
    wreg(CYC(15, 100), 0x00, 0x02);
    run_to(CYC(16, 113));
    CHECK(halted[CYC(16, 1)] == 0 && halted[CYC(16, 6)] == 0);
    CHECK(an.dlist == 0x1003);
    CHECK(an.ir == 0x42);
    CHECK(halted[CYC(16, 18)] == 1); /* mode 2 fetches go on */
}

/* HRM 4.8 "DLIs and writes to VSCROL": vertical scroll changes the mode line height and the DLI
 * line. VSCROL 3: first line rows 3 to 7 (lines 8 to 12), second line rows
 * 0 to 3 (lines 13 to 16). */
static void test_vscroll(void)
{
    static const uint8_t dl[] = {0xE2, 0x00, 0x20, 0x82, 0x41, 0x00, 0x10};
    unsigned l;
    boot();
    dlist(dl, sizeof dl, 0x22);
    wreg(0, 0x05, 3);
    wreg(0, 0x0E, 0x80);
    for (l = 8; l <= 17; l++) {
        run_to(CYC(l, 9));
        CHECK((bus.nmi_edge == CYC(l, 8)) == (l == 12 || l == 16));
        bus.nmi_taken = 1;
        CHECK(halted[CYC(l, 1)] == (l == 8 || l == 13 || l == 17));
    }
}

/* ---- NMI ------------------------------------------------------------------- */

static const uint8_t dl_dli8[] = {0x80, 0x41, 0x00, 0x10};

/* HRM 4.8: DLI and VBI status and NMI cycles (status from cycle 7, NMI on 8). */
static void test_dli_vbi(void)
{
    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(0, 0x0E, 0xC0);
    CHECK(rreg(CYC(8, 6), 0x0F) == 0x7F);
    CHECK(rreg(CYC(8, 7), 0x0F) == 0xBF); /* DLI set, VBI clear */
    run_to(CYC(8, 7));
    CHECK(bus.nmi_edge == SALLY_NEVER);
    run_to(CYC(8, 8));
    CHECK(bus.nmi_edge == CYC(8, 8));
    bus.nmi_taken = 1;
    CHECK(rreg(CYC(248, 6), 0x0F) == 0xBF);
    CHECK(rreg(CYC(248, 7), 0x0F) == 0x7F); /* VBI set, DLI clear */
    run_to(CYC(248, 8));
    CHECK(bus.nmi_edge == CYC(248, 8));
}

/* HRM 4.8 "Enabling interrupts": NMIEN deadlines. An enable on cycle 7
 * gives the NMI one cycle later. For a disable, the core follows Altirra
 * 4.40 (last cycle 6), not the HRM (cycle 8). */
static void test_nmien_timing(void)
{
    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(CYC(8, 6), 0x0E, 0x80);
    run_to(CYC(8, 10));
    CHECK(bus.nmi_edge == CYC(8, 8));

    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(CYC(8, 7), 0x0E, 0x80); /* last cycle: NMI one cycle later */
    run_to(CYC(8, 10));
    CHECK(bus.nmi_edge == CYC(8, 9));

    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(CYC(8, 8), 0x0E, 0x80); /* too late; the status bit is set */
    run_to(CYC(8, 10));
    CHECK(bus.nmi_edge == SALLY_NEVER);
    CHECK(an.nmist & 0x80);

    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(0, 0x0E, 0x80);
    wreg(CYC(8, 6), 0x0E, 0x00);
    run_to(CYC(8, 10));
    CHECK(bus.nmi_edge == SALLY_NEVER);

    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(0, 0x0E, 0x80);
    wreg(CYC(8, 7), 0x0E, 0x00); /* Altirra 4.40: too late to disable */
    run_to(CYC(8, 10));
    CHECK(bus.nmi_edge == CYC(8, 8));
}

/* HRM 4.8 "Reading interrupt status": NMIRES clears the status; on cycle 7 the new bits stay. */
static void test_nmires(void)
{
    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(CYC(8, 20), 0x0F, 0x00);
    CHECK(an.nmist == 0x1F);
    wreg(CYC(248, 7), 0x0F, 0x00);
    CHECK(an.nmist == 0x5F);
}

/* HRM 2.4 and 4.8 "System Reset NMI": /RNMI held across the start of
 * vertical blank sets NMIST bits 5 and 6 and gives an NMI that NMIEN does
 * not mask. Bit 5 stays until NMIRES. */
static void test_reset_nmi(void)
{
    boot();
    wreg(0, 0x0E, 0x00); /* all NMIs off */
    wreg(10, 0x0F, 0x00); /* power-on NMIST is $7F (HRM 4.2) */
    sally_antic_set_reset_key(&an, 1);
    run_to(CYC(248, 10)); /* held across the start of vertical blank */
    sally_antic_set_reset_key(&an, 0);
    CHECK(bus.nmi_edge == CYC(248, 8));
    CHECK((an.nmist & 0x60) == 0x60);
    bus.nmi_taken = 1;
    run_to(CYC(261, 0));
    CHECK(an.nmist & 0x20);
    wreg(CYC(261, 20), 0x0F, 0x00);
    CHECK(an.nmist == 0x1F);
    /* Not held: VBI only, and no NMI with NMIEN off. */
    boot();
    wreg(0, 0x0E, 0x00);
    wreg(10, 0x0F, 0x00);
    run_to(CYC(248, 10));
    CHECK(bus.nmi_edge == SALLY_NEVER);
    CHECK((an.nmist & 0x60) == 0x40);
}

/* HRM 4.10: VCOUNT (the new value from cycle 111). */
static void test_vcount(void)
{
    boot();
    CHECK(rreg(CYC(0, 0), 0x0B) == 0);
    CHECK(rreg(CYC(100, 110), 0x0B) == 50);
    CHECK(rreg(CYC(101, 110), 0x0B) == 50);
    CHECK(rreg(CYC(101, 111), 0x0B) == 51);
    CHECK(rreg(CYC(261, 110), 0x0B) == 0x82);
    CHECK(rreg(CYC(261, 111), 0x0B) == 0x83);
    CHECK(rreg(CYC(261, 112), 0x0B) == 0x00);
    CHECK(rreg(CYC(262, 5), 0x0B) == 0x00);
    CHECK(rreg(CYC(262, 6), 0x0E) == 0xFF); /* no register: $FF */
}

/* HRM 4.10 (PAL: VCOUNT to $9B, $9C on cycle 111 of the last line), HRM
 * 4.1 (PAL: 312 lines of 114 cycles), 4.8 (the VBI at line 248, also on
 * PAL). */
static void test_vcount_pal(void)
{
    boot_pal = 1;
    boot();
    boot_pal = 0;
    CHECK(an.lines == 312u);
    CHECK(rreg(CYC(0, 0), 0x0B) == 0);
    CHECK(rreg(CYC(261, 112), 0x0B) == 0x83); /* no wrap at the NTSC end */
    CHECK(rreg(CYC(311, 110), 0x0B) == 0x9B);
    CHECK(rreg(CYC(311, 111), 0x0B) == 0x9C);
    CHECK(rreg(CYC(311, 112), 0x0B) == 0x00);
    CHECK(rreg(CYC(312, 5), 0x0B) == 0x00);
    /* The VBI: NMIEN bit 6 on, NMIST bit 6 set at line 248, cycle 7. */
    boot_pal = 1;
    boot();
    boot_pal = 0;
    wreg(0, 0x0E, 0x40);
    wreg(10, 0x0F, 0x00); /* NMIRES: power-on NMIST is $7F */
    CHECK(rreg(CYC(248, 6), 0x0F) == 0x1F);
    CHECK(rreg(CYC(248, 7), 0x0F) == 0x5F); /* VBI set at line 248 */
    run_to(CYC(248, 8));
    CHECK(bus.nmi_edge == CYC(248, 8));
}

/* ---- WSYNC ----------------------------------------------------------------- */

static const uint8_t sta_wsync_nop[] = {0x8D, 0x0A, 0xD4, 0xEA, 0xEA, 0xEA};
static const uint8_t inc_wsync_nop[] = {0xEE, 0x0A, 0xD4, 0xEA, 0xEA, 0xEA};

static void code_at(uint64_t start, const uint8_t *code, size_t n)
{
    memcpy(&bus.ram[0x0600], code, n);
    cpu.pc = 0x0600;
    bus.cycle = start;
}

/* HRM 4.9: STA WSYNC, then NOP. No DMA except refresh. */
static void test_wsync_basic(void)
{
    boot();
    code_at(CYC(0, 67), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(0, 71)); /* the write was on cycle 70 */
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(0, 106)); /* NOP: cycles 71 and 105 */

    boot();
    code_at(CYC(0, 101), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* write on cycle 104 */
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(1, 106));

    boot();
    code_at(CYC(0, 100), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* write on cycle 103: no wait */
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(0, 106));
}

/* HRM 4.9: DMA on the cycle after the write; DMA on cycle 105. */
static void test_wsync_dma(void)
{
    boot();
    code_at(CYC(0, 21), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* write on 24; refresh on 25 */
    CHECK(bus.cycle == CYC(0, 25));
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(0, 107)); /* NOP on 105 and 106 */

    /* Line 9 of a wide mode 2 line: character data on odd cycles, also 105. */
    boot();
    dlist(dl_mode2, sizeof dl_mode2, 0x23);
    code_at(CYC(9, 94), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* cycles 94, 96, 98, write on 100 */
    CHECK(bus.cycle == CYC(9, 101));
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(9, 108)); /* NOP on 106 and 107 */
}

/* HRM 4.9 "Read-modify-write instructions": read-modify-write to WSYNC. */
static void test_wsync_rmw(void)
{
    boot();
    code_at(CYC(0, 60), inc_wsync_nop, sizeof inc_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* writes on 64 and 65 */
    CHECK(bus.cycle == CYC(0, 66));
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(0, 107)); /* NOP on 105 and 106 */

    boot();
    code_at(CYC(0, 99), inc_wsync_nop, sizeof inc_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* writes on 103 and 104 */
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.cycle == CYC(1, 106)); /* NOP on 105, then 105 of line 1 */
}

/* HRM 4.9 "Bus activity during WSYNC": the trace has one entry for each CPU access, not for the repeated
 * reads while RDY is low. */
static void test_wsync_trace(void)
{
    static sally_bus_cycle tr[16];
    boot();
    bus.trace = tr;
    bus.trace_cap = 16;
    code_at(CYC(0, 67), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus);
    sally_cpu_step(&cpu, &bus);
    CHECK(bus.trace_len == 6);
    CHECK(tr[5].addr == 0x0604 && tr[5].write == 0);
    CHECK(bus.data == 0xEA);
}

/* HRM 4.9 "Interrupt delays due to WSYNC": an NMI during the WSYNC wait comes after the instruction that
 * follows the WSYNC write. DLI at line 8, cycle 8; the write is on line 7,
 * cycle 110, so the wait ends at line 8, cycle 105. */
static void test_wsync_nmi(void)
{
    boot();
    dlist(dl_dli8, sizeof dl_dli8, 0x20);
    wreg(0, 0x0E, 0x80);
    code_at(CYC(7, 107), sta_wsync_nop, sizeof sta_wsync_nop);
    sally_cpu_step(&cpu, &bus); /* STA */
    CHECK(bus.cycle == CYC(7, 111));
    sally_cpu_step(&cpu, &bus); /* NOP: cycles 111 and line 8, 105 */
    CHECK(bus.cycle == CYC(8, 106));
    CHECK(cpu.pc == 0x0604);
    sally_cpu_step(&cpu, &bus); /* the NMI sequence, not the second NOP */
    CHECK(cpu.pc == 0x0700);
    CHECK(bus.ram[0x01FF] == 0x06 && bus.ram[0x01FE] == 0x04);
}

int main(void)
{
    test_steal_mode2_wide();
    test_refresh_blocked();
    test_cpu_gets_free_cycles();
    test_dma_bus_value();
    test_chbase_delay();
    test_pm_dma();
    test_width_change();
    test_hscroll_virtual();
    test_dl_wrap();
    test_scan_wrap();
    test_jvb();
    test_dl_dma_off();
    test_vscroll();
    test_dli_vbi();
    test_nmien_timing();
    test_nmires();
    test_reset_nmi();
    test_vcount();
    test_vcount_pal();
    test_wsync_basic();
    test_wsync_dma();
    test_wsync_rmw();
    test_wsync_trace();
    test_wsync_nmi();
    printf("test_antic: %d failures\n", failures);
    return failures ? 1 : 0;
}
