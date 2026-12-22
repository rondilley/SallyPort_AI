/*
 * test_xegs.c - v0.5: XEGS cartridge banks (FR-12) and the 130XE extended
 * memory (FR-25c) in the core: the bank at $8000 and the fixed bank at
 * $A000, a bank select with a CPU write to $D500-$D5FF, the disable bit
 * of the switchable types and TRIG3, the bank after a System Reset and
 * after a snapshot load, the CPU window and the separate ANTIC window of
 * the 130XE, the self-test ROM priority, and configurations that are not
 * correct.
 * HWREF: Altirra HRM 2.7 "Extended memory", 2.8 "Cartridge sense (XL/XE
 * only)", 8.1 "Address regions" and "Power-on and reset behavior";
 * atari800 7.2.1 DOC/cart.txt types 12 to 14 and 33 to 35.
 *
 * The images are synthetic patterns (no Atari code).
 */
#include <stddef.h>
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

static uint8_t os800[SALLY_OS_800_LEN], osxl[SALLY_OS_XL_LEN], cart[SALLY_XEGS_MAX_LEN];
static sally_machine m, m2;
static uint8_t snap[1u << 20];

static void reset(sally_cpu *c, sally_bus *b)
{
    sally_cpu_reset(c, b);
}

/* Each 8K bank k of the cartridge is filled with $A0 + k, so a read
 * tells the bank. */
static void images(void)
{
    unsigned i;
    memset(os800, 0xEA, sizeof os800);
    os800[SALLY_OS_800_LEN - 4] = 0x00; /* reset vector $E000 (unmapped: the test runs no code) */
    os800[SALLY_OS_800_LEN - 3] = 0xE0;
    memset(osxl, 0xEA, sizeof osxl);
    osxl[0x3FFC] = 0x00;
    osxl[0x3FFD] = 0xC0;
    for (i = 0; i < sizeof cart; i++)
        cart[i] = (uint8_t)(0xA0u + (i >> 13));
}

static int power(sally_machine *mm, int xl, int xe, unsigned type, size_t len)
{
    sally_machine_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.os = xl ? osxl : os800;
    cfg.os_len = xl ? sizeof osxl : sizeof os800;
    cfg.cart = len ? cart : NULL;
    cfg.cart_len = len;
    cfg.cart_type = type;
    cfg.xl = xl;
    cfg.xe = xe;
    return sally_machine_power_on_cfg(mm, &cfg, reset);
}

static uint8_t rd(uint16_t a)
{
    return sally_bus_peek(&m.bus, a);
}

static void portb(uint8_t v)
{
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x38);
    sally_pia_write(&m.pia, &m.bus, 0xD301, 0xFF);
    sally_pia_write(&m.pia, &m.bus, 0xD303, 0x3C);
    sally_pia_write(&m.pia, &m.bus, 0xD301, v);
}

static void test_xegs(void)
{
    static const unsigned types[3] = {12, 13, 14};
    static const size_t lens[3] = {32768, 65536, 131072};
    unsigned i, xl;
    images();
    for (xl = 0; xl < 2; xl++)
        for (i = 0; i < 3; i++) {
            uint8_t last = (uint8_t)(0xA0u + lens[i] / 8192u - 1u);
            CHECK(power(&m, (int)xl, 0, types[i], lens[i]) == 0);
            /* Bank 0 at $8000 first, the last bank at $A000. */
            CHECK(rd(0x8000) == 0xA0 && rd(0x9FFF) == 0xA0);
            CHECK(rd(0xA000) == last && rd(0xBFFF) == last);
            /* A CPU write to $D5xx selects the bank with the low bits. */
            sally_bus_write(&m.bus, 0xD5FF, 0x02);
            CHECK(rd(0x8000) == 0xA2 && rd(0xA000) == last);
            sally_bus_write(&m.bus, 0xD500, 0xFF); /* bit 7: no effect on a type that is not switchable */
            CHECK(rd(0x8000) == last && m.bus.cart_off == 0);
            CHECK(m.bus.cart_bank == lens[i] / 8192u - 1u);
            /* Writes to the cartridge ROM do not change it. */
            sally_bus_write(&m.bus, 0x8000, 0x11);
            CHECK(rd(0x8000) == last);
            /* A read of $D5xx does not select a bank. */
            sally_bus_write(&m.bus, 0xD500, 0x01);
            (void)sally_bus_read(&m.bus, 0xD503);
            CHECK(rd(0x8000) == 0xA1);
            if (xl)
                CHECK(m.gtia.trig[3] == 1); /* TRIG3 1: a cartridge is present */
        }
    /* System Reset: no reset line at the cartridge port, the bank stays. */
    CHECK(power(&m, 1, 0, 13, 65536) == 0);
    sally_bus_write(&m.bus, 0xD500, 0x05);
    {
        sally_input in;
        memset(&in, 0, sizeof in);
        in.reset = 1;
        sally_machine_set_input(&m, &in);
        in.reset = 0;
        sally_machine_set_input(&m, &in);
    }
    CHECK(rd(0x8000) == 0xA5);
}

static void test_switchable(void)
{
    unsigned xl;
    images();
    for (xl = 0; xl < 2; xl++) {
        CHECK(power(&m, (int)xl, 0, 33, 32768) == 0);
        CHECK(rd(0x8000) == 0xA0 && rd(0xA000) == 0xA3);
        sally_bus_write(&m.bus, 0xD510, 0x81); /* disable */
        CHECK(m.bus.cart_off == 1);
        CHECK(m.bus.page_kind[0x80] == SALLY_PAGE_RAM && m.bus.page_kind[0xBF] == SALLY_PAGE_RAM);
        sally_bus_write(&m.bus, 0xA123, 0x5A);
        CHECK(rd(0xA123) == 0x5A); /* RAM under the cartridge */
        if (xl)
            CHECK(m.gtia.trig[3] == 0); /* TRIG3 0: no cartridge */
        sally_bus_write(&m.bus, 0xD500, 0x02); /* enable, bank 2 */
        CHECK(rd(0x8000) == 0xA2 && rd(0xA123) == 0xA3);
        if (xl)
            CHECK(m.gtia.trig[3] == 1);
    }
}

static void test_snapshot(void)
{
    size_t n;
    const char *err = "";
    images();
    CHECK(power(&m, 0, 0, 14, 131072) == 0);
    sally_bus_write(&m.bus, 0xD500, 0x09);
    n = sally_state_save(&m, snap, sizeof snap);
    CHECK(n > 0);
    CHECK(power(&m2, 0, 0, 14, 131072) == 0);
    CHECK(sally_state_load(&m2, snap, n, &err) == 0);
    CHECK(sally_bus_peek(&m2.bus, 0x8000) == 0xA9 && m2.bus.cart_bank == 9);
    /* A snapshot with a different cartridge type does not load. */
    CHECK(power(&m2, 0, 0, 13, 65536) == 0);
    CHECK(sally_state_load(&m2, snap, n, &err) != 0);
    /* A snapshot with a bank number that is not correct does not load. */
    CHECK(power(&m2, 0, 0, 14, 131072) == 0);
    {
        size_t off;
        for (off = 0; off + 4 <= n; off++)
            if (memcmp(snap + off, "BUS_", 4) == 0)
                break;
        CHECK(off + 4 <= n);
        if (off + 4 <= n) {
            snap[off + 8 + offsetof(sally_bus, cart_bank)] = 16;
            CHECK(sally_state_load(&m2, snap, n, &err) != 0);
        }
    }
}

static void test_xe(void)
{
    unsigned k;
    images();
    CHECK(power(&m, 1, 1, 0, 0) == 0);
    CHECK(m.xe == 1 && m.bus.page_kind[0x40] == SALLY_PAGE_RAM);
    sally_bus_write(&m.bus, 0x4000, 0x77); /* main RAM */
    /* Each bank: bit 4 = 0 for the CPU window, bits 2 and 3 the bank. */
    for (k = 0; k < 4; k++) {
        portb((uint8_t)(0xE3u | (k << 2))); /* bit 4 = 0, bit 5 = 1, OS on, self-test off */
        CHECK(m.bus.page_kind[0x40] == SALLY_PAGE_XRAM && m.bus.page_kind[0x7F] == SALLY_PAGE_XRAM);
        CHECK(m.bus.page_kind[0x3F] == SALLY_PAGE_RAM && m.bus.page_kind[0x80] == SALLY_PAGE_RAM);
        sally_bus_write(&m.bus, 0x4000, (uint8_t)(0x10u + k));
        sally_bus_write(&m.bus, 0x7FFF, (uint8_t)(0x20u + k));
    }
    for (k = 0; k < 4; k++) {
        portb((uint8_t)(0xE3u | (k << 2)));
        CHECK(rd(0x4000) == 0x10u + k && rd(0x7FFF) == 0x20u + k);
        CHECK(sally_bus_read(&m.bus, 0x4000) == 0x10u + k);
        CHECK(m.bus.xram[k * 16384u] == 0x10u + k);
        /* ANTIC with bit 5 = 1: main memory. */
        CHECK(sally_bus_dma_read(&m.bus, 0x4000) == 0x77);
    }
    /* Window off: main RAM again, unchanged. */
    portb(0xFF);
    CHECK(rd(0x4000) == 0x77);
    /* ANTIC window only (bit 5 = 0, bit 4 = 1): the CPU sees main RAM,
     * ANTIC sees bank 2. */
    portb((uint8_t)(0xD3u | (2u << 2)));
    CHECK(rd(0x4000) == 0x77);
    CHECK(sally_bus_dma_read(&m.bus, 0x4000) == 0x12);
    /* Self-test ROM priority: OS on, bit 7 = 0, window on. */
    portb((uint8_t)(0x63u | (1u << 2)));
    CHECK(m.bus.page_kind[0x50] == SALLY_PAGE_ROM && m.bus.page_kind[0x4F] == SALLY_PAGE_XRAM);
    sally_bus_write(&m.bus, 0x5000, 0x99); /* discarded */
    CHECK(m.bus.xram[16384u + 0x1000u] != 0x99);
    /* A snapshot keeps the extended memory and the window. */
    portb((uint8_t)(0xE3u | (3u << 2)));
    {
        size_t n = sally_state_save(&m, snap, sizeof snap);
        const char *err = "";
        CHECK(n > 0);
        CHECK(power(&m2, 1, 1, 0, 0) == 0);
        CHECK(sally_state_load(&m2, snap, n, &err) == 0);
        CHECK(sally_bus_peek(&m2.bus, 0x7FFF) == 0x23 && m2.bus.xram[16384u - 1u] == 0x20);
        /* Not into a machine with no extended memory. */
        CHECK(power(&m2, 1, 0, 0, 0) == 0);
        CHECK(sally_state_load(&m2, snap, n, &err) != 0);
    }
}

static void test_bad_cfg(void)
{
    images();
    CHECK(power(&m, 0, 1, 0, 0) != 0);         /* 130XE needs the XL */
    CHECK(power(&m, 0, 0, 12, 65536) != 0);    /* wrong length for type 12 */
    CHECK(power(&m, 0, 0, 23, 32768) != 0);    /* not an FR-12 type */
    CHECK(power(&m, 0, 0, 12, 0) != 0);        /* no image */
    CHECK(power(&m, 0, 0, 0, 32768) != 0);     /* 32K needs an XEGS type */
    CHECK(sally_xegs_len(35, NULL) == 131072u && sally_xegs_len(2, NULL) == 0);
}

int main(void)
{
    test_xegs();
    test_switchable();
    test_snapshot();
    test_xe();
    test_bad_cfg();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("test_xegs: all checks pass\n");
    return 0;
}
