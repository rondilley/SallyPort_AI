/*
 * test_gtia.c - slice S5: GTIA playfield colors, players and missiles,
 * priority, collisions, write delays, GTIA modes, CONSOL and triggers, the
 * frame buffer and the register log. Each test names its rule by the HRM
 * chapter 6 section.
 *
 * The machine is the flat 64K RAM map with GTIA on page $D0 and ANTIC on
 * page $D4. Most tests run ANTIC alone and write the registers on a given
 * cycle. The anchor test runs the CPU.
 */
#include <stdio.h>
#include <string.h>

#include "antic.h"
#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"
#include "gtia.h"
#include "reglog.h"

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
        unsigned va_ = (unsigned)(a), vb_ = (unsigned)(b);                     \
        if (va_ != vb_) {                                                      \
            printf("FAIL %s:%d: %s == $%02X, expected $%02X\n", __func__,      \
                   __LINE__, #a, va_, vb_);                                    \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define LINE 114u
#define CYC(l, x) ((uint64_t)(l) * LINE + (uint64_t)(x))

/* Register numbers */
enum {
    HPOSP0 = 0x00, HPOSM0 = 0x04, SIZEP0 = 0x08, SIZEM = 0x0C, GRAFP0 = 0x0D,
    GRAFM = 0x11, COLPM0 = 0x12, COLPF0 = 0x16, COLPF1 = 0x17, COLPF2 = 0x18,
    COLPF3 = 0x19, COLBK = 0x1A, PRIOR = 0x1B, VDELAY = 0x1C, GRACTL = 0x1D,
    HITCLR = 0x1E, CONSOL = 0x1F,
    M0PF = 0x00, P0PF = 0x04, M0PL = 0x08, P0PL = 0x0C, TRIG0 = 0x10, PAL = 0x14
};
enum { DMACTL = 0x0, CHACTL = 0x1, DLISTL = 0x2, DLISTH = 0x3, HSCROL = 0x4, PMBASE = 0x7, CHBASE = 0x9 };

static sally_bus bus;
static sally_antic an;
static sally_gtia gt;
static sally_cpu cpu;

static void boot(int pal)
{
    sally_bus_init(&bus);
    bus.trace = NULL;
    bus.page_kind[0xD0] = SALLY_PAGE_IO;
    bus.page_kind[0xD4] = SALLY_PAGE_IO;
    sally_antic_power_on(&an, &bus, pal);
    CHECK(sally_antic_attach(&an, &bus) == 0);
    sally_gtia_power_on(&gt, &bus, pal);
    CHECK(sally_gtia_attach(&gt, &bus, &an) == 0);
}

/* ANTIC alone up to and including cycle c. */
static void run_to(uint64_t c)
{
    uint64_t t;
    for (t = an.next; t <= c; t++) {
        bus.cycle = t;
        (void)sally_antic_clock(&an, &bus);
    }
    bus.cycle = c;
}

/* A CPU write or read on cycle c (no CPU). */
static void gw(uint64_t c, unsigned reg, uint8_t v)
{
    run_to(c);
    sally_gtia_write(&gt, &bus, (uint16_t)(0xD000u + reg), v);
}

static uint8_t gr(uint64_t c, unsigned reg)
{
    run_to(c);
    return sally_gtia_read(&gt, &bus, (uint16_t)(0xD000u + reg));
}

static void aw(uint64_t c, unsigned reg, uint8_t v)
{
    run_to(c);
    sally_antic_write(&an, &bus, (uint16_t)(0xD400u + reg), v);
}

/* Left and right hires pixel of position pos on scan line "line". GTIA
 * draws a line when ANTIC goes to the next line. */
static uint8_t pix(unsigned line, unsigned pos)
{
    return gt.fb[line - 8u][2u * (pos - 0x20u)];
}

static uint8_t pixr(unsigned line, unsigned pos)
{
    return gt.fb[line - 8u][2u * (pos - 0x20u) + 1u];
}

/*
 * A screen of one ANTIC mode: a display list at $1000 with an LMS to $2000
 * and the mode on each line from line 8, then JVB. Screen memory
 * $2000-$2FFF holds "fill". DLIST and DMACTL are written on line 0.
 */
static void screen(uint8_t mode, uint8_t dmactl, uint8_t fill)
{
    unsigned i, n = 0;
    bus.ram[0x1000u + n++] = (uint8_t)(0x40u | mode);
    bus.ram[0x1000u + n++] = 0x00;
    bus.ram[0x1000u + n++] = 0x20;
    for (i = 1; i < 240u; i++)
        bus.ram[0x1000u + n++] = mode;
    bus.ram[0x1000u + n++] = 0x41;
    bus.ram[0x1000u + n++] = 0x00;
    bus.ram[0x1000u + n++] = 0x10;
    memset(&bus.ram[0x2000], fill, 0x1000);
    aw(CYC(0, 2), DLISTL, 0x00);
    aw(CYC(0, 3), DLISTH, 0x10);
    aw(CYC(0, 4), DMACTL, dmactl);
}

/* First position from "from" where the left pixel is not "old" (0 if none). */
static unsigned first_change(unsigned line, unsigned from, uint8_t old)
{
    unsigned p;
    for (p = from; p < 0xDEu; p++)
        if (pix(line, p) != old)
            return p;
    return 0;
}

/* HRM 6.2 "Horizontal positions": visible range, playfield positions for
 * the three widths; buffer row r = line r + 8, column c = position $20 + c / 2. */
static void test_positions(void)
{
    static const struct { uint8_t dmactl; unsigned first, last; } w[3] = {
        {0x21, 0x40, 0xBF}, {0x22, 0x30, 0xCF}, {0x23, 0x2C, 0xDD}};
    unsigned k, p;
    for (k = 0; k < 3; k++) {
        boot(0);
        gw(CYC(0, 10), COLBK, 0x02);
        gw(CYC(0, 12), COLPF0, 0x44);
        screen(0x0E, w[k].dmactl, 0x55); /* %01 = PF0 */
        run_to(CYC(21, 0));
        for (p = 0x22; p < 0xDE; p++) {
            uint8_t want = (p >= w[k].first && p <= w[k].last) ? 0x44 : 0x02;
            if (pix(20, p) != want || pixr(20, p) != want) {
                printf("FAIL %s: width %u pos $%02X = $%02X, expected $%02X\n", __func__,
                       k, p, pix(20, p), want);
                failures++;
                break;
            }
        }
        CHECK_EQ(pix(20, 0x20), 0);
        CHECK_EQ(pix(20, 0x21), 0);
        CHECK_EQ(pixr(20, 0xDF), 0);
        /* Row 0 is line 8, the first display list line. */
        CHECK_EQ(pix(8, 0x80), 0x44);
    }
}

/* HRM 6.10 Table 18: a color write on cycle 65 shows at $83, on cycle 66 at
 * $85 (position 2 * cycle + 1, as in Altirra 4.40 and atari800; the HRM
 * anchor is 2 color clocks earlier). */
static void test_color_delay(void)
{
    boot(0);
    gw(CYC(0, 10), COLBK, 0x02);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 65), COLBK, 0x0E);
    gw(CYC(21, 66), COLBK, 0x04);
    run_to(CYC(22, 0));
    CHECK_EQ(first_change(20, 0x22, 0x02), 0x83);
    CHECK_EQ(first_change(21, 0x22, 0x0E), 0x85);
    /* Bit 0 of a color register is ignored (HRM 6.3). */
    gw(CYC(22, 20), COLBK, 0x0F);
    run_to(CYC(23, 0));
    CHECK_EQ(pix(22, 0x80), 0x0E);
}

/* HRM 6.10 Table 18: for a write on cycle 65, PRIOR bits 0-3 and 5 at $84, bit 4 at
 * $85, bits 6-7 at $85. */
static void test_prior_delay(void)
{
    /* Bits 0-3: player 0 over PF0, then PF0 over player 0. */
    boot(0);
    gw(CYC(0, 10), COLPF0, 0x44);
    gw(CYC(0, 11), COLPM0, 0x46);
    gw(CYC(0, 12), HPOSP0, 0x70);
    gw(CYC(0, 13), SIZEP0, 3);
    gw(CYC(0, 14), GRAFP0, 0xFF); /* $70 to $8F */
    gw(CYC(0, 15), PRIOR, 0x01);
    screen(0x0E, 0x22, 0x55);
    gw(CYC(20, 65), PRIOR, 0x04);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x83), 0x46);
    CHECK_EQ(pix(20, 0x84), 0x44);

    /* Bit 4: missile 0 changes from COLPM0 to COLPF3. */
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLPF3, 0xC8);
    gw(CYC(0, 12), HPOSM0, 0x70);
    gw(CYC(0, 13), SIZEM, 3);
    gw(CYC(0, 14), GRAFM, 0x03); /* missile 0: $70 to $77 */
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 50), HPOSM0, 0x80); /* effect at $69: image $80 to $87 */
    gw(CYC(20, 65), PRIOR, 0x10);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x84), 0x46);
    CHECK_EQ(pix(20, 0x85), 0xC8);

    /* Bits 6-7: mode F (all bits 1) changes to mode 11. */
    boot(0);
    gw(CYC(0, 10), COLPF2, 0x94);
    gw(CYC(0, 11), COLPF1, 0x0A);
    gw(CYC(0, 12), COLBK, 0x06);
    screen(0x0F, 0x22, 0xFF);
    gw(CYC(20, 65), PRIOR, 0xC0);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x84), 0x9A); /* PF2 hue, PF1 luminance */
    CHECK_EQ(pix(20, 0x85), 0xF6); /* mode 11: hue 15 OR COLBK */
}

/* HRM 6.5, 6.10: a GRAFP0 write on cycle 65 has its effect at $85, only
 * at a trigger. HPOS on cycle 65 has its effect at $87. */
static void test_pm_delay(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 10), HPOSP0, 0x85);
    gw(CYC(20, 65), GRAFP0, 0x80);
    gw(CYC(21, 10), HPOSP0, 0x84);
    gw(CYC(21, 20), GRAFP0, 0x00);
    gw(CYC(21, 65), GRAFP0, 0x80);
    run_to(CYC(22, 0));
    CHECK_EQ(pix(20, 0x85), 0x46);
    CHECK_EQ(pix(21, 0x84), 0x02);
    CHECK_EQ(first_change(21, 0x22, 0x02), 0);

    /* HPOS: from $90 to $88 (effect at $87): one image at $88. */
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x90);
    gw(CYC(0, 13), GRAFP0, 0xFF);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 65), HPOSP0, 0x88);
    gw(CYC(21, 65), HPOSP0, 0x86); /* $86 is before $87: no image */
    run_to(CYC(23, 0));
    CHECK_EQ(first_change(20, 0x22, 0x02), 0x88);
    CHECK_EQ(pix(20, 0x8F), 0x46);
    CHECK_EQ(pix(20, 0x90), 0x02);
    CHECK_EQ(pix(20, 0x97), 0x02);
    CHECK_EQ(first_change(21, 0x22, 0x02), 0);
    CHECK_EQ(first_change(22, 0x22, 0x02), 0x86);
}

/* HRM 6.5 "Mid-image size changes": a size change has its effect at once with the current shift
 * state; a GRAF change in an image does not change it. */
static void test_size_graf_mid_image(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x60);
    gw(CYC(0, 13), GRAFP0, 0xFF);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 48), SIZEP0, 1); /* effect at $65 */
    gw(CYC(21, 10), SIZEP0, 0);
    gw(CYC(21, 48), GRAFP0, 0x00); /* effect at $63, in the image */
    run_to(CYC(23, 0));
    CHECK_EQ(pix(20, 0x6A), 0x46); /* 5 bits single, 3 bits double */
    CHECK_EQ(pix(20, 0x6B), 0x02);
    CHECK_EQ(pix(21, 0x67), 0x46);
    CHECK_EQ(pix(21, 0x68), 0x02);
    CHECK_EQ(first_change(22, 0x22, 0x02), 0);
}

/* HRM 6.5 "Player/missile positioning": a move to the right gives a second image; a move to the left
 * gives no image; the shift registers run in horizontal blank. */
static void test_retrigger(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x40);
    gw(CYC(0, 13), GRAFP0, 0xFF);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 34), HPOSP0, 0x70); /* effect at $49 */
    gw(CYC(21, 34), HPOSP0, 0x40); /* from $70 to $40 at $49: none */
    gw(CYC(22, 10), HPOSP0, 0x1C); /* in horizontal blank */
    run_to(CYC(23, 0));
    CHECK_EQ(pix(20, 0x40), 0x46);
    CHECK_EQ(pix(20, 0x48), 0x02);
    CHECK_EQ(pix(20, 0x70), 0x46);
    CHECK_EQ(pix(20, 0x77), 0x46);
    CHECK_EQ(first_change(21, 0x22, 0x02), 0);
    CHECK_EQ(pix(22, 0x22), 0x46);
    CHECK_EQ(pix(22, 0x23), 0x46);
    CHECK_EQ(pix(22, 0x24), 0x02);
}

/* HRM 6.5 "Overlapping object images", "Shift state machine": a trigger in
 * state %01 shifts once, then ORs in the data. */
static void test_reload_shift(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x60);
    gw(CYC(0, 13), SIZEP0, 1);
    gw(CYC(0, 14), GRAFP0, 0x80);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 46), HPOSP0, 0x61); /* effect at $61: second trigger */
    gw(CYC(20, 47), GRAFP0, 0x40); /* effect at $61 */
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x60), 0x46);
    CHECK_EQ(pix(20, 0x61), 0x02); /* $80 shifted out, $40 in bit 6 */
    CHECK_EQ(pix(20, 0x62), 0x02);
    CHECK_EQ(pix(20, 0x63), 0x46);
    CHECK_EQ(pix(20, 0x64), 0x46);
    CHECK_EQ(pix(20, 0x65), 0x02);
}

/* HRM 6.5 "Shift register lockup anomaly", Table 15: size %10 in state %01
 * keeps the same bit; a new trigger ends it. */
static void test_lockup(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x60);
    gw(CYC(0, 13), SIZEP0, 1);
    gw(CYC(0, 14), GRAFP0, 0x80);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(20, 46), SIZEP0, 2); /* effect at $61, state %01 */
    run_to(CYC(22, 0));
    CHECK_EQ(pix(20, 0x60), 0x46);
    CHECK_EQ(pix(20, 0x9F), 0x46);
    CHECK_EQ(pix(20, 0xDD), 0x46);
    CHECK_EQ(pix(21, 0x22), 0x46); /* through horizontal blank */
    CHECK_EQ(pix(21, 0x60), 0x46);
    CHECK_EQ(pix(21, 0x61), 0x02); /* the trigger at $60 ends it */
}

/* HRM 6.5 "Player/missile graphics DMA": DMA loads with GRACTL; the latch keeps its value when GRACTL
 * stops the loads; VDELAY loads only on odd lines. */
static void test_pm_dma(void)
{
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x80);
    gw(CYC(0, 13), HPOSM0 + 1, 0x90);
    gw(CYC(0, 14), GRACTL, 0x03);
    aw(CYC(0, 15), PMBASE, 0x40);
    bus.ram[0x4400u + 20u] = 0xFF; /* player 0: PMBASE + $400 */
    bus.ram[0x4400u + 21u] = 0xF0;
    bus.ram[0x4400u + 22u] = 0x81;
    bus.ram[0x4300u + 20u] = 0x0C; /* missile 1 */
    screen(0x0E, 0x3E, 0x00); /* players, missiles, one-line resolution */
    gw(CYC(22, 50), GRACTL, 0x00);
    run_to(CYC(31, 0));
    CHECK_EQ(pix(20, 0x87), 0x46);
    CHECK_EQ(pix(21, 0x83), 0x46);
    CHECK_EQ(pix(21, 0x84), 0x02);
    CHECK_EQ(pix(20, 0x90), 0x00); /* missile 1 uses COLPM1 = 0 */
    CHECK_EQ(pix(20, 0x91), 0x00);
    CHECK_EQ(pix(20, 0x92), 0x02);
    CHECK_EQ(pix(21, 0x90), 0x02);
    CHECK_EQ(pix(30, 0x80), 0x46); /* $81 stays in the latch */
    CHECK_EQ(pix(30, 0x81), 0x02);
    CHECK_EQ(pix(30, 0x87), 0x46);

    /* VDELAY player 0: no load on line 20 (even). */
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x46);
    gw(CYC(0, 11), COLBK, 0x02);
    gw(CYC(0, 12), HPOSP0, 0x80);
    gw(CYC(0, 14), GRACTL, 0x02);
    gw(CYC(0, 15), VDELAY, 0x10);
    aw(CYC(0, 16), PMBASE, 0x40);
    bus.ram[0x4400u + 20u] = 0xFF;
    bus.ram[0x4400u + 21u] = 0xF0;
    bus.ram[0x4400u + 22u] = 0xFF;
    screen(0x0E, 0x3E, 0x00);
    run_to(CYC(23, 0));
    CHECK_EQ(first_change(20, 0x22, 0x02), 0);
    CHECK_EQ(pix(21, 0x83), 0x46);
    CHECK_EQ(pix(21, 0x84), 0x02);
    CHECK_EQ(pix(22, 0x84), 0x02); /* still $F0 */
}

/* Player/missile data with no ANTIC P/M DMA (HRM 6.5 "Player/missile
 * graphics DMA"; cycles: Altirra 4.40). The test sets the bus data of each
 * cycle in place of a CPU: cycle 2 $80, 3 $40, 4 $20, 5 $10, 6 $08, 7 $04.
 *   - DMACTL $26 (missile DMA only): players 0-3 get the data of cycles 2-5.
 *   - DMACTL $22 (no P/M DMA): missiles get the display list byte ($0E) of
 *     cycle 1, players 0-3 get the data of cycles 3-6.
 * Each player shows one pixel at HPOS + (7 - bit). */
static void phantom_line(uint8_t dmactl, uint8_t gractl)
{
    static const uint8_t data[6] = {0x80, 0x40, 0x20, 0x10, 0x08, 0x04};
    unsigned i;
    boot(0);
    for (i = 0; i < 4; i++) {
        gw(CYC(0, 10 + i), COLPM0 + i, (uint8_t)(0x46 + 0x10 * i));
        gw(CYC(0, 14 + i), HPOSP0 + i, (uint8_t)(0x60 + 0x10 * i));
    }
    gw(CYC(0, 18), HPOSM0, 0xA0);
    gw(CYC(0, 19), HPOSM0 + 1, 0xB0);
    gw(CYC(0, 20), COLBK, 0x02);
    gw(CYC(0, 21), GRACTL, gractl);
    aw(CYC(0, 22), PMBASE, 0x40);
    screen(0x0E, dmactl, 0x00);
    bus.ram[0x4300u + 40u] = 0x00; /* missile DMA data of line 40 */
    run_to(CYC(40, 1));
    for (i = 0; i < 6; i++) {
        bus.data = data[i]; /* the bus data of cycle 2 + i */
        run_to(CYC(40, 3 + i));
    }
    run_to(CYC(41, 0));
}

/* Position of the one pixel of player i on line 40, or 0. */
static unsigned player_pixel(unsigned i)
{
    unsigned p, base = 0x60u + 0x10u * i;
    for (p = base; p < base + 8u; p++)
        if (pix(40, p) == (uint8_t)(0x46 + 0x10 * i))
            return p;
    return 0;
}

static void test_phantom_pm(void)
{
    /* Missile DMA only: players get cycles 2 to 5 ($80 $40 $20 $10). */
    phantom_line(0x26, 0x03);
    CHECK_EQ(player_pixel(0), 0x60u);
    CHECK_EQ(player_pixel(1), 0x71u);
    CHECK_EQ(player_pixel(2), 0x82u);
    CHECK_EQ(player_pixel(3), 0x93u);
    CHECK_EQ(pix(40, 0xA0), 0x02); /* missile data from memory: $00 */

    /* No P/M DMA: players get cycles 3 to 6 ($40 $20 $10 $08), missiles the
     * display list byte $0E (missile 0 %10, missile 1 %11). */
    phantom_line(0x22, 0x03);
    CHECK_EQ(player_pixel(0), 0x61u);
    CHECK_EQ(player_pixel(1), 0x72u);
    CHECK_EQ(player_pixel(2), 0x83u);
    CHECK_EQ(player_pixel(3), 0x94u);
    CHECK_EQ(pix(40, 0xA0), 0x46);
    CHECK_EQ(pix(40, 0xA1), 0x02);
    CHECK_EQ(pix(40, 0xB0), 0x56);
    CHECK_EQ(pix(40, 0xB1), 0x56);

    /* GRACTL off: GTIA takes no data. */
    phantom_line(0x22, 0x00);
    CHECK_EQ(player_pixel(0), 0u);
    CHECK_EQ(pix(40, 0xA0), 0x02);
    CHECK_EQ(pix(40, 0xB0), 0x02);
}

/* HRM 6.6, ARCHITECTURE catch-up invariant 3: collisions, HITCLR, the visible area only, and a
 * read in the line sees only the part that the beam passed. */
static void test_collisions(void)
{
    boot(0);
    gw(CYC(0, 10), HPOSP0, 0x80);
    gw(CYC(0, 11), HPOSP0 + 1, 0x84);
    gw(CYC(0, 12), HPOSM0, 0x82);
    gw(CYC(0, 13), GRAFP0, 0xFF);
    gw(CYC(0, 14), GRAFP0 + 1, 0xFF);
    gw(CYC(0, 15), GRAFM, 0x03);
    gw(CYC(0, 16), HPOSP0 + 2, 0x10); /* players 2 and 3 meet in hblank */
    gw(CYC(0, 17), HPOSP0 + 3, 0x12);
    gw(CYC(0, 18), GRAFP0 + 2, 0xFF);
    gw(CYC(0, 19), GRAFP0 + 3, 0xFF);
    gw(CYC(0, 20), HITCLR, 0);
    screen(0x0E, 0x22, 0x55); /* PF0 */
    CHECK_EQ(gr(CYC(7, 113), P0PF), 0);   /* no collisions before line 8 */
    CHECK_EQ(gr(CYC(7, 113), P0PL), 0);
    run_to(CYC(9, 0));
    CHECK_EQ(gr(CYC(9, 0), P0PF), 0x01);
    CHECK_EQ(gr(CYC(9, 0), P0PF + 1), 0x01);
    CHECK_EQ(gr(CYC(9, 0), P0PL), 0x02);
    CHECK_EQ(gr(CYC(9, 0), P0PL + 1), 0x01);
    CHECK_EQ(gr(CYC(9, 0), M0PF), 0x01);
    CHECK_EQ(gr(CYC(9, 0), M0PL), 0x01);
    CHECK_EQ(gr(CYC(9, 0), P0PL + 2), 0x00); /* hblank only */
    CHECK_EQ(gr(CYC(9, 0), P0PL + 3), 0x00);

    /* HITCLR, then a read in the line (player 0 at $C0). */
    gw(CYC(30, 10), HPOSP0, 0xC0);
    gw(CYC(30, 11), HPOSP0 + 1, 0x40);
    gw(CYC(30, 12), HPOSM0, 0x00);
    gw(CYC(30, 20), HITCLR, 0);
    gw(CYC(31, 5), HITCLR, 0);
    CHECK_EQ(gr(CYC(31, 80), P0PF), 0x00); /* GTIA done to $A1 */
    CHECK_EQ(gr(CYC(31, 100), P0PF), 0x01); /* GTIA done to $C9 */
}

/* HRM 6.6, 6.8: hires pixels; PF1 luminance; PF2 collision only for a 1
 * bit in the pair. */
static void test_hires(void)
{
    boot(0);
    gw(CYC(0, 10), COLPF2, 0x94);
    gw(CYC(0, 11), COLPF1, 0x0A);
    gw(CYC(0, 12), COLBK, 0x02);
    gw(CYC(0, 13), HPOSP0, 0x30);
    gw(CYC(0, 14), HPOSP0 + 1, 0x31);
    gw(CYC(0, 15), GRAFP0, 0x80);
    gw(CYC(0, 16), GRAFP0 + 1, 0x80);
    gw(CYC(0, 17), COLPM0, 0x40);
    gw(CYC(0, 18), COLPM0 + 1, 0x40);
    gw(CYC(0, 19), PRIOR, 0x04); /* playfield over players */
    gw(CYC(0, 20), HITCLR, 0);
    screen(0x0F, 0x22, 0x00);
    bus.ram[0x2000] = 0x80; /* first pixel of line 8 */
    run_to(CYC(9, 0));
    CHECK_EQ(pix(8, 0x30), 0x9A);
    CHECK_EQ(pixr(8, 0x30), 0x94);
    CHECK_EQ(pix(8, 0x31), 0x94);
    CHECK_EQ(pix(8, 0x2F), 0x02);
    CHECK_EQ(gr(CYC(9, 0), P0PF), 0x04);
    CHECK_EQ(gr(CYC(9, 0), P0PF + 1), 0x00);
}

/* HRM 6.7: priority orders, mode 0 mixing, conflicts, multicolor. */
static void test_priority(void)
{
    static const struct { uint8_t prior; uint8_t fill; unsigned player; uint8_t want; } t[] = {
        {0x01, 0x55, 0, 0x40}, {0x02, 0x55, 0, 0x40}, {0x04, 0x55, 0, 0x04}, {0x08, 0x55, 0, 0x04},
        {0x01, 0x55, 2, 0x80}, {0x02, 0x55, 2, 0x04}, {0x04, 0x55, 2, 0x04}, {0x08, 0x55, 2, 0x04},
        {0x08, 0xFF, 0, 0x40}, /* PRIOR 8: P0 over PF2 */
        {0x02, 0xFF, 2, 0x08}, /* PRIOR 2: PF2 over P2 */
        {0x01, 0xFF, 2, 0x80}, /* PRIOR 1: P2 over PF2 */
        {0x00, 0x55, 0, 0x44}, /* mode 0: P0 and PF0 mix (OR) */
        {0x00, 0xFF, 2, 0x88}, /* mode 0: P2 and PF2 mix */
        {0x05, 0x55, 0, 0x00}, /* conflict: black (Table 16) */
    };
    unsigned k;
    for (k = 0; k < sizeof t / sizeof t[0]; k++) {
        boot(0);
        gw(CYC(0, 10), COLPF0, 0x04);
        gw(CYC(0, 11), COLPF2, 0x08);
        gw(CYC(0, 12), COLPM0, 0x40);
        gw(CYC(0, 13), COLPM0 + 2, 0x80);
        gw(CYC(0, 14), HPOSP0 + t[k].player, 0x80);
        gw(CYC(0, 15), GRAFP0 + t[k].player, 0xFF);
        gw(CYC(0, 16), PRIOR, t[k].prior);
        screen(0x0E, 0x22, t[k].fill);
        run_to(CYC(21, 0));
        if (pix(20, 0x80) != t[k].want) {
            printf("FAIL %s: case %u PRIOR $%02X = $%02X, expected $%02X\n", __func__, k,
                   t[k].prior, pix(20, 0x80), t[k].want);
            failures++;
        }
    }
    /* PRIOR 1: P0 over PF3 (the fifth player is PF3). */
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x40);
    gw(CYC(0, 11), COLPF3, 0xC8);
    gw(CYC(0, 12), HPOSP0, 0x80);
    gw(CYC(0, 13), HPOSM0, 0x80);
    gw(CYC(0, 14), GRAFP0, 0xFF);
    gw(CYC(0, 15), GRAFM, 0x03);
    gw(CYC(0, 16), PRIOR, 0x11);
    screen(0x0E, 0x22, 0x00);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x80), 0x40);
    CHECK_EQ(pix(20, 0x82), 0x40);

    /* Multicolor players (PRIOR bit 5): P0 and P1 mix. */
    boot(0);
    gw(CYC(0, 10), COLPM0, 0x40);
    gw(CYC(0, 11), COLPM0 + 1, 0x06);
    gw(CYC(0, 12), HPOSP0, 0x80);
    gw(CYC(0, 13), HPOSP0 + 1, 0x80);
    gw(CYC(0, 14), GRAFP0, 0xFF);
    gw(CYC(0, 15), GRAFP0 + 1, 0xFF);
    gw(CYC(0, 16), PRIOR, 0x21);
    screen(0x0E, 0x22, 0x00);
    gw(CYC(21, 10), PRIOR, 0x01);
    run_to(CYC(22, 0));
    CHECK_EQ(pix(20, 0x80), 0x46);
    CHECK_EQ(pix(21, 0x80), 0x40);
}

/* HRM 6.9: GTIA modes 9, 10, 11; HRM 6.8 pseudo mode E. */
static void test_gtia_modes(void)
{
    /* Mode 9: data $12 gives pixels 1 and 2. */
    boot(0);
    gw(CYC(0, 10), COLBK, 0x90);
    gw(CYC(0, 11), PRIOR, 0x40);
    screen(0x0F, 0x22, 0x12);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x30), 0x91);
    CHECK_EQ(pix(20, 0x31), 0x91);
    CHECK_EQ(pix(20, 0x32), 0x92);
    CHECK_EQ(pix(20, 0x2F), 0x90);

    /* Mode 11: hue from the data; pixel 0 has luminance 0. */
    boot(0);
    gw(CYC(0, 10), COLBK, 0x06);
    gw(CYC(0, 11), PRIOR, 0xC0);
    screen(0x0F, 0x22, 0x02);
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x30), 0x00);
    CHECK_EQ(pix(20, 0x32), 0x26);

    /* Mode 10: color registers, one color clock later; border = P0. */
    boot(0);
    gw(CYC(0, 10), COLBK, 0x02);
    gw(CYC(0, 11), COLPF0, 0x44);
    gw(CYC(0, 12), COLPM0, 0xC6);
    gw(CYC(0, 13), PRIOR, 0x80);
    gw(CYC(0, 14), HITCLR, 0);
    screen(0x0F, 0x22, 0x48); /* pixels 4 (PF0) and 8 (BAK) */
    run_to(CYC(21, 0));
    CHECK_EQ(pix(20, 0x30), 0xC6);
    CHECK_EQ(pix(20, 0x31), 0x44);
    CHECK_EQ(pix(20, 0x32), 0x44);
    CHECK_EQ(pix(20, 0x33), 0x02);

    /* Pseudo mode E: PRIOR $40 then $00 in the line; data %00 is PF0. */
    boot(0);
    gw(CYC(0, 10), COLPF0, 0x44);
    gw(CYC(0, 11), COLPF2, 0x94);
    screen(0x0F, 0x22, 0x00);
    gw(CYC(20, 30), PRIOR, 0x40);
    gw(CYC(20, 40), PRIOR, 0x00);
    run_to(CYC(22, 0));
    CHECK_EQ(pix(20, 0xC0), 0x44);
    CHECK_EQ(pix(21, 0xC0), 0x94);

    /* A GTIA mode in horizontal blank keeps the flip-flop off for the line. */
    boot(0);
    gw(CYC(0, 10), COLPF0, 0x44);
    gw(CYC(0, 11), COLPF2, 0x94);
    screen(0x0F, 0x22, 0x00);
    gw(CYC(19, 100), PRIOR, 0x40);
    gw(CYC(20, 20), PRIOR, 0x00); /* effect at $2B, after position $20 */
    run_to(CYC(22, 0));
    CHECK_EQ(pix(20, 0xC0), 0x44);
    CHECK_EQ(pix(21, 0xC0), 0x94);
}

/* HRM 4.11 "Mode 3": rows 0 and 1 are blank for $60-$7F; rows 8 and 9 show
 * only $60-$7F (font rows 0 and 1). */
static void test_mode3(void)
{
    unsigned i;
    boot(0);
    gw(CYC(0, 10), COLPF2, 0x94);
    gw(CYC(0, 11), COLPF1, 0x0A);
    for (i = 0; i < 8; i++) {
        bus.ram[0x3008u + i] = 0xFF;          /* character $01 */
        bus.ram[0x3000u + 0x61u * 8u + i] = 0xFF; /* character $61 */
    }
    aw(CYC(0, 12), CHBASE, 0x30);
    screen(0x03, 0x22, 0x00);
    bus.ram[0x2000] = 0x01;
    bus.ram[0x2001] = 0x61;
    run_to(CYC(19, 0));
    CHECK_EQ(pix(8, 0x30), 0x9A);  /* row 0: $01 shows */
    CHECK_EQ(pix(8, 0x34), 0x94);  /* row 0: $61 blank */
    CHECK_EQ(pix(12, 0x34), 0x9A); /* row 4: $61 shows */
    CHECK_EQ(pix(16, 0x30), 0x94); /* row 8: $01 blank */
    CHECK_EQ(pix(16, 0x34), 0x9A); /* row 8: $61 shows */
}

/* HRM 4.7 "Horizontal scrolling": the picture moves right one color clock
 * for each HSCROL step (even steps by DMA, bit 0 in the output). */
static void test_hscroll(void)
{
    unsigned h, p0 = 0;
    for (h = 0; h < 4u; h++) {
        unsigned p;
        boot(0);
        gw(CYC(0, 10), COLPF0, 0x44);
        aw(CYC(0, 11), HSCROL, (uint8_t)h);
        screen(0x1E, 0x22, 0x00); /* mode E with horizontal scroll */
        bus.ram[0x2000u + 12u * 48u + 20u] = 0x40; /* line 20, byte 20 */
        run_to(CYC(21, 0));
        p = first_change(20, 0x22, 0x00);
        if (h == 0)
            p0 = p;
        CHECK(p != 0);
        CHECK_EQ(p, p0 + h);
        CHECK_EQ(pix(20, p + 1u), 0x00);
    }
}

/* HRM 4.11: mode 2 characters with CHACTL invert and blank. */
static void test_text(void)
{
    unsigned i;
    boot(0);
    gw(CYC(0, 10), COLPF2, 0x94);
    gw(CYC(0, 11), COLPF1, 0x0A);
    for (i = 0; i < 8; i++)
        bus.ram[0x3008u + i] = 0xAA; /* character 1 */
    aw(CYC(0, 12), CHBASE, 0x30);
    screen(0x02, 0x22, 0x00);
    for (i = 0; i < 4; i++) {
        bus.ram[0x2000u + 40u * i] = 0x01; /* each mode line: 40 names */
        bus.ram[0x2001u + 40u * i] = 0x81;
    }
    aw(CYC(15, 10), CHACTL, 0x02); /* lines 16 to 23: invert */
    aw(CYC(23, 10), CHACTL, 0x01); /* lines 24 and after: blank */
    run_to(CYC(25, 0));
    CHECK_EQ(pix(8, 0x30), 0x9A);
    CHECK_EQ(pixr(8, 0x30), 0x94);
    CHECK_EQ(pix(8, 0x34), 0x9A); /* $81, no invert */
    CHECK_EQ(pix(16, 0x30), 0x9A);
    CHECK_EQ(pix(16, 0x34), 0x94); /* inverted: $55 */
    CHECK_EQ(pixr(16, 0x34), 0x9A);
    CHECK_EQ(pix(24, 0x30), 0x9A);
    CHECK_EQ(pix(24, 0x34), 0x94); /* blank */
    CHECK_EQ(pixr(24, 0x34), 0x94);
}

/* HRM 6.11, 6.1: CONSOL, triggers and latch, PAL register,
 * mirrors, power-on values. */
static void test_io(void)
{
    boot(0);
    CHECK_EQ(gr(CYC(0, 10), CONSOL), 0x00); /* power-on: all pulled low */
    CHECK_EQ(gr(CYC(0, 10), P0PL), 0x0E);
    CHECK_EQ(gr(CYC(0, 10), P0PL + 3), 0x07);
    CHECK_EQ(gr(CYC(0, 10), M0PL), 0x0F);
    CHECK_EQ(gr(CYC(0, 10), M0PF), 0x00);
    gw(CYC(0, 11), CONSOL, 0x00);
    CHECK_EQ(gr(CYC(0, 12), CONSOL), 0x0F);
    sally_gtia_set_console(&gt, 0, 1);
    CHECK_EQ(gr(CYC(0, 13), CONSOL), 0x0E);
    gw(CYC(0, 14), CONSOL, 0x08);
    CHECK_EQ(gr(CYC(0, 15), CONSOL), 0x06);
    CHECK_EQ(gr(CYC(0, 16), TRIG0), 0x01);
    sally_gtia_set_trigger(&gt, 0, 1);
    CHECK_EQ(gr(CYC(0, 17), TRIG0), 0x00);
    sally_gtia_set_trigger(&gt, 0, 0);
    CHECK_EQ(gr(CYC(0, 18), TRIG0), 0x01);
    gw(CYC(0, 19), GRACTL, 0x04);
    sally_gtia_set_trigger(&gt, 1, 1);
    sally_gtia_set_trigger(&gt, 1, 0);
    CHECK_EQ(gr(CYC(0, 20), TRIG0 + 1), 0x00); /* latched */
    gw(CYC(0, 21), GRACTL, 0x00);
    CHECK_EQ(gr(CYC(0, 22), TRIG0 + 1), 0x01);
    gw(CYC(0, 23), GRACTL, 0x04);
    CHECK_EQ(gr(CYC(0, 24), TRIG0 + 1), 0x01); /* new latch from input */
    CHECK_EQ(gr(CYC(0, 25), PAL), 0x0F);
    CHECK_EQ(gr(CYC(0, 26), 0x15), 0x0F);
    CHECK_EQ(gr(CYC(0, 27), 0xF0), 0x01); /* $D0F0 = TRIG0 */
    boot(1);
    CHECK_EQ(gr(CYC(0, 10), PAL), 0x01);
}

/* Frame contract section 4 and FR-62: the frame counter and the register
 * log. */
static void test_frame_and_log(void)
{
    static sally_reglog_entry store[16];
    sally_reglog log;
    boot(0);
    sally_reglog_init(&log, store, 16);
    gt.log = &log;
    an.log = &log;
    gw(CYC(20, 65), COLBK, 0x0E);
    gw(CYC(20, 70), HITCLR, 0);   /* not logged */
    aw(CYC(21, 30), DMACTL, 0x22);
    run_to(CYC(261, 113));
    CHECK_EQ(gt.frames, 0);
    run_to(CYC(262, 0));
    CHECK_EQ(gt.frames, 1);
    CHECK_EQ(log.count, 2);
    CHECK_EQ(store[0].addr, 0xD01A);
    CHECK_EQ(store[0].line, 20);
    CHECK_EQ(store[0].cycle, 65);
    CHECK_EQ(store[0].value, 0x0E);
    CHECK_EQ(store[0].frame, 0);
    CHECK_EQ(store[1].addr, 0xD400);
    CHECK_EQ(store[1].line, 21);
    CHECK_EQ(store[1].cycle, 30);
}

/*
 * The CPU program of harness/probe/delay/delay.asm: STA WSYNC, a delay, write X to the register, 6 NOP, write
 * Y, JMP. atari800 gave the first changed position on row 100 (measured on
 * 2026-12-05). The core must give the same position, except for PRIOR
 * bits 0-3 and 5: atari800 uses 3 cc, the HRM and Altirra 4.40 use 2 cc,
 * and the core follows Altirra.
 */
static void delay_program(unsigned test, unsigned shift, unsigned want_cycle, unsigned want_pos)
{
    static sally_reglog_entry store[1024];
    sally_reglog log;
    unsigned i, n = 0, found = 0, reg = (test == 1u) ? COLBK : PRIOR;
    uint8_t old;
    boot(0);
    sally_reglog_init(&log, store, 1024);
    gt.log = &log;
    for (i = 0; i < 3; i++)
        bus.ram[0x1000u + n++] = 0x70;
    bus.ram[0x1000u + n++] = 0x4E;
    bus.ram[0x1000u + n++] = 0x00;
    bus.ram[0x1000u + n++] = 0x40;
    for (i = 0; i < 191; i++)
        bus.ram[0x1000u + n++] = 0x0E;
    bus.ram[0x1000u + n++] = 0x41;
    bus.ram[0x1000u + n++] = 0x00;
    bus.ram[0x1000u + n++] = 0x10;
    memset(&bus.ram[0x4000], test == 6u ? 0x55 : 0x00, 0x1000);
    n = 0;
    bus.ram[0x0600u + n++] = 0x8D; /* STA WSYNC */
    bus.ram[0x0600u + n++] = 0x0A;
    bus.ram[0x0600u + n++] = 0xD4;
    if (shift) {
        bus.ram[0x0600u + n++] = 0x24; /* BIT $00 */
        bus.ram[0x0600u + n++] = 0x00;
    }
    for (i = 0; i < (shift ? 17u : 18u); i++)
        bus.ram[0x0600u + n++] = 0xEA;
    bus.ram[0x0600u + n++] = 0x8E; /* STX reg */
    bus.ram[0x0600u + n++] = (uint8_t)reg;
    bus.ram[0x0600u + n++] = 0xD0;
    for (i = 0; i < 6; i++)
        bus.ram[0x0600u + n++] = 0xEA;
    bus.ram[0x0600u + n++] = 0x8C; /* STY reg */
    bus.ram[0x0600u + n++] = (uint8_t)reg;
    bus.ram[0x0600u + n++] = 0xD0;
    bus.ram[0x0600u + n++] = 0x4C; /* JMP $0600 */
    bus.ram[0x0600u + n++] = 0x00;
    bus.ram[0x0600u + n++] = 0x06;

    /* The register setup of delay.asm */
    gw(CYC(0, 5), COLPF0, 0x94);
    gw(CYC(0, 6), SIZEM, 0xFF);
    for (i = 0; i < 4; i++) {
        gw(CYC(0, 7u + i), (unsigned)COLPM0 + i, 0x46);
        gw(CYC(0, 11u + i), (unsigned)HPOSM0 + i, (uint8_t)(0x68u + 8u * i));
    }
    gw(CYC(0, 15), COLPF3, 0xC8);
    gw(CYC(0, 16), GRAFM, (test == 3u || test == 6u) ? 0xFF : 0x00);
    gw(CYC(0, 17), COLBK, test == 1u ? 0x00 : 0x0E);
    if (test == 6u)
        gw(CYC(0, 18), PRIOR, 0x01);
    aw(CYC(0, 20), DLISTL, 0x00);
    aw(CYC(0, 21), DLISTH, 0x10);
    aw(CYC(0, 22), DMACTL, 0x22);
    bus.cycle = CYC(0, 23);
    memset(&cpu, 0, sizeof cpu);
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U | SP_FLAG_I;
    switch (test) {
    case 1: cpu.x = 0x0E; cpu.y = 0x00; break;
    case 3: cpu.x = 0x10; cpu.y = 0x00; break;
    case 4: cpu.x = 0x80; cpu.y = 0x00; break;
    case 5: cpu.x = 0xC0; cpu.y = 0x00; break;
    default: cpu.x = 0x04; cpu.y = 0x01; break;
    }
    cpu.pc = 0x0600;
    while (bus.cycle < CYC(110, 0))
        sally_cpu_step(&cpu, &bus);
    for (i = 0; i < log.count; i++)
        if (store[i].line == 108u && store[i].value == cpu.x && store[i].addr == 0xD000u + reg) {
            found = 1;
            if (store[i].cycle != want_cycle) {
                printf("FAIL %s: TEST %u SHIFT %u: write on cycle %u, expected %u\n",
                       __func__, test, shift, store[i].cycle, want_cycle);
                failures++;
            }
        }
    if (!found) {
        printf("FAIL %s: TEST %u SHIFT %u: no write on line 108\n", __func__, test, shift);
        failures++;
    }
    old = pix(108, 0x68);
    if (first_change(108, 0x68, old) != want_pos) {
        printf("FAIL %s: TEST %u SHIFT %u: change at $%02X, expected $%02X\n", __func__, test,
               shift, first_change(108, 0x68, old), want_pos);
        failures++;
    }
}

static void test_delay_program(void)
{
    /* atari800 values (section 6.1): COLBK $77/$7B, PRIOR $79/$7D. */
    delay_program(1, 0, 59, 0x77);
    delay_program(1, 1, 61, 0x7B);
    delay_program(3, 0, 59, 0x79); /* fifth player: 3 cc */
    delay_program(3, 1, 61, 0x7D);
    delay_program(4, 0, 59, 0x79); /* mode 10: 3 cc */
    delay_program(5, 0, 59, 0x79); /* mode 11: 3 cc */
    delay_program(5, 1, 61, 0x7D);
    /* PRIOR bits 0-3: atari800 $79, the core $78 (2 cc, Altirra value,
     * atari800 uses 3 cc). */
    delay_program(6, 0, 59, 0x78);
    delay_program(6, 1, 61, 0x7C);
}

int main(void)
{
    test_positions();
    test_color_delay();
    test_prior_delay();
    test_pm_delay();
    test_size_graf_mid_image();
    test_retrigger();
    test_reload_shift();
    test_lockup();
    test_pm_dma();
    test_phantom_pm();
    test_collisions();
    test_hires();
    test_priority();
    test_gtia_modes();
    test_hscroll();
    test_mode3();
    test_text();
    test_io();
    test_frame_and_log();
    test_delay_program();
    if (failures) {
        printf("test_gtia: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_gtia: all tests passed\n");
    return 0;
}
