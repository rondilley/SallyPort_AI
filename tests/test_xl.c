/*
 * test_xl.c - the XL/XE 64K model (FR-25b, v0.3 P6): the memory map of
 * each port B bit, cartridge and BASIC priority, input bits as 1, writes to
 * ROM addresses, the XL Reset key, a snapshot with the OS ROM off, and the
 * pulled-up data bus.
 * HWREF: Altirra HRM 2.3 "Floating data bus", 2.4, 2.5 "I/O direction",
 * 2.6 "Bank switching".
 *
 * The images are synthetic patterns (no Atari code), except the optional
 * boot check: with an argument (the folder of the pinned AltirraOS XL
 * image), it boots AltirraOS XL for 300 frames.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_interp.h"
#include "machine.h"
#include "state.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static uint8_t os[SALLY_OS_XL_LEN], basic[SALLY_BASIC_LEN], cart[16384];
static sally_machine m, m2;

static void reset(sally_cpu *c, sally_bus *b)
{
    sally_cpu_reset(c, b);
}

static uint8_t rd(uint16_t a)
{
    return sally_bus_peek(&m.bus, a);
}

/* PORTB writes as the OS does: DDRB all outputs, then data mode. */
static void portb(uint8_t v)
{
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x38); /* DDR mode */
    sally_pia_write(&m.pia, &m.bus, 0xD301, 0xFF); /* all outputs */
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x3C); /* data mode */
    sally_pia_write(&m.pia, &m.bus, 0xD301, v);
}

static void images(void)
{
    unsigned i;
    for (i = 0; i < sizeof os; i++)
        os[i] = (uint8_t)(0x10u + (i >> 10)); /* $10 at $C000 ... $1F at $FC00 */
    /* reset vector $FFFC in the image: offset $3FFC */
    os[0x3FFC] = 0x00;
    os[0x3FFD] = 0xC0;
    memset(basic, 0xBA, sizeof basic);
    memset(cart, 0xCA, sizeof cart);
}

static void test_map(void)
{
    images();
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    /* After reset: OS on, self-test off, no BASIC image: RAM at $A000. */
    CHECK(m.bus.portb == 0xFF);
    CHECK(rd(0xC000) == 0x10 && rd(0xD800) == 0x16 && rd(0xFFF0) == 0x1F);
    CHECK(m.bus.page_kind[0x50] == SALLY_PAGE_RAM && m.bus.page_kind[0xA0] == SALLY_PAGE_RAM);
    CHECK(m.bus.page_kind[0xD0] == SALLY_PAGE_IO && m.bus.page_kind[0xD7] == SALLY_PAGE_IO);
    /* A write to a ROM address does not change the RAM below it. */
    sally_bus_write(&m.bus, 0xC123, 0x55);
    CHECK(rd(0xC123) == 0x10 && m.bus.ram[0xC123] == 0x00);
    /* Bit 0 = 0: RAM at $C000-$CFFF and $D800-$FFFF. */
    portb(0xFE);
    CHECK(m.bus.page_kind[0xC0] == SALLY_PAGE_RAM && m.bus.page_kind[0xFF] == SALLY_PAGE_RAM);
    CHECK(m.bus.page_kind[0xD0] == SALLY_PAGE_IO);
    sally_bus_write(&m.bus, 0xC123, 0x66);
    sally_bus_write(&m.bus, 0xE000, 0x77);
    CHECK(rd(0xC123) == 0x66 && rd(0xE000) == 0x77);
    portb(0xFF);
    CHECK(rd(0xC123) == 0x10 && rd(0xE000) == 0x18);
    portb(0xFE);
    CHECK(rd(0xC123) == 0x66); /* the RAM kept its value */
    /* Bit 7 = 0 with the OS on: self-test ROM ($D000-$D7FF of the image) at $5000. */
    portb(0x7F);
    CHECK(m.bus.page_kind[0x50] == SALLY_PAGE_ROM && rd(0x5000) == 0x14 && rd(0x57FF) == 0x15);
    CHECK(m.bus.page_kind[0x58] == SALLY_PAGE_RAM);
    /* Bit 7 = 0 with the OS off: no self-test ROM. */
    portb(0x7E);
    CHECK(m.bus.page_kind[0x50] == SALLY_PAGE_RAM);
    /* Input bits act as 1: DDRB 0 gives the OS ROM, also with ORB 0. */
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x38);
    sally_pia_write(&m.pia, &m.bus, 0xD301, 0x00);
    CHECK(m.bus.portb == 0xFF && m.bus.page_kind[0xC0] == SALLY_PAGE_ROM);
    /* Only bit 0 an output, set to 0: OS off; bits 1 and 7 act as 1. */
    sally_pia_write(&m.pia, &m.bus, 0xD301, 0x01);
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x3C);
    sally_pia_write(&m.pia, &m.bus, 0xD301, 0x00);
    CHECK(m.bus.portb == 0xFE && m.bus.page_kind[0xC0] == SALLY_PAGE_RAM && m.bus.page_kind[0x50] == SALLY_PAGE_RAM);
    /* Port B reads give the output of output bits (HRM 2.5). */
    m.pia.in_b = 0x00;
    CHECK((sally_pia_read(&m.pia, &m.bus, 0xD301) & 0x01u) == 0x00);
}

static void test_basic_and_cart(void)
{
    images();
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, basic, sizeof basic, NULL, 0, 0, reset) == 0);
    CHECK(m.bus.page_kind[0xA0] == SALLY_PAGE_RAM); /* bit 1 = 1: BASIC off */
    portb(0xFD);
    CHECK(rd(0xA000) == 0xBA && rd(0xBFFF) == 0xBA && m.bus.page_kind[0x9F] == SALLY_PAGE_RAM);
    portb(0xFF);
    CHECK(m.bus.page_kind[0xA0] == SALLY_PAGE_RAM);
    /* An 8K cartridge is before BASIC. */
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, basic, sizeof basic, cart, 8192, 0, reset) == 0);
    portb(0xFD);
    CHECK(rd(0xA000) == 0xCA && m.bus.page_kind[0x9F] == SALLY_PAGE_RAM);
    /* A 16K cartridge at $8000-$BFFF. */
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, cart, 16384, 0, reset) == 0);
    CHECK(rd(0x8000) == 0xCA && rd(0xBFFF) == 0xCA);
    /* Bad lengths. */
    CHECK(sally_machine_power_on_xl(&m, os, SALLY_OS_800_LEN, NULL, 0, NULL, 0, 0, reset) != 0);
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, basic, 4096, NULL, 0, 0, reset) != 0);
    CHECK(sally_machine_power_on(&m, os, SALLY_OS_XL_LEN, NULL, 0, 0, reset) != 0);
}

static void test_reset_key(void)
{
    sally_input in;
    images();
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    portb(0xFE);
    m.antic.nmien = 0xC0;
    m.cpu.pc = 0x1234;
    memset(&in, 0, sizeof in);
    in.reset = 1;
    sally_machine_set_input(&m, &in);
    CHECK(m.bus.portb == 0xFF && m.bus.page_kind[0xC0] == SALLY_PAGE_ROM);
    CHECK(m.antic.nmien == 0 && m.cpu.pc == 0xC000);
    CHECK(m.antic.rnmi == 0); /* no reset NMI on the XL */
    /* Held: no second reset. */
    m.cpu.pc = 0x2345;
    sally_machine_set_input(&m, &in);
    CHECK(m.cpu.pc == 0x2345);
    in.reset = 0;
    sally_machine_set_input(&m, &in);
    in.reset = 1;
    sally_machine_set_input(&m, &in);
    CHECK(m.cpu.pc == 0xC000);
    /* Port B is not joystick 3 and 4 on the XL. */
    in.reset = 0;
    in.stick[2] = 0x0F;
    sally_machine_set_input(&m, &in);
    CHECK(m.pia.in_b == 0xFF);
}

/* An XL read that no device decodes gives $FF (pull-up resistors); the 800
 * gives the floating bus value of the previous cycle. Also for ANTIC DMA,
 * and after a snapshot load. */
static void test_pulled_up_bus(void)
{
    static const uint16_t addrs[] = {0xD100, 0xD500, 0xD5FF, 0xD600, 0xD7FF};
    size_t i, n = sally_state_size();
    uint8_t *s = malloc(n);
    const char *err = "";
    images();
    CHECK(s != NULL);
    if (s == NULL)
        return;
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    CHECK(m.bus.unmapped_ff == 1);
    for (i = 0; i < sizeof addrs / sizeof addrs[0]; i++) {
        sally_bus_write(&m.bus, 0x0080, 0x5A);
        CHECK(sally_bus_read(&m.bus, addrs[i]) == 0xFF);
        sally_bus_write(&m.bus, 0x0080, 0x5A);
        CHECK(sally_bus_dma_read(&m.bus, addrs[i]) == 0xFF);
    }
    /* A snapshot keeps the rule of the machine that loads it. */
    m.bus.unmapped_ff = 0;
    CHECK(sally_state_save(&m, s, n) == n);
    CHECK(sally_machine_power_on_xl(&m2, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    CHECK(sally_state_load(&m2, s, n, &err) == 0);
    CHECK(m2.bus.unmapped_ff == 1);
    /* The 800 bus floats. */
    CHECK(sally_machine_power_on(&m, os, SALLY_OS_800_LEN, NULL, 0, 0, reset) == 0);
    CHECK(m.bus.unmapped_ff == 0);
    sally_bus_write(&m.bus, 0x0080, 0x5A);
    CHECK(sally_bus_read(&m.bus, 0xD500) == 0x5A);
    free(s);
}

static void test_snapshot(void)
{
    size_t n = sally_state_size();
    uint8_t *s = malloc(n), *s2 = malloc(n);
    const char *err = "";
    images();
    CHECK(s != NULL && s2 != NULL);
    if (s == NULL || s2 == NULL)
        return;
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    portb(0x7E);
    sally_bus_write(&m.bus, 0xE000, 0x99);
    CHECK(sally_state_save(&m, s, n) == n);
    CHECK(sally_machine_power_on_xl(&m2, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    CHECK(sally_state_load(&m2, s, n, &err) == 0);
    CHECK(m2.bus.page_kind[0xE0] == SALLY_PAGE_RAM && sally_bus_peek(&m2.bus, 0xE000) == 0x99);
    CHECK(memcmp(m2.bus.page_kind, m.bus.page_kind, sizeof m.bus.page_kind) == 0);
    CHECK(sally_state_save(&m2, s2, n) == n && memcmp(s, s2, n) == 0);
    /* The OS back on in the loaded machine maps its own image. */
    sally_pia_write(&m2.pia, &m2.bus, 0xD301, 0xFF);
    CHECK(sally_bus_peek(&m2.bus, 0xE000) == 0x18 && m2.bus.page_rom[0xE0] == m2.os + 0x2000);
    /* An 800 snapshot does not load into an XL machine. */
    CHECK(sally_machine_power_on(&m2, os, SALLY_OS_800_LEN, NULL, 0, 0, reset) == 0);
    CHECK(sally_state_save(&m2, s2, n) == n);
    CHECK(sally_state_load(&m, s2, n, &err) != 0);
    free(s);
    free(s2);
}

/* AltirraOS XL boot (local check, pinned image). */
static int boot(const char *dir)
{
    char path[1024];
    FILE *f;
    unsigned fr, nz = 0, r, c;
    snprintf(path, sizeof path, "%s/altirraos_xl.rom", dir);
    f = fopen(path, "rb");
    if (f == NULL) {
        printf("skip boot: %s not found\n", path);
        return 0;
    }
    if (fread(os, 1, sizeof os, f) != sizeof os) {
        fclose(f);
        printf("FAIL boot: image size\n");
        return 1;
    }
    fclose(f);
    CHECK(sally_machine_power_on_xl(&m, os, sizeof os, NULL, 0, NULL, 0, 0, reset) == 0);
    for (fr = 0; fr < 300; fr++)
        sally_machine_run_frame(&m, sally_cpu_step);
    for (r = 0; r < SALLY_FB_H; r++)
        for (c = 0; c < SALLY_FB_W; c++)
            nz += m.gtia.fb[r][c] != m.gtia.fb[0][0];
    printf("boot: 300 frames, PC $%04X, port B $%02X, %u pixels differ from the corner, NMIEN $%02X\n", m.cpu.pc,
           m.bus.portb, nz, m.antic.nmien);
    CHECK(!m.cpu.halted && nz > 0 && (m.antic.nmien & 0x40u));
    return 0;
}

int main(int argc, char **argv)
{
    test_map();
    test_basic_and_cart();
    test_reset_key();
    test_snapshot();
    test_pulled_up_bus();
    if (argc > 1)
        failures += boot(argv[1]);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("all XL tests passed\n");
    return 0;
}
