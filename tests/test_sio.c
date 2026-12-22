/*
 * test_sio.c - the SIOV service (FR-31, runtime/sp_sio.c) on a small ATR in
 * memory: the trap condition, the read and status commands, the drive state
 * (FDC status, error flag, motor), the write-protected disk, NAK, timeout,
 * a short buffer and the CPU registers after the service.
 *
 * The expected values come from the oracle drive (Altirra 4.40, the generic
 * drive with the SIO patch, src/Altirra/source/siomanager.cpp and disk.cpp,
 * read as an oracle only). The TC-03 disk compare (tools/altirra_compare.py
 * --disk) is the test against the oracle itself.
 */
#include <stdio.h>
#include <string.h>

#include "bus.h"
#include "cpu.h"
#include "media.h"
#include "sp_sio.h"

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #c);                                                       \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* OS variables (Atari OS manual, the SIO device control block). */
enum {
    STATUS = 0x30, CHKSUM = 0x31, BUFRLO = 0x32, BUFRHI = 0x33,
    DDEVIC = 0x300, DUNIT = 0x301, DCOMND = 0x302, DSTATS = 0x303, DBUFLO = 0x304, DBYTLO = 0x308, DAUX1 = 0x30A,
    DAUX2 = 0x30B
};

static uint8_t img[16 + 720 * 128];
static sally_atr atr;
static sally_bus bus;
static sally_cpu cpu;

static void setup(void)
{
    unsigned i;
    memset(img, 0, sizeof img);
    img[0] = 0x96;
    img[1] = 0x02;
    img[2] = (uint8_t)((720u * 128u / 16u) & 0xFFu);
    img[3] = (uint8_t)((720u * 128u / 16u) >> 8);
    img[4] = 128;
    for (i = 0; i < 720u * 128u; i++)
        img[16 + i] = (uint8_t)(i / 128u + i);
    CHECK(sally_atr_parse(img, sizeof img, &atr) == SALLY_MEDIA_OK);
    sally_bus_init(&bus);
    for (i = 0; i < 0xC0u; i++)
        bus.page_kind[i] = SALLY_PAGE_RAM;
    bus.page_kind[0xE4] = SALLY_PAGE_ROM;
    memset(&cpu, 0, sizeof cpu);
    cpu.pc = 0xE459;
    sp_sio_start(&sp_sio_state, &atr);
}

/* One SIO request for drive 1. */
static uint8_t request(uint8_t cmd, unsigned sector, uint8_t mode, uint16_t buf, unsigned len)
{
    bus.ram[DDEVIC] = 0x31;
    bus.ram[DUNIT] = 1;
    bus.ram[DCOMND] = cmd;
    bus.ram[DSTATS] = mode;
    bus.ram[DBUFLO] = (uint8_t)buf;
    bus.ram[DBUFLO + 1] = (uint8_t)(buf >> 8);
    bus.ram[DBYTLO] = (uint8_t)len;
    bus.ram[DBYTLO + 1] = (uint8_t)(len >> 8);
    bus.ram[DAUX1] = (uint8_t)sector;
    bus.ram[DAUX2] = (uint8_t)(sector >> 8);
    sp_sio_service(&sp_sio_state, &cpu, &bus);
    return bus.ram[DSTATS];
}

static void test_trap_condition(void)
{
    setup();
    CHECK(sp_sio_at(&sp_sio_state, &bus, 0xE459));
    CHECK(!sp_sio_at(&sp_sio_state, &bus, 0xE45A));
    bus.page_kind[0xE4] = SALLY_PAGE_RAM; /* OS ROM off (XL): no trap */
    CHECK(!sp_sio_at(&sp_sio_state, &bus, 0xE459));
    bus.page_kind[0xE4] = SALLY_PAGE_ROM;
    sp_sio_start(&sp_sio_state, NULL); /* no disk: the service is off */
    CHECK(!sp_sio_at(&sp_sio_state, &bus, 0xE459));
}

static void test_read(void)
{
    setup();
    CHECK(request(0x52, 4, 0x40, 0x0600, 128) == 0x01);
    CHECK(bus.ram[0x0600] == img[16 + 3 * 128] && bus.ram[0x067F] == img[16 + 4 * 128 - 1]);
    CHECK(bus.ram[STATUS] == 0x01);
    CHECK(bus.ram[BUFRLO] == 0x80 && bus.ram[BUFRHI] == 0x06);
    /* Registers: A=0, X=$FE, Y=status, C set (status $01). */
    CHECK(cpu.a == 0 && cpu.x == 0xFE && cpu.y == 0x01 && (cpu.p & SP_FLAG_C));
    /* Not on the disk: NAK, C clear. */
    CHECK(request(0x52, 721, 0x40, 0x0600, 128) == 0x8B);
    CHECK(cpu.y == 0x8B && (cpu.p & SP_FLAG_N));
    /* Less data than the OS waits for: timeout. */
    CHECK(request(0x52, 5, 0x40, 0x0700, 256) == 0x8A);
    /* No read bit: no data into memory. */
    bus.ram[0x0800] = 0x55;
    CHECK(request(0x52, 6, 0x00, 0x0800, 128) == 0x01 && bus.ram[0x0800] == 0x55);
    CHECK(sp_sio_state.calls == 4);
}

static void test_status(void)
{
    setup();
    bus.cycle = 1000;
    /* After a cold reset: write-protected, FDC $DF, no motor, no error. */
    CHECK(request(0x53, 0, 0x40, 0x02EA, 4) == 0x01);
    CHECK(bus.ram[0x02EA] == 0x08 && bus.ram[0x02EB] == 0xDF && bus.ram[0x02EC] == 0xE0 && bus.ram[0x02ED] == 0);
    /* A good read: FDC $FF, the motor runs for 5476704 cycles. */
    CHECK(request(0x52, 1, 0x40, 0x0600, 128) == 0x01);
    bus.cycle = 1000 + 5476703;
    CHECK(request(0x53, 0, 0x40, 0x02EA, 4) == 0x01);
    CHECK(bus.ram[0x02EA] == 0x18 && bus.ram[0x02EB] == 0xFF);
    bus.cycle = 1000 + 5476704;
    CHECK(request(0x53, 0, 0x40, 0x02EA, 4) == 0x01 && bus.ram[0x02EA] == 0x08);
    /* A NAK sets the error flag; the FDC status stays. */
    CHECK(request(0x52, 0, 0x40, 0x0600, 128) == 0x8B);
    CHECK(request(0x53, 0, 0x40, 0x02EA, 4) == 0x01 && bus.ram[0x02EA] == 0x0C && bus.ram[0x02EB] == 0xFF);
}

static void test_write_protect(void)
{
    setup();
    CHECK(request(0x57, 10, 0x80, 0x0600, 128) == 0x90);
    CHECK((cpu.p & SP_FLAG_C) && cpu.y == 0x90);
    CHECK(request(0x53, 0, 0x40, 0x02EA, 4) == 0x01);
    CHECK(bus.ram[0x02EA] == (0x08 | 0x04 | 0x10) && bus.ram[0x02EB] == 0xBF);
    CHECK(request(0x50, 721, 0x80, 0x0600, 128) == 0x8B);
    CHECK(img[16 + 9 * 128] == ((9 * 128 / 128 + 9 * 128) & 0xFF)); /* the image does not change */
}

static void test_other_device(void)
{
    setup();
    bus.ram[DDEVIC] = 0x40; /* printer */
    bus.ram[DUNIT] = 1;
    bus.ram[DCOMND] = 0x57;
    sp_sio_service(&sp_sio_state, &cpu, &bus);
    CHECK(bus.ram[DSTATS] == 0x8A && bus.ram[0x0317] == 0); /* TIMFLG 0 */
    CHECK(cpu.y == 0x8A && (cpu.p & SP_FLAG_C));
    CHECK(request(0x21, 0, 0x40, 0x0600, 128) == 0x8B); /* format: NAK */
}

int main(void)
{
    test_trap_condition();
    test_read();
    test_status();
    test_write_protect();
    test_other_device();
    if (failures)
        printf("test_sio: %d failures\n", failures);
    else
        printf("test_sio: all tests passed\n");
    return failures != 0;
}
