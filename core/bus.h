/*
 * bus.h - SallyPort system bus, cycle counter and memory map
 * (ARCHITECTURE sections 4 and 15).
 *
 * Each CPU bus access moves the machine forward by one cycle.
 * HWREF: Altirra HRM 3.3 "Dead memory cycles".
 *
 * Two memory maps:
 *   - Flat: 64 KB of RAM. The CPU tests use it (the SingleStepTests data
 *     assumes that all 64 KB is RAM). sally_bus_init gives this map.
 *   - The 800 with 48K (FR-25a): sally_bus_map_800.
 *
 * The page table holds no pointers into the bus itself, so a byte copy of a
 * sally_bus is a correct copy of the machine memory (snapshots, FR-47).
 * ROM pages point into image data that the caller owns and keeps.
 *
 * DMA halts and RDY (slice S4): a clock device (ANTIC) can take a cycle from
 * the CPU. Before each CPU access, the bus calls the clock function for the
 * current cycle. If the device uses the cycle for DMA, the CPU access moves
 * to the next cycle. A WSYNC write holds RDY low: a CPU read in the RDY
 * window repeats until the window ends. Writes do not wait.
 * HWREF: Altirra HRM 4.9 "WSYNC", 4.14 "DMA timing", 3.3.
 */
#ifndef SALLY_BUS_H
#define SALLY_BUS_H

#include <stddef.h>
#include <stdint.h>

#define SALLY_NEVER UINT64_MAX

typedef struct sally_bus sally_bus;

/* One bus cycle, for the optional trace. */
typedef struct sally_bus_cycle {
    uint16_t addr;
    uint8_t value;
    uint8_t write; /* 1 = write, 0 = read */
} sally_bus_cycle;

/* Page kinds of the page table. */
enum {
    SALLY_PAGE_RAM = 0, /* RAM: reads and writes */
    SALLY_PAGE_ROM = 1, /* ROM: reads; writes are ignored */
    SALLY_PAGE_IO = 2,  /* a hardware register page, or no device */
    SALLY_PAGE_XRAM = 3 /* 130XE: the extended memory bank of the CPU window */
};

/* 1 if a page of this kind is RAM for the CPU (main or extended). */
#define SALLY_PAGE_IS_RAM(k) ((k) == SALLY_PAGE_RAM || (k) == SALLY_PAGE_XRAM)

/* XEGS cartridges (FR-12): 8K banks; the largest supported image. */
#define SALLY_XEGS_MAX_LEN 131072u
/* 130XE extended memory (FR-25c): 4 banks of 16K. */
#define SALLY_XRAM_LEN 65536u

/* A device on a hardware register page ($D000 to $D7FF). The bus calls the
 * functions during the access cycle: b->cycle is the index of that cycle. */
typedef uint8_t (*sally_io_read_fn)(void *ctx, sally_bus *b, uint16_t addr);
typedef void (*sally_io_write_fn)(void *ctx, sally_bus *b, uint16_t addr, uint8_t value);

/* The clock device. Called before each CPU access, with b->cycle the index of
 * the cycle. The device does its work up to and including that cycle. It
 * returns 1 if it uses the cycle for DMA (the CPU does not get the cycle).
 * A DMA read must set b->data. */
typedef int (*sally_bus_clock_fn)(void *ctx, sally_bus *b);

typedef struct sally_io_dev {
    sally_io_read_fn read;   /* NULL: reads give the unmapped value */
    sally_io_write_fn write; /* NULL: writes are ignored */
    void *ctx;
} sally_io_dev;

#define SALLY_IO_FIRST_PAGE 0xD0u
#define SALLY_IO_PAGES 8u

/* Size of the 800 OS ROM ($D800-$FFFF). */
#define SALLY_OS_800_LEN 10240u
#define SALLY_OS_XL_LEN 16384u /* $C000-$CFFF, self-test $D000-$D7FF, $D800-$FFFF */
#define SALLY_BASIC_LEN 8192u

/* IRQ sources. The IRQ line is asserted while one or more are set. */
enum {
    SALLY_IRQ_PIA_A = 0x01,
    SALLY_IRQ_PIA_B = 0x02,
    SALLY_IRQ_POKEY = 0x04
};

/* Sync device: a device that does its cycles on demand (POKEY). The bus
 * calls it before each interrupt poll with the poll cycle t. The device must
 * do all its cycles before t and set its IRQ source with the exact cycle
 * (ARCHITECTURE section 4, catch-up invariant 2). */
typedef void (*sally_bus_sync_fn)(void *ctx, sally_bus *b, uint64_t t);

struct sally_bus {
    uint64_t cycle; /* number of cycles done; the index of the next cycle */
    uint8_t data;   /* the last value on the data bus */

    /* Value of a read from an address that no device decodes.
     * 0: the last value on the data bus (floating bus, 400/800).
     * 1: $FF (pulled-up bus, 800XL). HRM 2.3: an XL has pull-up resistors on
     * the data bus, and the 400/800 bus floats. The machine power-on sets 0
     * for the 800 and 1 for the XL. atari800 7.2.1 gives $FF also for the
     * 800; the oracle harness can set this. */
    uint8_t unmapped_ff;

    uint8_t ram[65536];
    uint8_t page_kind[256];
    const uint8_t *page_rom[256]; /* SALLY_PAGE_ROM: the 256 bytes of the page */
    sally_io_dev io[SALLY_IO_PAGES];

    /* Page versions (FR-43): each write to a RAM page adds 1 to the version
     * of that page. ROM and I/O pages do not change version. */
    uint64_t page_version[256];

    /* Optional trace of each bus cycle. If trace is NULL, there is no trace.
     * The trace has one entry for each CPU access. DMA cycles and the
     * repeated reads while RDY is low are not in it. trace_len also counts
     * the entries after trace_cap. */
    sally_bus_cycle *trace;
    size_t trace_cap;
    size_t trace_len;

    /* IRQ line. It is asserted on the cycles irq_on to irq_off - 1.
     * sally_bus_set_irq keeps these two values. Tests can also set them. */
    uint32_t irq_src;
    uint64_t irq_on;
    uint64_t irq_off;

    /* NMI line: one falling edge on cycle nmi_edge (SALLY_NEVER: no edge).
     * ANTIC sets it with sally_bus_assert_nmi. Tests can also set it. */
    uint64_t nmi_edge;
    uint8_t nmi_taken;

    /* Sync device (POKEY). NULL: none. */
    sally_bus_sync_fn sync;
    void *sync_ctx;

    /* Clock device (ANTIC). NULL: no DMA, no RDY. */
    sally_bus_clock_fn clock;
    void *clock_ctx;

    /* RDY is low on the cycles rdy_from to rdy_until - 1 (WSYNC). */
    uint64_t rdy_from;
    uint64_t rdy_until;

    /* Interrupt poll and RDY (HRM 4.9 "Interrupt delays due to WSYNC").
     * The CPU sets poll_cycle at its poll point. If RDY holds the CPU access directly
     * after the poll, the bus sets repoll_at to the cycle of that access, and
     * the CPU polls again at the next instruction boundary. */
    uint64_t poll_cycle;
    uint64_t repoll_at;

    /* XL/XE memory control (FR-25b). xl 0: the 800 map, and the fields
     * below are not used. portb: the port B lines that select the map
     * (sally_bus_set_portb). xl_reset_held: the Reset key state, for the
     * edge (machine.c). The image pointers are set by sally_bus_map_xl. */
    uint8_t xl;
    uint8_t portb;
    uint8_t xl_reset_held;
    const uint8_t *xl_os;    /* SALLY_OS_XL_LEN bytes */
    const uint8_t *xl_basic; /* SALLY_BASIC_LEN bytes, or NULL (no BASIC) */
    const uint8_t *xl_cart;
    size_t xl_cart_len;

    /* XEGS cartridge (FR-12), set by sally_bus_map_xegs. cart_banks 0: no
     * banked cartridge. cart_bank: the 8K bank at $8000-$9FFF. cart_off 1:
     * the cartridge is disabled (switchable types only). */
    const uint8_t *cart_img;
    size_t cart_img_len;
    uint8_t cart_banks;
    uint8_t cart_switchable;
    uint8_t cart_bank;
    uint8_t cart_off;

    /* 130XE extended memory (FR-25c). xe 1: port B bits 2 to 5 control
     * the window at $4000-$7FFF (sally_bus_set_portb). */
    uint8_t xe;
    uint8_t xram[SALLY_XRAM_LEN];
};

/* The flat map: 64 KB of RAM, cleared. Also clears the counter, the data bus
 * value, the page versions, the trace length, the devices and the
 * interrupt lines. Leaves the trace buffer and unmapped_ff as they are. */
void sally_bus_init(sally_bus *b);

/*
 * The 800 with 48K. Call sally_bus_init first.
 *   $0000-$BFFF RAM, or the cartridge in $8000-$BFFF (16K) or $A000-$BFFF (8K)
 *   $C000-$CFFF no device
 *   $D000-$D7FF hardware registers (devices from sally_bus_attach)
 *   $D800-$FFFF OS ROM (10K)
 * os_rom must have 10240 bytes. cart_len must be 0 (no cartridge), 8192 or
 * 16384. Returns 0, or -1 with no change if a length is not correct.
 */
int sally_bus_map_800(sally_bus *b, const uint8_t *os_rom, size_t os_len, const uint8_t *cart, size_t cart_len);

/*
 * The XL/XE with 64K. Call sally_bus_init first.
 *   $0000-$FFFF RAM, except:
 *   $D000-$D7FF hardware registers (cannot be disabled)
 *   port B bit 0 = 1: OS ROM at $C000-$CFFF and $D800-$FFFF
 *   port B bit 7 = 0 and bit 0 = 1: self-test ROM ($D000-$D7FF of the OS
 *     image) at $5000-$57FF
 *   port B bit 1 = 0: BASIC ROM at $A000-$BFFF (if basic is not NULL)
 *   a cartridge: $8000-$BFFF (16K) or $A000-$BFFF (8K), before BASIC
 * os must have SALLY_OS_XL_LEN bytes, basic NULL or SALLY_BASIC_LEN bytes.
 * The map starts with port B $FF (the PIA reset state with the pull-ups).
 * Returns 0, or -1 with no change if a length is not correct.
 */
int sally_bus_map_xl(sally_bus *b, const uint8_t *os, size_t os_len, const uint8_t *basic, size_t basic_len,
                     const uint8_t *cart, size_t cart_len);

/* Sets the port B lines of the XL map and maps the pages again. No effect
 * on an 800 map. */
void sally_bus_set_portb(sally_bus *b, uint8_t portb);

/*
 * An XEGS cartridge (FR-12). Call after sally_bus_map_800 or
 * sally_bus_map_xl with no cartridge. len: 32K, 64K or 128K (4, 8 or 16
 * banks of 8K). The last bank is at $A000-$BFFF, and the selected bank at
 * $8000-$9FFF. The first selected bank is bank 0. switchable 1: bit 7 of a
 * bank select disables the cartridge (CART types 33 to 35). Returns 0, or
 * -1 with no change if the length is not correct.
 */
int sally_bus_map_xegs(sally_bus *b, const uint8_t *img, size_t len, int switchable);

/* A CPU write to the cartridge control area $D500-$D5FF with an XEGS
 * cartridge: selects the bank (and disables a switchable cartridge if bit
 * 7 is 1). No effect with no XEGS cartridge. */
void sally_bus_cart_write(sally_bus *b, uint8_t value);

/* 1 if a cartridge ROM is at $A000-$BFFF (the RD5 line). */
int sally_bus_cart_rd5(const sally_bus *b);

/* The 130XE extended memory (FR-25c). Call after sally_bus_map_xl. */
void sally_bus_enable_xe(sally_bus *b);

/* The RAM byte at addr as the CPU sees it: main RAM, or the selected
 * extended bank for a SALLY_PAGE_XRAM page. The page must be RAM. No bus
 * cycle. For the guards of translated code. */
static inline uint8_t sally_bus_ram_byte(const sally_bus *b, uint16_t addr)
{
    if (b->page_kind[addr >> 8] == SALLY_PAGE_XRAM)
        return b->xram[(((unsigned)b->portb >> 2) & 3u) * 16384u + (addr & 0x3FFFu)];
    return b->ram[addr];
}

/* Attaches a device to one hardware register page ($D0 to $D7). The device
 * gets all 256 addresses of the page. Returns 0, or -1 if the page is not
 * a hardware register page. */
int sally_bus_attach(sally_bus *b, unsigned page, sally_io_dev dev);

uint8_t sally_bus_read(sally_bus *b, uint16_t addr);
void sally_bus_write(sally_bus *b, uint16_t addr, uint8_t value);

/* One cycle with no CPU bus access (the CPU is stopped by a KIL opcode).
 * The clock device can use the cycle for DMA. */
void sally_bus_idle(sally_bus *b);

/* The value at addr in the memory map, with no bus cycle, no trace entry
 * and no change to the bus: RAM and ROM pages only. A hardware register
 * page gives $FF, because a read of a register can change the device. For
 * the missed-code stop and the report (not a hardware behavior). */
uint8_t sally_bus_peek(const sally_bus *b, uint16_t addr);

/* Sets the clock device (NULL: none). */
void sally_bus_set_clock(sally_bus *b, sally_bus_clock_fn fn, void *ctx);

/* A DMA read for the clock device: the value of the memory map at addr, as
 * a CPU read sees it, without a trace entry and without a cycle. Sets
 * b->data (Altirra HRM 2.3: ANTIC DMA drives the data bus). */
uint8_t sally_bus_dma_read(sally_bus *b, uint16_t addr);

/* A falling edge on the NMI line on the given cycle. If an earlier edge is
 * not yet taken, the CPU keeps the earlier edge (the 6502 latches one edge). */
void sally_bus_assert_nmi(sally_bus *b, uint64_t cycle);

/* Sets or clears one IRQ source (SALLY_IRQ_*) on the current cycle. */
void sally_bus_set_irq(sally_bus *b, uint32_t source, int asserted);

/* The same, on the given cycle. A sync device can give a cycle before
 * b->cycle, but not before a cycle that the CPU already polled. */
void sally_bus_set_irq_at(sally_bus *b, uint32_t source, int asserted, uint64_t cycle);

/*
 * Interrupt lines, as the CPU samples them at its poll point. The CPU calls
 * these after the second-to-last cycle of an instruction, when b->cycle is
 * the index of the last cycle. A line asserted on a cycle before that last
 * cycle counts. Thus an NMI asserted on cycle E is taken at an instruction
 * boundary on cycle t only if t - E >= 2.
 * HWREF: Altirra HRM 4.8 "Interrupt dispatch
 * timing" and "DLI timing" (NMI at cycle 8, earliest entry at cycle 10).
 *
 * sally_bus_nmi returns 1 one time for each edge (the CPU latches the edge).
 * HWREF: Altirra HRM 3.4 "Level-based vs.
 * edge-based interrupts".
 */
int sally_bus_irq(sally_bus *b);
int sally_bus_nmi(sally_bus *b);

/* The same, with the poll on the cycle t in place of b->cycle. */
int sally_bus_irq_at(sally_bus *b, uint64_t t);
int sally_bus_nmi_at(sally_bus *b, uint64_t t);

#endif
