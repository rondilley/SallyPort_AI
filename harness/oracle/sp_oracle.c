/*
 * sp_oracle.c - SallyPort oracle harness (slice S8, TC-03): runs the core
 * (development emulator) and libatari800 side by side from a cold boot,
 * with the same cartridge, OS and input, and compares each frame (the
 * compare window, SP_COL_FIRST to SP_COL_LAST in sp_common.h) and the RAM. It reports the
 * first difference and the number of frames that do not agree.
 *
 * Links libatari800 (GPL-2.0-or-later). This file lives in harness/, which
 * never links into a SallyPort output (AR-06, OPR-05).
 *
 * Usage: sp_oracle --os FILE (--cart FILE | --xex FILE) --frames N [--rec FILE]
 *                  [--seed N] [--ram 0|1] [--dump DIR] [--strict]
 *                  [--quiet] [--verbose] [--trace]
 *
 * Exit code: 0 if all frames and RAM agree, 3 if not, 1 or 2 on an error.
 *
 * Oracle compatibility (default on, --strict turns it off), for known
 * differences between atari800 and the hardware:
 *   PENV: at power-on it is $00 in atari800 (HRM and Altirra: $FF).
 *   RANDOM: the core CPU gets the RANDOM values of atari800 (refer to rq
 *        below). atari800 RANDOM is not cycle-exact.
 *   COLDST: the atari800 cold start writes 1 to $0244.
 *   CONSOL (--xl): OPTION held for the first OS reads (consol_override).
 *
 * --xex (v0.3 P7): both sides boot with no cartridge and no disk, and load
 * the XEX with the loader trap of the ports (runtime/sp_xex.c) at the same
 * instruction boundary: the core with sp_xex_step, atari800 with an ESC
 * instruction (src/esc.c) at DSKINV ($E453), also for the INIT return
 * (o_trap). The ESC handler restores the ROM bytes when it runs and takes
 * back the 2 cycles of the ESC opcode, so that the trap has no cycles, as
 * in the core. Known difference: the 2 bytes of the INIT return address on
 * the stack (RAM only).
 *
 * RANDOM start point: atari800 sets its RANDOM counter from the host
 * clock. The harness sets it to the seed (default 0), so that each run
 * gives the same result.
 *
 * RAM is compared at the end of each frame. The two CPUs stop at the first
 * instruction boundary after the frame end, which can differ by some
 * cycles, so a RAM difference is diagnostic data. TC-03 uses the frames.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libatari800.h"
#include "oracle_config.h"
#include "sp_common.h"

/* atari800 7.2.1 src/pokey.h (not in libatari800.h) */
void POKEY_SetRandomCounter(ULONG value);
/* atari800 7.2.1 src/cpu.h and src/antic.h: CPU and beam position, for the
 * --trace report. */
extern UWORD CPU_regPC;
extern UBYTE CPU_regA, CPU_regX, CPU_regY;
extern int ANTIC_xpos;
extern unsigned int ANTIC_screenline_cpu_clock;
#define SP_POLY17 131071ul

/* atari800 7.2.1 does not give RANDOM at the real cycle. It reads
 * the poly table at "counter + ANTIC_XPOS" (src/pokey.c), with its own
 * cycle numbering, 1 to 2 cycles from the real cycle (measured on
 * Galaxian, 2026-12-06), and it holds the counter per scan line in
 * initialization mode. Thus the harness records each RANDOM value that
 * atari800 returns to its CPU (linker option --wrap=POKEY_GetByte; atari800
 * is not changed) and gives the core CPU these values, in the same order.
 * The core RANDOM model stays the HRM model (tests/test_pokey.c). atari800
 * runs one frame before the core, so that its values are ready. */
static sally_machine m;
static sp_rec rec;
static sally_cart cart;
static sp_xex_img xi;
static int use_xex;

/* atari800 7.2.1 src/esc.h, src/memory.h and src/cpu.h (not in
 * libatari800.h): the ESC trap and the memory write path. */
typedef void (*sp_esc_fn)(void);
void ESC_Add(UWORD address, UBYTE esc_code, sp_esc_fn function);
void ESC_Remove(UBYTE esc_code);
void MEMORY_HwPutByte(UWORD addr, UBYTE byte);
extern UBYTE MEMORY_mem[65536 + 2];
extern UBYTE MEMORY_attrib[65536];
extern UBYTE CPU_regS;
static uint8_t os[SALLY_OS_XL_LEN];
static int xl; /* --xl: the XL/XE 64K model, AltirraOS XL, no BASIC (FR-25b) */

#define SP_RQ 65536u
static uint8_t rq[SP_RQ];
static unsigned rq_head, rq_tail;
static unsigned long rq_empty; /* core reads with no oracle value */

UBYTE __real_POKEY_GetByte(UWORD addr, int no_side_effects);
UBYTE __wrap_POKEY_GetByte(UWORD addr, int no_side_effects);
UBYTE __wrap_POKEY_GetByte(UWORD addr, int no_side_effects)
{
    UBYTE v = __real_POKEY_GetByte(addr, no_side_effects);
    if ((addr & 0x0Fu) == 0x0Au && !no_side_effects && rq_head - rq_tail < SP_RQ)
        rq[rq_head++ % SP_RQ] = v;
    return v;
}

static sally_io_dev core_pokey;

/* A store instruction reads its address only as a dummy read (indexed
 * modes). atari800 does no dummy reads, so these reads take no value. */
static int is_store(uint8_t op)
{
    switch (op) {
    case 0x81: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: case 0x8C: case 0x8D: case 0x8E:
    case 0x8F: case 0x91: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: case 0x99: case 0x9B:
    case 0x9C: case 0x9D: case 0x9E: case 0x9F:
        return 1;
    default:
        return 0;
    }
}

static uint8_t rnd_read(void *ctx, sally_bus *b, uint16_t addr)
{
    uint8_t v = core_pokey.read(core_pokey.ctx, b, addr);
    (void)ctx;
    if ((addr & 0x0Fu) == 0x0Au && !is_store(m.cpu.op)) {
        if (rq_head == rq_tail) {
            if (getenv("SP_RQ_LOG"))
                fprintf(stderr, "RANDOM read with no oracle value: frame %llu line %u x %u pc %04X\n",
                        (unsigned long long)m.gtia.frames, m.antic.y, m.antic.x, m.cpu.pc);
            rq_empty++;
            return v;
        }
        return rq[rq_tail++ % SP_RQ];
    }
    return v;
}

static void rnd_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    (void)ctx;
    core_pokey.write(core_pokey.ctx, b, addr, value);
}

/* atari800 7.2.1 on the XL with built-in BASIC and -nobasic holds OPTION
 * for the first 2 CONSOL reads from the OS after a cold start, and stops
 * at the first CONSOL read from a PC below $C000 (src/gtia.c GTIA_GetByte,
 * GTIA_consol_override; src/atari.c Atari800_Coldstart). The core gives the
 * same CONSOL values in --xl compatibility mode. */
static sally_io_dev core_gtia;
static int consol_override;

static uint8_t gtia_read(void *ctx, sally_bus *b, uint16_t addr)
{
    uint8_t v = core_gtia.read(core_gtia.ctx, b, addr);
    (void)ctx;
    if ((addr & 0x1Fu) == 0x1Fu && consol_override > 0 && !is_store(m.cpu.op)) {
        if (m.cpu.pc < 0xC000u) {
            consol_override = 0;
        } else {
            consol_override--;
            v &= (uint8_t)~0x04u; /* OPTION held */
        }
    }
    return v;
}

static void gtia_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    (void)ctx;
    core_gtia.write(core_gtia.ctx, b, addr, value);
}

static int compat = 1;
static long seed_used;
static uint8_t ofb_prev[384 * 240];
static uint8_t oram_prev[65536];

/* ---- The XEX loader trap in atari800 (--xex) ---- */
/* One ESC instruction at DSKINV ($E453) for the boot and for each INIT
 * return. The INIT return address that atari800 pushes is $E452 (the core
 * pushes $DFFF and traps at $E000, in the OS character set, where an ESC
 * would change the pixels of character 0). The RTS of the INIT code gets
 * the S value from before the push; a DSKINV call from INIT code has a
 * lower S, and then the handler runs the OS routine and sets the ESC again
 * at the next frame. Difference to the core: 2 stack bytes in page 1. */
#define O_ESC_TRAP 0xA0u
static int o_state; /* SP_XEX_* of sp_xex.h */
static unsigned o_next;
static int o_run_set, o_esc_on, o_reinstall;
static uint8_t o_init_s;
static uint8_t o_save[2];

static void o_put(uint16_t a, uint8_t v)
{
    if (MEMORY_attrib[a] == 0) /* MEMORY_RAM */
        MEMORY_mem[a] = v;
    else if (MEMORY_attrib[a] == 2) /* MEMORY_HARDWARE */
        MEMORY_HwPutByte(a, v);
}

static uint16_t o_word(uint16_t a)
{
    return (uint16_t)(MEMORY_mem[a] | (MEMORY_mem[(uint16_t)(a + 1u)] << 8));
}

static void o_push(uint8_t v)
{
    o_put((uint16_t)(0x100u | CPU_regS), v);
    CPU_regS = (UBYTE)(CPU_regS - 1u);
}

static void o_trap(void);

static void o_esc_set(void)
{
    if (o_esc_on)
        return;
    o_save[0] = MEMORY_mem[SP_XEX_TRAP_BOOT];
    o_save[1] = MEMORY_mem[SP_XEX_TRAP_BOOT + 1u];
    ESC_Add(SP_XEX_TRAP_BOOT, O_ESC_TRAP, o_trap);
    o_esc_on = 1;
}

static void o_esc_clear(void)
{
    if (!o_esc_on)
        return;
    ESC_Remove(O_ESC_TRAP);
    MEMORY_mem[SP_XEX_TRAP_BOOT] = o_save[0];
    MEMORY_mem[SP_XEX_TRAP_BOOT + 1u] = o_save[1];
    o_esc_on = 0;
}

static int o_covers(const sp_xex_seg *s, unsigned a)
{
    return a >= s->start && a <= s->end;
}

/* The same steps as sp_xex_trap (runtime/sp_xex.c). CPU_regPC is the
 * address after the 2 ESC bytes. */
static void o_trap(void)
{
    ANTIC_xpos -= 2; /* the ESC opcode takes 2 cycles in atari800; the trap takes none */
    if (o_state == SP_XEX_INIT && CPU_regS != o_init_s) {
        /* A DSKINV call from INIT code: run the OS routine. */
        o_esc_clear();
        CPU_regPC = SP_XEX_TRAP_BOOT;
        o_reinstall = 1;
        return;
    }
    if (o_state == SP_XEX_BOOT) {
        unsigned a;
        uint16_t rts = 0;
        o_esc_clear();
        for (a = 0xD800u; a < 0x10000u; a++)
            if (MEMORY_attrib[a] == 1 && MEMORY_mem[a] == 0x60u) { /* MEMORY_ROM */
                rts = (uint16_t)a;
                break;
            }
        o_put(0x09, 0x01);
        o_put(0x244, 0x00);
        o_put(0x0C, (uint8_t)(rts & 0xFFu));
        o_put(0x0D, (uint8_t)(rts >> 8));
    }
    o_esc_clear();
    while (o_next < xi.nseg) {
        const sp_xex_seg *s = &xi.seg[o_next++];
        unsigned a;
        for (a = s->start; a <= s->end; a++)
            o_put((uint16_t)a, xi.data[s->offset + (a - s->start)]);
        if (o_covers(s, 0x2E0u) || o_covers(s, 0x2E1u))
            o_run_set = 1;
        if (o_covers(s, 0x2E2u) || o_covers(s, 0x2E3u)) {
            o_init_s = CPU_regS;
            o_push((uint8_t)((SP_XEX_TRAP_BOOT - 1u) >> 8));
            o_push((uint8_t)((SP_XEX_TRAP_BOOT - 1u) & 0xFFu));
            o_state = SP_XEX_INIT;
            o_esc_set();
            CPU_regPC = o_word(0x2E2u);
            return;
        }
    }
    o_state = SP_XEX_DONE;
    CPU_regPC = o_run_set ? o_word(0x2E0u) : xi.seg[0].start;
}

static void oracle_frame(unsigned long f, const char *rec_path)
{
    sally_input in;
    input_template_t oin;
    if (o_reinstall && o_state == SP_XEX_INIT) {
        o_reinstall = 0;
        o_esc_set();
    }
    sp_rec_input(rec_path ? &rec : NULL, (uint32_t)f, &in);
    libatari800_clear_input_array(&oin);
    oin.joy0 = in.stick[0];
    oin.trig0 = in.trig[0];
    oin.start = (UBYTE)(in.consol & 1u);
    oin.select = (UBYTE)((in.consol >> 1) & 1u);
    oin.option = (UBYTE)((in.consol >> 2) & 1u);
    (void)libatari800_next_frame(&oin); /* the boot frames report an error code until the OS writes a display list */
}

static int core_boot(void)
{
    if (xl) {
        if (sally_machine_power_on_xl(&m, os, SALLY_OS_XL_LEN, NULL, 0, cart.data, cart.len, 0, sp_cpu_reset) != 0)
            return -1;
    } else if (sally_machine_power_on(&m, os, SALLY_OS_800_LEN, cart.data, cart.len, 0, sp_cpu_reset) != 0) {
        return -1;
    }
    sp_xex_start(&sp_xex_state, xi.data, xi.seg, use_xex ? xi.nseg : 0u);
    if (compat) {
        sally_io_dev d;
        m.antic.penv = 0x00; /* atari800 power-on PENV */
        core_pokey = m.bus.io[0xD2u - SALLY_IO_FIRST_PAGE];
        d.read = rnd_read;
        d.write = rnd_write;
        d.ctx = NULL;
        if (sally_bus_attach(&m.bus, 0xD2u, d) != 0) /* atari800 RANDOM values */
            return -1;
        m.bus.ram[0x0244] = 1; /* atari800 cold start sets COLDST (src/atari.c) */
        if (xl) {
            core_gtia = m.bus.io[0xD0u - SALLY_IO_FIRST_PAGE];
            d.read = gtia_read;
            d.write = gtia_write;
            consol_override = 2;
            if (sally_bus_attach(&m.bus, 0xD0u, d) != 0)
                return -1;
        }
    }
    return 0;
}

static void dump(const char *dir, unsigned long f, const uint8_t *core_fb, const uint8_t *orc_fb)
{
    char path[1024];
    FILE *o;
    snprintf(path, sizeof path, "%s/frame%06lu_core.pgm", dir, f);
    o = fopen(path, "wb");
    if (o) {
        fprintf(o, "P5 384 240 255\n");
        fwrite(core_fb, 1, 384 * 240, o);
        fclose(o);
    }
    snprintf(path, sizeof path, "%s/frame%06lu_oracle.pgm", dir, f);
    o = fopen(path, "wb");
    if (o) {
        fprintf(o, "P5 384 240 255\n");
        fwrite(orc_fb, 1, 384 * 240, o);
        fclose(o);
    }
}

int main(int argc, char **argv)
{
    const char *os_path = NULL, *cart_path = NULL, *rec_path = NULL, *dump_dir = NULL;
    unsigned long frames = 600, f, bad_frames = 0, bad_ram = 0, first_bad = 0, first_ram = 0;
    long seed = 0;
    int cmp_ram = 1, quiet = 0, verbose = 0, trace = 0, i, reported = 0, ram_reported = 0;
    char type_arg[8];
    unsigned top;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--os") && i + 1 < argc)
            os_path = argv[++i];
        else if (!strcmp(argv[i], "--cart") && i + 1 < argc)
            cart_path = argv[++i];
        else if (!strcmp(argv[i], "--rec") && i + 1 < argc)
            rec_path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = strtol(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--ram") && i + 1 < argc)
            cmp_ram = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc)
            dump_dir = argv[++i];
        else if (!strcmp(argv[i], "--xl"))
            xl = 1;
        else if (!strcmp(argv[i], "--xex") && i + 1 < argc) {
            cart_path = argv[++i];
            use_xex = 1;
        }
        else if (!strcmp(argv[i], "--quiet"))
            quiet = 1;
        else if (!strcmp(argv[i], "--trace"))
            trace = 1;
        else if (!strcmp(argv[i], "--verbose"))
            verbose = 1;
        else if (!strcmp(argv[i], "--strict"))
            compat = 0;
        else {
            fprintf(stderr, "usage: sp_oracle --os FILE (--cart FILE | --xex FILE) --frames N [--rec FILE] [--seed N] "
                            "[--ram 0|1] [--dump DIR] [--xl] [--quiet]\n");
            return 2;
        }
    }
    if (os_path == NULL || cart_path == NULL || frames == 0)
        return 2;
    if (xl) {
        size_t n = 0;
        if (sally_media_read_file(os_path, os, SALLY_OS_XL_LEN, SALLY_OS_XL_LEN, &n) != SALLY_MEDIA_OK ||
            n != SALLY_OS_XL_LEN) {
            fprintf(stderr, "cannot read the XL OS image (16384 bytes): %s\n", os_path);
            return 1;
        }
    } else if (sp_load_os(os_path, os)) {
        return 1;
    }
    if (use_xex ? sp_load_xex(cart_path, &xi) : sp_load_cart(cart_path, &cart))
        return 1;
    if (rec_path != NULL && sp_rec_load(rec_path, &rec))
        return 1;
    if (sp_oracle_cfg_check())
        return 1;
    top = sp_ram_top(cart.len);

    if (seed < 0)
        return 2;
    seed_used = seed % (long)SP_POLY17;

    snprintf(type_arg, sizeof type_arg, "%u", cart.type);
    {
        char *args[] = {SP_ORACLE_ARGS, xl ? "-xl" : "-atari", "-ntsc", "-nobasic", "-nopatchall",
                        "-cart-type", type_arg, "-cart", (char *)cart_path, NULL};
        int nargs = SP_ORACLE_NARGS + (use_xex ? 4 : 8);
        if (use_xex)
            args[SP_ORACLE_NARGS + 4] = NULL; /* no cartridge, no disk */
        if (!libatari800_init(nargs, args)) {
            fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message());
            return 1;
        }
    }
    if (use_xex) {
        o_state = SP_XEX_BOOT;
        o_esc_set();
    }
    POKEY_SetRandomCounter((ULONG)seed_used);
    if (core_boot() != 0)
        return 1;
    if (!quiet)
    {
        if (use_xex)
            printf("XEX, %u segments, RAM compare $0000-$%04X, seed %ld\n", xi.nseg, top - 1u, seed);
        else
            printf("cart type %u, %u bytes, RAM compare $0000-$%04X, seed %ld\n", cart.type, (unsigned)cart.len,
                   top - 1u, seed);
    }

    /* atari800 runs one frame before the core, so its RANDOM values are
     * recorded before the core reads them. */
    oracle_frame(0, rec_path);
    for (f = 0; f < frames; f++) {
        sally_input in;
        const uint8_t *ofb, *oram;
        unsigned r, c, diffs = 0;

        memcpy(ofb_prev, libatari800_get_screen_ptr(), sizeof ofb_prev);
        memcpy(oram_prev, libatari800_get_main_memory_ptr(), sizeof oram_prev);
        if (trace)
            printf("frame %lu oracle pc %04X a %02X x %02X y %02X xpos %d cycles %u\n", f, CPU_regPC, CPU_regA,
                   CPU_regX, CPU_regY, ANTIC_xpos, ANTIC_screenline_cpu_clock + (unsigned)ANTIC_xpos);
        oracle_frame(f + 1, rec_path);

        sp_rec_input(rec_path ? &rec : NULL, (uint32_t)f, &in);
        sally_machine_set_input(&m, &in);
        sally_machine_run_frame(&m, sp_xex_step);
        if (trace)
            printf("frame %lu core   pc %04X a %02X x %02X y %02X line %u x %u cycles %llu\n", f, m.cpu.pc, m.cpu.a,
                   m.cpu.x, m.cpu.y, m.antic.y, m.antic.x, (unsigned long long)m.bus.cycle);
        ofb = ofb_prev;
        for (r = 0; r < SALLY_FB_H; r++)
            for (c = SP_COL_FIRST; c <= SP_COL_LAST; c++)
                if (m.gtia.fb[r][c] != ofb[r * 384u + c]) {
                    if (!reported && !quiet)
                        printf("first frame difference: frame %lu row %u (line %u) col %u (hpos $%02X): core $%02X "
                               "oracle $%02X\n",
                               f, r, r + 8u, c, 0x20u + c / 2u, m.gtia.fb[r][c], ofb[r * 384u + c]);
                    if (!reported && dump_dir != NULL)
                        dump(dump_dir, f, &m.gtia.fb[0][0], ofb);
                    reported = 1;
                    diffs++;
                }
        if (diffs) {
            if (bad_frames == 0)
                first_bad = f;
            bad_frames++;
        }
        if (cmp_ram) {
            unsigned a, n = 0, first = 0;
            oram = oram_prev;
            for (a = 0; a < top; a++)
                if (m.bus.ram[a] != oram[a]) {
                    if (n == 0)
                        first = a;
                    n++;
                }
            if (n) {
                if ((!ram_reported || verbose) && !quiet) {
                    unsigned k = 0;
                    printf("first RAM difference: frame %lu, %u bytes:", f, n);
                    for (a = first; a < top && k < 16; a++)
                        if (m.bus.ram[a] != oram[a]) {
                            printf(" $%04X=%02X/%02X", a, m.bus.ram[a], oram[a]);
                            k++;
                        }
                    printf(" (core/oracle)\n");
                }
                ram_reported = 1;
                if (bad_ram == 0)
                    first_ram = f;
                bad_ram++;
            }
        }
    }
    printf("frames %lu, frames that differ %lu (first %lu), frames with RAM that differs %lu (first %lu)\n", frames,
           bad_frames, bad_frames ? first_bad : 0ul, bad_ram, bad_ram ? first_ram : 0ul);
    if (compat)
        printf("RANDOM reads: core %lu without an oracle value, %u oracle values not used\n", rq_empty,
               rq_head - rq_tail);
    libatari800_exit();
    return (bad_frames == 0 && bad_ram == 0) ? 0 : 3;
}
