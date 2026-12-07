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
 * Usage: sp_oracle --os FILE --cart FILE --frames N [--rec FILE]
 *                  [--seed N] [--ram 0|1] [--dump DIR] [--strict]
 *                  [--quiet] [--verbose] [--trace]
 *
 * Exit code: 0 if all frames and RAM agree, 3 if not, 1 or 2 on an error.
 *
 * Oracle compatibility (default on, --strict turns it off), for two known
 * differences between atari800 and the hardware:
 *   PENV: at power-on it is $00 in atari800 (HRM and Altirra: $FF).
 *   RANDOM: the core CPU gets the RANDOM values of atari800 (refer to rq
 *        below). atari800 RANDOM is not cycle-exact.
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
static uint8_t os[SALLY_OS_800_LEN];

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

static int compat = 1;
static long seed_used;
static uint8_t ofb_prev[384 * 240];
static uint8_t oram_prev[65536];

static void oracle_frame(unsigned long f, const char *rec_path)
{
    sally_input in;
    input_template_t oin;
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
    if (sally_machine_power_on(&m, os, sizeof os, cart.data, cart.len, 0, sp_cpu_reset) != 0)
        return -1;
    if (compat) {
        sally_io_dev d;
        m.antic.penv = 0x00; /* atari800 power-on PENV */
        core_pokey = m.bus.io[0xD2u - SALLY_IO_FIRST_PAGE];
        d.read = rnd_read;
        d.write = rnd_write;
        d.ctx = NULL;
        if (sally_bus_attach(&m.bus, 0xD2u, d) != 0) /* atari800 RANDOM values */
            return -1;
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
        else if (!strcmp(argv[i], "--quiet"))
            quiet = 1;
        else if (!strcmp(argv[i], "--trace"))
            trace = 1;
        else if (!strcmp(argv[i], "--verbose"))
            verbose = 1;
        else if (!strcmp(argv[i], "--strict"))
            compat = 0;
        else {
            fprintf(stderr, "usage: sp_oracle --os FILE --cart FILE --frames N [--rec FILE] [--seed N] "
                            "[--ram 0|1] [--dump DIR] [--quiet]\n");
            return 2;
        }
    }
    if (os_path == NULL || cart_path == NULL || frames == 0)
        return 2;
    if (sp_load_os(os_path, os) || sp_load_cart(cart_path, &cart))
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
        char *args[] = {SP_ORACLE_ARGS, "-atari", "-ntsc", "-nobasic", "-nopatchall",
                        "-cart-type", type_arg, "-cart", (char *)cart_path, NULL};
        int nargs = SP_ORACLE_NARGS + 8;
        if (!libatari800_init(nargs, args)) {
            fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message());
            return 1;
        }
    }
    POKEY_SetRandomCounter((ULONG)seed_used);
    if (core_boot() != 0)
        return 1;
    if (!quiet)
        printf("cart type %u, %u bytes, RAM compare $0000-$%04X, seed %ld\n", cart.type, (unsigned)cart.len,
               top - 1u, seed);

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
        sally_machine_run_frame(&m, sp_cpu_step);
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
