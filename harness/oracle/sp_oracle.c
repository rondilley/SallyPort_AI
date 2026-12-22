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
 * Usage: sp_oracle --os FILE (--cart FILE | --xex FILE | --atr FILE) --frames N
 *                  [--rec FILE] [--seed N] [--ram 0|1] [--dump DIR] [--xl] [--xe]
 *                  [--pal] [--strict] [--quiet] [--verbose] [--trace]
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
 * v0.5 modes (S8): --cart with a CART type of the XEGS (FR-12, with --xl),
 * --xe for the 130XE (FR-25c, atari800 -xe, 128K), --pal (atari800 -pal),
 * and --atr for a disk title (FR-13a). With --atr, the core boots the disk
 * through the SIO service of the ports (runtime/sp_sio.c). atari800 mounts
 * the disk read-only (as the ports) and uses its SIO patch (src/sio.c
 * SIO_Handler, an ESC instruction at SIOV $E459, then RTS). The harness
 * takes back the 2 cycles of the ESC opcode (__wrap_SIO_Handler), as for
 * the XEX trap. Known differences of the atari800 SIO patch: it writes
 * CDEVIC, CCOMND, CAUX1 and CAUX2 ($023A-$023D), and its status command
 * gives the bytes $10 (or more flags), $FF, $01, $00 (src/sio.c
 * SIO_DriveStatus). The ports give the drive state of Altirra (TC-03 with
 * Altirra, ARCHITECTURE section 7).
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
static int xe, pal, use_atr; /* --xe, --pal, --atr (v0.5) */
static sally_atr disk;

/* atari800 7.2.1 src/esc.h and src/sio.h (not in libatari800.h): the SIO
 * patch (--atr). */
extern int ESC_enable_sio_patch;
void ESC_UpdatePatches(void);
int SIO_Mount(int diskno, const char *filename, int b_open_readonly);
void __real_SIO_Handler(void);
void __wrap_SIO_Handler(void);

/* The atari800 SIO patch runs at an ESC instruction (2 cycles) at SIOV; the
 * SIO service of the ports takes no cycles before its RTS. When the patch
 * stays at SIOV (the sector 1 delay of src/sio.c), the ESC runs again and
 * the time must go on, so the cycles stay. */
#ifdef SP_A8_TRACE
static int tr_siolog;
#endif
void __wrap_SIO_Handler(void)
{
#ifdef SP_A8_TRACE
    unsigned sec = MEMORY_mem[0x30A] | (MEMORY_mem[0x30B] << 8), buf = MEMORY_mem[0x304] | (MEMORY_mem[0x305] << 8);
    unsigned cmd = MEMORY_mem[0x302];
#endif
    __real_SIO_Handler();
#ifdef SP_A8_TRACE
    if (tr_siolog && CPU_regPC != 0xE459u)
        printf("sio oracle: cmd %02X sector %u buffer $%04X status %02X, bytes 0 %02X 6E %02X 7F %02X\n", cmd, sec, buf,
               MEMORY_mem[0x303], MEMORY_mem[buf & 0xFFFFu], MEMORY_mem[(buf + 0x6Eu) & 0xFFFFu],
               MEMORY_mem[(buf + 0x7Fu) & 0xFFFFu]);
#endif
    if (CPU_regPC != 0xE459u)
        ANTIC_xpos -= 2;
}

/* The byte that the CPU sees in core RAM: on the 130XE, the extended bank
 * of port B at $4000-$7FFF (core/bus.c). atari800 copies the bank into its
 * main memory. */
static uint8_t core_ram(unsigned a)
{
    if (m.bus.xe && a >= 0x4000u && a < 0x8000u && m.bus.page_kind[a >> 8] == SALLY_PAGE_XRAM)
        return m.bus.xram[(((unsigned)m.bus.portb >> 2) & 3u) * 16384u + (a & 0x3FFFu)];
    return m.bus.ram[a];
}

#define SP_RQ 65536u
#ifdef SP_A8_TRACE
static long tr_gt_frame = -1;
static uint32_t tr_core_frame, tr_orc_frame;
static unsigned tr_gt_l0 = 150u, tr_gt_l1 = 164u;
static long tr_watch = -1;
static uint8_t tr_watch_v;
#endif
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

#ifdef SP_A8_TRACE
static long tr_pk_frame = -1;
#endif
static void rnd_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    (void)ctx;
#ifdef SP_A8_TRACE
    if (tr_pk_frame >= 0 && m.gtia.frames >= (uint64_t)tr_pk_frame && ((addr & 15u) == 0x0Eu || (addr & 15u) == 0x09u || (addr & 15u) == 0x08u || (addr & 15u) == 0x0Fu || (addr & 15u) == 0x00u || (addr & 15u) == 0x02u || (addr & 15u) == 0x06u))
        printf("pokey core: write $D2%02X = %02X at line %u x %u pc %04X\n", addr & 0x0Fu, value, m.antic.y, m.antic.x,
               m.cpu.pc);
#endif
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
#ifdef SP_A8_TRACE
    if (tr_gt_frame >= 0 && tr_core_frame == (uint32_t)tr_gt_frame && m.antic.y >= tr_gt_l0 && m.antic.y <= tr_gt_l1)
        printf("gtia core: write $D0%02X = %02X at line %u x %u pc %04X\n", addr & 0x1Fu, value, m.antic.y, m.antic.x,
               m.cpu.pc);
#endif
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

#ifdef SP_A8_TRACE
/* ---- Instruction compare (sp_oracle_trace, diagnosis only) ----
 * atari800 7.2.1 with MONITOR_BREAK records the PC and the beam position
 * before each instruction (src/cpu.c, CPU_remember_PC); the trace build has
 * CPU_REMEMBER_PC_STEPS 4194304. The core records the same data in
 * tr_step. The harness compares the two instruction streams and reports
 * the first PC that is different, with the instructions before it. With
 * SP_TR_LIMIT=N it also reports the first instruction where the beam
 * offset between the two is more than N cycles (a change of timing with the
 * same instructions), for 4 instructions or more. In a line with display
 * DMA, atari800 gives the position in its own CPU cycle units (src/cpu.c),
 * thus the offset changes by some cycles in each line. atari800 adds the
 * WSYNC wait to the store instruction, and the core adds it to the next
 * instruction (the RDY wait), thus the offset is large for 1 instruction.
 * atari800 records no entry for an interrupt sequence, so the core does
 * not record one. The atari800 SIO patch runs an ESC at $E459 and then the
 * RTS at $E45B; the core runs the RTS as the step at $E459, so the harness
 * removes the atari800 entry at $E45B. */
#define TR_RING 4194304u
extern UWORD CPU_remember_PC[];
extern int CPU_remember_xpos[];
extern unsigned int CPU_remember_PC_curpos;
typedef struct tr_ent {
    uint16_t pc, y, x;
    uint32_t frame;
} tr_ent;
#define TR_Q (1u << 21)
#define TR_HIST 24u
static tr_ent tq_o[TR_Q], tq_c[TR_Q], th_o[TR_HIST], th_c[TR_HIST];
static unsigned to_h, to_t, tc_h, tc_t, tr_rd, th_n;
static uint16_t tr_prev_o;
static unsigned long long tr_idx;
static int tr_stop;
static long tr_limit = -1;
static int tr_linemode;
static int tr_resync, tr_resync_log, tr_final;
#define TR_WIN 3000u
static long tr_pclog_frame = -1;
static unsigned tr_pclog_pc;
static long tr_antic_frame = -1;
static unsigned tr_antic_l0 = 245u, tr_antic_l1 = 249u;
static long tr_show_frame = -1;
static long tr_vbl_left, tr_vbl_d = 0x7FFFFFFF;
static unsigned tr_show_l0, tr_show_l1;
static uint64_t tr_cyc0;
static unsigned tr_over;

/* VCOUNT log (SP_TR_VCOUNT=frame): each VCOUNT read of the CPUs in one
 * frame, with its value and the beam position. */
extern int ANTIC_ypos;
static long tr_vc_frame = -1;
UBYTE __real_ANTIC_GetByte(UWORD addr, int no_side_effects);
UBYTE __wrap_ANTIC_GetByte(UWORD addr, int no_side_effects);
UBYTE __wrap_ANTIC_GetByte(UWORD addr, int no_side_effects)
{
    UBYTE v = __real_ANTIC_GetByte(addr, no_side_effects);
    if (tr_vc_frame >= 0 && tr_orc_frame == (uint32_t)tr_vc_frame && (addr & 0x0Fu) == 0x0Bu && !no_side_effects)
        printf("vcount oracle: pc %04X line %d xpos %d value %02X\n", CPU_regPC, ANTIC_ypos, ANTIC_xpos, v);
    return v;
}

static sally_io_dev tr_core_antic;
static uint8_t tr_antic_read(void *ctx, sally_bus *b, uint16_t addr)
{
    uint8_t v = tr_core_antic.read(tr_core_antic.ctx, b, addr);
    (void)ctx;
    if (tr_vc_frame >= 0 && tr_core_frame == (uint32_t)tr_vc_frame && (addr & 0x0Fu) == 0x0Bu)
        printf("vcount core:   pc %04X line %u x %u value %02X\n", m.cpu.pc, m.antic.y, m.antic.x, v);
    return v;
}
static void tr_antic_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    (void)ctx;
    tr_core_antic.write(tr_core_antic.ctx, b, addr, value);
}

static void tr_pull_oracle(void)
{
    while (tr_rd != CPU_remember_PC_curpos) {
        tr_ent e;
        int v = CPU_remember_xpos[tr_rd];
        e.pc = CPU_remember_PC[tr_rd];
        e.y = (uint16_t)((unsigned)v >> 8);
        e.x = (uint16_t)(v & 0xFF);
        e.frame = tr_orc_frame;
        tr_rd = (tr_rd + 1u) % TR_RING;
        if (use_atr && e.pc == 0xE45Bu && tr_prev_o == 0xE459u) {
            tr_prev_o = e.pc;
            continue;
        }
        tr_prev_o = e.pc;
        if (tr_pclog_frame >= 0 && (tr_pclog_frame == 9999 || e.frame == (uint32_t)tr_pclog_frame) && e.pc == tr_pclog_pc)
            printf("pclog oracle: pc %04X line %u x %u frame %u\n", e.pc, e.y, e.x, (unsigned)e.frame);
        if (to_h - to_t < TR_Q)
            tq_o[to_h++ % TR_Q] = e;
    }
}

static void tr_step(sally_cpu *c, sally_bus *b)
{
    tr_ent e;
    uint8_t s0 = c->s;
    int halted = c->halted;
    e.pc = c->pc;
    e.y = (uint16_t)m.antic.y;
    e.x = (uint16_t)m.antic.x;
    e.frame = tr_core_frame;
    if (tr_gt_frame >= 0 && tr_core_frame == (uint32_t)tr_gt_frame && (c->pc == 0xA608u || c->pc == 0xA60Eu) &&
        e.y >= 158u && e.y <= 163u)
        printf("pm write core: $%04X = %02X at line %u x %u (instruction start)\n",
               (unsigned)((c->pc == 0xA608u ? 0x1400u : 0x1500u) + c->x), c->a, e.y, e.x);
    sp_xex_step(c, b);
    if (tr_siolog && e.pc == 0xE459u && m.cpu.pc != 0xE459u && sp_sio_state.active) {
        unsigned sec = m.bus.ram[0x30A] | (m.bus.ram[0x30B] << 8), buf = m.bus.ram[0x304] | (m.bus.ram[0x305] << 8);
        printf("sio core:   cmd %02X sector %u buffer $%04X status %02X, bytes 0 %02X 6E %02X 7F %02X\n",
               m.bus.ram[0x302], sec, buf, m.bus.ram[0x303], m.bus.ram[buf & 0xFFFFu],
               m.bus.ram[(buf + 0x6Eu) & 0xFFFFu], m.bus.ram[(buf + 0x7Fu) & 0xFFFFu]);
    }
    if (tr_watch >= 0 && m.bus.ram[tr_watch] != tr_watch_v) {
        printf("watch core: $%04lX %02X -> %02X by pc %04X (a %02X x %02X y %02X) frame %u line %u x %u, end line %u x "
               "%u\n",
               tr_watch, tr_watch_v, m.bus.ram[tr_watch], e.pc, c->a, c->x, c->y, (unsigned)tr_core_frame, e.y, e.x,
               m.antic.y, m.antic.x);
        tr_watch_v = m.bus.ram[tr_watch];
    }
    if (tr_antic_frame >= 0 && tr_core_frame == (uint32_t)tr_antic_frame && e.y >= tr_antic_l0 && e.y <= tr_antic_l1 &&
        e.x < 12u)
        printf("antic scan: line %u x %u dlist %04X scan %04X chbase %04X\n", e.y, e.x, m.antic.dlist,
               (unsigned)(m.antic.scan_base | m.antic.scan_off), m.antic.char_base128);
    if (tr_antic_frame >= 0 && tr_core_frame == (uint32_t)tr_antic_frame && e.y >= tr_antic_l0 && e.y <= tr_antic_l1)
        printf("antic: line %u x %u pc %04X cycles %u ir %02X row %u/%u pf_active %u dl_active %u dmactl %02X\n", e.y,
               e.x, e.pc, (unsigned)(b->cycle - tr_cyc0), m.antic.ir, m.antic.row, m.antic.row_count,
               m.antic.pf_active, m.antic.dl_active, m.antic.dmactl);
    tr_cyc0 = b->cycle;
    if (halted)
        return;
    if ((uint8_t)(s0 - c->s) == 3u && c->op != 0x00u) {
        if (tr_show_frame >= 0 && tr_core_frame == (uint32_t)tr_show_frame)
            printf("core interrupt: line %u x %u to pc %04X, irq sources %02X, nmist %02X\n", e.y, e.x, c->pc,
                   (unsigned)b->irq_src, m.antic.nmist);
        return; /* an interrupt sequence: no instruction */
    }
    if (tr_pclog_frame >= 0 && (tr_pclog_frame == 9999 || e.frame == (uint32_t)tr_pclog_frame) && e.pc == tr_pclog_pc)
        printf("pclog core:   pc %04X line %u x %u frame %u\n", e.pc, e.y, e.x, (unsigned)e.frame);
    if (tc_h - tc_t < TR_Q)
        tq_c[tc_h++ % TR_Q] = e;
}

static void tr_show(const char *what, const tr_ent *e, int n)
{
    int i;
    for (i = 0; i < n; i++)
        printf("  %s frame %u pc %04X line %u x %u\n", what, (unsigned)e[i].frame, e[i].pc, e[i].y, e[i].x);
}

static void tr_compare(void)
{
    unsigned lines = pal ? 312u : 262u;
    long period = (long)lines * 114L;
    while (!tr_stop && to_t != to_h && tc_t != tc_h) {
        tr_ent o = tq_o[to_t++ % TR_Q], c = tq_c[tc_t++ % TR_Q];
        long d = ((long)o.y * 114L + o.x) - ((long)c.y * 114L + c.x);
        d %= period;
        if (d > period / 2)
            d -= period;
        if (d < -period / 2)
            d += period;
        if ((tr_limit >= 0 && (d > tr_limit || d < -tr_limit)) || (tr_linemode && o.y != c.y && o.pc == c.pc))
            tr_over++;
        else
            tr_over = 0;
        if ((o.pc != c.pc && !tr_resync) || tr_over >= (tr_linemode ? 6u : 4u)) {
            unsigned k, n = th_n < TR_HIST ? th_n : TR_HIST;
            tr_ent ho[TR_HIST], hc[TR_HIST], no[8], nc[8];
            if (o.pc != c.pc)
                printf("trace: first instruction difference at instruction %llu: core pc %04X, oracle pc %04X\n",
                       tr_idx, c.pc, o.pc);
            else
                printf("trace: beam offset %ld cycles (more than %ld) at instruction %llu, pc %04X\n", d, tr_limit,
                       tr_idx, c.pc);
            for (k = 0; k < n; k++) {
                ho[k] = th_o[(th_n - n + k) % TR_HIST];
                hc[k] = th_c[(th_n - n + k) % TR_HIST];
            }
            printf(" the %u instructions before it (oracle, then core):\n", n);
            tr_show("oracle", ho, (int)n);
            tr_show("core  ", hc, (int)n);
            no[0] = o;
            nc[0] = c;
            for (k = 1; k < 8 && to_t != to_h && tc_t != tc_h; k++) {
                no[k] = tq_o[to_t++ % TR_Q];
                nc[k] = tq_c[tc_t++ % TR_Q];
            }
            printf(" from the difference:\n");
            tr_show("oracle", no, (int)k);
            tr_show("core  ", nc, (int)k);
            tr_stop = 1;
            return;
        }
        if (o.pc != c.pc && tr_resync) {
            /* Find the smallest skip i + j (oracle i, core j, each up to
             * TR_WIN) after which 16 instructions are the same. */
            unsigned si, sj, sum, j2, best_i = 0, best_j = 0, found = 0;
            to_t--;
            tc_t--;
            if (to_h - to_t < TR_WIN + 16u || tc_h - tc_t < TR_WIN + 16u) {
                if (!tr_final)
                    return; /* wait for more entries */
            }
            for (sum = 0; sum <= 2u * TR_WIN && !found; sum++)
                for (si = (sum > TR_WIN ? sum - TR_WIN : 0); si <= sum && si <= TR_WIN && !found; si++) {
                    sj = sum - si;
                    if (to_t + si + 16u > to_h || tc_t + sj + 16u > tc_h)
                        continue;
                    for (j2 = 0; j2 < 16u; j2++)
                        if (tq_o[(to_t + si + j2) % TR_Q].pc != tq_c[(tc_t + sj + j2) % TR_Q].pc)
                            break;
                    if (j2 == 16u) {
                        best_i = si;
                        best_j = sj;
                        found = 1;
                    }
                }
            if (!found) {
                printf("resync: not found at instruction %llu (core pc %04X, oracle pc %04X)\n", tr_idx, c.pc, o.pc);
                tr_stop = 1;
                return;
            }
            to_t += best_i;
            tc_t += best_j;
            if (tr_resync_log)
                printf("resync: frame %u line %u, core pc %04X, oracle pc %04X: %u oracle and %u core instructions "
                       "skipped\n",
                       (unsigned)c.frame, c.y, c.pc, o.pc, best_i, best_j);
            continue;
        }
        if (tr_vbl_left > 0 && (o.y < 8u || o.y >= 248u) && (c.y < 8u || c.y >= 248u) && d != tr_vbl_d) {
            if (tr_vbl_d != 0x7FFFFFFF) {
                printf("vbl: offset %ld -> %ld at instruction %llu pc %04X, oracle frame %u line %u x %u, core frame %u "
                       "line %u x %u\n",
                       tr_vbl_d, d, tr_idx, c.pc, (unsigned)o.frame, o.y, o.x, (unsigned)c.frame, c.y, c.x);
                tr_vbl_left--;
            }
            tr_vbl_d = d;
        }
        if (tr_show_frame >= 0 && c.frame == (uint32_t)tr_show_frame && c.y >= tr_show_l0 && c.y <= tr_show_l1)
            printf("show: pc %04X  oracle line %u x %u  core line %u x %u  offset %ld\n", c.pc, o.y, o.x, c.y, c.x, d);
        th_o[th_n % TR_HIST] = o;
        th_c[th_n % TR_HIST] = c;
        th_n++;
        tr_idx++;
    }
}
#endif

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
#ifdef SP_A8_TRACE
    tr_pull_oracle();
    tr_orc_frame = (uint32_t)f + 1u;
#endif
}

static int core_boot(void)
{
    {
        sally_machine_cfg cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.os = os;
        cfg.os_len = xl ? SALLY_OS_XL_LEN : SALLY_OS_800_LEN;
        cfg.cart = cart.len ? cart.data : NULL;
        cfg.cart_len = cart.len;
        cfg.cart_type = sally_xegs_len(cart.type, NULL) ? cart.type : 0u;
        cfg.xl = xl;
        cfg.xe = xe;
        cfg.pal = pal;
        if (sally_machine_power_on_cfg(&m, &cfg, sp_cpu_reset) != 0)
            return -1;
    }
    sp_xex_start(&sp_xex_state, xi.data, xi.seg, use_xex ? xi.nseg : 0u);
    sp_sio_start(&sp_sio_state, use_atr ? &disk : NULL);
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
        else if (!strcmp(argv[i], "--xe"))
            xl = xe = 1;
        else if (!strcmp(argv[i], "--pal"))
            pal = 1;
        else if (!strcmp(argv[i], "--atr") && i + 1 < argc) {
            cart_path = argv[++i];
            use_atr = 1;
        }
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
            fprintf(stderr, "usage: sp_oracle --os FILE (--cart FILE | --xex FILE | --atr FILE) --frames N [--rec FILE] "
                            "[--seed N] [--ram 0|1] [--dump DIR] [--xl] [--xe] [--pal] [--quiet]\n");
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
    if (use_atr ? sp_load_atr(cart_path, &disk) : use_xex ? sp_load_xex(cart_path, &xi) : sp_load_cart(cart_path, &cart))
        return 1;
    if (rec_path != NULL && sp_rec_load(rec_path, &rec))
        return 1;
    if (sp_oracle_cfg_check())
        return 1;
    top = sally_xegs_len(cart.type, NULL) ? 0x8000u : sp_ram_top(cart.len);

    if (seed < 0)
        return 2;
    seed_used = seed % (long)SP_POLY17;

    snprintf(type_arg, sizeof type_arg, "%u", cart.type);
    {
        char *args[] = {SP_ORACLE_ARGS, xe ? "-xe" : xl ? "-xl" : "-atari", pal ? "-pal" : "-ntsc", "-nobasic",
                        "-nopatchall", "-cart-type", type_arg, "-cart", (char *)cart_path, NULL};
        int nargs = SP_ORACLE_NARGS + (use_xex || use_atr ? 4 : 8);
        if (use_xex || use_atr)
            args[SP_ORACLE_NARGS + 4] = NULL; /* no cartridge; the disk is mounted below */
        if (!libatari800_init(nargs, args)) {
            fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message());
            return 1;
        }
    }
    if (use_atr) {
        /* -nopatchall keeps the H:, P: and R: patches off; only the SIO
         * patch goes on (src/esc.c ESC_PatchOS). */
        if (!SIO_Mount(1, cart_path, 1)) {
            fprintf(stderr, "atari800 cannot mount the disk image: %s\n", cart_path);
            return 1;
        }
        ESC_enable_sio_patch = 1;
        ESC_UpdatePatches();
    }
#ifdef SP_A8_TRACE
    tr_rd = CPU_remember_PC_curpos;
    if (getenv("SP_TR_SHOW")) {
        unsigned fr = 0, l0 = 0, l1 = 0;
        if (sscanf(getenv("SP_TR_SHOW"), "%u,%u,%u", &fr, &l0, &l1) == 3) {
            tr_show_frame = (long)fr;
            tr_show_l0 = l0;
            tr_show_l1 = l1;
        }
    }
    tr_resync = getenv("SP_TR_RESYNC") != NULL;
    tr_siolog = getenv("SP_TR_SIO") != NULL;
    tr_watch = getenv("SP_TR_WATCH") ? strtol(getenv("SP_TR_WATCH"), NULL, 16) & 0xFFFF : -1;
    tr_resync_log = tr_resync && getenv("SP_TR_RESYNC")[0] == '2';
    if (getenv("SP_TR_GTIA")) {
        unsigned fr = 0, l0 = 150u, l1 = 164u;
        if (sscanf(getenv("SP_TR_GTIA"), "%u,%u,%u", &fr, &l0, &l1) >= 1) {
            tr_gt_frame = (long)fr;
            tr_gt_l0 = l0;
            tr_gt_l1 = l1;
        }
    }
    tr_pk_frame = getenv("SP_TR_POKEY") ? strtol(getenv("SP_TR_POKEY"), NULL, 10) : -1;
    if (getenv("SP_TR_PCLOG")) {
        unsigned fr = 0, pc = 0;
        if (sscanf(getenv("SP_TR_PCLOG"), "%u,%x", &fr, &pc) == 2) {
            tr_pclog_frame = (long)fr;
            tr_pclog_pc = pc;
        }
    }
    tr_vc_frame = getenv("SP_TR_VCOUNT") ? strtol(getenv("SP_TR_VCOUNT"), NULL, 10) : -1;
    tr_vbl_left = getenv("SP_TR_VBL") ? strtol(getenv("SP_TR_VBL"), NULL, 10) : 0;
    if (getenv("SP_TR_ANTIC")) {
        unsigned fr = 0, l0 = 245u, l1 = 249u;
        if (sscanf(getenv("SP_TR_ANTIC"), "%u,%u,%u", &fr, &l0, &l1) >= 1) {
            tr_antic_frame = (long)fr;
            tr_antic_l0 = l0;
            tr_antic_l1 = l1;
        }
    }
    tr_linemode = getenv("SP_TR_LINES") != NULL;
    tr_limit = getenv("SP_TR_LIMIT") ? strtol(getenv("SP_TR_LIMIT"), NULL, 10) : -1;
#endif
    if (use_xex) {
        o_state = SP_XEX_BOOT;
        o_esc_set();
    }
    POKEY_SetRandomCounter((ULONG)seed_used);
    if (core_boot() != 0)
        return 1;
#ifdef SP_A8_TRACE
    {
        sally_io_dev d;
        tr_core_antic = m.bus.io[0xD4u - SALLY_IO_FIRST_PAGE];
        d.read = tr_antic_read;
        d.write = tr_antic_write;
        d.ctx = NULL;
        if (sally_bus_attach(&m.bus, 0xD4u, d) != 0)
            return 1;
    }
#endif
    if (!quiet)
    {
        if (use_atr)
            printf("ATR, %u sectors of %u bytes, RAM compare $0000-$%04X, seed %ld\n", disk.sectors, disk.sector_size,
                   top - 1u, seed);
        else if (use_xex)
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
#ifdef SP_A8_TRACE
        tr_core_frame = (uint32_t)f;
        sally_machine_run_frame(&m, tr_step);
        tr_compare();
#else
        sally_machine_run_frame(&m, sp_xex_step);
#endif
        if (trace)
            printf("frame %lu core   pc %04X a %02X x %02X y %02X line %u x %u cycles %llu\n", f, m.cpu.pc, m.cpu.a,
                   m.cpu.x, m.cpu.y, m.antic.y, m.antic.x, (unsigned long long)m.bus.cycle);
        ofb = ofb_prev;
#ifdef SP_A8_TRACE
        if (getenv("SP_TR_DIFF_FROM") && f == strtoul(getenv("SP_TR_DIFF_FROM"), NULL, 10))
            reported = 0;
        if (getenv("SP_TR_DIFF_FROM") && f < strtoul(getenv("SP_TR_DIFF_FROM"), NULL, 10))
            reported = 1;
#endif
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
                if (core_ram(a) != oram[a]) {
                    if (n == 0)
                        first = a;
                    n++;
                }
            if (n) {
                if ((!ram_reported || verbose) && !quiet) {
                    unsigned k = 0;
                    printf("first RAM difference: frame %lu, %u bytes:", f, n);
                    for (a = first; a < top && k < 16; a++)
                        if (core_ram(a) != oram[a]) {
                            printf(" $%04X=%02X/%02X", a, core_ram(a), oram[a]);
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
#ifdef SP_A8_TRACE
    if (getenv("SP_TR_MEMDUMP")) {
        FILE *mf = fopen(getenv("SP_TR_MEMDUMP"), "wb");
        if (mf) {
            unsigned a2;
            for (a2 = 0; a2 < 0x10000u; a2++)
                fputc(m.bus.ram[a2], mf);
            fclose(mf);
        }
    }
#endif
    printf("frames %lu, frames that differ %lu (first %lu), frames with RAM that differs %lu (first %lu)\n", frames,
           bad_frames, bad_frames ? first_bad : 0ul, bad_ram, bad_ram ? first_ram : 0ul);
    if (compat)
        printf("RANDOM reads: core %lu without an oracle value, %u oracle values not used\n", rq_empty,
               rq_head - rq_tail);
    libatari800_exit();
    return (bad_frames == 0 && bad_ram == 0) ? 0 : 3;
}
