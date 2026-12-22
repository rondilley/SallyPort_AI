/*
 * bus.c - SallyPort system bus, cycle counter and memory map.
 * See bus.h for the rules and the HWREF citations.
 */
#include "bus.h"

#include <string.h>


void sally_bus_init(sally_bus *b)
{
    unsigned p;
    memset(b->ram, 0, sizeof b->ram);
    memset(b->page_version, 0, sizeof b->page_version);
    memset(b->io, 0, sizeof b->io);
    for (p = 0; p < 256; p++) {
        b->page_kind[p] = SALLY_PAGE_RAM;
        b->page_rom[p] = NULL;
    }
    b->cycle = 0;
    b->data = 0;
    b->trace_len = 0;
    b->xl = 0;
    b->portb = 0xFF;
    b->xl_reset_held = 0;
    b->xl_os = b->xl_basic = b->xl_cart = NULL;
    b->xl_cart_len = 0;
    b->cart_img = NULL;
    b->cart_img_len = 0;
    b->cart_banks = 0;
    b->cart_switchable = 0;
    b->cart_bank = 0;
    b->cart_off = 0;
    b->xe = 0;
    memset(b->xram, 0, sizeof b->xram);
    b->irq_src = 0;
    b->irq_on = SALLY_NEVER;
    b->irq_off = SALLY_NEVER;
    b->nmi_edge = SALLY_NEVER;
    b->nmi_taken = 0;
    b->clock = NULL;
    b->clock_ctx = NULL;
    b->sync = NULL;
    b->sync_ctx = NULL;
    b->rdy_from = 0;
    b->rdy_until = 0;
    b->poll_cycle = SALLY_NEVER;
    b->repoll_at = SALLY_NEVER;
}

static void map_rom(sally_bus *b, unsigned first_page, const uint8_t *rom, unsigned pages)
{
    unsigned i;
    for (i = 0; i < pages; i++) {
        b->page_kind[first_page + i] = SALLY_PAGE_ROM;
        b->page_rom[first_page + i] = rom + (size_t)i * 256u;
    }
}

static void map_kind(sally_bus *b, unsigned first_page, unsigned pages, uint8_t kind)
{
    unsigned i;
    for (i = 0; i < pages; i++) {
        b->page_kind[first_page + i] = kind;
        b->page_rom[first_page + i] = NULL;
    }
}

/*
 * HWREF: Altirra HRM 14.1 "Memory map" (48K RAM, OS ROM $D800-$FFFF,
 * hardware registers $D000-$D7FF), 8.1 "Address regions" (left cartridge
 * $A000-$BFFF, right cartridge window $8000-$9FFF, both from the left slot
 * for a 16K cartridge), 2.3 "Floating data bus" ($C000-$CFFF has no device
 * on the 400/800), 2.6 "Writes to ROM" (the MMU ignores writes to ROM).
 */
/* HWREF: Altirra HRM 2.6 "Bank switching": "ROM control" (bits 0, 1 and
 * 7 of port B, the self-test ROM only with the OS ROM), "BASIC ROM overlap"
 * (cartridge before BASIC before RAM), "Writes to ROM" (a write to a ROM
 * address does not change the RAM: the bus ignores writes to ROM pages);
 * 14 PORTB register (the address ranges). */
/* HWREF: Altirra HRM 2.7 "Extended memory": "Window control" (bit 4 = 0:
 * the CPU accesses at $4000-$7FFF go to the extended bank that bits 2 and 3
 * select), "Separate ANTIC access" (the 130XE: bit 5 = 0 for ANTIC),
 * "Self-test ROM conflict" (the self-test ROM has priority at $5000-$57FF:
 * reads from the ROM, writes discarded). */
void sally_bus_set_portb(sally_bus *b, uint8_t portb)
{
    int os_on = (portb & 0x01u) != 0;
    if (!b->xl)
        return;
    b->portb = portb;
    if (b->xe)
        map_kind(b, 0x40, 0x40, (portb & 0x10u) ? SALLY_PAGE_RAM : SALLY_PAGE_XRAM);
    else
        map_kind(b, 0x50, 0x08, SALLY_PAGE_RAM);
    if (os_on && !(portb & 0x80u))
        map_rom(b, 0x50, b->xl_os + 0x1000, 0x08);
    map_kind(b, 0x80, 0x40, SALLY_PAGE_RAM);
    if (b->cart_banks && !b->cart_off) {
        map_rom(b, 0x80, b->cart_img + (size_t)b->cart_bank * 8192u, 0x20);
        map_rom(b, 0xA0, b->cart_img + b->cart_img_len - 8192u, 0x20);
    } else if (b->xl_cart_len == 16384u)
        map_rom(b, 0x80, b->xl_cart, 0x40);
    else if (b->xl_cart_len == 8192u)
        map_rom(b, 0xA0, b->xl_cart, 0x20);
    else if (b->xl_basic != NULL && !(portb & 0x02u))
        map_rom(b, 0xA0, b->xl_basic, 0x20);
    if (os_on) {
        map_rom(b, 0xC0, b->xl_os, 0x10);
        map_rom(b, 0xD8, b->xl_os + 0x1800, 0x28);
    } else {
        map_kind(b, 0xC0, 0x10, SALLY_PAGE_RAM);
        map_kind(b, 0xD8, 0x28, SALLY_PAGE_RAM);
    }
}

int sally_bus_map_xl(sally_bus *b, const uint8_t *os, size_t os_len, const uint8_t *basic, size_t basic_len,
                     const uint8_t *cart, size_t cart_len)
{
    if (os == NULL || os_len != SALLY_OS_XL_LEN)
        return -1;
    if (basic != NULL && basic_len != SALLY_BASIC_LEN)
        return -1;
    if ((cart_len != 0 && cart_len != 8192u && cart_len != 16384u) || (cart_len != 0 && cart == NULL))
        return -1;
    b->xl = 1;
    b->xl_os = os;
    b->xl_basic = basic;
    b->xl_cart = cart_len ? cart : NULL;
    b->xl_cart_len = cart_len;
    b->xl_reset_held = 0;
    map_kind(b, 0x00, 0xD0, SALLY_PAGE_RAM);
    map_kind(b, 0xD0, 0x08, SALLY_PAGE_IO); /* hardware registers */
    sally_bus_set_portb(b, 0xFF);
    return 0;
}

int sally_bus_map_800(sally_bus *b, const uint8_t *os_rom, size_t os_len, const uint8_t *cart, size_t cart_len)
{
    if (os_rom == NULL || os_len != SALLY_OS_800_LEN)
        return -1;
    if (cart_len != 0 && cart_len != 8192u && cart_len != 16384u)
        return -1;
    if (cart_len != 0 && cart == NULL)
        return -1;

    map_kind(b, 0x00, 0xC0, SALLY_PAGE_RAM);
    if (cart_len == 16384u)
        map_rom(b, 0x80, cart, 0x40);
    else if (cart_len == 8192u)
        map_rom(b, 0xA0, cart, 0x20);
    map_kind(b, 0xC0, 0x10, SALLY_PAGE_IO); /* no device */
    map_kind(b, 0xD0, 0x08, SALLY_PAGE_IO); /* hardware registers */
    map_rom(b, 0xD8, os_rom, 0x28);
    return 0;
}

/* The XEGS map of the 800 ($8000-$BFFF is RAM when the cartridge is off). */
static void map_xegs_800(sally_bus *b)
{
    if (b->cart_off) {
        map_kind(b, 0x80, 0x40, SALLY_PAGE_RAM);
        return;
    }
    map_rom(b, 0x80, b->cart_img + (size_t)b->cart_bank * 8192u, 0x20);
    map_rom(b, 0xA0, b->cart_img + b->cart_img_len - 8192u, 0x20);
}

/* HWREF: Altirra HRM 8.1 "Address regions" (the left cartridge maps
 * $8000-$9FFF, $A000-$BFFF and the cartridge control area $D500-$D5FF) and
 * "Power-on and reset behavior" (no reset line at the cartridge port, so a
 * System Reset does not change the bank). The XEGS bank rules: atari800
 * 7.2.1 DOC/cart.txt, types 12 to 14 and 33 to 35 (the last bank fixed at
 * $A000, the low bits of a byte written to $D500-$D5FF select the bank at
 * $8000, bank 0 first, bit 7 disables a switchable cartridge). */
int sally_bus_map_xegs(sally_bus *b, const uint8_t *img, size_t len, int switchable)
{
    if (img == NULL || (len != 32768u && len != 65536u && len != SALLY_XEGS_MAX_LEN))
        return -1;
    if (b->xl ? b->xl_cart_len != 0 : b->page_kind[0x80] != SALLY_PAGE_RAM || b->page_kind[0xA0] != SALLY_PAGE_RAM)
        return -1;
    b->cart_img = img;
    b->cart_img_len = len;
    b->cart_banks = (uint8_t)(len / 8192u);
    b->cart_switchable = (uint8_t)(switchable != 0);
    b->cart_bank = 0;
    b->cart_off = 0;
    if (b->xl)
        sally_bus_set_portb(b, b->portb);
    else
        map_xegs_800(b);
    return 0;
}

void sally_bus_cart_write(sally_bus *b, uint8_t value)
{
    if (!b->cart_banks)
        return;
    b->cart_bank = (uint8_t)(value & (b->cart_banks - 1u));
    b->cart_off = (uint8_t)(b->cart_switchable && (value & 0x80u));
    if (b->xl)
        sally_bus_set_portb(b, b->portb);
    else
        map_xegs_800(b);
}

int sally_bus_cart_rd5(const sally_bus *b)
{
    if (b->cart_banks)
        return !b->cart_off;
    return b->xl ? b->xl_cart_len != 0 : b->page_kind[0xA0] == SALLY_PAGE_ROM;
}

void sally_bus_enable_xe(sally_bus *b)
{
    if (!b->xl)
        return;
    b->xe = 1;
    sally_bus_set_portb(b, b->portb);
}

int sally_bus_attach(sally_bus *b, unsigned page, sally_io_dev dev)
{
    if (page < SALLY_IO_FIRST_PAGE || page >= SALLY_IO_FIRST_PAGE + SALLY_IO_PAGES)
        return -1;
    b->io[page - SALLY_IO_FIRST_PAGE] = dev;
    return 0;
}

static void trace_add(sally_bus *b, uint16_t addr, uint8_t value, uint8_t write)
{
    if (b->trace_len < b->trace_cap) {
        b->trace[b->trace_len].addr = addr;
        b->trace[b->trace_len].value = value;
        b->trace[b->trace_len].write = write;
    }
    b->trace_len++;
}

static const sally_io_dev *io_dev(const sally_bus *b, uint16_t addr)
{
    unsigned page = (unsigned)(addr >> 8);
    if (page >= SALLY_IO_FIRST_PAGE && page < SALLY_IO_FIRST_PAGE + SALLY_IO_PAGES)
        return &b->io[page - SALLY_IO_FIRST_PAGE];
    return NULL;
}

/* HWREF: Altirra HRM 2.3 "Floating data bus": with no device, the 400/800
 * data bus floats and gives the byte of the previous cycle. Altirra 4.40 uses
 * one floating bus value for the 800 by default (simulator.cpp
 * UpdateFloatingBus; the separate I/O bus of HRM 2.3 is an option that is
 * off by default). */
static uint8_t unmapped(const sally_bus *b)
{
    return b->unmapped_ff ? 0xFFu : b->data;
}

static uint8_t mem_read(sally_bus *b, uint16_t addr)
{
    unsigned page = (unsigned)(addr >> 8);
    switch (b->page_kind[page]) {
    case SALLY_PAGE_RAM:
        return b->ram[addr];
    case SALLY_PAGE_XRAM:
        return sally_bus_ram_byte(b, addr);
    case SALLY_PAGE_ROM:
        return b->page_rom[page][addr & 0xFFu];
    default: {
        const sally_io_dev *d = io_dev(b, addr);
        return (d != NULL && d->read != NULL) ? d->read(d->ctx, b, addr) : unmapped(b);
    }
    }
}

/* HWREF: Altirra HRM 4.14 "DMA timing" (ANTIC halts the CPU for each DMA
 * cycle; the CPU access moves to the next free cycle). */
static void dma_wait(sally_bus *b)
{
    if (b->clock == NULL)
        return;
    while (b->clock(b->clock_ctx, b))
        b->cycle++;
}

/* HWREF: Altirra HRM 3.3 "Dead memory cycles":
 * one access for each cycle, also on dummy cycles.
 * RDY: HRM 4.9 "Bus activity during WSYNC" (the CPU repeats its read cycle
 * while RDY is low, and a read-sensitive address sees each read). */
uint8_t sally_bus_read(sally_bus *b, uint16_t addr)
{
    uint64_t start = b->cycle;
    int held = 0;
    uint8_t v;
    for (;;) {
        dma_wait(b);
        if (b->cycle < b->rdy_from || b->cycle >= b->rdy_until)
            break;
        b->data = mem_read(b, addr);
        b->cycle++;
        held = 1;
    }
    if (held && start == b->poll_cycle)
        b->repoll_at = b->cycle;
    v = mem_read(b, addr);
    b->data = v;
    if (b->trace != NULL)
        trace_add(b, addr, v, 0);
    b->cycle++;
    return v;
}

/* HWREF: Altirra HRM 2.6 "Writes to ROM" (ignored, no write-through to the
 * RAM), 2.3 "Memory bus" (only the CPU writes). Page versions: FR-43.
 * A write does not wait for RDY (HRM 4.9 "Read-modify-write instructions"). */
void sally_bus_write(sally_bus *b, uint16_t addr, uint8_t value)
{
    unsigned page;
    dma_wait(b);
    page = (unsigned)(addr >> 8);
    switch (b->page_kind[page]) {
    case SALLY_PAGE_RAM:
        b->ram[addr] = value;
        b->page_version[page]++;
        break;
    case SALLY_PAGE_XRAM:
        b->xram[(((unsigned)b->portb >> 2) & 3u) * 16384u + (addr & 0x3FFFu)] = value;
        b->page_version[page]++;
        break;
    case SALLY_PAGE_ROM:
        break;
    default: {
        const sally_io_dev *d = io_dev(b, addr);
        if (d != NULL && d->write != NULL)
            d->write(d->ctx, b, addr, value);
        break;
    }
    }
    b->data = value;
    if (b->trace != NULL)
        trace_add(b, addr, value, 1);
    b->cycle++;
}

void sally_bus_idle(sally_bus *b)
{
    if (b->clock != NULL)
        (void)b->clock(b->clock_ctx, b);
    b->cycle++;
}

void sally_bus_set_clock(sally_bus *b, sally_bus_clock_fn fn, void *ctx)
{
    b->clock = fn;
    b->clock_ctx = ctx;
}

uint8_t sally_bus_peek(const sally_bus *b, uint16_t addr)
{
    unsigned p = addr >> 8;
    if (SALLY_PAGE_IS_RAM(b->page_kind[p]))
        return sally_bus_ram_byte(b, addr);
    if (b->page_kind[p] == SALLY_PAGE_ROM && b->page_rom[p] != NULL)
        return b->page_rom[p][addr & 0xFFu];
    return 0xFFu;
}

/* HWREF: Altirra HRM 2.7 "Separate ANTIC access": on the 130XE, port B bit
 * 5 = 0 sends the ANTIC reads at $4000-$7FFF to the extended bank of bits 2
 * and 3, independent of the CPU window (bit 4). */
uint8_t sally_bus_dma_read(sally_bus *b, uint16_t addr)
{
    uint8_t v;
    unsigned page = (unsigned)(addr >> 8);
    if (b->xe && page >= 0x40u && page < 0x80u && b->page_kind[page] != SALLY_PAGE_ROM)
        v = (b->portb & 0x20u) ? b->ram[addr]
                               : b->xram[(((unsigned)b->portb >> 2) & 3u) * 16384u + (addr & 0x3FFFu)];
    else
        v = mem_read(b, addr);
    b->data = v;
    return v;
}

/* HWREF: Altirra HRM 3.4 "Level-based vs.
 * edge-based interrupts" (the CPU latches the NMI edge). */
void sally_bus_assert_nmi(sally_bus *b, uint64_t cycle)
{
    if (b->nmi_taken || b->nmi_edge == SALLY_NEVER) {
        b->nmi_edge = cycle;
        b->nmi_taken = 0;
    }
}

/* HWREF: Altirra HRM 3.4 (IRQ is a level:
 * the line stays asserted while one source asserts it).
 * A source set on cycle c asserts the line from cycle c. A clear on cycle c
 * makes c the first cycle with no IRQ. */
void sally_bus_set_irq_at(sally_bus *b, uint32_t source, int asserted, uint64_t cycle)
{
    uint32_t before = b->irq_src;
    if (asserted)
        b->irq_src |= source;
    else
        b->irq_src &= ~source;
    if (before == 0 && b->irq_src != 0) {
        b->irq_on = cycle;
        b->irq_off = SALLY_NEVER;
    } else if (before != 0 && b->irq_src == 0) {
        b->irq_off = cycle;
    } else if (b->irq_src != 0 && cycle < b->irq_on) {
        b->irq_on = cycle;
    }
}

void sally_bus_set_irq(sally_bus *b, uint32_t source, int asserted)
{
    sally_bus_set_irq_at(b, source, asserted, b->cycle);
}

/* The poll occurs when b->cycle is the index of the last cycle of the
 * instruction. A line asserted on cycle b->cycle - 1 or before counts. */
int sally_bus_irq_at(sally_bus *b, uint64_t t)
{
    if (b->sync != NULL)
        b->sync(b->sync_ctx, b, t);
    return b->irq_on < t && b->irq_off >= t;
}

int sally_bus_nmi_at(sally_bus *b, uint64_t t)
{
    if (!b->nmi_taken && b->nmi_edge < t) {
        b->nmi_taken = 1;
        return 1;
    }
    return 0;
}

int sally_bus_irq(sally_bus *b)
{
    return sally_bus_irq_at(b, b->cycle);
}

int sally_bus_nmi(sally_bus *b)
{
    return sally_bus_nmi_at(b, b->cycle);
}
