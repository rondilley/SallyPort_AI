/*
 * test_xex_load.c - the XEX loader trap (runtime/sp_xex.c, FR-33): the
 * boot variables, the segment load, the INIT call through the trap return
 * address, RUNAD and the default run address. The test makes its own
 * segments and a test OS ROM with no Atari code.
 */
#include <stdio.h>
#include <string.h>

#include "bus.h"
#include "sp_xex.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static sally_bus bus;
static sally_cpu cpu;
static uint8_t os[SALLY_OS_800_LEN];
static uint8_t img[64];

static void setup(void)
{
    memset(&bus, 0, sizeof bus);
    memset(&cpu, 0, sizeof cpu);
    memset(os, 0xEA, sizeof os);
    os[0xE123 - 0xD800] = 0x60; /* the first RTS of the test ROM */
    os[0xF000 - 0xD800] = 0x60;
    sally_bus_init(&bus);
    CHECK(sally_bus_map_800(&bus, os, sizeof os, NULL, 0) == 0);
    bus.ram[0x244] = 0xFF; /* COLDST during the cold start */
    cpu.s = 0xFB;
    cpu.pc = SP_XEX_TRAP_BOOT;
    memset(img, 0, sizeof img);
}

static void test_init_and_run(void)
{
    /* Code at $3000 (4 bytes), INITAD = $3001, RUNAD = $3002. */
    static const sp_xex_seg seg[3] = {{0x3000, 0x3003, 0}, {0x02E2, 0x02E3, 4}, {0x02E0, 0x02E1, 6}};
    sp_xex x;
    setup();
    img[0] = 0xA9;
    img[1] = 0x11;
    img[2] = 0x60;
    img[3] = 0x4C;
    img[4] = 0x01;
    img[5] = 0x30;
    img[6] = 0x02;
    img[7] = 0x30;
    sp_xex_start(&x, img, seg, 3);
    CHECK(x.state == SP_XEX_BOOT);
    CHECK(sp_xex_at(&x, SP_XEX_TRAP_BOOT));
    CHECK(!sp_xex_at(&x, SP_XEX_TRAP_INIT));

    sp_xex_trap(&x, &cpu, &bus);
    CHECK(bus.ram[0x09] == 0x01);
    CHECK(bus.ram[0x244] == 0x00);
    CHECK(bus.ram[0x0C] == 0x23 && bus.ram[0x0D] == 0xE1);
    CHECK(bus.ram[0x3000] == 0xA9 && bus.ram[0x3003] == 0x4C);
    CHECK(x.state == SP_XEX_INIT);
    CHECK(cpu.pc == 0x3001);
    CHECK(cpu.s == 0xF9);
    CHECK(bus.ram[0x1FB] == ((SP_XEX_TRAP_INIT - 1u) >> 8) && bus.ram[0x1FA] == ((SP_XEX_TRAP_INIT - 1u) & 0xFFu));
    CHECK(sp_xex_at(&x, SP_XEX_TRAP_INIT));
    CHECK(!sp_xex_at(&x, SP_XEX_TRAP_BOOT));
    CHECK(bus.ram[0x2E0] == 0); /* the RUNAD segment is not loaded yet */

    /* The INIT code returns: RTS pops the address and adds 1. */
    cpu.s = 0xFB;
    cpu.pc = SP_XEX_TRAP_INIT;
    sp_xex_trap(&x, &cpu, &bus);
    CHECK(x.state == SP_XEX_DONE);
    CHECK(cpu.pc == 0x3002);
    CHECK(!sp_xex_at(&x, SP_XEX_TRAP_INIT) && !sp_xex_at(&x, SP_XEX_TRAP_BOOT));
}

static void test_default_run_and_rom(void)
{
    /* No RUNAD: run at the start of the first segment. A DOSINI segment
     * changes the boot value. */
    static const sp_xex_seg seg[2] = {{0x4000, 0x4001, 0}, {0x000C, 0x000D, 2}};
    sp_xex x;
    setup();
    img[0] = 0xAA;
    img[1] = 0xBB;
    img[2] = 0x34;
    img[3] = 0x12;
    sp_xex_start(&x, img, seg, 2);
    sp_xex_trap(&x, &cpu, &bus);
    CHECK(x.state == SP_XEX_DONE);
    CHECK(cpu.pc == 0x4000);
    CHECK(bus.ram[0x0C] == 0x34 && bus.ram[0x0D] == 0x12);
    CHECK(cpu.s == 0xFB);
}

static void test_off(void)
{
    sp_xex x;
    setup();
    sp_xex_start(&x, NULL, NULL, 0);
    CHECK(x.state == SP_XEX_OFF);
    CHECK(!sp_xex_at(&x, SP_XEX_TRAP_BOOT) && !sp_xex_at(&x, SP_XEX_TRAP_INIT));
}

int main(void)
{
    test_init_and_run();
    test_default_run_and_rom();
    test_off();
    if (failures) {
        printf("test_xex_load: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_xex_load: all tests passed\n");
    return 0;
}
