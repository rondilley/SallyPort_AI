/*
 * test_bus_pia.c - slice S3: the 800 48K memory map, the bus (cycle counter,
 * data bus value, page versions, IRQ sources) and the PIA.
 *
 * The OS ROM and cartridge images here are test patterns made by this file,
 * not Atari ROMs.
 */
#include <stdio.h>
#include <string.h>

#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"
#include "pia.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static sally_bus bus;
static sally_pia pia;
static uint8_t os[10240];
static uint8_t cart[16384];

/* Test patterns. The OS pattern has the IRQ vector at $FFFE = $0600. */
static void make_images(void)
{
    size_t i;
    for (i = 0; i < sizeof os; i++)
        os[i] = (uint8_t)(i * 7u + 3u);
    os[0xFFFE - 0xD800] = 0x00;
    os[0xFFFF - 0xD800] = 0x06;
    for (i = 0; i < sizeof cart; i++)
        cart[i] = (uint8_t)(i * 13u + 5u);
}

static void machine(size_t cart_len)
{
    sally_bus_init(&bus);
    bus.trace = NULL;
    bus.unmapped_ff = 0;
    CHECK(sally_bus_map_800(&bus, os, sizeof os, cart, cart_len) == 0);
    sally_pia_power_on(&pia, &bus);
    sally_pia_attach(&pia, &bus);
}

/* ---- Memory map ---------------------------------------------------------- */

static void test_map_lengths(void)
{
    sally_bus_init(&bus);
    CHECK(sally_bus_map_800(&bus, os, 8192, NULL, 0) == -1);
    CHECK(sally_bus_map_800(&bus, NULL, sizeof os, NULL, 0) == -1);
    CHECK(sally_bus_map_800(&bus, os, sizeof os, cart, 4096) == -1);
    CHECK(sally_bus_map_800(&bus, os, sizeof os, NULL, 8192) == -1);
    CHECK(bus.page_kind[0xD8] == SALLY_PAGE_RAM); /* no change after an error */
}

static void test_map_no_cart(void)
{
    machine(0);
    sally_bus_write(&bus, 0x0000, 0x11);
    sally_bus_write(&bus, 0xBFFF, 0x22);
    CHECK(sally_bus_read(&bus, 0x0000) == 0x11);
    CHECK(sally_bus_read(&bus, 0xBFFF) == 0x22);
    CHECK(sally_bus_read(&bus, 0xD800) == os[0]);
    CHECK(sally_bus_read(&bus, 0xFFFF) == os[sizeof os - 1]);
    /* writes to ROM are ignored */
    sally_bus_write(&bus, 0xE123, 0x99);
    CHECK(sally_bus_read(&bus, 0xE123) == os[0xE123 - 0xD800]);
    CHECK(bus.page_version[0xE1] == 0);
    CHECK(bus.cycle == 8);
}

static void test_map_carts(void)
{
    machine(8192);
    bus.ram[0x9FFF] = 0x44;
    CHECK(sally_bus_read(&bus, 0x9FFF) == 0x44); /* RAM below the 8K window */
    CHECK(sally_bus_read(&bus, 0xA000) == cart[0]);
    CHECK(sally_bus_read(&bus, 0xBFFF) == cart[8191]);
    sally_bus_write(&bus, 0xA000, 0x55);
    CHECK(sally_bus_read(&bus, 0xA000) == cart[0]);
    CHECK(bus.ram[0xA000] == 0x00); /* no write-through to the RAM */

    machine(16384);
    CHECK(sally_bus_read(&bus, 0x8000) == cart[0]);
    CHECK(sally_bus_read(&bus, 0xBFFF) == cart[16383]);
}

/* HRM 2.3: an address with no device gives the last data bus value. */
static void test_unmapped(void)
{
    static const uint16_t addrs[] = {0xC000, 0xCFFF, 0xD100, 0xD500, 0xD600, 0xD7FF};
    size_t i;
    machine(8192);
    for (i = 0; i < sizeof addrs / sizeof addrs[0]; i++) {
        sally_bus_write(&bus, 0x0080, (uint8_t)(0x30 + i));
        (void)sally_bus_read(&bus, 0x0080);
        CHECK(sally_bus_read(&bus, addrs[i]) == 0x30 + i);
    }
    /* a write drives the data bus also with no device */
    sally_bus_write(&bus, 0xC000, 0x5A);
    CHECK(sally_bus_read(&bus, 0xC123) == 0x5A);
    /* pulled-up mode (atari800) */
    bus.unmapped_ff = 1;
    CHECK(sally_bus_read(&bus, 0xC000) == 0xFF);
    CHECK(sally_bus_read(&bus, 0xD500) == 0xFF);
}

/* The CPU example of HRM 2.3: LDA $C000 reads the high operand byte $C0,
 * the value of the previous cycle. */
static void test_unmapped_cpu(void)
{
    static const uint8_t code[] = {0xAD, 0x00, 0xC0}; /* LDA $C000 */
    sally_cpu cpu;
    machine(0);
    memcpy(bus.ram + 0x0600, code, sizeof code);
    memset(&cpu, 0, sizeof cpu);
    cpu.pc = 0x0600;
    sally_cpu_step(&cpu, &bus);
    CHECK(cpu.a == 0xC0);
}

static void test_page_versions(void)
{
    machine(8192);
    sally_bus_write(&bus, 0x1234, 1);
    sally_bus_write(&bus, 0x12FF, 2);
    sally_bus_write(&bus, 0x1234, 2);
    CHECK(bus.page_version[0x12] == 3);
    CHECK(bus.page_version[0x11] == 0 && bus.page_version[0x13] == 0);
    sally_bus_write(&bus, 0xA000, 1); /* cartridge ROM */
    sally_bus_write(&bus, 0xD302, 0); /* PIA */
    sally_bus_write(&bus, 0xC000, 0); /* no device */
    CHECK(bus.page_version[0xA0] == 0 && bus.page_version[0xD3] == 0 && bus.page_version[0xC0] == 0);
    (void)sally_bus_read(&bus, 0x1234); /* a read does not change the version */
    CHECK(bus.page_version[0x12] == 3);
}

/* A source set on cycle c counts at a poll on cycle c + 1 or later. */
static void test_irq_sources(void)
{
    machine(0);
    bus.cycle = 100;
    sally_bus_set_irq(&bus, SALLY_IRQ_PIA_A, 1);
    CHECK(!sally_bus_irq(&bus));
    bus.cycle = 101;
    CHECK(sally_bus_irq(&bus));
    sally_bus_set_irq(&bus, SALLY_IRQ_PIA_B, 1);
    sally_bus_set_irq(&bus, SALLY_IRQ_PIA_A, 0);
    bus.cycle = 102;
    CHECK(sally_bus_irq(&bus)); /* B is still set */
    sally_bus_set_irq(&bus, SALLY_IRQ_PIA_B, 0);
    bus.cycle = 103;
    CHECK(!sally_bus_irq(&bus));
}

/* ---- PIA ----------------------------------------------------------------- */

static void test_pia_power_on_and_mirror(void)
{
    machine(0);
    CHECK(sally_bus_read(&bus, 0xD300) == 0x00); /* DDRA */
    CHECK(sally_bus_read(&bus, 0xD302) == 0x00);
    sally_bus_write(&bus, 0xD302, 0x3C);
    CHECK(sally_bus_read(&bus, 0xD306) == 0x3C); /* repeated each 4 bytes */
    CHECK(sally_bus_read(&bus, 0xD3FE) == 0x3C);
    sally_bus_write(&bus, 0xD3FF, 0x34);
    CHECK(pia.pbctl == 0x34);
    CHECK(bus.page_version[0xD3] == 0);
}

static void test_pia_ports(void)
{
    machine(0);
    sally_bus_write(&bus, 0xD302, 0x3C);
    sally_bus_write(&bus, 0xD303, 0x3C);
    CHECK(sally_bus_read(&bus, 0xD300) == 0xFF); /* no joystick */
    CHECK(sally_bus_read(&bus, 0xD301) == 0xFF);
    sally_pia_set_port(&pia, 0, 0xFE); /* joystick 1 up */
    CHECK(sally_bus_read(&bus, 0xD300) == 0xFE);
    sally_pia_set_port(&pia, 0, 0x7F); /* joystick 2 right */
    CHECK(sally_bus_read(&bus, 0xD300) == 0x7F);

    /* port A output bits: output AND external state */
    sally_bus_write(&bus, 0xD302, 0x38); /* DDR */
    sally_bus_write(&bus, 0xD300, 0x0F);
    sally_bus_write(&bus, 0xD302, 0x3C);
    sally_bus_write(&bus, 0xD300, 0x0E);
    sally_pia_set_port(&pia, 0, 0xFD);
    CHECK(sally_bus_read(&bus, 0xD300) == 0xFC); /* bit 0 output low, bit 1 external low */

    /* port B output bits: the output state only */
    sally_bus_write(&bus, 0xD303, 0x38);
    sally_bus_write(&bus, 0xD301, 0x0F);
    sally_bus_write(&bus, 0xD303, 0x3C);
    sally_bus_write(&bus, 0xD301, 0x05);
    sally_pia_set_port(&pia, 1, 0x00);
    CHECK(sally_bus_read(&bus, 0xD301) == 0x05);
}

static void test_pia_ctl_bits(void)
{
    machine(0);
    sally_bus_write(&bus, 0xD302, 0xFF);
    CHECK(sally_bus_read(&bus, 0xD302) == 0x3F); /* bits 7 and 6 are read-only */
    CHECK(sally_pia_ca2_out(&pia) == 1);
    sally_bus_write(&bus, 0xD302, 0x34);
    CHECK(sally_pia_ca2_out(&pia) == 0);
    sally_bus_write(&bus, 0xD303, 0x34);
    CHECK(sally_pia_cb2_out(&pia) == 0);
    sally_bus_write(&bus, 0xD303, 0x3C);
    CHECK(sally_pia_cb2_out(&pia) == 1);
}

static void test_pia_irq(void)
{
    machine(0);
    sally_bus_write(&bus, 0xD302, 0x05); /* CA1 IRQ on, falling edge, data register */
    sally_pia_set_ca1(&pia, &bus, 0);
    CHECK(pia.pactl == 0x85);
    CHECK(bus.irq_src == SALLY_IRQ_PIA_A);
    sally_pia_set_ca1(&pia, &bus, 1); /* rising edge: no effect */
    CHECK(sally_bus_read(&bus, 0xD302) == 0x85); /* a control read does not clear */
    (void)sally_bus_read(&bus, 0xD300);
    CHECK(pia.pactl == 0x05);
    CHECK(bus.irq_src == 0);

    /* a read of the DDR does not clear the flag */
    sally_bus_write(&bus, 0xD302, 0x01);
    sally_pia_set_ca1(&pia, &bus, 0);
    CHECK(pia.pactl == 0x81);
    (void)sally_bus_read(&bus, 0xD300);
    CHECK(pia.pactl == 0x81 && bus.irq_src == SALLY_IRQ_PIA_A);

    /* an edge sets the flag with the IRQ off; an enable then gives the IRQ */
    machine(0);
    sally_bus_write(&bus, 0xD303, 0x04);
    sally_pia_set_cb1(&pia, &bus, 0);
    CHECK(pia.pbctl == 0x84 && bus.irq_src == 0);
    sally_bus_write(&bus, 0xD303, 0x05);
    CHECK(bus.irq_src == SALLY_IRQ_PIA_B);

    /* CA2 input edge; output mode clears bit 6 */
    machine(0);
    sally_bus_write(&bus, 0xD302, 0x0C); /* CA2 input, IRQ on, falling edge */
    sally_pia_set_ca2(&pia, &bus, 0);
    CHECK(pia.pactl == 0x4C && bus.irq_src == SALLY_IRQ_PIA_A);
    sally_bus_write(&bus, 0xD302, 0x3C);
    CHECK(pia.pactl == 0x3C && bus.irq_src == 0);
}

/* HRM 2.5 "Spurious interrupts". */
static void test_pia_spurious(void)
{
    machine(0);
    sally_bus_write(&bus, 0xD303, 0x34); /* CB2 low */
    sally_bus_write(&bus, 0xD303, 0x3C); /* CB2 high */
    sally_bus_write(&bus, 0xD303, 0x08); /* input mode, IRQ on */
    CHECK(pia.pbctl == 0x48);
    CHECK(bus.irq_src == SALLY_IRQ_PIA_B);

    machine(0);
    sally_bus_write(&bus, 0xD303, 0x3C); /* high with no low before */
    sally_bus_write(&bus, 0xD303, 0x08);
    CHECK(pia.pbctl == 0x08 && bus.irq_src == 0);

    machine(0);
    sally_bus_write(&bus, 0xD302, 0x34); /* CA2 low */
    sally_bus_write(&bus, 0xD302, 0x14); /* positive edge input */
    CHECK(pia.pactl == 0x54);
    CHECK(bus.irq_src == 0); /* IRQ off (bit 3 = 0) */

    machine(0);
    sally_bus_write(&bus, 0xD302, 0x34);
    sally_bus_write(&bus, 0xD302, 0x04); /* negative edge input: no flag */
    sally_bus_write(&bus, 0xD302, 0x14);
    CHECK(pia.pactl == 0x14);
}

/* ---- CPU, bus and PIA together ------------------------------------------- */

/* The CPU reads joystick 1 through PORTA. Then a CA1 edge gives an IRQ, and
 * the CPU goes to the vector in the OS ROM ($FFFE = $0600). */
static void test_cpu_pia(void)
{
    static const uint8_t code[] = {
        0xA9, 0x3C,       /* LDA #$3C   */
        0x8D, 0x02, 0xD3, /* STA PACTL  */
        0xAD, 0x00, 0xD3, /* LDA PORTA  */
        0x85, 0x80,       /* STA $80    */
        0xA9, 0x3D,       /* LDA #$3D (CA1 IRQ on) */
        0x8D, 0x02, 0xD3, /* STA PACTL  */
        0x58,             /* CLI        */
        0xEA, 0xEA, 0xEA, 0xEA};
    sally_cpu cpu;
    int i;
    machine(0);
    memcpy(bus.ram + 0x2000, code, sizeof code);
    bus.ram[0x0600] = 0xEA;
    memset(&cpu, 0, sizeof cpu);
    cpu.pc = 0x2000;
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U | SP_FLAG_I;
    sally_pia_set_port(&pia, 0, 0xFB); /* joystick 1 left */
    for (i = 0; i < 4; i++)
        sally_cpu_step(&cpu, &bus);
    CHECK(bus.ram[0x80] == 0xFB);
    CHECK(bus.cycle == 2 + 4 + 4 + 3);
    for (i = 0; i < 3; i++)
        sally_cpu_step(&cpu, &bus); /* LDA, STA, CLI */
    sally_pia_set_ca1(&pia, &bus, 0);
    sally_cpu_step(&cpu, &bus); /* NOP after CLI */
    sally_cpu_step(&cpu, &bus); /* IRQ sequence */
    CHECK(cpu.pc == 0x0600);
    CHECK(bus.ram[0x01FD] == (SP_FLAG_U)); /* pushed P: B clear, I clear */
}

int main(void)
{
    make_images();
    test_map_lengths();
    test_map_no_cart();
    test_map_carts();
    test_unmapped();
    test_unmapped_cpu();
    test_page_versions();
    test_irq_sources();
    test_pia_power_on_and_mirror();
    test_pia_ports();
    test_pia_ctl_bits();
    test_pia_irq();
    test_pia_spurious();
    test_cpu_pia();
    printf("test_bus_pia: %d failures\n", failures);
    return failures ? 1 : 0;
}
