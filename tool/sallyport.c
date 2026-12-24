/*
 * sallyport.c - the SallyPort port tool (v0.2): standard 8K and 16K
 * cartridges, and XEX files with a direct load (FR-11, FR-33) that put
 * all segments in RAM (ARCHITECTURE sections 6, 7, 11 and 16).
 *
 *   sallyport port IMAGE [--out FILE] [--target windows|linux|macos|android]
 *                  [--os FILE] [--pal] [--rec FILE]... [--frames N]
 *                  [--random-runs K] [--seed S] [--no-rom-scan] [--no-verify]
 *                  [--device] [--no-keys] [--[no-]touch-keyboard]
 *                  [--abi arm64-v8a|armeabi-v7a] [--serial ID]
 *
 * 1. Capture (FR-40, FR-46): the development emulator (libsally plus the
 *    interpreter, in this tool only) runs the image: attract mode, a
 *    scripted run, each input recording and K runs with seeded random input.
 *    The tool records each instruction that the CPU runs (address, opcode,
 *    execution count, first frame), each write to a code byte and each
 *    indirect target (RTS, RTI, JMP (a), interrupts).
 *    Keys (FR-59, tool/keys.h): one more run presses each Atari key. If the
 *    game reads the keyboard, the tool then makes more such runs. It also
 *    saves the state at many points of the runs, and from each point it
 *    makes one branch for each key, so that a key that stops or pauses the
 *    game does not hide the code of the other keys.
 * 2. ROM code cannot change, so the tool also follows the static control
 *    flow (branches, JMP and JSR targets) from each captured ROM address,
 *    and (ROM scan, the default) translates an instruction at each other
 *    ROM address. Then only RAM code can be missed. For a XEX file, the
 *    RAM scan translates an instruction at each other RAM address of the
 *    pages with code, from the RAM at the end of the attract run. The
 *    opcode guard of RAM code makes this safe.
 *    Self-modifying code (FR-49, v0.4): each translated instruction reads
 *    its operand bytes from memory through the bus, so one translation is
 *    correct for each operand value. A RAM address with more than one
 *    opcode in the captures gets one variant for each opcode, and a switch
 *    on the opcode in memory selects the variant. Any other opcode gives
 *    the missed-code stop (FR-43).
 * 3. Translation (FR-41, FR-42): C for each captured instruction, from the
 *    micro-op definition (cpu_ops.h), the same text that the interpreter
 *    expands. Each translated instruction does the same bus cycles.
 * 4. zig cc compiles the generated C with the runtime, libsally and SDL3
 *    into one executable. The interpreter is never on that link line (AR-07).
 * 5. Co-simulation (TC-04): the verify mode of the executable must give the
 *    same frame, memory and audio hashes as the development emulator for
 *    each capture run and for one more seeded recording.
 * 6. The port report (FR-03): <out>.report.txt and <out>.report.json.
 *
 * Android (FR-07, decision 22, tool/android.c): the tool also builds a host
 * executable of the same generated C in <out>.work/ for the co-simulation
 * (TC-04). Then the NDK compiler builds the APK and a headless verify
 * program. With --device, the verify program runs each co-simulation run
 * on the device that adb finds, and the hashes must agree (TC-33).
 *
 * Work files go into <out>.work/: the generated C, the compiler response
 * file, the random input recordings and the capture data (DR-03).
 *
 * Images are untrusted. No string from an image goes into a path, a
 * compiler argument or the generated code: the images go into the
 * generated C as numbers only.
 */
#ifndef _WIN32
/* popen, pclose, realpath (XSI in glibc 2.28) and PATH_MAX; -std=c17
 * hides them. */
#define _XOPEN_SOURCE 700
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define SP_MKDIR(p) _mkdir(p)
#define SP_POPEN _popen
#define SP_PCLOSE _pclose
#else
#include <limits.h>
#include <sys/stat.h>
#define SP_MKDIR(p) mkdir((p), 0777)
#define SP_POPEN popen
#define SP_PCLOSE pclose
#endif

#include "cpu_interp.h"
#include "cpu_ops.h"
#include "machine.h"
#include "media.h"
#include "sp_sha256.h"
#include "sp_xex.h"
#include "sp_sio.h"
#include "batch.h"
#include "batch_tc13.h"
#include "sp_path.h"
#include "sally.h"
#include "android.h"
#include "capdb.h"
#include "keys.h"
#include "rec.h"
#include "report.h"
#include "sp_input.h"
#include "sp_platform.h"
#include "state.h"

#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED /* the tool has its own main */
#include <SDL3/SDL_main.h>

#ifndef SP_ZIG_EXE
#error "SP_ZIG_EXE must be set by the build"
#endif

#define MAX_RUNS 32u
#define PATH_CAP 1024u
#define FNV_INIT 0xcbf29ce484222325ull
#define BLOCK_MAX 64u

/* The pinned AltirraOS images (third_party/manifest.toml, rom.altirraos_800
 * and rom.altirraos_xl). */
#define OS_PINNED_SHA256 "1bbb1d3f72017654725fc71ad6aa8ffd786637541fd49ddda3c32f7ada73db18"
#define OS_PINNED_NAME "AltirraOS 800 (kernel 3.11)"
#define OS_DEFAULT_PATH SP_SRC_DIR "/third_party/cache/roms_from_atari800/altirraos_800.rom"
#define OS_XL_PINNED_SHA256 "9de5a313fe3946f04fe236a8d3ceacb471fbed4ec5fc5db009732e1169946ccf"
#define OS_XL_PINNED_NAME "AltirraOS XL (kernel 3.11)"
#define OS_XL_DEFAULT_PATH SP_SRC_DIR "/third_party/cache/roms_from_atari800/altirraos_xl.rom"

/* ---- Messages ----------------------------------------------------------- */

#define MAX_WARN 32u
static char warnings[MAX_WARN][256];
static unsigned nwarn;

static void warn(const char *text)
{
    printf("warning: %s\n", text);
    if (nwarn < MAX_WARN) {
        snprintf(warnings[nwarn], sizeof warnings[nwarn], "%s", text);
        nwarn++;
    }
}

/* ---- Images ---------------------------------------------------------------- */

/* The machine model (FR-25b, FR-06): 0 the 800 48K, 1 the XL/XE 64K. */
static int machine_xl;
static int machine_xe;      /* 1: the 130XE (FR-25c), with machine_xl */
static unsigned cart_xegs;  /* the CART type of an XEGS cartridge (FR-12), else 0 */
static int cart_sw;         /* 1: a switchable XEGS cartridge (types 33 to 35) */
static char machine_why[96];
static const char *machine_arg; /* --machine 800|xl|130xe, or NULL */
static uint8_t os_img[SALLY_OS_XL_LEN];
static size_t os_len;
static char os_sha[65];
static sally_cart cart;
static char image_sha[65];
static uint8_t img_buf[SALLY_QUOTA_ATR]; /* the largest quota (media.h) */
static size_t img_len;
static int is_xex;
static int is_atr;     /* a disk image (FR-13a), with the SIO service (FR-31) */
static sally_atr atr;
static sally_xex xex;
static sp_xex_seg xseg[SALLY_XEX_MAX_SEGS];

static const char *os_pinned_sha(void)
{
    return machine_xl ? OS_XL_PINNED_SHA256 : OS_PINNED_SHA256;
}

static const char *os_pinned_name(void)
{
    return machine_xl ? OS_XL_PINNED_NAME : OS_PINNED_NAME;
}

static const char *os_default_path(void)
{
    return machine_xl ? OS_XL_DEFAULT_PATH : OS_DEFAULT_PATH;
}

/* The OS image of the selected machine: 10240 bytes (800) or 16384 (XL). */
static int load_os(const char *path)
{
    size_t len = 0, want = machine_xl ? SALLY_OS_XL_LEN : SALLY_OS_800_LEN;
    sally_media_err e = sally_media_read_file(path, os_img, sizeof os_img, sizeof os_img, &len);
    if (e != SALLY_MEDIA_OK || len != want) {
        fprintf(stderr, "sallyport: OS image %s: %s\n", path,
                e != SALLY_MEDIA_OK ? sally_media_error(e)
                : machine_xl     ? "not 16384 bytes (the XL machine needs an XL OS image)"
                                 : "not 10240 bytes (the 800 machine needs an 800 OS image)");
        return -1;
    }
    os_len = len;
    sp_sha256_hex(os_img, os_len, os_sha);
    return 0;
}

/* Power-on of the selected machine with the image of this port. */
static int machine_on(sally_machine *mm, int pal, sally_cpu_fn reset_fn)
{
    sally_machine_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.os = os_img;
    cfg.os_len = os_len;
    cfg.cart = is_xex || is_atr ? NULL : cart.data;
    cfg.cart_len = is_xex || is_atr ? 0 : cart.len;
    cfg.cart_type = is_xex || is_atr ? 0 : cart_xegs;
    cfg.pal = pal;
    cfg.xl = machine_xl;
    cfg.xe = machine_xe;
    return sally_machine_power_on_cfg(mm, &cfg, reset_fn);
}

static uint64_t fnv(uint64_t h, const void *data, size_t n);

/* The RAM hash of TC-04 (and the executable verify mode): the main RAM up
 * to top, then on the 130XE the 64K of extended memory. */
static uint64_t ram_hash(const sally_machine *mm, unsigned top)
{
    uint64_t h = fnv(FNV_INIT, mm->bus.ram, top);
    if (mm->xe)
        h = fnv(h, mm->bus.xram, sizeof mm->bus.xram);
    return h;
}

/* The end of the RAM hash (TC-04 and harness/sp_run): the XL hashes all 64K
 * (the RAM below the ROMs too). */
static unsigned ram_top(void)
{
    if (machine_xl)
        return 0x10000u;
    return is_xex || is_atr ? 0xC000u : cart.len == 16384u ? 0x8000u : 0xA000u;
}

static int xl_bank_page(unsigned p);

/* The number of instructions of the XL ROM side (emit_xl_rom_page). */
static unsigned xl_rom_count(void)
{
    unsigned p, n = 0;
    for (p = 0; p < 256u; p++)
        if (xl_bank_page(p))
            n += 256u;
    return n;
}

/* XL pages that are ROM or RAM as port B selects (HRM 2.6): the self-test
 * ROM $5000-$57FF and the OS ROM $C000-$CFFF and $D800-$FFFF. The tool
 * translates the ROM side from the OS image, and the capture gives the
 * RAM side. No BASIC image is mapped, so $A000-$BFFF is RAM or the
 * cartridge. */
static int xl_bank_page(unsigned p)
{
    return machine_xl && ((p >= 0x50u && p <= 0x57u) || (p >= 0xC0u && p <= 0xCFu) || p >= 0xD8u);
}

/* XEGS pages (FR-12): $8000-$9FFF, where the bank changes, and for a
 * switchable cartridge also $A000-$BFFF, which can be RAM. The tool
 * translates the ROM side of each bank from the image (emit_rom_side), as
 * for an XL bank page, and the capture gives the RAM side. */
static int cart_bank_page(unsigned p)
{
    return cart_xegs && p >= 0x80u && (p <= 0x9Fu || (cart_sw && p <= 0xBFu));
}

/* Format detection from the content (FR-02), then the parser.
 * select_machine then checks the segments against the selected machine. */
static int load_image(const char *path)
{
    sally_media_err e = sally_media_read_file(path, img_buf, sizeof img_buf, sizeof img_buf, &img_len);
    sally_media_format fmt = e == SALLY_MEDIA_OK ? sally_media_detect(img_buf, img_len) : SALLY_FMT_UNKNOWN;
    unsigned i;
    if (e == SALLY_MEDIA_OK && fmt == SALLY_FMT_CAS) {
        fprintf(stderr, "sallyport: image %s: CAS images are not supported at v0.5 (cartridges, XEX and ATR)\n",
                path);
        return -1;
    }
    if (e == SALLY_MEDIA_OK && fmt == SALLY_FMT_ATR) {
        is_atr = 1;
        e = sally_atr_parse(img_buf, img_len, &atr);
    } else if (e == SALLY_MEDIA_OK && fmt == SALLY_FMT_XEX) {
        is_xex = 1;
        e = sally_xex_parse(img_buf, img_len, &xex);
    } else if (e == SALLY_MEDIA_OK) {
        e = sally_cart_parse(img_buf, img_len, &cart);
        if (e == SALLY_MEDIA_OK && sally_xegs_len(cart.type, &cart_sw) != 0)
            cart_xegs = cart.type;
    }
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "sallyport: image %s: %s\n", path, sally_media_error(e));
        return -1;
    }
    for (i = 0; is_xex && i < xex.nseg; i++) {
        xseg[i].start = xex.seg[i].start;
        xseg[i].end = xex.seg[i].end;
        xseg[i].offset = xex.seg[i].offset;
    }
    sp_sha256_hex(img_buf, img_len, image_sha);
    return 0;
}

/* ---- Input recordings (DR-02, harness/sp_common.h format) ------------------ */

/* Input recordings: media/rec.c (DR-02, untrusted input). */
static char rec_text[SALLY_QUOTA_REC];

static int load_rec(const char *path, sally_rec *r)
{
    size_t n = 0;
    unsigned long line = 0;
    sally_media_err e = sally_media_read_file(path, (uint8_t *)rec_text, sizeof rec_text, sizeof rec_text, &n);
    if (e == SALLY_MEDIA_OK)
        e = sally_rec_parse(rec_text, n, r, &line);
    if (e != SALLY_MEDIA_OK) {
        if (line)
            fprintf(stderr, "sallyport: recording %s: line %lu is not correct\n", path, line);
        else
            fprintf(stderr, "sallyport: recording %s: %s\n", path, sally_media_error(e));
        return -1;
    }
    return 0;
}

static uint32_t lcg(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

/* Writes a generated input recording.
 *   kind 0, scripted (FR-46): START, then joystick sweeps in the 8
 *   directions, with and without fire, and START again each 2400 frames.
 *   kind 1, seeded random: a new joystick value about every 8 frames, fire
 *   about half of the time, START at frames 30 to 59 and each 2400 frames. */
static int write_rec(const char *path, int kind, uint32_t seed, unsigned long start, unsigned long frames)
{
    static const uint8_t dirs[9] = {0, 1, 2, 4, 8, 5, 6, 9, 10};
    FILE *f = fopen(path, "w");
    unsigned long fr;
    unsigned prev = 0xFFFFu;
    uint8_t st = 0, tr = 0;
    if (f == NULL) {
        fprintf(stderr, "sallyport: cannot write %s\n", path);
        return -1;
    }
    fprintf(f, "# SallyPort input recording (harness/sp_common.h): frame stick0 trig0 consol\n");
    fprintf(f, "# made by sallyport port: %s, seed %u\n", kind ? "seeded random input" : "scripted input", seed);
    for (fr = start; fr < start + frames; fr++) {
        uint8_t co = (uint8_t)((fr >= 30 && fr < 60) || (fr % 2400u >= 1800u && fr % 2400u < 1830u) ? 1 : 0);
        unsigned cur;
        if (kind) {
            if (fr % 8u == 0) {
                st = dirs[lcg(&seed) % 9u];
                tr = (uint8_t)(lcg(&seed) & 1u);
            }
        } else {
            unsigned long step = fr / 60u;
            st = dirs[1u + step % 8u];
            tr = (uint8_t)((step / 8u) & 1u);
        }
        cur = (unsigned)st | ((unsigned)tr << 4) | ((unsigned)co << 5);
        if (cur != prev)
            fprintf(f, "%lu %X %u %X\n", fr, st, tr, co);
        prev = cur;
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* ---- Capture --------------------------------------------------------------- */

enum { IND_RTS = 1, IND_RTI = 2, IND_JMPI = 4, IND_INT = 8 };

static sally_machine m;
static uint8_t seen[65536];       /* 1: captured by a run, 2: ROM flow, 3: ROM scan */
static uint8_t opcode[65536];     /* the opcode at the first capture */
static uint8_t conflict[65536];   /* RAM: more than one opcode in the captures (variants, FR-49) */
static uint8_t opset[65536][32]; /* RAM: each captured opcode, bit (op & 7) of byte (op >> 3) */
static uint32_t exec_count[65536];
static uint32_t first_frame[65536]; /* frame + 1 of the first capture, 0: none */
static uint8_t entered[65536];    /* reached by a non-sequential transfer */
static uint8_t codebyte[65536];   /* a byte of a captured instruction */
static uint8_t code_written[65536];
/* run_code: a byte of an instruction that the current run executed. Each
 * run starts with a cold start, and the OS clears RAM, so a write counts as
 * a write to code only if the same run executed the code first.
 * run_written: such writes in the runs of this port (TC-13), not from the
 * capture database. */
static uint8_t run_code[65536];
static uint8_t run_written[65536];
/* TC-13: run_checked: the current run compared this RAM instruction with
 * the image. not_image: a RAM instruction whose bytes at its first
 * execution in a run were not in the image (code that the program copied,
 * unpacked or made). */
static uint8_t run_checked[65536];
static uint8_t not_image[65536];

/* 1 if the bytes at a agree with the data of a XEX segment at a. A
 * cartridge has no RAM data, so its RAM code is never in the image. The
 * segment offsets were checked by the XEX parser (media/). */
static int in_image(const sally_bus *b, uint16_t a, unsigned len)
{
    unsigned j, i;
    if (!is_xex)
        return 0;
    for (j = 0; j < len; j++) {
        uint16_t q = (uint16_t)(a + j);
        int ok = 0;
        for (i = 0; i < xex.nseg && !ok; i++) {
            size_t off;
            if (q < xex.seg[i].start || q > xex.seg[i].end)
                continue;
            off = xex.seg[i].offset + (size_t)(q - xex.seg[i].start);
            ok = off < img_len && img_buf[off] == b->ram[q];
        }
        if (!ok)
            return 0;
    }
    return 1;
}
static uint8_t indirect[65536];   /* IND_* kinds that reached this address */
static unsigned long io_steps;    /* CPU steps at an I/O address (not translated) */
static uint32_t cur_frame;
static sally_bus_cycle tbuf[64];
static sp_keyuse keyuse; /* keyboard use of the game (FR-59) */

/* 1 if a step at pc runs OS ROM code (not game code). */
static int os_code_at(int kind, uint16_t pc)
{
    return kind == 1 && (pc >= 0xD800u || xl_bank_page(pc >> 8));
}

static int peek(const sally_bus *b, uint16_t a, uint8_t *v)
{
    unsigned p = a >> 8;
    if (b->page_kind[p] == SALLY_PAGE_ROM) {
        *v = b->page_rom[p][a & 0xFFu];
        return 1;
    }
    if (SALLY_PAGE_IS_RAM(b->page_kind[p])) {
        *v = sally_bus_ram_byte(b, a);
        return 0;
    }
    return -1;
}

/* Instruction length of each NMOS 6502 opcode (documented and undocumented). */
static unsigned op_len(uint8_t op)
{
    switch (op & 0x0Fu) {
    case 0x0:
        if (op == 0x20)
            return 3;
        if (op == 0x00 || op == 0x40 || op == 0x60)
            return 1;
        return 2; /* branches, NOP #, LDY #, CPY #, CPX # */
    case 0x2:
        return (op == 0x82 || op == 0xA2 || op == 0xC2 || op == 0xE2) ? 2 : 1;
    case 0x1: case 0x3: case 0x4: case 0x5: case 0x6: case 0x7:
        return 2;
    case 0x8: case 0xA:
        return 1;
    case 0x9: case 0xB:
        return (op & 0x10u) ? 3 : 2;
    default:
        return 3;
    }
}

static int is_kil(uint8_t op)
{
    return (op & 0x0Fu) == 0x02 && op != 0x82 && op != 0xA2 && op != 0xC2 && op != 0xE2;
}

static int is_branch(uint8_t op)
{
    return (op & 0x1Fu) == 0x10;
}

/* 1 if control does not go on to the next instruction. */
static int ends_flow(uint8_t op)
{
    return op == 0x00 || op == 0x40 || op == 0x60 || op == 0x4C || op == 0x6C || is_kil(op);
}

/* RAM flow. A program can unpack different code into the same RAM at
 * different times, so the RAM scan (one RAM state, after the attract run)
 * does not see all of it. At intervals during each capture run, the tool
 * follows the code from each RAM instruction that ran since the last
 * interval, through the branches, jumps and calls that the run did not take,
 * with the RAM bytes of that time. flow_op holds the opcodes that it finds.
 * They become translations with the opcode guard of RAM code, thus a wrong
 * guess (a data byte) has no effect on the result. */
#define RAM_FLOW_FRAMES 30u
static uint8_t flow_op[65536][32]; /* as opset, for code that did not run */
static uint8_t step_on[65536], step_op[65536];
static uint16_t step_list[65536];
static unsigned step_n;
/* Exploration: the new pairs since the last sample, to remove them after a crash. */
#define EX_JOURNAL 4096u
static uint32_t ex_journal[EX_JOURNAL];
static unsigned ex_njournal;
static unsigned long new_ops; /* count of (address, opcode) pairs that the capture found */
static uint8_t patch_op[65536][32]; /* as flow_op: opcodes that code writes, see find_patch */

static void ram_flow_start(void)
{
    memset(step_on, 0, sizeof step_on);
    step_n = 0;
}

/* A program can write a constant over an instruction (LDA #op, STA there).
 * From an immediate load at pc, this reads the row of immediate loads and
 * stores, and gives each constant that goes to an absolute address to
 * patch_op. If the constants make a JMP or JSR, *to gets its target. The
 * merge uses patch_op only at the address of a known instruction. */
#define PATCH_MAX 16u
static unsigned find_patch(const sally_bus *b, uint16_t pc, uint16_t *to, unsigned cap)
{
    uint16_t at[PATCH_MAX];
    uint8_t val[PATCH_MAX], reg[3] = {0, 0, 0}, op, v, hi;
    int known[3] = {0, 0, 0};
    unsigned n = 0, i, j, step, nto = 0;
    for (step = 0; step < 4u * PATCH_MAX && n < PATCH_MAX; step++) {
        int k;
        if (peek(b, pc, &op) != 0 || peek(b, (uint16_t)(pc + 1), &v) != 0)
            break;
        k = op == 0xA9 || op == 0x8D || op == 0x85 ? 0 : op == 0xA2 || op == 0x8E || op == 0x86 ? 1 :
            op == 0xA0 || op == 0x8C || op == 0x84 ? 2 : -1;
        if (k < 0)
            break;
        if (op >= 0xA0) {
            reg[k] = v;
            known[k] = 1;
        } else if ((op & 0x0Fu) >= 0x0Cu && known[k]) {
            uint16_t t;
            if (peek(b, (uint16_t)(pc + 2), &hi) != 0)
                break;
            t = (uint16_t)(v | (hi << 8));
            if (t >= 0x200u && peek(b, t, &hi) == 0) {
                at[n] = t;
                val[n++] = reg[k];
                patch_op[t][reg[k] >> 3] |= (uint8_t)(1u << (reg[k] & 7u));
            }
        }
        pc = (uint16_t)(pc + op_len(op));
    }
    for (i = 0; i < n && nto < cap; i++) {
        uint8_t t[2];
        if (val[i] != 0x4C && val[i] != 0x20)
            continue;
        if (peek(b, (uint16_t)(at[i] + 1), &t[0]) != 0 || peek(b, (uint16_t)(at[i] + 2), &t[1]) != 0)
            continue;
        for (j = 0; j < n; j++)
            if (at[j] == (uint16_t)(at[i] + 1) || at[j] == (uint16_t)(at[i] + 2))
                t[(uint16_t)(at[j] - at[i]) - 1u] = val[j];
        to[nto++] = (uint16_t)(t[0] | (t[1] << 8));
    }
    return nto;
}

static void ram_flow(const sally_bus *b)
{
    static uint8_t done[65536];
    static uint16_t q[65536];
    unsigned head = 0, tail = 0, i;
    memset(done, 0, sizeof done);
    for (i = 0; i < step_n; i++) {
        uint16_t a = step_list[i];
        uint8_t v;
        step_on[a] = 0;
        /* Only code that is still in RAM. */
        if (peek(b, a, &v) == 0 && v == step_op[a]) {
            done[a] = 1;
            q[tail++] = a;
        }
    }
    step_n = 0;
    while (head != tail) {
        uint16_t pc = q[head++], next[2u + 4u];
        uint8_t op, lo, hi, v;
        unsigned n = 0;
        if (peek(b, pc, &op) != 0)
            continue;
        if (!ends_flow(op))
            next[n++] = (uint16_t)(pc + op_len(op));
        if (is_branch(op) && peek(b, (uint16_t)(pc + 1), &lo) == 0)
            next[n++] = (uint16_t)(pc + 2 + (uint16_t)(int8_t)lo);
        if (op == 0xA9 || op == 0xA2 || op == 0xA0)
            n += find_patch(b, pc, next + n, 4u);
        if ((op == 0x4C || op == 0x20) && peek(b, (uint16_t)(pc + 1), &lo) == 0 &&
            peek(b, (uint16_t)(pc + 2), &hi) == 0)
            next[n++] = (uint16_t)(lo | (hi << 8));
        for (i = 0; i < n; i++) {
            if (done[next[i]] || peek(b, next[i], &v) != 0)
                continue;
            done[next[i]] = 1;
            flow_op[next[i]][v >> 3] |= (uint8_t)(1u << (v & 7u));
            q[tail++] = next[i];
        }
    }
}

static uint8_t *data_read; /* exploration: RAM addresses that an instruction read, not its own bytes */
static int changed_run; /* 1: the exploration changed a RAM value, so this is not a real run */

static void capture_step(sally_cpu *c, sally_bus *b)
{
    uint16_t pc0 = c->pc;
    uint8_t s0 = c->s, op0 = 0;
    int k = -1;
    size_t i, n;
    if (!c->halted) {
        k = peek(b, pc0, &op0);
        if (k < 0) {
            io_steps++;
        } else if (k == 1 && (xl_bank_page(pc0 >> 8u) || cart_bank_page(pc0 >> 8u))) {
            /* The ROM side of an XL bank page or an XEGS page: translated
             * from the OS image or the cartridge image. */
        } else if (changed_run) {
            /* Only a guarded translation, as from the RAM flow. */
            if (k == 0) {
                flow_op[pc0][op0 >> 3] |= (uint8_t)(1u << (op0 & 7u));
                step_op[pc0] = op0;
                if (!step_on[pc0]) {
                    step_on[pc0] = 1;
                    step_list[step_n++] = pc0;
                }
            }
        } else {
            unsigned j;
            if (!seen[pc0]) {
                seen[pc0] = 1;
                opcode[pc0] = op0;
                first_frame[pc0] = cur_frame + 1u;
            } else if (opcode[pc0] != op0) {
                conflict[pc0] = 1;
            }
            if (!((opset[pc0][op0 >> 3] >> (op0 & 7u)) & 1u)) {
                new_ops++;
                if (ex_njournal < EX_JOURNAL)
                    ex_journal[ex_njournal++] = (uint32_t)pc0 << 8 | op0;
            }
            opset[pc0][op0 >> 3] |= (uint8_t)(1u << (op0 & 7u));
            if (exec_count[pc0] != 0xFFFFFFFFu)
                exec_count[pc0]++;
            for (j = 0; j < op_len(op0); j++) {
                codebyte[(uint16_t)(pc0 + j)] = 1;
                run_code[(uint16_t)(pc0 + j)] = 1;
            }
            if (k == 0) {
                step_op[pc0] = op0;
                if (!step_on[pc0]) {
                    step_on[pc0] = 1;
                    step_list[step_n++] = pc0;
                }
            }
            if (k == 0 && !run_checked[pc0]) {
                run_checked[pc0] = 1;
                if (!in_image(b, pc0, op_len(op0)))
                    not_image[pc0] = 1;
            }
        }
    }
    b->trace_len = 0;
    sally_cpu_step(c, b);
    n = b->trace_len < b->trace_cap ? b->trace_len : b->trace_cap;
    sp_keyuse_step(&keyuse, tbuf, n, pc0, os_code_at(k, pc0));
    for (i = 0; i < n; i++)
        if (tbuf[i].write && run_code[tbuf[i].addr] && SALLY_PAGE_IS_RAM(b->page_kind[tbuf[i].addr >> 8])) {
            code_written[tbuf[i].addr] = 1;
            run_written[tbuf[i].addr] = 1;
        }
    if (data_read != NULL && k >= 0 && !os_code_at(k, pc0))
        for (i = 0; i < n; i++)
            if (!tbuf[i].write && (uint16_t)(tbuf[i].addr - pc0) > 3u)
                data_read[tbuf[i].addr] = 1;
    if (k < 0 || changed_run)
        return;
    if ((uint8_t)(s0 - c->s) == 3u && op0 != 0x20) {
        indirect[c->pc] |= IND_INT; /* IRQ, NMI or BRK */
        entered[c->pc] = 1;
    } else if (c->pc != (uint16_t)(pc0 + op_len(op0))) {
        entered[c->pc] = 1;
        if (op0 == 0x60)
            indirect[c->pc] |= IND_RTS;
        else if (op0 == 0x40)
            indirect[c->pc] |= IND_RTI;
        else if (op0 == 0x6C)
            indirect[c->pc] |= IND_JMPI;
    }
}

static void capture_reset(sally_cpu *c, sally_bus *b)
{
    sally_cpu_reset(c, b);
}

/* One CPU step with the XEX loader trap. The trap runs at the same point
 * as in the dispatcher of the translated code: after the WSYNC repoll and
 * the interrupt checks, before the opcode fetch. */
static int capturing;

static void run_step(sally_cpu *c, sally_bus *b)
{
    if (!c->halted && (sp_xex_state.state == SP_XEX_BOOT || sp_xex_state.state == SP_XEX_INIT)) {
        SP_REPOLL;
        if (!c->nmi_pend && !c->irq_pend && sp_xex_at(&sp_xex_state, c->pc)) {
            sp_xex_trap(&sp_xex_state, c, b);
            if (capturing)
                entered[c->pc] = 1;
            return;
        }
    }
    if (!c->halted && sp_sio_at(&sp_sio_state, b, c->pc)) {
        SP_REPOLL;
        if (!c->nmi_pend && !c->irq_pend) {
            /* The SIO service (FR-31), then an RTS at SIOV. */
            sp_sio_service(&sp_sio_state, c, b);
            sally_cpu_step_as(c, b, 0x60);
            return;
        }
    }
    if (capturing)
        capture_step(c, b);
    else
        sally_cpu_step(c, b);
}

static uint64_t fnv(uint64_t h, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

/* One run of the development emulator. With capture on, it records the
 * code. It always computes the hashes of harness/sp_run (frame hash over
 * columns 24-359, RAM hash to the RAM top, audio log hash). */
static sally_audio_step steps[65536];
static sally_audio_log alog;

/* The missed-code report of --resume-capture (FR-48), and its path. */
static uint8_t rep_buf[SALLY_QUOTA_REPORT];
static sally_report resume_rep;
static int have_resume;
static char resume_path[PATH_CAP];

static sp_frame_in prev_in;

/* A saved state of a capture run, for the key branches (FR-59). */
typedef struct key_point {
    uint8_t *snap; /* sally_state_size() bytes */
    sp_xex xex;
    uint32_t frame;
} key_point;

#define KEY_POINTS_RUN 12u /* points of each run */
#define KEY_POINTS_MAX (MAX_RUNS * KEY_POINTS_RUN)
static key_point key_points[KEY_POINTS_MAX];
static unsigned nkey_points;

static int save_key_point(uint32_t frame)
{
    size_t n = sally_state_size();
    key_point *kp;
    if (nkey_points == KEY_POINTS_MAX)
        return 0;
    kp = &key_points[nkey_points];
    if (kp->snap == NULL && (kp->snap = (uint8_t *)malloc(n)) == NULL) {
        fprintf(stderr, "sallyport: no memory for the key capture\n");
        return -1;
    }
    if (sally_state_save(&m, kp->snap, n) != n) {
        fprintf(stderr, "sallyport: cannot save a state for the key capture\n");
        return -1;
    }
    kp->xex = sp_xex_state;
    kp->frame = frame;
    nkey_points++;
    return 0;
}

static int load_key_point(const key_point *kp)
{
    const char *err = "";
    if (sally_state_load(&m, kp->snap, sally_state_size(), &err) != 0) {
        fprintf(stderr, "sallyport: a state of the key capture does not load: %s\n", err);
        return -1;
    }
    sp_xex_state = kp->xex;
    return 0;
}

/* points: the count of states to save for the key branches. */
static int interp_run(sally_rec *r, int pal, int capture, int resume, unsigned points, unsigned long frames,
                      uint64_t *all_out, uint64_t *audio_out)
{
    unsigned long f, f_first = 0;
    unsigned np = 0;
    uint64_t all = FNV_INIT, audio = FNV_INIT;
    unsigned top = ram_top();
    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    alog.count = 0;
    alog.lost = 0;
    m.pokey.audio = &alog;
    memset(run_code, 0, sizeof run_code);
    memset(run_checked, 0, sizeof run_checked);
    if (machine_on(&m, pal, capture_reset) != 0) {
        fprintf(stderr, "sallyport: power-on failed\n");
        return -1;
    }
    sp_xex_start(&sp_xex_state, img_buf, xseg, is_xex ? xex.nseg : 0u);
    sp_sio_start(&sp_sio_state, is_atr ? &atr : NULL);
    if (resume) {
        const char *err = "";
        if (sally_state_load(&m, resume_rep.snap, resume_rep.snap_len, &err) != 0) {
            fprintf(stderr, "sallyport: the snapshot of the report does not load: %s\n", err);
            return -1;
        }
        sp_xex_state.state = resume_rep.xex_state;
        sp_xex_state.next = resume_rep.xex_next;
        sp_xex_state.run_set = resume_rep.xex_run_set;
        f_first = (unsigned long)resume_rep.frame;
    }
    capturing = capture;
    if (capture) {
        m.bus.trace = tbuf;
        m.bus.trace_cap = sizeof tbuf / sizeof tbuf[0];
    }
    sp_input_from_machine(&prev_in, &m);
    sp_keyuse_run(&keyuse);
    ram_flow_start();
    for (f = f_first; f < f_first + frames; f++) {
        sally_rec_state st;
        sp_frame_in cur;
        uint64_t hf = FNV_INIT, hr;
        size_t k;
        unsigned row;
        cur_frame = (uint32_t)f;
        /* Point n is at (2n + 1) / (2 points) of the run. */
        if (np < points && f - f_first == frames * (2u * np + 1u) / (2u * points)) {
            if (save_key_point((uint32_t)f))
                return -1;
            np++;
        }
        sally_rec_at(r, (uint32_t)f, &st);
        sp_input_from_rec(&st, &cur);
        sp_keyuse_input(&keyuse, &cur);
        sp_input_apply(&m, &prev_in, &cur);
        sally_machine_run_frame(&m, run_step);
        if (capture && (f + 1u) % RAM_FLOW_FRAMES == 0)
            ram_flow(&m.bus);
        for (k = 0; k < alog.count; k++) {
            audio = fnv(audio, &steps[k].cycle, sizeof steps[k].cycle);
            audio = fnv(audio, &steps[k].level, 1);
        }
        if (alog.lost) {
            fprintf(stderr, "sallyport: audio log overflow\n");
            return -1;
        }
        alog.count = 0;
        for (row = 0; row < SALLY_FB_H; row++)
            hf = fnv(hf, &m.gtia.fb[row][24], 336);
        hr = ram_hash(&m, top);
        all = fnv(all, &hf, sizeof hf);
        all = fnv(all, &hr, sizeof hr);
    }
    m.bus.trace = NULL;
    *all_out = all;
    *audio_out = audio;
    return 0;
}

static unsigned long captured_count(void)
{
    unsigned long n = 0;
    unsigned a, i;
    for (a = 0; a < 65536u; a++)
        for (i = 0; seen[a] && i < 32u; i++) {
            uint8_t v = opset[a][i];
            for (; v; v &= (uint8_t)(v - 1u))
                n++;
        }
    return n;
}

/* The key branches (FR-59). Round r uses the saved state r of each run. From
 * each state, the tool makes one branch for each key press. It stops after
 * KEY_QUIET rounds one after the other that found no new instruction, or when there are
 * no more states. The branches are for the capture only: TC-04 does not run
 * them. Then the machine goes back to the state before the branches, because
 * the next steps read its memory map. */
#define KEY_QUIET 2u
static unsigned long key_branches, key_new, key_last_new;
static unsigned key_rounds;

static int key_branch_capture(unsigned points, uint32_t seed)
{
    unsigned r, i, p, nrun = points ? nkey_points / points : 0, quiet = 0;
    static key_point end;
    unsigned save_n = nkey_points;
    if (nrun == 0)
        return 0;
    /* The end state goes into a point of its own. */
    if (end.snap == NULL && (end.snap = (uint8_t *)malloc(sally_state_size())) == NULL) {
        fprintf(stderr, "sallyport: no memory for the key capture\n");
        return -1;
    }
    m.bus.trace = NULL;
    if (sally_state_save(&m, end.snap, sally_state_size()) == 0)
        return -1;
    end.xex = sp_xex_state;
    capturing = 1;
    for (r = 0; r < points && quiet < KEY_QUIET; r++) {
        /* The middle state first, then the states before and after it. */
        unsigned col = (r & 1u) ? points / 2u - 1u - r / 2u : points / 2u + r / 2u;
        unsigned long before = captured_count(), now;
        for (i = 0; i < nrun; i++) {
            const key_point *kp = &key_points[i * points + col];
            for (p = 0; p < SP_KEY_PRESSES; p++) {
                unsigned f;
                if (load_key_point(kp))
                    return -1;
                m.bus.trace = tbuf;
                m.bus.trace_cap = sizeof tbuf / sizeof tbuf[0];
                alog.count = 0;
                /* No TC-13 data from a branch: its start is not a cold start. */
                memset(run_code, 0, sizeof run_code);
                memset(run_checked, 1, sizeof run_checked);
                sp_keyuse_run(&keyuse);
                ram_flow_start();
                sp_input_from_machine(&prev_in, &m);
                for (f = 0; f < SP_KEY_BRANCH_FRAMES && !m.cpu.halted; f++) {
                    sp_frame_in cur;
                    cur_frame = kp->frame + f;
                    sp_key_branch_input(p, seed + r * 131u + i, f, &cur);
                    sp_keyuse_input(&keyuse, &cur);
                    sp_input_apply(&m, &prev_in, &cur);
                    sally_machine_run_frame(&m, run_step);
                    alog.count = 0;
                }
                ram_flow(&m.bus);
                key_branches++;
            }
        }
        now = captured_count();
        key_last_new = now - before;
        key_new += key_last_new;
        key_rounds++;
        quiet = key_last_new ? 0 : quiet + 1u;
        printf("key capture round %u: %u states, %u presses each, %lu new instructions\n", r + 1u, nrun,
               (unsigned)SP_KEY_PRESSES, key_last_new);
        fflush(stdout);
    }
    m.bus.trace = NULL;
    alog.count = 0;
    alog.lost = 0;
    nkey_points = save_n;
    return load_key_point(&end);
}

/* Instructions in memory that read the keyboard with an absolute address, in
 * the memory of the game (not the OS ROM, not the registers). */
static unsigned scan_hits;
static uint16_t scan_first;

static void key_scan(void)
{
    static uint8_t mem[65536];
    uint8_t skip[256];
    unsigned a, n;
    uint16_t first = 0;
    for (a = 0; a < 256u; a++) {
        int kind = m.bus.page_kind[a];
        skip[a] = (uint8_t)((!SALLY_PAGE_IS_RAM(kind) && kind != SALLY_PAGE_ROM) ||
                            os_code_at(kind == SALLY_PAGE_ROM, (uint16_t)(a << 8)));
    }
    for (a = 0; a < 65536u; a++)
        if (skip[a >> 8] || peek(&m.bus, (uint16_t)a, &mem[a]) < 0)
            mem[a] = 0;
    n = sp_keyuse_scan(mem, skip, &first);
    if (n > scan_hits) {
        scan_hits = n;
        scan_first = first;
    }
}

/* ---- Machine selection (FR-25b, FR-06) ---------------------------------- */

/* The settings probe of a XEX title. The interpreter runs the title with
 * no input on each model, from power-on:
 *   the 800 48K: the CPU gets to $C000-$CFFF (no memory there on the 800),
 *     or the CPU stops (KIL);
 *   the XL 64K: the CPU runs code from the RAM below the OS ROM
 *     ($C000-$CFFF or $D800-$FFFF with port B bit 0 = 0), or stops (KIL).
 * The XL is selected if the title runs code below the OS ROM on the XL and
 * does not stop there, or if the 800 run fails and the XL run does not
 * stop. Else the 800 (the model of the v0.2 ports). A port B write alone
 * does not select the XL: many 800 titles write port B for joystick ports
 * 3 and 4. */
#define PROBE_FRAMES 1200ul
static unsigned probe_hit;
static int probe_on_xl;

enum { PROBE_C000 = 1, PROBE_KIL = 2, PROBE_UNDER_OS = 4 };

static void probe_step(sally_cpu *c, sally_bus *b)
{
    unsigned p = c->pc >> 8;
    if (probe_on_xl && !c->halted && b->page_kind[p] == SALLY_PAGE_RAM && (p >= 0xD8u || (p >= 0xC0u && p <= 0xCFu)))
        probe_hit |= PROBE_UNDER_OS;
    run_step(c, b);
    if (c->halted)
        probe_hit |= PROBE_KIL;
    if (!probe_on_xl && (c->pc & 0xF000u) == 0xC000u) {
        probe_hit |= PROBE_C000;
    }
}

static int probe_run(int xl, unsigned *hit)
{
    unsigned long f;
    int save_xl = machine_xl;
    static uint8_t save_os[SALLY_OS_XL_LEN];
    size_t save_len = os_len;
    char save_sha[65];
    int r = 0;
    memcpy(save_os, os_img, sizeof save_os);
    memcpy(save_sha, os_sha, sizeof save_sha);
    machine_xl = xl;
    if (load_os(os_default_path()) != 0) {
        r = -1;
    } else {
        alog.steps = steps;
        alog.cap = sizeof steps / sizeof steps[0];
        alog.count = 0;
        alog.lost = 0;
        m.pokey.audio = &alog;
        if (machine_on(&m, 0, capture_reset) != 0) {
            r = -1;
        } else {
            sp_xex_start(&sp_xex_state, img_buf, xseg, xex.nseg);
            sp_sio_start(&sp_sio_state, NULL);
            capturing = 0;
            probe_hit = 0;
            probe_on_xl = xl;
            for (f = 0; f < PROBE_FRAMES && !(probe_hit & PROBE_KIL); f++) {
                sally_machine_run_frame(&m, probe_step);
                alog.count = 0;
            }
            *hit = probe_hit;
        }
    }
    machine_xl = save_xl;
    memcpy(os_img, save_os, sizeof save_os);
    memcpy(os_sha, save_sha, sizeof save_sha);
    os_len = save_len;
    return r;
}

/* 1 if the segment has a byte in $C000-$CFFF or $D800-$FFFF (RAM only on
 * the XL, below the OS ROM). $D000-$D7FF are the hardware registers. */
static int seg_under_os(const sally_xex_seg *s)
{
    return (s->start <= 0xCFFFu && s->end >= 0xC000u) || s->end >= 0xD800u;
}

/* Selects the machine: --machine, else the size of an --os image, else
 * the 800 for a cartridge and the probe for a XEX title. Returns 0, or the
 * exit code. */
static int select_machine(const char *arg, const char *os_override_path)
{
    unsigned i;
    if (arg != NULL) {
        if (strcmp(arg, "800") == 0)
            machine_xl = 0;
        else if (strcmp(arg, "xl") == 0)
            machine_xl = 1;
        else if (strcmp(arg, "130xe") == 0)
            machine_xl = machine_xe = 1;
        else {
            fprintf(stderr, "sallyport: --machine must be 800, xl or 130xe\n");
            return 2;
        }
        snprintf(machine_why, sizeof machine_why, "--machine %s", arg);
    } else if (os_override_path != NULL) {
        static uint8_t tmp[SALLY_OS_XL_LEN + 1];
        size_t n = 0;
        if (sally_media_read_file(os_override_path, tmp, sizeof tmp, sizeof tmp, &n) != SALLY_MEDIA_OK ||
            (n != SALLY_OS_800_LEN && n != SALLY_OS_XL_LEN)) {
            fprintf(stderr, "sallyport: OS image %s: not 10240 bytes (800) or 16384 bytes (XL)\n", os_override_path);
            return 1;
        }
        machine_xl = n == SALLY_OS_XL_LEN;
        snprintf(machine_why, sizeof machine_why, "size of the --os image");
    } else if (is_atr) {
        /* A disk title: the XL/XE 64K, the most common machine of the
         * disk titles (--machine selects a different one). */
        machine_xl = 1;
        snprintf(machine_why, sizeof machine_why, "disk default");
    } else if (!is_xex && cart_xegs) {
        /* An XEGS cartridge is for the XE game system, an XL-class
         * machine. */
        machine_xl = 1;
        snprintf(machine_why, sizeof machine_why, "XEGS cartridge default");
    } else if (!is_xex) {
        machine_xl = 0;
        snprintf(machine_why, sizeof machine_why, "cartridge default");
    } else {
        unsigned h800 = 0, hxl = 0;
        int under_os = 0;
        for (i = 0; i < xex.nseg; i++)
            if (seg_under_os(&xex.seg[i]))
                under_os = 1;
        if (under_os) {
            machine_xl = 1;
            snprintf(machine_why, sizeof machine_why, "probe: a XEX segment is in $C000-$FFFF");
        } else if (probe_run(0, &h800) != 0 || probe_run(1, &hxl) != 0) {
            fprintf(stderr, "sallyport: the machine probe cannot load the pinned OS images\n");
            return 1;
        } else if ((hxl & PROBE_UNDER_OS) && !(hxl & PROBE_KIL)) {
            machine_xl = 1;
            snprintf(machine_why, sizeof machine_why, "probe: the title runs code in the RAM below the OS ROM");
        } else if ((h800 & (PROBE_C000 | PROBE_KIL)) && !(hxl & PROBE_KIL)) {
            machine_xl = 1;
            snprintf(machine_why, sizeof machine_why, "probe: the title %s on the 800 and not on the XL",
                     (h800 & PROBE_C000) ? "gets to $C000-$CFFF" : "stops (KIL)");
        } else {
            machine_xl = 0;
            snprintf(machine_why, sizeof machine_why, "probe: the title runs on the 800");
        }
    }
    for (i = 0; is_xex && !machine_xl && i < xex.nseg; i++)
        if (seg_under_os(&xex.seg[i])) {
            fprintf(stderr, "sallyport: the XEX segment $%04X-$%04X is in $C000-$CFFF or $D800-$FFFF, where the "
                            "800 has no RAM; use --machine xl\n", xex.seg[i].start, xex.seg[i].end);
            return 1;
        }
    printf("machine: %s (%s)\n", machine_xe ? "130XE 128K" : machine_xl ? "XL/XE 64K" : "800 48K", machine_why);
    return 0;
}

/* ---- Exploration ----------------------------------------------------------- */

/* The capture runs start at power-on and their input plays badly, so they
 * do not get to the later parts of a game. The exploration plays from saved
 * states. EX_TASKS worker processes each keep a pool of machine states.
 * A worker takes a state, plays from it with seeded random input that is
 * similar to a player, and keeps each new state that ran new code or that
 * has a new combination of slow RAM values (a level and a count of enemies).
 * One branch in EX_CHANGE first changes some of these values in RAM, so
 * that the game goes to other levels and modes. The code of such a branch
 * becomes only guarded translations (flow_op), and its states are not kept.
 * After a round, the best states of all workers are the start of the next
 * round. The gap of a round is the count of (address, opcode) pairs that
 * ran and that had no translation before the round. The exploration ends
 * after EX_QUIET rounds with a gap of 0. The result depends only on the
 * seed, not on the count of processes that run at the same time. */
#define EX_TASKS 16u
#define EX_QUIET 2u
#define EX_POOL 400u
#define EX_MIN 6u        /* rounds before the end is possible: the first rounds do not go deep */
#define EX_KEEP 10u     /* states that a worker gives to the next round */
#define EX_BRANCH 900u  /* frames of a branch */
#define EX_SAMPLE 90u   /* frames between two examinations of the RAM */
#define EX_GAIN 0.5     /* the smallest gain of a state that the pool keeps */
#define EX_CHANGE 3u    /* one branch in this count changes RAM values */
#define EX_SLOW 400u    /* the most slow RAM addresses */
#define EX_MAP 0x1000000u /* bytes of the map of value pairs */

typedef struct ex_state {
    uint8_t *snap;
    sp_xex xex;
    uint32_t frame;
    uint32_t visits;
    uint32_t serial; /* 0, or the order in which this worker found it */
    double gain;
} ex_state;

/* The result, for the report. */
static unsigned ex_rounds;
static unsigned long ex_gap_last, ex_gap_all, ex_frames;
static ex_state ex_pool[EX_POOL];
static unsigned ex_n;
static uint32_t ex_serial;
static uint8_t ex_prev[65536];    /* the RAM at the last sample of this branch */
static uint32_t ex_chg[65536];    /* samples in which the byte changed */
static uint32_t ex_samples;
static uint16_t ex_slow[EX_SLOW]; /* game variables: they change, but not frequently */
static unsigned ex_nslow;
static uint8_t *ex_map;           /* pairs of values at two slow addresses, by a hash */
static double ex_new;             /* the sum of all gains of this worker */

static uint32_t ex_rnd(uint32_t *st)
{
    *st ^= *st << 13;
    *st ^= *st >> 17;
    *st ^= *st << 5;
    return *st;
}

static void ex_branch_start(void)
{
    memcpy(ex_prev, m.bus.ram, sizeof ex_prev);
}

static int ex_slow_cmp(const void *x, const void *y)
{
    uint32_t a = ex_chg[*(const uint16_t *)x], b = ex_chg[*(const uint16_t *)y];
    if (a != b)
        return a < b ? -1 : 1;
    return *(const uint16_t *)x < *(const uint16_t *)y ? -1 : 1;
}

/* The slow addresses: a change in at most one of 12 samples, not the stack
 * and not code. If there are too many, the lowest addresses come first,
 * because most games have their variables there. */
static void ex_find_slow(void)
{
    unsigned a, top = ram_top();
    ex_nslow = 0;
    for (a = 0x80u; a < top && ex_nslow < EX_SLOW; a++)
        if ((a >> 8) != 1u && ex_chg[a] >= 2u && ex_chg[a] <= ex_samples / 12u && !codebyte[a])
            ex_slow[ex_nslow++] = (uint16_t)a;
    qsort(ex_slow, ex_nslow, sizeof ex_slow[0], ex_slow_cmp);
}

/* The gain of the present state: the count of new value pairs, divided by
 * the count of slow addresses. One variable with a value that is new for
 * the present situation gives approximately 1. */
static double ex_gain(void)
{
    unsigned a, i, k, top = ram_top();
    unsigned long n = 0;
    double g;
    ex_samples++;
    for (a = 0; a < top; a++)
        if (m.bus.ram[a] != ex_prev[a]) {
            ex_chg[a]++;
            ex_prev[a] = m.bus.ram[a];
        }
    if (ex_samples < 40u)
        return 0;
    if (ex_samples % 40u == 0)
        ex_find_slow();
    for (i = 0; i < ex_nslow; i++) {
        uint32_t hi = ((uint32_t)ex_slow[i] << 8 | m.bus.ram[ex_slow[i]]) * 2654435761u;
        for (k = 0; k < ex_nslow; k++) {
            uint32_t h;
            if (ex_slow[k] <= ex_slow[i])
                continue;
            h = (hi ^ ((uint32_t)ex_slow[k] << 8 | m.bus.ram[ex_slow[k]])) * 2246822519u;
            h ^= h >> 15;
            h &= EX_MAP * 8u - 1u;
            if (!((ex_map[h >> 3] >> (h & 7u)) & 1u)) {
                ex_map[h >> 3] |= (uint8_t)(1u << (h & 7u));
                n++;
            }
        }
    }
    g = ex_nslow ? (double)n / ex_nslow : 0;
    ex_new += g;
    return g;
}

/* An address to change. Half of the time a slow address. Else an address
 * that the game reads as data: a value that selects a level or an object
 * type can stay the same in all runs. The page comes first, then the
 * address, so that large graphics tables do not hide the variables. */
static uint8_t ex_read_map[65536];

static unsigned ex_change_at(uint32_t *rng)
{
    unsigned i, a;
    if (ex_nslow && (ex_rnd(rng) & 1u))
        return ex_slow[ex_rnd(rng) % ex_nslow];
    for (i = 0; i < 400u; i++) {
        unsigned page = ex_rnd(rng) % ((ram_top() + 255u) >> 8), from = ex_rnd(rng) & 0xFFu, k;
        if (page == 1u)
            continue;
        for (k = 0; k < 256u; k++) {
            a = page << 8 | ((from + k) & 0xFFu);
            if (ex_read_map[a] && !codebyte[a])
                return a;
        }
    }
    return ex_nslow ? ex_slow[0] : 0x80u;
}

/* Changes one to three values: a step, a small value or any value. */
static void ex_change(uint32_t *rng)
{
    unsigned n = 1u + ex_rnd(rng) % 3u;
    while (n--) {
        uint8_t *v = &m.bus.ram[ex_change_at(rng)];
        uint32_t k = ex_rnd(rng) % 4u, x = ex_rnd(rng);
        *v = (uint8_t)(k == 0 ? *v + 1u : k == 1u ? *v + x % 16u : k == 2u ? x % 40u : x);
    }
}

/* The map and the change counts of all earlier rounds. The parent joins the
 * files of the workers. */
static int ex_map_file(const char *path, int save)
{
    FILE *f = fopen(path, save ? "wb" : "rb");
    int ok;
    if (f == NULL)
        return -1;
    ok = save ? fwrite(ex_map, EX_MAP, 1, f) == 1 && fwrite(ex_chg, sizeof ex_chg, 1, f) == 1 &&
                    fwrite(&ex_samples, sizeof ex_samples, 1, f) == 1
              : fread(ex_map, EX_MAP, 1, f) == 1 && fread(ex_chg, sizeof ex_chg, 1, f) == 1 &&
                    fread(&ex_samples, sizeof ex_samples, 1, f) == 1;
    return fclose(f) == 0 && ok ? 0 : -1;
}

/* Joins the map files of the workers into <work>/ex.map. */
static int ex_join_maps(const char *work)
{
    static uint32_t t[65536], sum[65536];
    static uint8_t part[65536];
    char path[PATH_CAP + 64];
    uint8_t *all = (uint8_t *)calloc(EX_MAP, 1);
    uint32_t ns = 0, nt = 0;
    unsigned i, a, k;
    FILE *f;
    int ok = all != NULL;
    memset(sum, 0, sizeof sum);
    for (i = 0; ok && i < EX_TASKS; i++) {
        snprintf(path, sizeof path, "%s/ex_%u.map", work, i);
        if ((f = fopen(path, "rb")) == NULL) {
            ok = 0;
            break;
        }
        for (a = 0; ok && a < EX_MAP; a += (unsigned)sizeof part) {
            ok = fread(part, sizeof part, 1, f) == 1;
            for (k = 0; ok && k < sizeof part; k++)
                all[a + k] |= part[k];
        }
        ok = ok && fread(t, sizeof t, 1, f) == 1 && fread(&nt, sizeof nt, 1, f) == 1;
        fclose(f);
        remove(path);
        /* The mean of the workers, so that the counts do not grow by 16 in each round. */
        for (a = 0; a < 65536u; a++)
            sum[a] += t[a] / 4u;
        ns += nt / 4u;
    }
    snprintf(path, sizeof path, "%s/ex.map", work);
    if (ok && (f = fopen(path, "wb")) != NULL) {
        ok = fwrite(all, EX_MAP, 1, f) == 1 && fwrite(sum, sizeof sum, 1, f) == 1 && fwrite(&ns, sizeof ns, 1, f) == 1;
        ok = fclose(f) == 0 && ok;
    } else {
        ok = 0;
    }
    free(all);
    return ok ? 0 : -1;
}

static int ex_keep(uint32_t frame, double gain)
{
    unsigned i, at = ex_n;
    ex_state *e;
    if (ex_n == EX_POOL) {
        double low = 0;
        at = 1; /* state 0 is the power-on state and stays */
        for (i = 1; i < EX_POOL; i++) {
            double v = ex_pool[i].gain / (1.0 + ex_pool[i].visits);
            if (i == 1 || v < low) {
                low = v;
                at = i;
            }
        }
        if (low > gain)
            return 0;
    }
    e = &ex_pool[at];
    if (e->snap == NULL && (e->snap = (uint8_t *)malloc(sally_state_size())) == NULL)
        return -1;
    if (sally_state_save(&m, e->snap, sally_state_size()) == 0)
        return -1;
    e->xex = sp_xex_state;
    e->frame = frame;
    e->visits = 0;
    e->serial = ++ex_serial;
    e->gain = gain;
    if (at == ex_n)
        ex_n++;
    return 0;
}

static int ex_load(const ex_state *e)
{
    key_point kp;
    kp.snap = e->snap;
    kp.xex = e->xex;
    kp.frame = e->frame;
    return load_key_point(&kp);
}

typedef struct ex_player {
    uint32_t rng;
    unsigned left, fire, tap, keys;
    sp_frame_in in;
} ex_player;

/* The input of one frame: a direction for 0.3 to 2 s with rapid fire, held
 * fire or no fire, sometimes a pause, a console key or a keyboard key. */
static void ex_input(ex_player *pl, sp_frame_in *out)
{
    static const uint8_t dir[9] = {0, 1, 2, 4, 8, 5, 6, 9, 10};
    if (pl->left == 0) {
        uint32_t k = ex_rnd(&pl->rng) % 100u;
        memset(&pl->in, 0, sizeof pl->in);
        pl->fire = 0;
        pl->left = 20u + ex_rnd(&pl->rng) % 100u;
        if (k < 2u) {
            pl->in.in.consol = 1;
            pl->left = 10;
        } else if (k < 3u) {
            pl->in.in.consol = (uint8_t)(2u << (ex_rnd(&pl->rng) & 1u));
            pl->left = 10;
        } else if (k < 6u) {
            pl->left *= 3u; /* a pause */
        } else if (k < 12u && pl->keys) {
            sp_key_press(ex_rnd(&pl->rng) % SP_KEY_PRESSES, &pl->in.keys, &pl->in.mods);
            pl->left = 8;
        } else {
            pl->in.in.stick[0] = dir[ex_rnd(&pl->rng) % 9u];
            pl->fire = ex_rnd(&pl->rng) % 4u; /* 0: none, 1: held, 2 and 3: rapid */
            pl->tap = 4u + ex_rnd(&pl->rng) % 8u;
        }
    }
    pl->left--;
    pl->in.in.trig[0] = (uint8_t)(pl->fire == 1u || (pl->fire >= 2u && pl->left / pl->tap % 2u == 0));
    *out = pl->in;
}

static int ex_write_states(const char *path)
{
    /* The latest states that the worker found: they are new for all earlier
     * rounds and for the worker, thus the farthest. */
    FILE *f = fopen(path, "wb");
    unsigned k;
    int ok = f != NULL;
    for (k = 0; ok && k < EX_KEEP; k++) {
        unsigned i, best = 0;
        for (i = 1; i < ex_n; i++)
            if (ex_pool[i].serial > 0 && (best == 0 || ex_pool[i].serial > ex_pool[best].serial))
                best = i;
        if (best == 0)
            break;
        ex_pool[best].serial = 0;
        ok = fwrite(&ex_pool[best].xex, sizeof(sp_xex), 1, f) == 1 && fwrite(&ex_pool[best].frame, 4, 1, f) == 1 &&
             fwrite(ex_pool[best].snap, sally_state_size(), 1, f) == 1;
    }
    if (f != NULL && fclose(f) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

static int ex_read_states(const char *path)
{
    FILE *f = fopen(path, "rb");
    ex_state e;
    if (f == NULL)
        return 0;
    memset(&e, 0, sizeof e);
    if ((e.snap = (uint8_t *)malloc(sally_state_size())) == NULL) {
        fclose(f);
        return -1;
    }
    while (ex_n < EX_POOL && fread(&e.xex, sizeof(sp_xex), 1, f) == 1 && fread(&e.frame, 4, 1, f) == 1 &&
           fread(e.snap, sally_state_size(), 1, f) == 1) {
        if (ex_load(&e) != 0 || ex_keep(e.frame, 4.0) != 0)
            break;
        ex_pool[ex_n - 1u].serial = 0; /* from an earlier round */
    }
    free(e.snap);
    fclose(f);
    return 0;
}

static int ex_flow_file(const char *path, int save)
{
    static uint8_t t[2][65536][32];
    FILE *f = fopen(path, save ? "wb" : "rb");
    int ok;
    unsigned a, i;
    if (f == NULL)
        return -1;
    if (save) {
        ok = fwrite(flow_op, sizeof flow_op, 1, f) == 1 && fwrite(patch_op, sizeof patch_op, 1, f) == 1;
    } else {
        ok = fread(t, sizeof t, 1, f) == 1;
        for (a = 0; ok && a < 65536u; a++)
            for (i = 0; i < 32u; i++) {
                flow_op[a][i] |= t[0][a][i];
                patch_op[a][i] |= t[1][a][i];
            }
    }
    return fclose(f) == 0 && ok ? 0 : -1;
}

static void runs_to_db(sp_capdb *d);
static int load_images(const char *image, const char **os_path, int os_override);
static sp_capdb ex_db;

/* A crash: the CPU halted (a KIL opcode), usually after it ran data. The
 * game would also crash on the original computer, unless the hardware
 * library has an error. The pairs since the last sample are not code. The
 * start state of the branch and its input go into <work>/crash_R_I.sprep and
 * .rec, for `sallyport check-rec --resume` and `play --resume`. */
static unsigned ex_crashes;

static void ex_crash(const char *work, unsigned long round, unsigned long index, const ex_state *from,
                     const sp_frame_in *in, unsigned n)
{
    char path[PATH_CAP + 64], line[80];
    static uint8_t buf[SALLY_QUOTA_REPORT];
    sally_report rep;
    size_t len;
    unsigned i;
    FILE *f;
    for (i = 0; i < ex_njournal; i++) {
        unsigned a = ex_journal[i] >> 8, op = ex_journal[i] & 0xFFu, k, any = 0;
        opset[a][op >> 3] &= (uint8_t)~(1u << (op & 7u));
        for (k = 0; k < 256u; k++)
            if ((opset[a][k >> 3] >> (k & 7u)) & 1u) {
                if (any++ == 0)
                    opcode[a] = (uint8_t)k;
            }
        conflict[a] = any > 1u;
        if (any == 0) {
            seen[a] = 0;
            exec_count[a] = 0;
            first_frame[a] = 0;
        }
    }
    if (ex_crashes++ > 0)
        return;
    memset(&rep, 0, sizeof rep);
    snprintf(rep.sha256, sizeof rep.sha256, "%s", image_sha);
    rep.pc = m.cpu.pc;
    rep.mode = SALLY_REPORT_VERIFY;
    rep.xex_state = (uint8_t)from->xex.state;
    rep.xex_next = from->xex.next;
    rep.xex_run_set = (uint8_t)from->xex.run_set;
    rep.frame = from->frame;
    rep.snap = from->snap;
    rep.snap_len = sally_state_size();
    len = sally_report_write(&rep, buf, sizeof buf);
    snprintf(path, sizeof path, "%s/crash_%lu_%lu.sprep", work, round, index);
    if (len == 0 || (f = fopen(path, "wb")) == NULL)
        return;
    (void)fwrite(buf, 1, len, f);
    fclose(f);
    snprintf(path, sizeof path, "%s/crash_%lu_%lu.rec", work, round, index);
    if ((f = fopen(path, "w")) == NULL)
        return;
    fprintf(f, "# SallyPort input recording (media/rec.h): frame stick trig consol reset keys mods\n"
               "# the CPU halted at $%04X, frame %u\n", m.cpu.pc, from->frame + n);
    for (i = 0; i < n; i++) {
        sally_rec_state st;
        if (i > 0 && memcmp(&in[i], &in[i - 1u], sizeof in[i]) == 0)
            continue;
        sp_input_to_rec(&in[i], &st);
        (void)sally_rec_format(from->frame + i, &st, line, sizeof line);
        fputs(line, f);
        if (strchr(line, '\n') == NULL)
            fputc('\n', f);
    }
    fclose(f);
}

/* sallyport explore-worker TASK INDEX: one worker process. TASK is a file
 * that explore() writes: image, machine, OS image, folder, then numbers. */
static int explore_worker_main(int argc, char **argv)
{
    static char line[4][PATH_CAP];
    static sp_frame_in log[4u * EX_BRANCH];
    char path[PATH_CAP + 64];
    const char *os_path;
    unsigned long index, frames, seed, round, pal, keys, done = 0, i;
    int os_override;
    ex_player pl;
    FILE *f;
    if (argc != 4 || (f = fopen(argv[2], "r")) == NULL)
        return 2;
    index = strtoul(argv[3], NULL, 10);
    for (i = 0; i < 4u; i++) {
        if (fgets(line[i], sizeof line[i], f) == NULL) {
            fclose(f);
            return 2;
        }
        line[i][strcspn(line[i], "\r\n")] = 0;
    }
    if (fscanf(f, "%lu %lu %lu %lu %lu", &frames, &seed, &round, &pal, &keys) != 5) {
        fclose(f);
        return 2;
    }
    fclose(f);
    machine_arg = line[1];
    os_override = line[2][0] != 0;
    os_path = os_override ? line[2] : NULL;
    if (load_images(line[0], &os_path, os_override) != 0)
        return 1;
    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    m.pokey.audio = &alog;
    if (machine_on(&m, (int)pal, capture_reset) != 0)
        return 1;
    sp_xex_start(&sp_xex_state, img_buf, xseg, is_xex ? xex.nseg : 0u);
    sp_sio_start(&sp_sio_state, is_atr ? &atr : NULL);
    capturing = 1;
    data_read = ex_read_map;
    m.bus.trace = tbuf;
    m.bus.trace_cap = sizeof tbuf / sizeof tbuf[0];
    if (ex_keep(0, 1.0) != 0)
        return 1;
    if ((ex_map = (uint8_t *)calloc(EX_MAP, 1)) == NULL)
        return 1;
    if (round > 0) {
        snprintf(path, sizeof path, "%s/ex.map", line[3]);
        if (ex_map_file(path, 0) != 0)
            return 1;
    } else {
        /* The states of the capture runs, from the parent. */
        snprintf(path, sizeof path, "%s/ex_runs.st", line[3]);
        if (ex_read_states(path) != 0)
            return 1;
    }
    for (i = 0; round > 0 && i < EX_TASKS; i++) {
        /* Each worker starts at a different file: the pool can get full. */
        snprintf(path, sizeof path, "%s/ex%lu_%lu.st", line[3], (round - 1u) & 1u, (i + index) % EX_TASKS);
        if (ex_read_states(path) != 0)
            return 1;
    }
    memset(&pl, 0, sizeof pl);
    pl.rng = (uint32_t)(seed * 2654435761u + round * 7919u + index * 104729u) | 1u;
    pl.keys = (unsigned)keys;
    while (done < frames) {
        unsigned at = 0, fr, len = EX_BRANCH;
        uint32_t frame;
        double best = -1;
        unsigned long ops;
        int change;
        for (i = 0; i < 5u && ex_n > 1u; i++) {
            unsigned c = 1u + ex_rnd(&pl.rng) % (ex_n - 1u);
            double v = ex_pool[c].gain / (1.0 + ex_pool[c].visits);
            if (v > best) {
                best = v;
                at = c;
            }
        }
        /* The power-on state: the first branch, and then some of them, with
         * more time, because the game must load and start. */
        if (ex_n == 1u || ex_rnd(&pl.rng) % 24u == 0) {
            at = 0;
            len = EX_BRANCH * 4u;
        }
        change = at != 0 && ex_rnd(&pl.rng) % EX_CHANGE == 0;
        if (!change)
            ex_pool[at].visits++;
        if (ex_load(&ex_pool[at]) != 0)
            return 1;
        frame = ex_pool[at].frame;
        m.bus.trace = tbuf;
        m.bus.trace_cap = sizeof tbuf / sizeof tbuf[0];
        m.pokey.audio = &alog;
        memset(run_code, 0, sizeof run_code);
        memset(run_checked, 1, sizeof run_checked);
        sp_keyuse_run(&keyuse);
        ram_flow_start();
        ex_branch_start();
        if (change) {
            ex_change(&pl.rng);
            len = EX_BRANCH / 2u;
        }
        changed_run = change;
        ex_njournal = 0;
        sp_input_from_machine(&prev_in, &m);
        pl.left = 0;
        ops = new_ops;
        for (fr = 1; fr <= len && done < frames && !m.cpu.halted; fr++, done++) {
            sp_frame_in cur;
            cur_frame = frame + fr;
            ex_input(&pl, &cur);
            log[fr - 1u] = cur;
            sp_input_apply(&m, &prev_in, &cur);
            alog.count = 0;
            sally_machine_run_frame(&m, run_step);
            if (fr % RAM_FLOW_FRAMES == 0)
                ram_flow(&m.bus);
            if (fr % EX_SAMPLE == 0 && !change) {
                double g = ex_gain() + (new_ops - ops > 4u ? 4.0 : (double)(new_ops - ops));
                ops = new_ops;
                ex_njournal = 0;
                if (g >= EX_GAIN && ex_keep(frame + fr, g) != 0)
                    return 1;
            }
        }
        if (m.cpu.halted && !change)
            ex_crash(line[3], round, index, &ex_pool[at], log, fr - 1u);
    }
    changed_run = 0;
    m.bus.trace = NULL;
    runs_to_db(&ex_db);
    snprintf(path, sizeof path, "%s/ex_%lu.db", line[3], index);
    if (sp_capdb_save(&ex_db, path) != 0)
        return 1;
    snprintf(path, sizeof path, "%s/ex_%lu.flow", line[3], index);
    if (ex_flow_file(path, 1) != 0)
        return 1;
    snprintf(path, sizeof path, "%s/ex%lu_%lu.st", line[3], round & 1u, index);
    if (ex_write_states(path) != 0)
        return 1;
    snprintf(path, sizeof path, "%s/ex_%lu.map", line[3], index);
    if (ex_map_file(path, 1) != 0)
        return 1;
    for (i = 1, frames = 0; i < ex_n; i++)
        if (ex_pool[i].frame > frames)
            frames = ex_pool[i].frame;
    printf("explored frames %lu states %u latest %lu new %.0f crashes %u\n", done, ex_n, frames, ex_new, ex_crashes);
    return 0;
}

/* A set of tasks, each one process, with a limit on the count at one time. */
typedef struct par_job {
    void (*fn)(void *ctx, unsigned i);
    void *ctx;
    unsigned n;
    SDL_AtomicInt next;
} par_job;

static int SDLCALL par_thread(void *p)
{
    par_job *j = (par_job *)p;
    for (;;) {
        int i = SDL_AddAtomicInt(&j->next, 1);
        if ((unsigned)i >= j->n)
            return 0;
        j->fn(j->ctx, (unsigned)i);
    }
}

static void par_run(void (*fn)(void *ctx, unsigned i), void *ctx, unsigned n)
{
    static par_job j;
    SDL_Thread *th[EX_TASKS];
    int cores = SDL_GetNumLogicalCPUCores();
    unsigned nt = cores > 5 ? (unsigned)cores - 4u : 1u, i; /* leaves 4 for the user */
    if (nt > EX_TASKS)
        nt = EX_TASKS;
    if (nt > n)
        nt = n;
    j.fn = fn;
    j.ctx = ctx;
    j.n = n;
    SDL_SetAtomicInt(&j.next, 0);
    for (i = 0; i < nt; i++)
        th[i] = SDL_CreateThread(par_thread, "task", &j);
    par_thread(&j); /* all tasks run, also if no thread starts */
    for (i = 0; i < nt; i++)
        if (th[i] != NULL)
            SDL_WaitThread(th[i], NULL);
}

/* ---- Static control flow in ROM ---------------------------------------- */

static uint16_t queue[65536];

static unsigned rom_flow(const sally_bus *b)
{
    unsigned head = 0, tail = 0, added = 0, a;
    for (a = 0; a < 65536u; a++)
        if (seen[a] && b->page_kind[a >> 8] == SALLY_PAGE_ROM && !xl_bank_page(a >> 8) && !cart_bank_page(a >> 8))
            queue[tail++] = (uint16_t)a;
    while (head != tail) {
        uint16_t pc = queue[head++];
        uint8_t op, lo, hi;
        uint16_t next[2];
        unsigned n = 0, i;
        if (peek(b, pc, &op) != 1)
            continue;
        if (!ends_flow(op))
            next[n++] = (uint16_t)(pc + op_len(op));
        if (is_branch(op) && peek(b, (uint16_t)(pc + 1), &lo) == 1)
            next[n++] = (uint16_t)(pc + 2 + (uint16_t)(int8_t)lo);
        if ((op == 0x4C || op == 0x20) && peek(b, (uint16_t)(pc + 1), &lo) == 1 &&
            peek(b, (uint16_t)(pc + 2), &hi) == 1)
            next[n++] = (uint16_t)(lo | (hi << 8));
        for (i = 0; i < n; i++) {
            uint8_t v;
            if (seen[next[i]] || peek(b, next[i], &v) != 1 || xl_bank_page(next[i] >> 8) ||
                cart_bank_page(next[i] >> 8))
                continue;
            seen[next[i]] = 2;
            opcode[next[i]] = v;
            queue[tail++] = next[i];
            added++;
        }
    }
    return added;
}

/* ROM scan: ROM bytes cannot change, so an instruction at each ROM address
 * is translated. Then no ROM entry can be missed, also an entry through a
 * jump table that neither the capture nor the static flow found. A data
 * byte translated as code has no effect, because the CPU never runs it. */
static unsigned rom_scan(const sally_bus *b)
{
    unsigned a, added = 0;
    for (a = 0; a < 65536u; a++) {
        uint8_t v;
        if (seen[a] || peek(b, (uint16_t)a, &v) != 1 || xl_bank_page(a >> 8) || cart_bank_page(a >> 8))
            continue;
        seen[a] = 3;
        opcode[a] = v;
        added++;
    }
    return added;
}

/* RAM scan: an instruction at each RAM address of the pages
 * that have captured code or XEX data, from the RAM at the end of the
 * attract run (code that the game moved is there). Pages 0 and 1 are not
 * scanned. The opcode guard of RAM code stops a translation whose opcode is
 * not the one in RAM, thus a wrong guess cannot give a wrong result. */
static uint8_t ram_snap[65536];

/* A page that can hold RAM code: a RAM page of the 800 map, or on the XL
 * each page that is not a cartridge or hardware register page. */
static int ram_page(const sally_bus *b, unsigned p)
{
    if (machine_xl)
        return !(p >= 0xD0u && p <= 0xD7u) && (b->page_kind[p] != SALLY_PAGE_ROM || xl_bank_page(p) ||
                                                (cart_sw && cart_bank_page(p)));
    return b->page_kind[p] == SALLY_PAGE_RAM || (cart_sw && cart_bank_page(p));
}

static unsigned ram_scan(const sally_bus *b)
{
    static uint8_t page[256];
    unsigned a, i, added = 0;
    for (a = 0; a < 65536u; a++)
        if (seen[a] == 1 && ram_page(b, a >> 8))
            page[a >> 8] = 1;
    for (i = 0; i < xex.nseg; i++)
        for (a = xex.seg[i].start; a <= xex.seg[i].end; a++)
            page[a >> 8] = 1;
    for (a = 0x200u; a < 65536u; a++) {
        if (!page[a >> 8] || seen[a] || !ram_page(b, a >> 8))
            continue;
        seen[a] = 4;
        opcode[a] = ram_snap[a];
        added++;
    }
    return added;
}

/* Adds the opcodes of the RAM flow to the translation. Call it after
 * write_capture_data: the capture data and the database hold only code that
 * ran (and the scans). Returns the count of new translations. */
static unsigned ram_flow_merge(const sally_bus *b)
{
    unsigned a, op, added = 0;
    for (a = 0; a < 65536u; a++) {
        unsigned known = seen[a] == 1;
        if (!ram_page(b, a >> 8))
            continue;
        for (op = 0; op < 32u; op++)
            known |= flow_op[a][op];
        for (op = 0; op < 32u && known; op++)
            flow_op[a][op] |= patch_op[a][op];
        for (op = 0; op < 256u; op++) {
            if (!((flow_op[a][op >> 3] >> (op & 7u)) & 1u))
                continue;
            if (!seen[a]) {
                seen[a] = 5;
                opcode[a] = (uint8_t)op;
            } else if (conflict[a] ? (opset[a][op >> 3] >> (op & 7u)) & 1u : opcode[a] == op) {
                continue; /* has a translation */
            } else {
                conflict[a] = 1;
            }
            opset[a][opcode[a] >> 3] |= (uint8_t)(1u << (opcode[a] & 7u));
            opset[a][op >> 3] |= (uint8_t)(1u << (op & 7u));
            added++;
        }
    }
    return added;
}

/* ---- Capture data (DR-03) -------------------------------------------------- */

/* An address with a translation: one opcode, or variants (FR-49). */
static int usable(unsigned a)
{
    return seen[a] != 0;
}

/* An address with one known opcode (the block data and the flow need it). */
static int single(unsigned a)
{
    return seen[a] && !conflict[a];
}


static unsigned long nblocks, ncode_writes, nindirect;

/* TC-13 run-time code statistics, from the capture runs (seen == 1). An
 * instruction counts as RAM code if its page was RAM at the end of the
 * capture. "Not in the image": the bytes at the first execution in a run
 * were not in the image (not_image). "Written after execution": a CPU
 * write to one of its bytes after the same run executed it (run_written),
 * also a write of the same value. Only the runs of this
 * port count for these two, not the capture database. The XEX loader does not count, because the tool loads the
 * segments directly (FR-33). */
static unsigned long tc13_all, tc13_ram, tc13_written, tc13_not_image;
static unsigned long long tc13_exec_all, tc13_exec_ram;

static void tc13_count(const sally_bus *b)
{
    unsigned a, j;
    tc13_all = tc13_ram = tc13_written = tc13_not_image = 0;
    tc13_exec_all = tc13_exec_ram = 0;
    for (a = 0; a < 65536u; a++) {
        if (seen[a] != 1)
            continue;
        tc13_all++;
        tc13_exec_all += exec_count[a];
        if (b->page_kind[a >> 8] == SALLY_PAGE_ROM)
            continue;
        tc13_ram++;
        tc13_exec_ram += exec_count[a];
        tc13_not_image += not_image[a];
        for (j = 0; j < op_len(opcode[a]); j++)
            if (run_written[(a + j) & 0xFFFFu]) {
                tc13_written++;
                break;
            }
    }
}

static double pct(unsigned long long part, unsigned long long all)
{
    return all ? 100.0 * (double)part / (double)all : 0.0;
}

/* Blocks: a block starts at an address that a non-sequential transfer
 * reached, or that has no captured instruction directly before it. It ends
 * after a control transfer, before such a start, or at 64 instructions. */
static int write_capture_data(const char *path)
{
    FILE *o = fopen(path, "w");
    unsigned a;
    nblocks = ncode_writes = nindirect = 0;
    if (o == NULL) {
        fprintf(stderr, "sallyport: cannot write %s\n", path);
        return -1;
    }
    fprintf(o, "# SallyPort capture data (DR-03), image sha256 %s\n", image_sha);
    fprintf(o, "# block <start> <bank key> <instructions> <bytes> <code bytes> <fnv32> <count> <first frame> <source>\n");
    for (a = 0; a < 65536u; a++) {
        unsigned pc = a, ninst = 0, nbytes = 0, j;
        uint32_t h = 0x811C9DC5u;
        char hex[3 * BLOCK_MAX * 3 + 1];
        size_t hl = 0;
        int starts;
        if (!seen[a] || conflict[a])
            continue;
        /* A start, unless a captured instruction directly before it falls
         * into it and no non-sequential transfer reached it. */
        starts = entered[a];
        if (!starts) {
            unsigned q;
            starts = 1;
            for (q = 1; q <= 3 && q <= a; q++)
                if (single(a - q) && op_len(opcode[a - q]) == q && !ends_flow(opcode[a - q]) &&
                    !is_branch(opcode[a - q]) && opcode[a - q] != 0x20)
                    starts = 0;
        }
        if (!starts)
            continue;
        for (;;) {
            uint8_t op = opcode[pc];
            unsigned len = op_len(op);
            for (j = 0; j < len && hl + 3 < sizeof hex; j++) {
                uint8_t v = 0;
                peek(&m.bus, (uint16_t)(pc + j), &v);
                if (j == 0)
                    v = op;
                h = (h ^ v) * 0x01000193u;
                hl += (size_t)snprintf(hex + hl, sizeof hex - hl, "%02X", v);
            }
            ninst++;
            nbytes += len;
            if (ends_flow(op) || is_branch(op) || op == 0x20 || ninst == BLOCK_MAX)
                break;
            pc = (pc + len) & 0xFFFFu;
            if (!seen[pc] || conflict[pc] || entered[pc])
                break;
        }
        fprintf(o, "block %04X 0 %u %u %s %08X %u %u %s\n", a, ninst, nbytes, hex, (unsigned)h, exec_count[a],
                first_frame[a] ? first_frame[a] - 1u : 0u,
                seen[a] == 1 ? "run" : seen[a] == 2 ? "rom-flow" : seen[a] == 3 ? "rom-scan" : "ram-scan");
        nblocks++;
    }
    for (a = 0; a < 65536u; a++)
        if (code_written[a]) {
            fprintf(o, "code-write %04X\n", a);
            ncode_writes++;
        }
    for (a = 0; a < 65536u; a++)
        if (indirect[a]) {
            fprintf(o, "indirect %04X%s%s%s%s\n", a, (indirect[a] & IND_RTS) ? " rts" : "",
                    (indirect[a] & IND_RTI) ? " rti" : "", (indirect[a] & IND_JMPI) ? " jmp-ind" : "",
                    (indirect[a] & IND_INT) ? " interrupt" : "");
            nindirect++;
        }
    return fclose(o) == 0 ? 0 : -1;
}

/* ---- C generator --------------------------------------------------------- */

static void emit_bytes(FILE *o, const char *name, const uint8_t *d, size_t n)
{
    size_t i;
    fprintf(o, "const uint8_t %s[%zu] = {", name, n);
    for (i = 0; i < n; i++)
        fprintf(o, "%s0x%02X,", (i % 16u) ? "" : "\n    ", d[i]);
    fprintf(o, "\n};\n\n");
}

/* One C function for each 256-byte page of code. A switch on the PC enters
 * the translation of each captured instruction. After each instruction,
 * SP_GEN_STOP goes back to the dispatcher (AR-03, FR-44). A transfer to an
 * address in the same page goes on with no host call. */
/* A XEX trap address: the code there goes back to the dispatcher when the
 * trap applies, and no goto or fall-through gets to it directly. */
static int is_trap(unsigned a)
{
    return (is_xex && (a == SP_XEX_TRAP_BOOT || a == SP_XEX_TRAP_INIT)) || (is_atr && a == SP_SIOV);
}

/* The page switch case of a trap address: back to the dispatcher when the
 * trap applies. */
static void emit_trap_case(FILE *o, unsigned a)
{
    if (is_atr)
        fprintf(o, "        case 0x%04X: if (sp_sio_at(&sp_sio_state, b, 0x%04X)) return 0; goto L_%04X;\n", a, a, a);
    else
        fprintf(o, "        case 0x%04X: if (sp_xex_at(&sp_xex_state, 0x%04X)) return 0; goto L_%04X;\n", a, a, a);
}

/* Code variants (FR-49): a RAM address that had more than one opcode in the
 * captures. A switch on the opcode in memory selects the translation. An
 * opcode that the captures did not find gives the missed-code stop, as the
 * RAM guard does. As for the guard, the compare is before the opcode fetch
 * and has no bus cycle. After each variant, the page switch selects the
 * next instruction. Returns the count of variants. */
static unsigned long nvariants; /* translations at variant addresses */

/* A game can write an RTS over an instruction to end a routine early, call
 * it, and then put the instruction back. The address can come from a table,
 * so neither the capture nor the RAM flow finds all of these places. Each
 * page of RAM code has one translation of RTS, and a RAM instruction whose
 * guard finds an RTS in RAM goes there. */
#define OP_RTS 0x60u
static int page_rts; /* 1: the page that emit_page writes uses L_RTS */

static void emit_guard_miss(FILE *o, unsigned a)
{
    fprintf(o, "{ if (SP_RAM(0x%04X) == 0x60) goto L_RTS; return -1; }\n", a);
    page_rts = 1;
}

static unsigned emit_variants(FILE *o, unsigned p, unsigned a)
{
    unsigned op, n = 0;
    fprintf(o, "    L_%04X: /* variants */\n", a);
    if (xl_bank_page(p) || cart_bank_page(p))
        fprintf(o, "        if (!SP_IS_RAM(0x%02X)) return 0;\n", p);
    else
        fprintf(o, "        if (!SP_IS_RAM(0x%02X)) return -1;\n", p);
    fprintf(o, "        switch (SP_RAM(0x%04X)) {\n", a);
    for (op = 0; op < 256u; op++) {
        if (!((opset[a][op >> 3] >> (op & 7u)) & 1u))
            continue;
        fprintf(o, "        case 0x%02X: /* %s */\n", op, sally_cpu_mnemonic((uint8_t)op));
        fprintf(o, "            SP_C_OPCODE;\n");
        fprintf(o, "            { %s; }\n            if (SP_GEN_STOP) return 0;\n            continue;\n",
                sally_cpu_microops((uint8_t)op));
        n++;
    }
    fprintf(o, "        default: ");
    if ((opset[a][OP_RTS >> 3] >> (OP_RTS & 7u)) & 1u)
        fprintf(o, "return -1;\n");
    else
        emit_guard_miss(o, a);
    fprintf(o, "        }\n");
    nvariants += n;
    return n;
}

static unsigned emit_page(FILE *o, const sally_bus *b, unsigned p)
{
    unsigned a, count = 0;
    int rom = b->page_kind[p] == SALLY_PAGE_ROM && !xl_bank_page(p) && !cart_bank_page(p);
    page_rts = 0;
    fprintf(o, "static int pg_%02X(sally_machine *m, sally_cpu *c, sally_bus *b, uint64_t f0)\n{\n", p);
    fprintf(o, "    for (;;) {\n        switch (c->pc) {\n");
    for (a = p << 8; a < ((p + 1u) << 8); a++) {
        if (!usable(a))
            continue;
        if (is_trap(a))
            emit_trap_case(o, a);
        else
            fprintf(o, "        case 0x%04X: goto L_%04X;\n", a, a);
    }
    fprintf(o, "        default: return (c->pc >> 8) == 0x%02Xu ? -1 : 0;\n        }\n", p);
    for (a = p << 8; a < ((p + 1u) << 8); a++) {
        uint8_t op = opcode[a];
        unsigned next = a + op_len(op);
        if (!usable(a))
            continue;
        count++;
        if (conflict[a] && !rom) {
            count += emit_variants(o, p, a) - 1u;
            continue;
        }
        fprintf(o, "    L_%04X: /* %s */\n", a, sally_cpu_mnemonic(op));
        /* The RAM guard compares before the opcode fetch, with no bus cycle.
         * Thus a missed-code stop leaves the machine at the instruction
         * boundary, where the report snapshot must be (FR-47). Only the CPU
         * writes RAM, so the byte is the same at the fetch cycle. */
        if (!rom && (xl_bank_page(p) || cart_bank_page(p)))
            /* XL bank page or XEGS page in ROM mode: back to the
             * dispatcher, which runs the ROM side (pgR_ or pgK_). */
            fprintf(o, "        if (!SP_IS_RAM(0x%02X)) return 0;\n", p);
        else if (!rom)
            fprintf(o, "        if (!SP_IS_RAM(0x%02X)) return -1;\n", p);
        if (!rom) {
            fprintf(o, "        if (SP_RAM(0x%04X) != 0x%02X) ", a, op);
            if (op == OP_RTS)
                fprintf(o, "return -1;\n");
            else
                emit_guard_miss(o, a);
        }
        fprintf(o, "        SP_C_OPCODE;\n");
        fprintf(o, "        { %s; }\n        if (SP_GEN_STOP) return 0;\n", sally_cpu_microops(op));
        if (op == 0x4C && rom) {
            uint8_t lo = 0, hi = 0;
            unsigned t;
            int in_rom = peek(b, (uint16_t)(a + 1), &lo) == 1 && peek(b, (uint16_t)(a + 2), &hi) == 1;
            t = (unsigned)lo | ((unsigned)hi << 8);
            if (in_rom && (t >> 8) == p && usable(t) && !is_trap(t)) {
                fprintf(o, "        goto L_%04X;\n", t);
                continue;
            }
        }
        if (ends_flow(op) || is_branch(op) || op == 0x20 || (next >> 8) != p || !usable(next) || is_trap(next)) {
            fprintf(o, "        continue;\n");
            continue;
        }
        {
            unsigned q = a + 1;
            while (q < next && !usable(q))
                q++;
            if (q != next)
                fprintf(o, "        goto L_%04X;\n", next);
        }
    }
    if (page_rts)
        fprintf(o, "    L_RTS: /* an RTS that the game wrote over an instruction */\n        SP_C_OPCODE;\n"
                   "        { %s; }\n        if (SP_GEN_STOP) return 0;\n        continue;\n",
                sally_cpu_microops((uint8_t)OP_RTS));
    fprintf(o, "    }\n}\n\n");
    return count;
}

/* The ROM side of an XL bank page: an instruction at each address, from
 * the OS image (ROM bytes cannot change, as in rom_scan). Each instruction
 * first checks that the page is ROM: a port B write can change the map, and
 * then the dispatcher runs the RAM side (pg_). */
static unsigned emit_rom_side(FILE *o, const char *fname, unsigned p, const uint8_t *src, int bank);

static unsigned emit_xl_rom_page(FILE *o, unsigned p)
{
    char fname[16];
    size_t off = (p >= 0x50u && p <= 0x57u) ? 0x1000u + ((p - 0x50u) << 8) : (p << 8) - 0xC000u;
    snprintf(fname, sizeof fname, "pgR_%02X", p);
    return emit_rom_side(o, fname, p, &os_img[off], -1);
}

/* The ROM side of an XEGS page: one function for each bank of $8000-$9FFF
 * (pgKbb_pp), and one for the fixed bank at $A000-$BFFF of a switchable
 * cartridge. Each instruction first checks the page kind and the bank: a
 * bank select or a disable goes back to the dispatcher. */
static unsigned emit_cart_bank_page(FILE *o, unsigned p, unsigned bank)
{
    char fname[16];
    size_t off = p < 0xA0u ? (size_t)bank * 8192u + ((p - 0x80u) << 8) : cart.len - 8192u + ((p - 0xA0u) << 8);
    snprintf(fname, sizeof fname, "pgK%02X_%02X", bank, p);
    return emit_rom_side(o, fname, p, &cart.data[off], p < 0xA0u ? (int)bank : -1);
}

/* The ROM side of a page from the 256 bytes src: an instruction at each
 * address (ROM bytes cannot change, as in rom_scan). Each instruction goes
 * back to the dispatcher if the page is not ROM, or (bank >= 0) if the
 * XEGS bank is not bank. */
static unsigned emit_rom_side(FILE *o, const char *fname, unsigned p, const uint8_t *src, int bank)
{
    unsigned a, count = 0;
    fprintf(o, "static int %s(sally_machine *m, sally_cpu *c, sally_bus *b, uint64_t f0)\n{\n", fname);
    fprintf(o, "    for (;;) {\n        switch (c->pc) {\n");
    for (a = p << 8; a < ((p + 1u) << 8); a++) {
        if (is_trap(a))
            emit_trap_case(o, a);
        else
            fprintf(o, "        case 0x%04X: goto L_%04X;\n", a, a);
    }
    fprintf(o, "        default: return 0;\n        }\n");
    for (a = p << 8; a < ((p + 1u) << 8); a++) {
        uint8_t op = src[a & 0xFFu];
        unsigned len = op_len(op), next = a + len;
        count++;
        fprintf(o, "    L_%04X: /* %s */\n", a, sally_cpu_mnemonic(op));
        if (bank >= 0)
            fprintf(o, "        if (b->page_kind[0x%02X] != SALLY_PAGE_ROM || b->cart_bank != %du) return 0;\n", p, bank);
        else
            fprintf(o, "        if (b->page_kind[0x%02X] != SALLY_PAGE_ROM) return 0;\n", p);
        fprintf(o, "        SP_C_OPCODE;\n");
        fprintf(o, "        { %s; }\n        if (SP_GEN_STOP) return 0;\n", sally_cpu_microops(op));
        if (op == 0x4C && ((a + 2u) >> 8) == p) {
            unsigned tg = (unsigned)src[(a + 1u) & 0xFFu] | ((unsigned)src[(a + 2u) & 0xFFu] << 8);
            if ((tg >> 8) == p && !is_trap(tg)) {
                fprintf(o, "        goto L_%04X;\n", tg);
                continue;
            }
        }
        if (ends_flow(op) || is_branch(op) || op == 0x20 || (next >> 8) != p || is_trap(next)) {
            fprintf(o, "        continue;\n");
            continue;
        }
        if (len > 1u)
            fprintf(o, "        goto L_%04X;\n", next);
    }
    fprintf(o, "    }\n}\n\n");
    return count;
}

static unsigned translated;

static int generate(const char *path, int pal)
{
    FILE *o = fopen(path, "w");
    unsigned p, a;
    unsigned char page_used[256] = {0};
    translated = 0;
    nvariants = 0;
    if (o == NULL) {
        fprintf(stderr, "sallyport: cannot write %s\n", path);
        return -1;
    }
    for (a = 0; a < 65536u; a++)
        if (usable(a))
            page_used[a >> 8] = 1;
    fprintf(o, "/* Generated by sallyport port. Translated 6502 code and the images as\n"
               " * data. This file contains a translation of a game image and is for the\n"
               " * owner of that image only. Do not edit. */\n"
               "#include \"sp_gen.h\"\n#include \"cpu_ops.h\"\n#include \"sp_xex.h\"\n#include \"sp_sio.h\"\n\n"
               "#if defined(__clang__)\n#pragma clang diagnostic ignored \"-Wunused-label\"\n#endif\n\n"
               "/* Back to the dispatcher at a frame end, an interrupt, a WSYNC repoll\n"
               " * or a KIL: the same instruction boundary as the interpreter. */\n"
               "#define SP_GEN_STOP (c->nmi_pend | c->irq_pend | c->halted | \\\n"
               "    (b->repoll_at != SALLY_NEVER) | (m->gtia.frames != f0))\n\n");
    /* The RAM guard: the page is RAM, and the opcode in RAM. On the 130XE
     * the CPU window can be the extended bank (FR-25c). */
    if (machine_xe)
        fprintf(o, "#define SP_IS_RAM(p) SALLY_PAGE_IS_RAM(b->page_kind[p])\n"
                   "#define SP_RAM(a) sally_bus_ram_byte(b, (a))\n\n");
    else
        fprintf(o, "#define SP_IS_RAM(p) (b->page_kind[p] == SALLY_PAGE_RAM)\n#define SP_RAM(a) (b->ram[a])\n\n");
    emit_bytes(o, "sp_gen_os", os_img, os_len);
    fprintf(o, "const size_t sp_gen_os_len = %zu;\nconst int sp_gen_xl = %d;\nconst int sp_gen_os_altirra = %d;\n\n",
            os_len, machine_xl, strcmp(os_sha, os_pinned_sha()) == 0);
    if (is_xex) {
        static const uint8_t none[1] = {0};
        unsigned i;
        emit_bytes(o, "sp_gen_cart", none, 1);
        fprintf(o, "const size_t sp_gen_cart_len = 0;\n");
        emit_bytes(o, "sp_gen_xex", img_buf, img_len);
        fprintf(o, "const sp_xex_seg sp_gen_xex_seg[%u] = {\n", xex.nseg);
        for (i = 0; i < xex.nseg; i++)
            fprintf(o, "    {0x%04X, 0x%04X, %lu},\n", xseg[i].start, xseg[i].end, (unsigned long)xseg[i].offset);
        fprintf(o, "};\nconst unsigned sp_gen_xex_nseg = %u;\n", xex.nseg);
    } else {
        static const uint8_t none[1] = {0};
        emit_bytes(o, "sp_gen_cart", cart.data, cart.len);
        fprintf(o, "const size_t sp_gen_cart_len = %zu;\n", cart.len);
        emit_bytes(o, "sp_gen_xex", none, 1);
        fprintf(o, "const sp_xex_seg sp_gen_xex_seg[1] = {{0, 0, 0}};\nconst unsigned sp_gen_xex_nseg = 0;\n");
    }
    fprintf(o, "const unsigned sp_gen_cart_type = %uu;\nconst int sp_gen_xe = %d;\n", is_xex || is_atr ? 0u : cart_xegs,
            machine_xe);
    if (is_atr) {
        emit_bytes(o, "sp_gen_disk", img_buf, img_len);
        fprintf(o, "const size_t sp_gen_disk_len = %zu;\n", img_len);
    } else {
        static const uint8_t none[1] = {0};
        emit_bytes(o, "sp_gen_disk", none, 1);
        fprintf(o, "const size_t sp_gen_disk_len = 0;\n");
    }
    fprintf(o, "const int sp_gen_pal = %d;\n", pal);
    fprintf(o, "const char sp_gen_image_sha256[65] = \"%s\";\n\n", image_sha);
    for (p = 0; p < 256u; p++) {
        if (page_used[p])
            translated += emit_page(o, &m.bus, p);
        if (xl_bank_page(p))
            translated += emit_xl_rom_page(o, p);
        if (cart_bank_page(p)) {
            unsigned k, nb = p < 0xA0u ? (unsigned)(cart.len / 8192u) : 1u;
            for (k = 0; k < nb; k++)
                translated += emit_cart_bank_page(o, p, k);
            if (p < 0xA0u) {
                fprintf(o, "static int (*const pgK_%02X[%u])(sally_machine *, sally_cpu *, sally_bus *, uint64_t) = {", p,
                        nb);
                for (k = 0; k < nb; k++)
                    fprintf(o, "%spgK%02X_%02X", k ? ", " : "", k, p);
                fprintf(o, "};\n\n");
            }
        }
    }
    fprintf(o, "const unsigned sp_gen_instructions = %u;\n\n", translated);
    fprintf(o, "int sp_gen_run_frame(sally_machine *m)\n{\n"
               "    sally_cpu *c = &m->cpu;\n    sally_bus *b = &m->bus;\n"
               "    uint64_t f0 = m->gtia.frames;\n    int r;\n"
               "    while (m->gtia.frames == f0) {\n"
               "        if (c->halted) {\n            sally_bus_idle(b);\n            continue;\n        }\n"
               "        SP_REPOLL;\n"
               "        if (c->nmi_pend) {\n            c->nmi_pend = 0;\n            c->irq_pend = 0;\n"
               "            SP_INTERRUPT(SP_VEC_NMI);\n            continue;\n        }\n"
               "        if (c->irq_pend) {\n            c->irq_pend = 0;\n"
               "            SP_INTERRUPT(SP_VEC_IRQ);\n            continue;\n        }\n");
    if (is_xex)
        fprintf(o, "        if (sp_xex_at(&sp_xex_state, c->pc)) {\n            sp_xex_trap(&sp_xex_state, c, b);\n"
                   "            continue;\n        }\n");
    if (is_atr)
        /* The SIO service (FR-31), then an RTS at SIOV: the same steps as
         * run_step with sally_cpu_step_as in the port tool. */
        fprintf(o, "        if (sp_sio_at(&sp_sio_state, b, c->pc)) {\n            sp_sio_service(&sp_sio_state, c, b);\n"
                   "            SP_C_OPCODE;\n            c->op = 0x60;\n            { %s; }\n            continue;\n"
                   "        }\n",
                sally_cpu_microops(0x60));
    fprintf(o, "        switch (c->pc >> 8) {\n");
    for (p = 0; p < 256u; p++) {
        char rom_side[32];
        if (cart_bank_page(p)) {
            if (p < 0xA0u)
                snprintf(rom_side, sizeof rom_side, "pgK_%02X[b->cart_bank]", p);
            else
                snprintf(rom_side, sizeof rom_side, "pgK00_%02X", p);
            if (page_used[p])
                fprintf(o, "        case 0x%02X: r = b->page_kind[0x%02X] == SALLY_PAGE_ROM ? %s(m, c, b, f0) "
                           ": pg_%02X(m, c, b, f0); break;\n", p, p, rom_side, p);
            else
                fprintf(o, "        case 0x%02X: r = b->page_kind[0x%02X] == SALLY_PAGE_ROM ? %s(m, c, b, f0) : -1; "
                           "break;\n", p, p, rom_side);
        } else if (xl_bank_page(p) && page_used[p])
            fprintf(o, "        case 0x%02X: r = b->page_kind[0x%02X] == SALLY_PAGE_ROM ? pgR_%02X(m, c, b, f0) "
                       ": pg_%02X(m, c, b, f0); break;\n", p, p, p, p);
        else if (xl_bank_page(p))
            fprintf(o, "        case 0x%02X: r = b->page_kind[0x%02X] == SALLY_PAGE_ROM ? pgR_%02X(m, c, b, f0) : -1; "
                       "break;\n", p, p, p);
        else if (page_used[p])
            fprintf(o, "        case 0x%02X: r = pg_%02X(m, c, b, f0); break;\n", p, p);
    }
    fprintf(o, "        default: r = -1; break;\n        }\n"
               "        if (r != 0) {\n            c->op = sally_bus_peek(b, c->pc);\n            return -1;\n        }\n"
               "    }\n    sally_pokey_sync(&m->pokey);\n    return 0;\n}\n");
    if (fclose(o) != 0)
        return -1;
    printf("translated %u instructions\n", translated);
    return 0;
}

/* ---- Compile --------------------------------------------------------------- */

static void rsp_arg(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++)
        fputc(*s == '\\' ? '/' : *s, f);
    fputs("\"\n", f);
}

/* Runs a command line. On Windows, cmd.exe removes the first and the last
 * quote of the line, so the line gets one more pair. */
static FILE *open_cmd(const char *line, char *buf, size_t cap)
{
#ifdef _WIN32
    snprintf(buf, cap, "\"%s\"", line);
#else
    snprintf(buf, cap, "%s", line);
#endif
    return SP_POPEN(buf, "r");
}

static int run_cmd(const char *line)
{
    char buf[4096], out[512];
    FILE *p = open_cmd(line, buf, sizeof buf);
    if (p == NULL)
        return -1;
    while (fgets(out, sizeof out, p) != NULL)
        fputs(out, stdout);
    return SP_PCLOSE(p);
}

/* The OS of a desktop output (decision 30 added macOS). */
typedef enum desk_os { OS_WINDOWS, OS_LINUX, OS_MACOS } desk_os;

static const struct desk_def {
    const char *name, *label, *triple, *arch, *arch_json, *exe;
} desk[] = {{"windows", "Windows", "x86_64-windows-gnu", "x86-64", "x86_64", ".exe"},
            {"linux", "Linux", "x86_64-linux-gnu.2.28", "x86-64", "x86_64", ""},
            {"macos", "macOS", "aarch64-macos.11.0", "arm64", "arm64", ""}};

#if defined(_WIN32)
#define HOST_OS OS_WINDOWS
#elif defined(__APPLE__)
#define HOST_OS OS_MACOS
#else
#define HOST_OS OS_LINUX
#endif

/* The entry of desk for a --target name, or -1. */
static int desk_find(const char *name)
{
    int i;
    for (i = 0; i < (int)(sizeof desk / sizeof desk[0]); i++)
        if (strcmp(name, desk[i].name) == 0)
            return i;
    return -1;
}

/* libsally from source for a cross-target output (FR-04): the library of
 * the tool build is for the host. The interpreter is not in this list. */
static const char *const cross_core_src[] = {"sally_version.c", "bus.c", "pia.c",     "antic.c", "gtia.c",
                                             "reglog.c",        "pokey.c", "machine.c", "state.c", NULL};

static int compile(const char *gen_c, const char *out_exe, const char *rsp_path, desk_os os)
{
    int cross = os != HOST_OS;
    static const char *const win_libs[] = {"-lsetupapi", "-lwinmm", "-limm32", "-lversion", "-lole32",
                                           "-loleaut32", "-lgdi32", "-luser32", "-lshell32", "-luuid",
                                           "-ladvapi32", "-lcfgmgr32", NULL};
    static const char *const linux_libs[] = {"-lm", "-lpthread", "-ldl", NULL};
    /* The frameworks of libSDL3.a (sdl3.pc of the SDL3 build). */
    static const char *const mac_libs[] = {
        "-framework CoreMedia", "-framework CoreVideo", "-framework Cocoa", "-framework UniformTypeIdentifiers",
        "-framework IOKit", "-framework ForceFeedback", "-framework Carbon", "-framework CoreAudio",
        "-framework AudioToolbox", "-framework AVFoundation", "-framework Foundation", "-framework GameController",
        "-framework Metal", "-framework QuartzCore", "-framework CoreHaptics", "-lobjc", NULL};
    const char *const *libs = os == OS_WINDOWS ? win_libs : os == OS_LINUX ? linux_libs : mac_libs;
    const char *inputs[] = {SP_LIBSALLY, cross ? SP_SDL3_LIB_OTHER : SP_SDL3_LIB};
    char line[2048];
    FILE *f;
    unsigned i;
    int rc;
    /* AR-07, OPR-06, TC-14: the interpreter never goes on an output link line. */
    for (i = 0; i < 2; i++) {
        if (strstr(inputs[i], "cpu_interp") != NULL || strstr(inputs[i], "sally_interp") != NULL) {
            fprintf(stderr, "sallyport: the interpreter is on the output link line (%s)\n", inputs[i]);
            return -1;
        }
    }
    if (cross) {
        FILE *t = fopen(inputs[1], "rb");
        if (t == NULL) {
            fprintf(stderr, "sallyport: no SDL3 static library for the %s target at %s (FR-04). Build SDL3 for that "
                            "target with zig cc first.\n", desk[os].label, inputs[1]);
            return -1;
        }
        fclose(t);
    }
    f = fopen(rsp_path, "w");
    if (f == NULL)
        return -1;
    fprintf(f, "-target\n%s\n-O2\n-std=c17\n", desk[os].triple);
    if (cross) {
        fprintf(f, "-DSALLY_VERSION_STRING=\\\"%s\\\"\n", SP_SALLY_VERSION);
        for (i = 0; cross_core_src[i]; i++) {
            snprintf(line, sizeof line, "%s/core/%s", SP_SRC_DIR, cross_core_src[i]);
            rsp_arg(f, line);
        }
    }
    rsp_arg(f, "-I" SP_SRC_DIR "/core");
    rsp_arg(f, "-I" SP_SRC_DIR "/runtime");
    rsp_arg(f, "-I" SP_SRC_DIR "/media");
    rsp_arg(f, "-I" SP_SRC_DIR "/platform");
    rsp_arg(f, "-I" SP_SDL3_INC);
    rsp_arg(f, gen_c);
    rsp_arg(f, SP_SRC_DIR "/runtime/sp_runtime.c");
    rsp_arg(f, SP_SRC_DIR "/runtime/sp_xex.c");
    rsp_arg(f, SP_SRC_DIR "/runtime/sp_sio.c");
    rsp_arg(f, SP_SRC_DIR "/media/atr.c");
    rsp_arg(f, SP_SRC_DIR "/media/report.c");
    rsp_arg(f, SP_SRC_DIR "/media/rec.c");
    rsp_arg(f, SP_SRC_DIR "/runtime/sp_input.c");
    rsp_arg(f, SP_SRC_DIR "/platform/sp_sdl.c");
    rsp_arg(f, SP_SRC_DIR "/platform/sp_audio.c");
    rsp_arg(f, SP_SRC_DIR "/platform/sp_touch.c");
    for (i = cross ? 1u : 0u; i < 2; i++)
        rsp_arg(f, inputs[i]);
#ifdef SP_MACOS_SDK
    if (os == OS_MACOS) { /* zig has libSystem, but not the Apple frameworks */
        rsp_arg(f, "-F" SP_MACOS_SDK "/System/Library/Frameworks");
        rsp_arg(f, "-L" SP_MACOS_SDK "/usr/lib");
    }
#endif
    for (i = 0; libs[i]; i++)
        fprintf(f, "%s\n", libs[i]);
    if (os == OS_WINDOWS)
        fputs("-Wl,--subsystem,windows\n", f);
    else
        fputs("-s\n", f); /* no debug data in the file (Windows puts it in a .pdb) */
    fputs("-o\n", f);
    rsp_arg(f, out_exe);
    fclose(f);
    snprintf(line, sizeof line, "\"%s\" cc @\"%s\"", SP_ZIG_EXE, rsp_path);
    printf("compiling with zig cc\n");
    fflush(stdout);
    rc = run_cmd(line);
    if (rc != 0) {
        fprintf(stderr, "sallyport: zig cc failed (%d)\n", rc);
        return -1;
    }
    return 0;
}

/* ---- Runs and co-simulation ---------------------------------------------- */

typedef struct run {
    char name[48];
    char rec_path[PATH_CAP]; /* empty: no input (attract mode) */
    int capture;
    int resume;              /* 1: starts from the snapshot of the missed-code report (FR-48) */
    uint64_t all, audio;     /* development emulator */
    uint64_t n_all, n_audio; /* executable */
    char result[160];        /* "same", "different", "missed code at ...", "not run" */
    uint64_t d_all, d_audio; /* Android device (TC-33) */
    char d_result[160];      /* as result; empty: not run */
} run;

static run runs[MAX_RUNS];
static unsigned nruns;
static sally_rec rec_buf;

static int add_run(const char *name, const char *rec_path, int capture)
{
    if (nruns == MAX_RUNS)
        return -1;
    snprintf(runs[nruns].name, sizeof runs[nruns].name, "%s", name);
    snprintf(runs[nruns].rec_path, sizeof runs[nruns].rec_path, "%s", rec_path ? rec_path : "");
    runs[nruns].capture = capture;
    runs[nruns].resume = 0;
    snprintf(runs[nruns].result, sizeof runs[nruns].result, "not run");
    nruns++;
    return 0;
}

static int verify_run(const char *exe, run *r, unsigned long frames)
{
    char line[4 * PATH_CAP], buf[4 * PATH_CAP + 8], out[512];
    FILE *p;
    int got = 0;
    char res[PATH_CAP + 16] = "";
    if (r->resume)
        snprintf(res, sizeof res, " --resume \"%s\"", resume_path);
    if (r->rec_path[0])
        snprintf(line, sizeof line, "\"%s\" --verify --frames %lu%s --rec \"%s\"", exe, frames, res, r->rec_path);
    else
        snprintf(line, sizeof line, "\"%s\" --verify --frames %lu%s", exe, frames, res);
    p = open_cmd(line, buf, sizeof buf);
    if (p == NULL)
        return -1;
    while (fgets(out, sizeof out, p) != NULL) {
        unsigned long fr;
        unsigned long long a, au;
        char *nl = strchr(out, '\n');
        if (nl)
            *nl = 0;
        if (sscanf(out, "frames %lu all_hash %llx audio_hash %llx", &fr, &a, &au) == 3) {
            r->n_all = a;
            r->n_audio = au;
            got = 1;
        } else if (strncmp(out, "missed code", 11) == 0) {
            snprintf(r->result, sizeof r->result, "%.150s", out);
            got = 2;
        }
    }
    SP_PCLOSE(p);
    if (got == 1)
        snprintf(r->result, sizeof r->result, "%s",
                 (r->n_all == r->all && r->n_audio == r->audio) ? "same" : "different");
    else if (got == 0)
        snprintf(r->result, sizeof r->result, "no result from the executable");
    return 0;
}

/* ---- Report (FR-03) ------------------------------------------------------- */

typedef struct report_info {
    const char *image_path, *out, *target, *os_path;
    int pal, os_override, touch_keyboard, verified, cross;
    unsigned long frames, rom_seen, ram_seen, rom_flow_added, rom_scan_added, ram_scan_added, ram_flow_added, conflicts;
    const char *db_path;
    unsigned long db_before, db_after, db_merges;
    const char *key_text;
    int keys_on;
} report_info;

static unsigned capture_runs(void)
{
    unsigned i, n = 0;
    for (i = 0; i < nruns; i++)
        n += runs[i].capture != 0;
    return n;
}

static void json_str(FILE *o, const char *s)
{
    fputc('"', o);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            fputc('\\', o);
        if ((unsigned char)*s < 0x20)
            continue;
        fputc(*s, o);
    }
    fputc('"', o);
}

static int write_report(const report_info *ri, const char *txt_path, const char *json_path, int cosim_ok,
                        int device_ok)
{
    FILE *t = fopen(txt_path, "w"), *j = fopen(json_path, "w");
    unsigned i;
    if (t == NULL || j == NULL) {
        if (t)
            fclose(t);
        if (j)
            fclose(j);
        return -1;
    }
    fprintf(t, "SallyPort port report\n\n");
    fprintf(t, "Notice: the executable contains a translation of a game image. It is for the owner of that image only.\n\n");
    fprintf(t, "image            %s\n", ri->image_path);
    fprintf(t, "image sha256     %s\n", image_sha);
    if (is_xex)
        fprintf(t, "format           XEX file, %u segments, direct load at the OS disk boot (FR-33)\n", xex.nseg);
    else if (is_atr)
        fprintf(t, "format           ATR disk, %u sectors of %u bytes, OS boot with the SIO service (FR-13a, FR-31)\n",
                atr.sectors, atr.sector_size);
    else
        fprintf(t, "format           %s, %s %uK cartridge\n", cart.had_header ? "CART file" : "raw dump",
                cart_xegs ? (cart_sw ? "switchable XEGS" : "XEGS") : "standard", (unsigned)(cart.len / 1024u));
    fprintf(t, "machine          %s, %s (%s)\n",
            machine_xe ? "Atari 130XE, 128K" : machine_xl ? "Atari XL/XE, 64K" : "Atari 800, 48K",
            ri->pal ? "PAL" : "NTSC", machine_why);
    fprintf(t, "OS               %s, sha256 %s%s\n", ri->os_override ? ri->os_path : os_pinned_name(), os_sha,
            ri->os_override ? " (override)" : "");
    fprintf(t, "BASIC            off\n");
    fprintf(t, "target           %s %s%s\n", ri->target,
            strcmp(ri->target, "android") == 0 ? sp_android_abi() : desk[desk_find(ri->target)].arch,
            ri->cross ? " (cross-target build, FR-04: TC-04 ran on a host build of the same C; the output was not run "
                        "on its target)" : "");
    fprintf(t, "keyboard use     %s\n", ri->key_text);
    if (strcmp(ri->target, "android") == 0)
        fprintf(t, "touch keyboard   %s\n", ri->touch_keyboard ? "on" : "off");
    fprintf(t, "overrides        %s%s%s\n", ri->pal ? "--pal " : "", ri->os_override ? "--os " : "",
            (!ri->pal && !ri->os_override) ? "none" : "");
    fprintf(t, "output           %s\n\n", ri->out);
    fprintf(t, "capture: %u runs of %lu frames\n", capture_runs(), ri->frames);
    if (!ri->keys_on)
        fprintf(t, "  key presses                       off (--no-keys)\n");
    else
        fprintf(t, "  key branches (FR-59)              %lu of %u frames in %u rounds: %lu new instructions, %lu in the "
                   "last round\n", key_branches, (unsigned)SP_KEY_BRANCH_FRAMES, key_rounds, key_new, key_last_new);
    fprintf(t, "  capture database                  %s\n", ri->db_path);
    fprintf(t, "  database instruction addresses    %lu before this port, %lu after (%lu merges)\n", ri->db_before,
            ri->db_after, ri->db_merges);
    fprintf(t, "  instruction addresses (runs, db)  ROM %lu, RAM %lu\n", ri->rom_seen, ri->ram_seen);
    fprintf(t, "  more from the ROM control flow    %lu\n", ri->rom_flow_added);
    fprintf(t, "  more from the ROM scan            %lu\n", ri->rom_scan_added);
    if (machine_xl)
        fprintf(t, "  XL OS ROM side (from the image)   %u (64 pages that port B can switch)\n", xl_rom_count());
    fprintf(t, "  more from the RAM scan            %lu\n", ri->ram_scan_added);
    fprintf(t, "  more from the RAM flow            %lu\n", ri->ram_flow_added);
    fprintf(t, "  exploration                       %u rounds, %lu frames, gap %lu in all, %lu in the last round\n",
            ex_rounds, ex_frames, ex_gap_all, ex_gap_last);
    fprintf(t, "  translated instructions           %u\n", translated);
    fprintf(t, "  blocks                            %lu\n", nblocks);
    fprintf(t, "  RAM addresses with variants       %lu (FR-49), %lu variants in all\n", ri->conflicts, nvariants);
    fprintf(t, "  writes to code bytes              %lu addresses\n", ncode_writes);
    fprintf(t, "  indirect targets                  %lu\n", nindirect);
    fprintf(t, "  known missed entries              %lu I/O steps\n\n", io_steps);
    fprintf(t, "run-time code (TC-13, capture runs)\n");
    fprintf(t, "  instructions in RAM               %lu of %lu (%.1f%%)\n", tc13_ram, tc13_all, pct(tc13_ram, tc13_all));
    fprintf(t, "  executions in RAM                 %.1f%%\n", pct(tc13_exec_ram, tc13_exec_all));
    fprintf(t, "  RAM instructions not in the image %lu (%.1f%% of RAM instructions)\n", tc13_not_image,
            pct(tc13_not_image, tc13_ram));
    fprintf(t, "  RAM instructions written after    %lu (%.1f%% of RAM instructions)\n", tc13_written,
            pct(tc13_written, tc13_ram));
    fprintf(t, "  execution in the same run (also a write of the same value)\n");
    fprintf(t, "  RAM addresses with variants       %lu\n\n", ri->conflicts);
    fprintf(t, "co-simulation (TC-04): %s\n", !ri->verified ? "not run" : cosim_ok ? "pass" : "FAIL");
    for (i = 0; i < nruns; i++)
        fprintf(t, "  %-24s %-8s interp %016llx/%016llx  exe %016llx/%016llx  %s\n", runs[i].name,
                runs[i].capture ? "capture" : "extra", (unsigned long long)runs[i].all,
                (unsigned long long)runs[i].audio, (unsigned long long)runs[i].n_all,
                (unsigned long long)runs[i].n_audio, runs[i].result);
    if (nruns > 0 && runs[0].d_result[0]) {
        fprintf(t, "\nAndroid device (TC-33): %s\n", device_ok ? "pass" : "FAIL");
        for (i = 0; i < nruns; i++)
            fprintf(t, "  %-24s interp %016llx/%016llx  device %016llx/%016llx  %s\n", runs[i].name,
                    (unsigned long long)runs[i].all, (unsigned long long)runs[i].audio,
                    (unsigned long long)runs[i].d_all, (unsigned long long)runs[i].d_audio, runs[i].d_result);
    }
    fprintf(t, "\noracle (TC-03): not run by the port command (harness: sp_oracle, tools/altirra_compare.py)\n");
    fprintf(t, "\nwarnings: %u\n", nwarn);
    for (i = 0; i < nwarn; i++)
        fprintf(t, "  %s\n", warnings[i]);

    fprintf(j, "{\n  \"tool\": \"sallyport\",\n  \"notice\": \"The executable contains a translation of a game "
               "image. It is for the owner of that image only.\",\n");
    fprintf(j, "  \"image\": ");
    json_str(j, ri->image_path);
    fprintf(j, ",\n  \"image_sha256\": \"%s\",\n", image_sha);
    if (is_xex)
        fprintf(j, "  \"format\": {\"kind\": \"xex\", \"segments\": %u, \"size\": %zu},\n", xex.nseg, img_len);
    else if (is_atr)
        fprintf(j, "  \"format\": {\"kind\": \"atr\", \"sectors\": %u, \"sector_size\": %u, \"size\": %zu},\n",
                atr.sectors, atr.sector_size, img_len);
    else
        fprintf(j, "  \"format\": {\"kind\": \"cartridge\", \"cart_header\": %s, \"cart_type\": %u, \"size\": %zu},\n",
                cart.had_header ? "true" : "false", cart.type, cart.len);
    fprintf(j, "  \"machine\": {\"model\": \"%s\", \"ram_kb\": %d, \"region\": \"%s\", \"selected_by\": ",
            machine_xe ? "130xe" : machine_xl ? "xl" : "800", machine_xe ? 128 : machine_xl ? 64 : 48,
            ri->pal ? "PAL" : "NTSC");
    json_str(j, machine_why);
    fprintf(j, "},\n");
    fprintf(j, "  \"os\": {\"name\": ");
    json_str(j, ri->os_override ? ri->os_path : os_pinned_name());
    fprintf(j, ", \"sha256\": \"%s\", \"override\": %s},\n", os_sha, ri->os_override ? "true" : "false");
    fprintf(j, "  \"basic\": false,\n  \"target\": \"%s-%s\",\n  \"cross_target\": %s,\n", ri->target,
            strcmp(ri->target, "android") != 0 ? desk[desk_find(ri->target)].arch_json
            : strcmp(sp_android_abi(), "arm64-v8a") == 0 ? "arm64_v8a" : "armeabi_v7a", ri->cross ? "true" : "false");
    fprintf(j, "  \"touch_keyboard\": %s,\n", ri->touch_keyboard ? "true" : "false");
    fprintf(j, "  \"keyboard\": {\"reads_keys\": %s, \"text\": ", keyuse.kinds ? "true" : "false");
    json_str(j, ri->key_text);
    fprintf(j, ", \"possible_reads\": %u, \"key_presses\": %s, \"branches\": %lu, \"rounds\": %u, "
               "\"new_instructions\": %lu, \"new_in_last_round\": %lu},\n",
            scan_hits, ri->keys_on ? "true" : "false", key_branches, key_rounds, key_new, key_last_new);
    fprintf(j, "  \"overrides\": [%s%s%s],\n", ri->pal ? "\"pal\"" : "", (ri->pal && ri->os_override) ? ", " : "",
            ri->os_override ? "\"os\"" : "");
    fprintf(j, "  \"output\": ");
    json_str(j, ri->out);
    fprintf(j, ",\n  \"capture\": {\"runs\": %u, \"frames_per_run\": %lu, \"rom_addresses\": %lu, "
               "\"ram_addresses\": %lu, \"rom_flow_added\": %lu, \"rom_scan_added\": %lu, \"ram_scan_added\": %lu, "
               "\"ram_flow_added\": %lu, "
               "\"explore_rounds\": %u, \"explore_frames\": %lu, \"explore_gap\": %lu, \"explore_gap_last\": %lu, "
               "\"xl_rom_side\": %u, \"translated_instructions\": %u, "
               "\"blocks\": %lu, \"variant_addresses\": %lu, \"variants\": %lu, "
               "\"code_write_addresses\": %lu, \"indirect_targets\": %lu, \"io_steps\": %lu, "
               "\"db_addresses_before\": %lu, \"db_addresses_after\": %lu, \"db_merges\": %lu, \"db\": ",
            capture_runs(), ri->frames, ri->rom_seen, ri->ram_seen, ri->rom_flow_added, ri->rom_scan_added, ri->ram_scan_added,
            ri->ram_flow_added, ex_rounds, ex_frames, ex_gap_all, ex_gap_last,
            machine_xl ? xl_rom_count() : 0u, translated, nblocks, ri->conflicts, nvariants,
            ncode_writes, nindirect, io_steps, ri->db_before, ri->db_after, ri->db_merges);
    json_str(j, ri->db_path);
    fprintf(j, "},\n");
    fprintf(j, "  \"tc13\": {\"instructions\": %lu, \"ram_instructions\": %lu, \"executions\": %llu, "
               "\"ram_executions\": %llu, \"ram_not_in_image\": %lu, \"ram_written_after_execution\": %lu, "
               "\"variant_addresses\": %lu},\n",
            tc13_all, tc13_ram, tc13_exec_all, tc13_exec_ram, tc13_not_image, tc13_written, ri->conflicts);
    fprintf(j, "  \"cosim\": {\"result\": \"%s\", \"runs\": [\n", !ri->verified ? "not run" : cosim_ok ? "pass" : "fail");
    for (i = 0; i < nruns; i++) {
        fprintf(j, "    {\"name\": ");
        json_str(j, runs[i].name);
        fprintf(j, ", \"capture\": %s, \"interp_all\": \"%016llx\", \"interp_audio\": \"%016llx\", "
                   "\"exe_all\": \"%016llx\", \"exe_audio\": \"%016llx\", \"result\": ",
                runs[i].capture ? "true" : "false", (unsigned long long)runs[i].all,
                (unsigned long long)runs[i].audio, (unsigned long long)runs[i].n_all,
                (unsigned long long)runs[i].n_audio);
        json_str(j, runs[i].result);
        fprintf(j, "}%s\n", i + 1 < nruns ? "," : "");
    }
    fprintf(j, "  ]},\n");
    if (nruns > 0 && runs[0].d_result[0]) {
        fprintf(j, "  \"device\": {\"result\": \"%s\", \"runs\": [\n", device_ok ? "pass" : "fail");
        for (i = 0; i < nruns; i++) {
            fprintf(j, "    {\"name\": ");
            json_str(j, runs[i].name);
            fprintf(j, ", \"device_all\": \"%016llx\", \"device_audio\": \"%016llx\", \"result\": ",
                    (unsigned long long)runs[i].d_all, (unsigned long long)runs[i].d_audio);
            json_str(j, runs[i].d_result);
            fprintf(j, "}%s\n", i + 1 < nruns ? "," : "");
        }
        fprintf(j, "  ]},\n");
    }
    fprintf(j, "  \"oracle\": {\"result\": \"not run\"},\n  \"warnings\": [");
    for (i = 0; i < nwarn; i++) {
        fprintf(j, "%s", i ? ", " : "");
        json_str(j, warnings[i]);
    }
    fprintf(j, "]\n}\n");
    fclose(t);
    return fclose(j) == 0 ? 0 : -1;
}

/* ---- Main -------------------------------------------------------------------- */

static int usage(void)
{
    fprintf(stderr,
            "usage: sallyport port IMAGE [--out FILE] [--target windows|linux|macos|android] [--os FILE] [--pal]\n"
            "                      [--machine 800|xl|130xe]\n"
            "       sallyport machine IMAGE [--machine 800|xl|130xe] [--os FILE]   (the machine selection only)\n"
            "       sallyport --version   (print the version and stop)\n"
            "       sallyport batch FOLDER --out DIR [--jobs N] [--frames N] [--keep]   (FR-05)\n"
            "                      [--rec FILE]... [--frames N] [--random-runs K] [--seed S]\n"
            "                      [--no-rom-scan] [--no-verify] [--resume-capture REPORT] [--device]\n"
            "                      [--explore-rounds N]\n"
            "                      [--no-keys] [--touch-keyboard] [--no-touch-keyboard]\n"
            "  --target android         an APK for arm64-v8a (FR-07); co-simulation uses a host build\n"
            "  --abi armeabi-v7a        with --target android: an APK for a device with 32-bit Android\n"
            "  --serial ID              with --device: the adb serial number of the device\n"
            "  --device                 with --target android: run each co-simulation run on the device\n"
            "                           that adb finds, and compare the hashes (TC-33)\n"
            "  --touch-keyboard, --no-touch-keyboard\n"
            "                           with --target android: the game gets, or does not get, a KEYS button,\n"
            "                           which opens an Atari keyboard on the screen (FR-58). Default: the game\n"
            "                           gets it if the tool finds that the game reads the keyboard.\n"
            "  --no-keys                no key presses in the capture (FR-59). The port is faster, but a key can\n"
            "                           get to missed code.\n"
            "  --explore-rounds N  the most rounds of the exploration, which plays from saved states to\n"
            "                    find more code (default 16, 0: no exploration)\n"
            "  --resume-capture REPORT  capture from the snapshot of a missed-code report (FR-48). Each\n"
            "                           --rec FILE then gives one run from the snapshot, with the frame\n"
            "                           numbers of the report. With no --rec: one run with no input and\n"
            "                           one with seeded random input, from the snapshot.\n"
            "  --machine 800|xl|130xe   the 800 48K, the XL/XE 64K (FR-25b) or the 130XE 128K (FR-25c).\n"
            "                           Default: the size of the --os image, else the XL for an XEGS\n"
            "                           cartridge, the 800 for a different cartridge and a probe for a XEX.\n");
    return 2;
}

/* Returns -1 if the absolute path does not fit in out. */
static int make_abs(const char *in, char *out, size_t cap)
{
    int n;
#ifdef _WIN32
    if (_fullpath(out, in, cap) != NULL)
        return 0;
    n = snprintf(out, cap, "%s", in);
#else
    char tmp[PATH_MAX];
    const char *slash = strrchr(in, '/');
    if (realpath(in, tmp) != NULL) {
        n = snprintf(out, cap, "%s", tmp);
    } else if (slash != NULL) {
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%.*s", (int)(slash - in), in);
        if (realpath(dir, tmp) != NULL)
            n = snprintf(out, cap, "%s%s", tmp, slash);
        else
            n = snprintf(out, cap, "%s", in);
    } else if (realpath(".", tmp) != NULL) {
        n = snprintf(out, cap, "%s/%s", tmp, in);
    } else {
        n = snprintf(out, cap, "%s", in);
    }
#endif
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

/* Output name from the image file name: letters, digits, '-' and '_' only. */
static void default_out(const char *image, char *out, size_t cap, const char *suffix)
{
    const char *base = image, *s;
    char name[64];
    size_t n = 0;
    for (s = image; *s; s++)
        if (*s == '/' || *s == '\\')
            base = s + 1;
    for (s = base; *s && *s != '.' && n + 1 < sizeof name; s++) {
        char ch = *s;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')
            name[n++] = ch;
        else if (n > 0 && name[n - 1] != '_')
            name[n++] = '_';
    }
    while (n > 0 && name[n - 1] == '_')
        n--;
    name[n] = 0;
    snprintf(out, cap, "%s%s", n ? name : "game", suffix);
}

/* Reads and checks the missed-code report of --resume-capture or play
 * --resume. Returns 0, or the exit code. */
static int load_resume(const char *resume_arg, unsigned long frames)
{
    /* The report comes from the user data folder: untrusted (SR-01). */
    size_t n = 0;
    sally_media_err e;
    if (make_abs(resume_arg, resume_path, sizeof resume_path) != 0) {
        fprintf(stderr, "sallyport: the report path is too long\n");
        return 2;
    }
    e = sally_media_read_file(resume_path, rep_buf, sizeof rep_buf, sizeof rep_buf, &n);
    if (e == SALLY_MEDIA_OK)
        e = sally_report_parse(rep_buf, n, &resume_rep);
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "sallyport: report %s: %s\n", resume_path, sally_media_error(e));
        return 1;
    }
    if (strcmp(resume_rep.sha256, image_sha) != 0) {
        fprintf(stderr, "sallyport: the report is for a different image (SHA-256 %s)\n", resume_rep.sha256);
        return 1;
    }
    if ((!is_xex && resume_rep.xex_state != SP_XEX_OFF) ||
        (is_xex && (resume_rep.xex_state == SP_XEX_OFF || resume_rep.xex_next > xex.nseg)) ||
        resume_rep.frame > 0xFFFFFFFFull - frames) {
        fprintf(stderr, "sallyport: the report has a loader state or frame that is not correct\n");
        return 1;
    }
    if (resume_rep.pc < 0x0100u || resume_rep.bank != 0)
        warn("the report PC is in page 0, or the report has a bank key; v0.3 has no banks");
    have_resume = 1;
    printf("resume: report %s, missed code at $%04X (%02X %02X %02X), frame %llu\n", resume_path, resume_rep.pc,
           resume_rep.code[0], resume_rep.code[1], resume_rep.code[2], (unsigned long long)resume_rep.frame);
    return 0;
}

/* ---- Capture database (FR-48) --------------------------------------------- */

static sp_capdb db, run_db;

/* The capture data of this port's runs (seen == 1 only: the ROM flow and
 * the scans are not in the database). */
static void runs_to_db(sp_capdb *d)
{
    unsigned a;
    sp_capdb_init(d, image_sha, os_sha);
    for (a = 0; a < 65536u; a++) {
        uint8_t f = 0;
        if (seen[a] == 1)
            f |= SP_CAP_SEEN;
        if (seen[a] == 1 && conflict[a])
            f |= SP_CAP_CONFLICT;
        if (entered[a])
            f |= SP_CAP_ENTERED;
        if (codebyte[a])
            f |= SP_CAP_CODEBYTE;
        if (code_written[a])
            f |= SP_CAP_WRITTEN;
        d->flags[a] = f;
        d->opcode[a] = seen[a] == 1 ? opcode[a] : 0;
        if (seen[a] == 1)
            memcpy(d->opset[a], opset[a], 32);
        d->indirect[a] = (uint8_t)(indirect[a] & SP_CAP_IND_ALL);
        d->exec_count[a] = exec_count[a];
        d->first_frame[a] = first_frame[a];
    }
}

/* The merged database becomes the capture data for the translation. */
static void db_to_capture(const sp_capdb *d)
{
    unsigned a;
    for (a = 0; a < 65536u; a++) {
        uint8_t f = d->flags[a];
        seen[a] = (f & SP_CAP_SEEN) ? 1 : 0;
        opcode[a] = d->opcode[a];
        if (seen[a])
            conflict[a] = sp_capdb_opset(d, a, opset[a]) > 1u;
        else {
            conflict[a] = 0;
            memset(opset[a], 0, 32);
        }
        entered[a] = (f & SP_CAP_ENTERED) ? 1 : 0;
        codebyte[a] = (f & SP_CAP_CODEBYTE) ? 1 : 0;
        code_written[a] = (f & SP_CAP_WRITTEN) ? 1 : 0;
        indirect[a] = d->indirect[a];
        exec_count[a] = d->exec_count[a];
        first_frame[a] = d->first_frame[a];
    }
}

/* ---- Exploration: the parent ------------------------------------------------ */

typedef struct ex_ctx {
    const char *self, *task;
    unsigned long latest[EX_TASKS], frames[EX_TASKS];
    double fresh[EX_TASKS];
    unsigned crashes[EX_TASKS];
    int ok[EX_TASKS];
} ex_ctx;

static void ex_task(void *vctx, unsigned i)
{
    ex_ctx *c = (ex_ctx *)vctx;
    char line[2 * PATH_CAP + 64], buf[2 * PATH_CAP + 72], out[256];
    unsigned long fr, la;
    unsigned st;
    double nw;
    unsigned cr;
    FILE *p;
    c->ok[i] = 0;
    snprintf(line, sizeof line, "\"%s\" explore-worker \"%s\" %u", c->self, c->task, i);
    p = open_cmd(line, buf, sizeof buf);
    if (p == NULL)
        return;
    while (fgets(out, sizeof out, p) != NULL)
        if (sscanf(out, "explored frames %lu states %u latest %lu new %lf crashes %u", &fr, &st, &la, &nw, &cr) == 5) {
            c->crashes[i] = cr;
            c->fresh[i] = nw;
            c->frames[i] = fr;
            c->latest[i] = la;
            c->ok[i] = 1;
        }
    SP_PCLOSE(p);
}

/* 1 if the port would have a translation of op at RAM address a, with the
 * present capture data. scan_page: the pages of the RAM scan. */
static int ex_known(unsigned a, unsigned op, const uint8_t *scan_page)
{
    unsigned i, bit = 1u << (op & 7u), any = 0;
    if ((opset[a][op >> 3] | flow_op[a][op >> 3]) & bit)
        return 1;
    if (scan_page[a >> 8] && !seen[a] && a >= 0x200u && ram_snap[a] == op)
        return 1;
    for (i = 0; i < 32u; i++)
        any |= (unsigned)opset[a][i] | flow_op[a][i];
    if (any && (patch_op[a][op >> 3] & bit))
        return 1;
    return op == 0x60u && (any || (scan_page[a >> 8] && a >= 0x200u));
}

/* Explores, and merges the captures into d. Returns 0, or -1. */
static int explore(sp_capdb *d, const char *argv0, const char *image, const char *os_path, int os_override, int pal,
                   int keys, unsigned long frames, unsigned long seed, unsigned max_rounds, const char *work)
{
    static uint8_t page[256];
    static ex_ctx c;
    char self[PATH_CAP], task[PATH_CAP + 64], path[PATH_CAP + 64];
    unsigned round, i, a, op, quiet = 0;
    if (sp_batch_self_path(argv0, self, sizeof self) != 0 || !sp_batch_cmd_safe(self)) {
        fprintf(stderr, "sallyport: exploration: the path of the tool is not available\n");
        return -1;
    }
    snprintf(task, sizeof task, "%s/explore.txt", work);
    c.self = self;
    c.task = task;
    {
        /* The states of the capture runs (save_key_point), latest first. */
        FILE *f;
        unsigned long k;
        snprintf(path, sizeof path, "%s/ex_runs.st", work);
        if ((f = fopen(path, "wb")) == NULL)
            return -1;
        for (k = 0; k < nkey_points; k++) {
            const key_point *kp = &key_points[nkey_points - 1u - k];
            if (fwrite(&kp->xex, sizeof(sp_xex), 1, f) != 1 || fwrite(&kp->frame, 4, 1, f) != 1 ||
                fwrite(kp->snap, sally_state_size(), 1, f) != 1) {
                fclose(f);
                return -1;
            }
        }
        if (fclose(f) != 0)
            return -1;
    }
    for (round = 0; round < max_rounds && (quiet < EX_QUIET || round < EX_MIN); round++) {
        unsigned long gap = 0, latest = 0;
        unsigned first = 0, first_op = 0;
        double fresh = 0;
        unsigned crashes = 0;
        FILE *f = fopen(task, "w");
        if (f == NULL)
            return -1;
        fprintf(f, "%s\n%s\n%s\n%s\n%lu %lu %u %d %d\n", image, machine_xe ? "130xe" : machine_xl ? "xl" : "800",
                os_override ? os_path : "", work, frames, seed, round, pal, keys);
        if (fclose(f) != 0)
            return -1;
        par_run(ex_task, &c, EX_TASKS);
        db_to_capture(d);
        memset(page, 0, sizeof page);
        for (a = 0; a < 65536u; a++)
            if (seen[a] && ram_page(&m.bus, a >> 8))
                page[a >> 8] = 1;
        for (i = 0; i < xex.nseg; i++)
            for (a = xex.seg[i].start; a <= xex.seg[i].end; a++)
                page[a >> 8] = 1;
        /* The gap first, against the data before this round. */
        {
            static uint8_t found[65536][32];
            memset(found, 0, sizeof found);
            for (i = 0; i < EX_TASKS; i++) {
                const char *err = "";
                uint8_t set[32];
                unsigned k;
                snprintf(path, sizeof path, "%s/ex_%u.db", work, i);
                if (!c.ok[i] || sp_capdb_load(&ex_db, path, image_sha, os_sha, &err) != 0) {
                    fprintf(stderr, "sallyport: exploration: worker %u gave no result %s\n", i, err);
                    return -1;
                }
                ex_frames += c.frames[i];
                fresh += c.fresh[i];
                crashes += c.crashes[i];
                if (c.latest[i] > latest)
                    latest = c.latest[i];
                for (a = 0; a < 65536u; a++)
                    if ((ex_db.flags[a] & SP_CAP_SEEN) && ram_page(&m.bus, a >> 8)) {
                        (void)sp_capdb_opset(&ex_db, a, set);
                        for (k = 0; k < 32u; k++)
                            found[a][k] |= set[k];
                    }
                sp_capdb_merge(d, &ex_db);
            }
            for (a = 0; a < 65536u; a++)
                for (op = 0; op < 256u; op++)
                    if (((found[a][op >> 3] >> (op & 7u)) & 1u) && !ex_known(a, op, page)) {
                        if (gap++ == 0) {
                            first = a;
                            first_op = op;
                        }
                    }
        }
        for (i = 0; i < EX_TASKS; i++) {
            snprintf(path, sizeof path, "%s/ex_%u.flow", work, i);
            if (ex_flow_file(path, 0) != 0)
                return -1;
        }
        if (ex_join_maps(work) != 0)
            return -1;
        db_to_capture(d);
        ex_rounds++;
        ex_gap_last = gap;
        ex_gap_all += gap;
        quiet = gap ? 0 : quiet + 1u;
        printf("exploration round %u: latest frame %lu, new states %.0f, gap %lu", round + 1u, latest, fresh, gap);
        if (gap)
            printf(" (first $%04X opcode $%02X)", first, first_op);
        if (crashes)
            printf(", %u crashes of the game", crashes);
        printf(", %u instruction addresses\n", sp_capdb_seen(d));
        fflush(stdout);
    }
    for (i = 0; i < EX_TASKS; i++) { /* the states are large */
        snprintf(path, sizeof path, "%s/ex0_%u.st", work, i);
        remove(path);
        snprintf(path, sizeof path, "%s/ex1_%u.st", work, i);
        remove(path);
        snprintf(path, sizeof path, "%s/ex_%u.flow", work, i);
        remove(path);
    }
    snprintf(path, sizeof path, "%s/ex.map", work);
    remove(path);
    snprintf(path, sizeof path, "%s/ex_runs.st", work);
    remove(path);
    if (quiet < EX_QUIET && max_rounds)
        warn("the exploration still found new code near its end: more code is probable (--explore-rounds)");
    return 0;
}

/* The co-simulation runs, at the same time. */
typedef struct cosim_ctx {
    const char *exe;
    unsigned long frames;
} cosim_ctx;

static void cosim_task(void *vctx, unsigned i)
{
    const cosim_ctx *c = (const cosim_ctx *)vctx;
    verify_run(c->exe, &runs[i], c->frames);
}

/* <folder of out>/.sallyport-capture/<image SHA-256>.db. Makes the folder. */
static int db_path_for(const char *out, char *path, size_t cap)
{
    const char *s = strrchr(out, '/');
#ifdef _WIN32
    const char *bs = strrchr(out, '\\');
    if (bs != NULL && (s == NULL || bs > s))
        s = bs;
#endif
    int dl = s != NULL ? (int)(s - out) : 0;
    char dir[PATH_CAP + 32];
    if (s == NULL || snprintf(dir, sizeof dir, "%.*s/.sallyport-capture", dl, out) >= (int)sizeof dir)
        return -1;
    if (SP_MKDIR(dir) != 0 && errno != EEXIST)
        return -1;
    if (snprintf(path, cap, "%s/%s%s.db", dir, image_sha, machine_xe ? "-130xe" : machine_xl ? "-xl" : "") >=
        (int)cap)
        return -1;
    return 0;
}

/* ---- sallyport play (FR-45) and check-rec (DR-02) --------------------------- */

/* The play session: the development emulator in the window of the shared
 * platform layer. Each change of the input goes into the recording. The
 * hashes of the session are the hashes of --verify (TC-04 format), so that
 * a replay can be checked against the live session. */
typedef struct play_ctx {
    int pal, capture;
    unsigned long frame, frames_played;
    uint64_t all, audio;
    unsigned top;
    uint32_t nev;
    int full;
    char err[256];
} play_ctx;

static uint32_t play_frame[SALLY_REC_MAX];
static sally_rec_state play_state[SALLY_REC_MAX];

static int play_power_on(void *vctx, sally_machine *mm)
{
    play_ctx *c = (play_ctx *)vctx;
    if (machine_on(mm, c->pal, capture_reset) != 0) {
        snprintf(c->err, sizeof c->err, "power-on failed");
        return -1;
    }
    sp_xex_start(&sp_xex_state, img_buf, xseg, is_xex ? xex.nseg : 0u);
    sp_sio_start(&sp_sio_state, is_atr ? &atr : NULL);
    c->frame = 0;
    if (have_resume) {
        const char *err = "";
        if (sally_state_load(mm, resume_rep.snap, resume_rep.snap_len, &err) != 0) {
            snprintf(c->err, sizeof c->err, "the snapshot of the report does not load: %s", err);
            return -1;
        }
        sp_xex_state.state = resume_rep.xex_state;
        sp_xex_state.next = resume_rep.xex_next;
        sp_xex_state.run_set = resume_rep.xex_run_set;
        c->frame = (unsigned long)resume_rep.frame;
    }
    capturing = c->capture;
    if (c->capture) {
        mm->bus.trace = tbuf;
        mm->bus.trace_cap = sizeof tbuf / sizeof tbuf[0];
    }
    c->all = FNV_INIT;
    c->audio = FNV_INIT;
    c->frames_played = 0;
    c->nev = 0;
    return 0;
}

static void play_input(void *vctx, const sally_machine *mm, const sp_frame_in *in)
{
    play_ctx *c = (play_ctx *)vctx;
    sally_rec_state s;
    (void)mm;
    sp_input_to_rec(in, &s);
    if (c->nev > 0 && memcmp(&play_state[c->nev - 1u], &s, sizeof s) == 0)
        return;
    if (c->nev == SALLY_REC_MAX) {
        c->full = 1;
        return;
    }
    play_frame[c->nev] = (uint32_t)c->frame;
    play_state[c->nev] = s;
    c->nev++;
}

static int play_run_frame(void *vctx, sally_machine *mm)
{
    play_ctx *c = (play_ctx *)vctx;
    uint64_t hf = FNV_INIT, hr;
    unsigned row;
    size_t k;
    cur_frame = (uint32_t)c->frame;
    sally_machine_run_frame(mm, run_step);
    if (mm->pokey.audio != NULL) {
        for (k = 0; k < mm->pokey.audio->count; k++) {
            c->audio = fnv(c->audio, &mm->pokey.audio->steps[k].cycle, sizeof mm->pokey.audio->steps[k].cycle);
            c->audio = fnv(c->audio, &mm->pokey.audio->steps[k].level, 1);
        }
    }
    for (row = 0; row < SALLY_FB_H; row++)
        hf = fnv(hf, &mm->gtia.fb[row][24], 336);
    hr = fnv(FNV_INIT, mm->bus.ram, c->top);
    c->all = fnv(c->all, &hf, sizeof hf);
    c->all = fnv(c->all, &hr, sizeof hr);
    c->frame++;
    c->frames_played++;
    return 0;
}

static const char *play_error(void *vctx)
{
    return ((play_ctx *)vctx)->err;
}

static int play_usage(void)
{
    fprintf(stderr,
            "usage: sallyport play IMAGE [--out FOLDER] [--rec-out FILE] [--no-capture] [--resume REPORT]\n"
            "                      [--os FILE] [--pal] [--run-in-background]\n"
            "  Plays the image in the development emulator (FR-45) and records the session.\n"
            "  --out FOLDER      the output folder of the ports: the capture database is in\n"
            "                    FOLDER/.sallyport-capture (default: the current folder)\n"
            "  --rec-out FILE    the recording (default: FOLDER/play-<image SHA-256>-<n>.rec)\n"
            "  --no-capture      record a test recording only; the database does not change (TC-12)\n"
            "  --resume REPORT   start at the snapshot of a missed-code report\n"
            "usage: sallyport check-rec IMAGE REC [--resume REPORT] [--os FILE] [--pal]\n"
            "  Replays a play recording in the development emulator and compares the hashes\n"
            "  with the hashes of the live session (the '# end' line of the recording).\n");
    return 2;
}

/* The "# end frame N all_hash H audio_hash A" line of a play recording. */
static int rec_end_line(const char *text, size_t n, unsigned long *frames, unsigned long long *all,
                        unsigned long long *audio)
{
    size_t i = 0;
    while (i < n) {
        const char *s = text + i;
        const char *nl = memchr(s, '\n', n - i);
        size_t len = nl ? (size_t)(nl - s) : n - i;
        char line[160];
        if (len < sizeof line) {
            memcpy(line, s, len);
            line[len] = 0;
            if (sscanf(line, "# end frames %lu all_hash %llx audio_hash %llx", frames, all, audio) == 3)
                return 0;
        }
        i += len + 1u;
    }
    return -1;
}

static int image_args(int argc, char **argv, int first, const char **image, const char **os_path, int *os_override,
                      int *pal, const char **resume, const char **extra, int nextra, const char *extra_val[],
                      int *flags, const char **flag_names, int nflags)
{
    int k, j;
    for (k = first; k < argc; k++) {
        int done = 0;
        if (!strcmp(argv[k], "--os") && k + 1 < argc) {
            *os_path = argv[++k];
            *os_override = 1;
            done = 1;
        } else if (!strcmp(argv[k], "--pal")) {
            *pal = 1;
            done = 1;
        } else if (!strcmp(argv[k], "--machine") && k + 1 < argc) {
            machine_arg = argv[++k];
            done = 1;
        } else if (!strcmp(argv[k], "--resume") && k + 1 < argc) {
            *resume = argv[++k];
            done = 1;
        }
        for (j = 0; !done && j < nextra; j++)
            if (!strcmp(argv[k], extra[j]) && k + 1 < argc) {
                extra_val[j] = argv[++k];
                done = 1;
            }
        for (j = 0; !done && j < nflags; j++)
            if (!strcmp(argv[k], flag_names[j])) {
                flags[j] = 1;
                done = 1;
            }
        if (!done && argv[k][0] != '-' && *image == NULL) {
            *image = argv[k];
            done = 1;
        }
        if (!done)
            return -1;
    }
    return *image == NULL ? -1 : 0;
}

/* The image, the machine (select_machine) and its OS image. */
static int load_images(const char *image, const char **os_path, int os_override)
{
    int rc;
    if (load_image(image))
        return 1;
    if ((rc = select_machine(machine_arg, os_override ? *os_path : NULL)) != 0)
        return rc;
    if (!os_override)
        *os_path = os_default_path();
    if (load_os(*os_path))
        return 1;
    if (strcmp(os_sha, os_pinned_sha()) != 0) {
        char msg[128];
        if (!os_override) {
            fprintf(stderr, "sallyport: the OS image %s does not have the pinned SHA-256\n", *os_path);
            return 1;
        }
        snprintf(msg, sizeof msg, "the OS image is not the pinned %s image (override)", os_pinned_name());
        warn(msg);
    }
    return 0;
}

static int play_main(int argc, char **argv)
{
    static const char *extra[2] = {"--out", "--rec-out"};
    static const char *flag_names[2] = {"--no-capture", "--run-in-background"};
    const char *extra_val[2] = {".", NULL};
    int flags[2] = {0, 0};
    const char *image = NULL, *os_path = NULL, *resume = NULL, *max_env;
    int os_override = 0, pal = 0, rc, k;
    char dir[PATH_CAP], rec_path[PATH_CAP + 128], db_file[PATH_CAP + 128], probe[PATH_CAP + 8], help[PATH_CAP + 512];
    const char *db_err = "";
    unsigned long db_before = 0;
    play_ctx c;
    sp_host h;
    FILE *f;
    uint32_t i;

    if (image_args(argc, argv, 2, &image, &os_path, &os_override, &pal, &resume, extra, 2, extra_val, flags,
                   flag_names, 2) != 0)
        return play_usage();
    if ((rc = load_images(image, &os_path, os_override)) != 0)
        return rc;
    if (resume != NULL && (rc = load_resume(resume, 0)) != 0)
        return rc;
    if (make_abs(extra_val[0], dir, sizeof dir) != 0) {
        fprintf(stderr, "sallyport: the output folder path is too long\n");
        return 2;
    }
    /* The --out folder and its parent folders. */
    if (sp_make_parents(dir) != 0 || (SP_MKDIR(dir) != 0 && errno != EEXIST)) {
        fprintf(stderr, "sallyport: cannot make the folder %s\n", dir);
        return 1;
    }
    if (extra_val[1] != NULL) {
        if (make_abs(extra_val[1], rec_path, sizeof rec_path) != 0) {
            fprintf(stderr, "sallyport: the recording path is too long\n");
            return 2;
        }
    } else {
        for (k = 1; k < 1000; k++) {
            snprintf(rec_path, sizeof rec_path, "%s/play-%s-%d.rec", dir, image_sha, k);
            f = fopen(rec_path, "r");
            if (f == NULL)
                break;
            fclose(f);
        }
    }
    if (!flags[0]) {
        snprintf(probe, sizeof probe, "%s/x", dir);
        if (db_path_for(probe, db_file, sizeof db_file) != 0) {
            fprintf(stderr, "sallyport: cannot make the capture database folder in %s\n", dir);
            return 1;
        }
        k = sp_capdb_load(&db, db_file, image_sha, os_sha, &db_err);
        if (k < 0) {
            fprintf(stderr, "sallyport: capture database %s: %s. The tool does not change or delete it.\n", db_file,
                    db_err);
            return 1;
        }
        db_before = sp_capdb_seen(&db);
        printf("capture database: %s (%lu instruction addresses)\n", db_file, db_before);
    }

    memset(&c, 0, sizeof c);
    c.pal = pal;
    c.capture = !flags[0];
    c.top = ram_top();
    snprintf(help, sizeof help,
             "sallyport play: the development emulator (capture %s). Image SHA-256: %s\n"
             "Machine: Atari 800, %s. The session goes into %s when you quit.",
             c.capture ? "on" : "off", image_sha, pal ? "PAL" : "NTSC", rec_path);
    memset(&h, 0, sizeof h);
    h.pal = pal;
    h.help = help;
    h.allow_restart = 0; /* a restart cannot go into a recording */
    max_env = getenv("SALLYPORT_PLAY_FRAMES"); /* tests: stop after this count of frames */
    h.max_frames = max_env != NULL ? strtoul(max_env, NULL, 10) : 0;
    h.power_on = play_power_on;
    h.run_frame = play_run_frame;
    h.error = play_error;
    h.frame_input = play_input;
    h.ctx = &c;
    printf("play: %s. Esc quits. F1 shows the keys.\n", image);
    fflush(stdout);
    SDL_SetMainReady();
    rc = sp_platform_main(&m, "SallyPort play", flags[1] ? 0 : 1, &h);
    m.bus.trace = NULL;
    capturing = 0;

    f = fopen(rec_path, "w");
    if (f == NULL) {
        fprintf(stderr, "sallyport: cannot write the recording %s\n", rec_path);
        return 1;
    }
    fprintf(f, "# SallyPort input recording (media/rec.h): frame stick trig consol reset keys mods\n");
    fprintf(f, "# made by sallyport play, capture %s, image sha256 %s\n", c.capture ? "on" : "off", image_sha);
    if (have_resume)
        fprintf(f, "# start: the snapshot of the report %s, frame %llu (replay with --resume)\n", resume_path,
                (unsigned long long)resume_rep.frame);
    else
        fprintf(f, "# start: power-on\n");
    for (i = 0; i < c.nev; i++) {
        char line[96];
        if (sally_rec_format(play_frame[i], &play_state[i], line, sizeof line) != 0)
            fputs(line, f);
    }
    fprintf(f, "# end frames %lu all_hash %016llx audio_hash %016llx\n", c.frames_played, (unsigned long long)c.all,
            (unsigned long long)c.audio);
    if (fclose(f) != 0) {
        fprintf(stderr, "sallyport: write error on %s\n", rec_path);
        return 1;
    }
    printf("recording: %s (%lu frames, %u input changes%s)\n", rec_path, c.frames_played, c.nev,
           c.full ? ", the event limit stopped the recording" : "");
    printf("session hashes: all_hash %016llx audio_hash %016llx\n", (unsigned long long)c.all,
           (unsigned long long)c.audio);
    if (c.capture) {
        runs_to_db(&run_db);
        sp_capdb_merge(&db, &run_db);
        if (sp_capdb_save(&db, db_file) != 0) {
            fprintf(stderr, "sallyport: cannot write the capture database %s\n", db_file);
            return 1;
        }
        printf("capture database: %lu instruction addresses before, %lu after\n", db_before, (unsigned long)sp_capdb_seen(&db));
    }
    return rc == 0 && c.full ? 1 : rc;
}

/* Replays a play recording in the development emulator and compares the
 * hashes with the live session. */
static int check_rec_main(int argc, char **argv)
{
    const char *image = NULL, *os_path = NULL, *resume = NULL, *recp = NULL;
    static const char *extra[1] = {"--rec"};
    const char *extra_val[1] = {NULL};
    int os_override = 0, pal = 0, rc, dummy = 0;
    unsigned long frames;
    unsigned long long want_all, want_audio;
    uint64_t all, audio;
    size_t n = 0;
    if (argc >= 4 && argv[3][0] != '-') {
        /* sallyport check-rec IMAGE REC [...] */
        image = argv[2];
        recp = argv[3];
        if (image_args(argc, argv, 4, &image, &os_path, &os_override, &pal, &resume, extra, 1, extra_val, &dummy,
                       NULL, 0) != 0)
            return play_usage();
    } else {
        return play_usage();
    }
    if ((rc = load_images(image, &os_path, os_override)) != 0)
        return rc;
    if (sally_media_read_file(recp, (uint8_t *)rec_text, sizeof rec_text, sizeof rec_text, &n) != SALLY_MEDIA_OK ||
        rec_end_line(rec_text, n, &frames, &want_all, &want_audio) != 0) {
        fprintf(stderr, "sallyport: %s is not a play recording with an '# end' line\n", recp);
        return 1;
    }
    if (load_rec(recp, &rec_buf) != 0)
        return 1;
    if (resume != NULL && (rc = load_resume(resume, frames)) != 0)
        return rc;
    if (interp_run(&rec_buf, pal, 0, have_resume, 0, frames, &all, &audio) != 0)
        return 1;
    printf("frames %lu all_hash %016llx audio_hash %016llx\n", frames, (unsigned long long)all,
           (unsigned long long)audio);
    if (all != want_all || audio != want_audio) {
        printf("check-rec: different from the live session (all_hash %016llx audio_hash %016llx)\n", want_all,
               want_audio);
        return 3;
    }
    printf("check-rec: same as the live session\n");
    return 0;
}


/* ---- Batch item (FR-05, TC-05 levels a and b, TC-08) --------------------- */

/* Level b: from power-on with no input, the frame hash stops its changes
 * or starts a cycle (ARCHITECTURE section 13). The test: for a period p of
 * 1 to 64 frames, each of the last max(60, 2p) frames has the hash of the
 * frame p frames before it, and the frame has 2 or more pixel values (a
 * blank screen is not a first frame).
 * A second rule is for attract modes that move all the time (Asteroids and
 * Galaxian of the MVP set): for 60 frames, playfield DMA is on, and the
 * display list address and its first 64 bytes do not change, on frames
 * with 2 or more pixel values. Then the screen of the title is set up, and
 * only its content moves. */
#define LEVEL_B_FRAMES 3600ul
#define LEVEL_B_WINDOW 60u
#define LEVEL_B_PERIOD 64u

static int fb_two_values(void)
{
    unsigned row, x;
    uint8_t v = m.gtia.fb[0][24];
    for (row = 0; row < SALLY_FB_H; row++)
        for (x = 24; x < 360u; x++)
            if (m.gtia.fb[row][x] != v)
                return 1;
    return 0;
}

/* Returns the frame count to the stable frame, or 0 with the cause. */
static unsigned long level_b(char *why, size_t cap)
{
    static uint64_t h[256];
    unsigned long f, dl_same = 0;
    uint64_t dl_prev = 0;
    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    alog.count = 0;
    alog.lost = 0;
    m.pokey.audio = &alog;
    if (machine_on(&m, 0, capture_reset) != 0) {
        snprintf(why, cap, "power-on failed");
        return 0;
    }
    sp_xex_start(&sp_xex_state, img_buf, xseg, is_xex ? xex.nseg : 0u);
    sp_sio_start(&sp_sio_state, is_atr ? &atr : NULL);
    capturing = 0;
    for (f = 0; f < LEVEL_B_FRAMES; f++) {
        uint64_t hf = FNV_INIT;
        unsigned row, p;
        sally_machine_run_frame(&m, run_step);
        alog.count = 0;
        if (m.cpu.halted) {
            snprintf(why, cap, "the CPU stopped (KIL) at $%04X in frame %lu", (unsigned)m.cpu.pc, f);
            return 0;
        }
        for (row = 0; row < SALLY_FB_H; row++)
            hf = fnv(hf, &m.gtia.fb[row][24], 336);
        h[f & 255u] = hf;
        if ((m.antic.dmactl & 3u) != 0 && fb_two_values()) {
            uint64_t hd = fnv(FNV_INIT, &m.antic.dlist, sizeof m.antic.dlist);
            unsigned k;
            for (k = 0; k < 64u; k++) {
                uint8_t v = sally_bus_peek(&m.bus, (uint16_t)(m.antic.dlist + k));
                hd = fnv(hd, &v, 1);
            }
            dl_same = (dl_same && hd == dl_prev) ? dl_same + 1u : 1u;
            dl_prev = hd;
            if (dl_same >= LEVEL_B_WINDOW)
                return f + 1u;
        } else {
            dl_same = 0;
        }
        for (p = 1; p <= LEVEL_B_PERIOD; p++) {
            unsigned w = 2u * p > LEVEL_B_WINDOW ? 2u * p : LEVEL_B_WINDOW, i;
            if (f + 1u < (unsigned long)(w + p))
                continue;
            for (i = 0; i < w; i++)
                if (h[(f - i) & 255u] != h[(f - i - p) & 255u])
                    break;
            if (i == w && fb_two_values())
                return f + 1u;
        }
    }
    snprintf(why, cap, "no stable frame in %lu frames with no input", LEVEL_B_FRAMES);
    return 0;
}

/* The class of TC-05 and BC-03 from the CART header type: 1 and 2 are
 * the standard 8K and 16K cartridges; the XEGS types of the CART format. */
static const char *cart_class(const uint8_t *d, size_t n)
{
    static const unsigned xegs[] = {12, 13, 14, 23, 24, 25, 33, 34, 35, 36, 37, 38};
    unsigned type, i;
    if (n < 16u)
        return "other cartridge";
    type = ((unsigned)d[4] << 24) | ((unsigned)d[5] << 16) | ((unsigned)d[6] << 8) | d[7];
    if (type == 1u || type == 2u)
        return "standard cartridge";
    for (i = 0; i < sizeof xegs / sizeof xegs[0]; i++)
        if (type == xegs[i])
            return "XEGS cartridge";
    return "other cartridge";
}

/* sallyport batch-item DIR INDEX FRAMES [keep]: one image of a batch
 * (tool/batch.c). It writes DIR/items/NNNNN.row. */
static int batch_item_main(int argc, char **argv)
{
    char list[PATH_CAP + 32], image_path[PATH_CAP], rel[PATH_CAP], rowp[PATH_CAP + 32], outp[PATH_CAP + 32];
    char self[PATH_CAP], cmd[4 * PATH_CAP], buf[4 * PATH_CAP + 8], line[512], last_err[200] = "";
    char cls[32] = "-", mach[32] = "-", level[4] = "-", port_r[16] = "not run", tc04[64] = "not run";
    char sha[65] = "-", detail[256] = "", tc13[200] = SP_BATCH_TC13_NONE;
    const char *fail = NULL, *dir;
    unsigned long idx, frames, lb;
    unsigned same = 0, total = 0, missed = 0;
    int keep, wrote = 0, cosim_pass = 0, rc, b_failed = 0;
    sally_media_err e;
    sally_media_format fmt;
    FILE *p, *o;
    if (argc < 5)
        return usage();
    dir = argv[2];
    idx = strtoul(argv[3], NULL, 10);
    frames = strtoul(argv[4], NULL, 10);
    keep = argc > 5 && strcmp(argv[5], "keep") == 0;
    if (frames == 0 || frames > 36000ul || !sp_batch_cmd_safe(dir) || strlen(dir) > 700u)
        return usage();
    snprintf(list, sizeof list, "%s/batch_list.txt", dir);
    snprintf(rowp, sizeof rowp, "%s/items/%05lu.row", dir, idx);
    /* Windows starts only a file with the .exe extension. */
#ifdef _WIN32
    snprintf(outp, sizeof outp, "%s/items/%05lu.exe", dir, idx);
#else
    snprintf(outp, sizeof outp, "%s/items/%05lu", dir, idx);
#endif
    if (sp_batch_list_get(list, idx, image_path, sizeof image_path, rel, sizeof rel) != 0) {
        snprintf(rel, sizeof rel, "?");
        fail = SP_FAIL_UNCLASSIFIED;
        snprintf(detail, sizeof detail, "the list has no usable path for this index");
        goto row;
    }
    printf("image %lu: %s\n", idx, rel);

    /* Level a: parses and is classified (FR-02). */
    e = sally_media_read_file(image_path, img_buf, sizeof img_buf, sizeof img_buf, &img_len);
    if (e != SALLY_MEDIA_OK) {
        snprintf(cls, sizeof cls, "unknown");
        fail = SP_FAIL_BAD_IMAGE;
        snprintf(detail, sizeof detail, "%s", sally_media_error(e));
        goto row;
    }
    sp_sha256_hex(img_buf, img_len, sha);
    fmt = sally_media_detect(img_buf, img_len);
    if (fmt == SALLY_FMT_ATR || fmt == SALLY_FMT_CAS) {
        snprintf(cls, sizeof cls, "%s", fmt == SALLY_FMT_ATR ? "ATR" : "CAS");
        fail = SP_FAIL_OUT_OF_SCOPE;
        snprintf(detail, sizeof detail, "%s images are not in scope at v0.3", cls);
        goto row;
    }
    if (fmt == SALLY_FMT_XEX) {
        snprintf(cls, sizeof cls, "XEX");
        e = sally_xex_parse(img_buf, img_len, &xex);
    } else {
        snprintf(cls, sizeof cls, "%s",
                 fmt == SALLY_FMT_CART ? cart_class(img_buf, img_len)
                 : fmt == SALLY_FMT_RAW ? "standard cartridge"
                                        : "unknown");
        e = sally_cart_parse(img_buf, img_len, &cart);
    }
    if (e != SALLY_MEDIA_OK) {
        fail = (e == SALLY_MEDIA_ESIZE || e == SALLY_MEDIA_ETYPE || e == SALLY_MEDIA_ESEGS) ? SP_FAIL_UNSUPPORTED
                                                                                           : SP_FAIL_BAD_IMAGE;
        snprintf(detail, sizeof detail, "%s", sally_media_error(e));
        goto row;
    }
    if (load_image(image_path) != 0) {
        fail = SP_FAIL_DEFECT;
        snprintf(detail, sizeof detail, "the second load of the image did not succeed");
        goto row;
    }
    if (select_machine(NULL, NULL) != 0) {
        fail = SP_FAIL_UNSUPPORTED;
        snprintf(detail, sizeof detail, "no machine model for this image");
        goto row;
    }
    snprintf(mach, sizeof mach, "%s", machine_xe ? "130XE 128K" : machine_xl ? "XL 64K" : "800 48K");
    if (load_os(os_default_path()) != 0) {
        fail = SP_FAIL_DEFECT;
        snprintf(detail, sizeof detail, "the OS image did not load");
        goto row;
    }
    snprintf(level, sizeof level, "a");

    /* Level b: loads and gets to a stable first frame. */
    lb = level_b(detail, sizeof detail);
    if (lb) {
        snprintf(level, sizeof level, "b");
        printf("level b at frame %lu\n", lb);
    } else {
        fail = SP_FAIL_UNCLASSIFIED;
        b_failed = 1;
        printf("level b not reached: %s\n", detail);
    }
    fflush(stdout);

    /* The port and TC-04 (a port with short runs). The image path goes
     * through the list file, not the command line. */
    if (sp_batch_self_path(argv[0], self, sizeof self) != 0 || !sp_batch_cmd_safe(self)) {
        if (fail == NULL) {
            fail = SP_FAIL_DEFECT;
            snprintf(detail, sizeof detail, "the tool path is not usable on a command line");
        }
        goto row;
    }
    snprintf(cmd, sizeof cmd,
             "\"%s\" port --image-list \"%s\" --image-index %lu --out \"%s\" --frames %lu --random-runs 1 --no-keys 2>&1", self,
             list, idx, outp, frames);
    p = open_cmd(cmd, buf, sizeof buf);
    if (p == NULL) {
        rc = -1;
    } else {
        while (fgets(line, sizeof line, p) != NULL) {
            char *nl = strchr(line, '\n');
            size_t ln;
            fputs(line, stdout);
            if (nl)
                *nl = 0;
            ln = strlen(line);
            if (strncmp(line, "wrote ", 6) == 0)
                wrote = 1;
            else if (strcmp(line, "co-simulation: pass") == 0)
                cosim_pass = 1;
            else if (strncmp(line, "sallyport: ", 11) == 0)
                snprintf(last_err, sizeof last_err, "%.190s", line + 11);
            else if (strncmp(line, "  ", 2) == 0 && line[2] != ' ' && ln > 27u) {
                const char *res = line + 27;
                total++;
                if (strcmp(res, "same") == 0)
                    same++;
                else if (strncmp(res, "missed code", 11) == 0)
                    missed++;
            }
        }
        rc = SP_PCLOSE(p);
    }
    if (wrote) {
        char jp[PATH_CAP + 48];
        sp_batch_tc13 t;
        snprintf(jp, sizeof jp, "%s.report.json", outp);
        if (sp_batch_tc13_read(jp, &t) == 0)
            snprintf(tc13, sizeof tc13, "%llu\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu", t.instructions,
                     t.ram_instructions, t.executions, t.ram_executions, t.not_in_image, t.written, t.variants);
        snprintf(port_r, sizeof port_r, "ok");
        if (cosim_pass && total && same == total)
            snprintf(tc04, sizeof tc04, "pass %u/%u", same, total);
        else
            snprintf(tc04, sizeof tc04, "fail %u/%u", same, total);
    } else {
        snprintf(port_r, sizeof port_r, "failed");
    }
    /* TC-08: one class for each title. A port or TC-04 failure has a
     * known cause, so it replaces the "not classified" of level b. */
    if (fail == NULL || b_failed) {
        char b_why[256];
        snprintf(b_why, sizeof b_why, "%s", b_failed ? detail : "");
        if (!wrote) {
            fail = SP_FAIL_DEFECT;
            snprintf(detail, sizeof detail, "port: %.150s (exit %d)%s%.80s", last_err[0] ? last_err : "no executable",
                     rc, b_why[0] ? "; level b: " : "", b_why);
        } else if (!(cosim_pass && total && same == total)) {
            fail = missed ? SP_FAIL_MISSED : SP_FAIL_DEFECT;
            snprintf(detail, sizeof detail, "co-simulation: %u of %u runs same, %u missed-code stops%s%.80s", same,
                     total, missed, b_why[0] ? "; level b: " : "", b_why);
        }
    }
    if (!keep) {
        char w[PATH_CAP + 40];
        remove(outp);
        snprintf(w, sizeof w, "%s.work", outp);
        sp_batch_rm_dir(w);
#ifdef _WIN32
        snprintf(w, sizeof w, "%s/items/%05lu.pdb", dir, idx); /* the zig cc debug data */
        remove(w);
#endif
    }

row:
    sp_batch_field(rel);
    sp_batch_field(detail);
    o = fopen(rowp, "w");
    if (o == NULL) {
        fprintf(stderr, "sallyport: cannot write %s\n", rowp);
        return 1;
    }
    if (fail == NULL)
        fail = SP_FAIL_NONE;
    fprintf(o, "%lu\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n", idx, rel, sha, cls, mach, level, port_r, tc04,
            fail, detail[0] ? detail : "-", sally_version(), tc13);
    fclose(o);
    printf("row: %s %s %s %s %s\n", level, port_r, tc04, fail, detail);
    return 0;
}

int main(int argc, char **argv)
{
    const char *image = NULL, *out_arg = NULL, *os_path = NULL, *target = NULL, *resume_arg = NULL;
    const char *list_arg = NULL, *abi_arg = NULL, *serial_arg = NULL;
    static char list_image[PATH_CAP], list_rel[PATH_CAP];
    unsigned long list_index = 0;
    const char *user_rec[MAX_RUNS];
    unsigned nrec = 0, i, random_runs = 4;
    unsigned long frames = 18000, seed = 1;
    int pal = 0, verify = 1, scan = 1, os_override = 0, cosim_ok = 1;
    desk_os os = HOST_OS;
    int android_target, device = 0, device_ok = 1, touch_keyboard = -1; /* -1: the tool selects */
    int keys_on = 1;
    unsigned explore_rounds = 16;
    char image_abs[PATH_CAP];
    unsigned key_run = MAX_RUNS;
    char key_text[200];
    char host_exe[PATH_CAP + 64], why[300];
    char out[PATH_CAP], work[PATH_CAP], path[PATH_CAP + 64], gen_c[PATH_CAP + 64], rsp[PATH_CAP + 64];
    char txt[PATH_CAP + 64], json[PATH_CAP + 64], name[48], msg[256], db_path[PATH_CAP + 128];
    const char *db_err = "";
    unsigned long db_before;
    report_info ri;
    unsigned long added, scanned = 0, ram_scanned = 0, ram_flowed = 0, conflicts = 0, rom_seen = 0, ram_seen = 0;
    unsigned a;
    int k;

    if (argc == 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0)) {
        printf("sallyport %s\n", SP_SALLY_VERSION); /* from project() in CMakeLists.txt */
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "explore-worker") == 0)
        return explore_worker_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "play") == 0)
        return play_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "check-rec") == 0)
        return check_rec_main(argc, argv);
    if (argc >= 2 && strcmp(argv[1], "batch") == 0) {
        char self[PATH_CAP];
        if (sp_batch_self_path(argv[0], self, sizeof self) != 0) {
            fprintf(stderr, "sallyport: batch: the path of the tool is not available\n");
            return 1;
        }
        return sp_batch_main(argc, argv, self, SDL_GetNumLogicalCPUCores());
    }
    if (argc >= 2 && strcmp(argv[1], "batch-item") == 0)
        return batch_item_main(argc, argv);
    if (argc >= 3 && strcmp(argv[1], "machine") == 0) {
        /* sallyport machine IMAGE [--machine 800|xl] [--os FILE]: the machine
         * selection only (FR-25b). */
        int dummy = 0;
        if (image_args(argc, argv, 2, &image, &os_path, &os_override, &pal, &resume_arg, NULL, 0, NULL, &dummy, NULL,
                       0) != 0)
            return usage();
        if (load_image(image))
            return 1;
        return select_machine(machine_arg, os_override ? os_path : NULL);
    }
    if (argc < 2 || strcmp(argv[1], "port") != 0) {
        play_usage();
        return usage();
    }
    for (k = 2; k < argc; k++) {
        if ((!strcmp(argv[k], "--cart") || !strcmp(argv[k], "--image")) && k + 1 < argc)
            image = argv[++k];
        else if (!strcmp(argv[k], "--os") && k + 1 < argc) {
            os_path = argv[++k];
            os_override = 1;
        } else if (!strcmp(argv[k], "--out") && k + 1 < argc)
            out_arg = argv[++k];
        else if (!strcmp(argv[k], "--target") && k + 1 < argc)
            target = argv[++k];
        else if (!strcmp(argv[k], "--pal"))
            pal = 1;
        else if (!strcmp(argv[k], "--machine") && k + 1 < argc)
            machine_arg = argv[++k];
        else if (!strcmp(argv[k], "--ntsc"))
            pal = 0;
        else if (!strcmp(argv[k], "--rec") && k + 1 < argc && nrec < MAX_RUNS - 16u)
            user_rec[nrec++] = argv[++k];
        else if (!strcmp(argv[k], "--frames") && k + 1 < argc)
            frames = strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--random-runs") && k + 1 < argc)
            random_runs = (unsigned)strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--seed") && k + 1 < argc)
            seed = strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--no-rom-scan"))
            scan = 0;
        else if (!strcmp(argv[k], "--device"))
            device = 1;
        else if (!strcmp(argv[k], "--abi") && k + 1 < argc)
            abi_arg = argv[++k];
        else if (!strcmp(argv[k], "--serial") && k + 1 < argc)
            serial_arg = argv[++k];
        else if (!strcmp(argv[k], "--touch-keyboard"))
            touch_keyboard = 1;
        else if (!strcmp(argv[k], "--no-touch-keyboard"))
            touch_keyboard = 0;
        else if (!strcmp(argv[k], "--no-keys"))
            keys_on = 0;
        else if (!strcmp(argv[k], "--explore-rounds") && k + 1 < argc)
            explore_rounds = (unsigned)strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--no-verify"))
            verify = 0;
        else if (!strcmp(argv[k], "--resume-capture") && k + 1 < argc)
            resume_arg = argv[++k];
        else if (!strcmp(argv[k], "--image-list") && k + 1 < argc)
            list_arg = argv[++k];
        else if (!strcmp(argv[k], "--image-index") && k + 1 < argc)
            list_index = strtoul(argv[++k], NULL, 10);
        else if (argv[k][0] != '-' && image == NULL)
            image = argv[k];
        else
            return usage();
    }
    if (target == NULL)
        target = desk[HOST_OS].name;
    android_target = strcmp(target, "android") == 0;
    if (!android_target) {
        if (desk_find(target) < 0)
            return usage();
        os = (desk_os)desk_find(target);
        /* A macOS output needs the Apple SDK, and FR-04 has no macOS host. */
        if (os != HOST_OS && (os == OS_MACOS || HOST_OS == OS_MACOS)) {
            fprintf(stderr, "sallyport: --target %s is not available on a %s host\n", target, desk[HOST_OS].label);
            return 2;
        }
    }
    if ((device || touch_keyboard >= 0 || abi_arg != NULL) && !android_target)
        return usage();
    if (serial_arg != NULL && !device)
        return usage();
    if (android_target) {
        if (sp_android_select(abi_arg, serial_arg, why, sizeof why) != 0) {
            fprintf(stderr, "sallyport: %s\n", why);
            return 2;
        }
        if (sp_android_check(why, sizeof why) != 0) {
            fprintf(stderr, "sallyport: --target android: %s\n", why);
            return 2;
        }
        /* A pull can change the Java source and keep the old classes.dex. */
        if (sp_android_dex_stale(SP_SRC_DIR "/build/android/classes.dex",
                                 SP_SRC_DIR "/platform/android/org/sallyport/app/SallyActivity.java"))
            warn("build/android/classes.dex is older than platform/android SallyActivity.java: the APK "
                 "does not have the change; run python tools/build_android_deps.py");
        /* The co-simulation uses a host executable of the same generated C. */
    }
    if (list_arg != NULL) {
        /* --image-list FILE --image-index N: the image path from a batch
         * list file (tool/batch.c), not from the command line. */
        if (image != NULL ||
            sp_batch_list_get(list_arg, list_index, list_image, sizeof list_image, list_rel, sizeof list_rel) != 0) {
            fprintf(stderr, "sallyport: --image-list: no usable entry %lu\n", list_index);
            return 2;
        }
        image = list_image;
    }
    if (image == NULL || frames == 0 || frames > 1000000ul || random_runs > 8u)
        return usage();
    if (out_arg != NULL) {
        if (strlen(out_arg) > 900)
            return usage();
        if (make_abs(out_arg, out, sizeof out) != 0) {
            fprintf(stderr, "sallyport: the output path is too long\n");
            return 2;
        }
    } else {
        char rel[96];
        default_out(image, rel, sizeof rel, android_target ? ".apk" : desk[os].exe);
        if (make_abs(rel, out, sizeof out) != 0) {
            fprintf(stderr, "sallyport: the output path is too long\n");
            return 2;
        }
    }
    if (load_image(image))
        return 1;
    if ((k = select_machine(machine_arg, os_override ? os_path : NULL)) != 0)
        return k;
    if (!os_override)
        os_path = os_default_path();
    if (load_os(os_path))
        return 1;
    if (is_xex && xex.trailing) {
        snprintf(msg, sizeof msg, "the XEX file has %zu bytes after the last segment; the load ignores them",
                 xex.trailing);
        warn(msg);
    }
    if (strcmp(os_sha, os_pinned_sha()) != 0) {
        if (!os_override) {
            fprintf(stderr, "sallyport: the OS image %s does not have the pinned SHA-256\n", os_path);
            return 1;
        }
        snprintf(msg, sizeof msg, "the OS image is not the pinned %s image (override)", os_pinned_name());
        warn(msg);
    } else if (os_override) {
        os_override = 0; /* the same image as the default */
    }
    if (pal)
        warn("PAL override: the machine runs at the PAL frame rate (49.86 Hz)");
    if (resume_arg != NULL && (k = load_resume(resume_arg, frames)) != 0)
        return k;

    if (snprintf(work, sizeof work, "%s.work", out) >= (int)sizeof work) {
        fprintf(stderr, "sallyport: the output path is too long\n");
        return 2;
    }
    if (sp_make_parents(out) != 0) {
        fprintf(stderr, "sallyport: cannot make the folder of %s\n", out);
        return 1;
    }
    if (SP_MKDIR(work) != 0 && errno != EEXIST) {
        fprintf(stderr, "sallyport: cannot make the folder %s\n", work);
        return 1;
    }
    /* FR-48: the capture database of this image, read before the runs. */
    if (db_path_for(out, db_path, sizeof db_path) != 0) {
        fprintf(stderr, "sallyport: cannot make the capture database folder for %s\n", out);
        return 1;
    }
    k = sp_capdb_load(&db, db_path, image_sha, os_sha, &db_err);
    if (k < 0) {
        fprintf(stderr, "sallyport: capture database %s: %s. The tool does not change or delete it. "
                        "Move it away to start a new database.\n", db_path, db_err);
        return 1;
    }
    db_before = sp_capdb_seen(&db);
    printf("capture database: %s (%s, %lu instruction addresses, %lu merges)\n", db_path,
           k == 1 ? "new" : "read", db_before, (unsigned long)db.merges);

    /* The runs: attract mode, scripted input, user recordings, seeded
     * random input (capture), then one more seeded recording that the
     * capture does not see (co-simulation only, TC-04). */
    add_run("attract", NULL, 1);
    snprintf(path, sizeof path, "%s/scripted.rec", work);
    if (write_rec(path, 0, 0, 0, frames))
        return 1;
    add_run("scripted", path, 1);
    for (i = 0; i < nrec; i++) {
        char abs_rec[PATH_CAP];
        if (make_abs(user_rec[i], abs_rec, sizeof abs_rec) != 0) {
            fprintf(stderr, "sallyport: the recording path %s is too long\n", user_rec[i]);
            return 2;
        }
        snprintf(name, sizeof name, have_resume ? "resume, recording %u" : "recording %u", i + 1u);
        add_run(name, abs_rec, 1);
        runs[nruns - 1u].resume = have_resume;
    }
    if (have_resume && nrec == 0) {
        add_run("resume, no input", NULL, 1);
        runs[nruns - 1u].resume = 1;
        snprintf(path, sizeof path, "%s/resume_random.rec", work);
        if (write_rec(path, 1, (uint32_t)(seed + 2000003u), (unsigned long)resume_rep.frame, frames))
            return 1;
        add_run("resume, random input", path, 1);
        runs[nruns - 1u].resume = 1;
    }
    for (i = 0; i < random_runs; i++) {
        snprintf(path, sizeof path, "%s/random_%u.rec", work, i + 1u);
        if (write_rec(path, 1, (uint32_t)(seed + i * 7919u), 0, frames))
            return 1;
        snprintf(name, sizeof name, "random %u", i + 1u);
        add_run(name, path, 1);
    }
    snprintf(path, sizeof path, "%s/extra.rec", work);
    if (write_rec(path, 1, (uint32_t)(seed + 1000003u), 0, frames))
        return 1;
    add_run("extra (not captured)", path, 0);
    if (keys_on) {
        /* FR-59: this run finds out if the game reads the keyboard. */
        snprintf(path, sizeof path, "%s/keys_1.rec", work);
        if (sp_keys_write_rec(path, (uint32_t)(seed + 3000017u), 1, frames))
            return 1;
        key_run = nruns;
        add_run("all keys 1", path, 1);
    }

    if (make_abs(image, image_abs, sizeof image_abs) != 0) {
        fprintf(stderr, "sallyport: the image path is too long\n");
        return 2;
    }
    printf("capture: %u runs of %lu frames\n", capture_runs(), frames);
    fflush(stdout);
    for (i = 0; i < nruns; i++) {
        sally_rec *r = NULL;
        if (runs[i].rec_path[0]) {
            if (load_rec(runs[i].rec_path, &rec_buf))
                return 1;
            r = &rec_buf;
        }
        if (interp_run(r, pal, runs[i].capture, runs[i].resume, keys_on && runs[i].capture ? KEY_POINTS_RUN : 0u,
                       frames, &runs[i].all, &runs[i].audio))
            return 1;
        if (i == 0) {
            /* The RAM as the CPU sees it (on the 130XE, with the window). */
            unsigned a;
            for (a = 0; a < 65536u; a++)
                ram_snap[a] = SALLY_PAGE_IS_RAM(m.bus.page_kind[a >> 8]) ? sally_bus_ram_byte(&m.bus, (uint16_t)a)
                                                                         : m.bus.ram[a];
        }
        key_scan();
        if (i == key_run && (keyuse.kinds || scan_hits)) {
            snprintf(path, sizeof path, "%s/keys_2.rec", work);
            if (sp_keys_write_rec(path, (uint32_t)(seed + 3007937u), 0, frames))
                return 1;
            add_run("all keys 2, no joystick", path, 1);
            snprintf(path, sizeof path, "%s/keys_extra.rec", work);
            if (sp_keys_write_rec(path, (uint32_t)(seed + 4000037u), 1, frames))
                return 1;
            add_run("extra keys (not capt.)", path, 0);
        }
    }
    if (keys_on && (keyuse.kinds || scan_hits) && key_branch_capture(KEY_POINTS_RUN, (uint32_t)seed))
        return 1;
    if (keyuse.kinds)
        sp_keyuse_text(&keyuse, key_text, sizeof key_text);
    else if (scan_hits)
        snprintf(key_text, sizeof key_text, "possible: %u instructions that did not run, the first at $%04X", scan_hits,
                 scan_first);
    else
        snprintf(key_text, sizeof key_text, "none found");
    printf("keyboard use: %s\n", key_text);
    if (touch_keyboard < 0)
        touch_keyboard = android_target && (keyuse.kinds || scan_hits);
    else if (android_target && !touch_keyboard && (keyuse.kinds || scan_hits))
        warn("the game reads the keyboard, but the port has no keyboard on the screen (--no-touch-keyboard)");
    if (android_target)
        printf("touch keyboard: %s\n", touch_keyboard ? "on" : "off");
    runs_to_db(&run_db);
    sp_capdb_merge(&db, &run_db);
    db_to_capture(&db);
    if (explore_rounds && explore(&db, argv[0], image_abs, os_path, os_override, pal,
                                  keys_on && (keyuse.kinds || scan_hits), 4u * frames, seed, explore_rounds, work) != 0)
        return 1;
    if (sp_capdb_save(&db, db_path) != 0) {
        fprintf(stderr, "sallyport: cannot write the capture database %s\n", db_path);
        return 1;
    }
    added = rom_flow(&m.bus);
    if (scan)
        scanned = rom_scan(&m.bus);
    if (scan)
        ram_scanned = ram_scan(&m.bus);
    for (a = 0; a < 65536u; a++) {
        if (seen[a] == 1 && m.bus.page_kind[a >> 8] == SALLY_PAGE_ROM)
            rom_seen++;
        else if (seen[a] == 1)
            ram_seen++;
        conflicts += conflict[a];
    }
    tc13_count(&m.bus);
    printf("captured %lu ROM and %lu RAM instruction addresses, %lu more from the ROM flow, %lu from the ROM scan, "
           "%lu from the RAM scan\n",
           rom_seen, ram_seen, added, scanned, ram_scanned);
    if (conflicts)
        printf("%lu RAM addresses had more than one opcode: each opcode gets a variant (FR-49)\n", conflicts);
    if (io_steps) {
        snprintf(msg, sizeof msg, "%lu CPU steps at I/O addresses were not translated", io_steps);
        warn(msg);
    }

    snprintf(path, sizeof path, "%s/capture.txt", work);
    if (write_capture_data(path))
        return 1;
    if (scan) {
        ram_flowed = ram_flow_merge(&m.bus);
        printf("%lu more from the RAM flow\n", ram_flowed);
    }
    snprintf(gen_c, sizeof gen_c, "%s/game.c", work);
    snprintf(rsp, sizeof rsp, "%s/link.rsp", work);
    if (generate(gen_c, pal))
        return 1;
    if (android_target) {
        snprintf(host_exe, sizeof host_exe, "%s/cosim%s", work, desk[HOST_OS].exe);
    } else if (os != HOST_OS) {
        /* FR-04: the output is for the other OS, so it cannot run here. The
         * co-simulation uses a host build of the same generated C, and the
         * report says that the output was not run on its target. */
        char rsp_x[PATH_CAP + 16];
        snprintf(rsp_x, sizeof rsp_x, "%s/link-%s.rsp", work, desk[os].name);
        if (compile(gen_c, out, rsp_x, os))
            return 1;
        snprintf(host_exe, sizeof host_exe, "%s/cosim%s", work, desk[HOST_OS].exe);
    } else {
        snprintf(host_exe, sizeof host_exe, "%s", out);
    }
    if (compile(gen_c, host_exe, rsp, HOST_OS))
        return 1;
    if (android_target) {
        char label[96];
        const char *b = out, *q;
        size_t n;
        for (q = out; *q; q++)
            if (*q == '/' || *q == '\\')
                b = q + 1;
        n = strcspn(b, ".");
        snprintf(label, sizeof label, "%.*s", (int)(n < 64 ? n : 64), b);
        if (sp_android_build(gen_c, work, out, image_sha, label, touch_keyboard))
            return 1;
    }
    printf("wrote %s\n", out);

    if (verify) {
        printf("co-simulation (TC-04): %u runs\n", nruns);
        fflush(stdout);
        {
            cosim_ctx cc;
            cc.exe = host_exe;
            cc.frames = frames;
            par_run(cosim_task, &cc, nruns);
        }
        for (i = 0; i < nruns; i++) {
            printf("  %-24s %s\n", runs[i].name, runs[i].result);
            if (strcmp(runs[i].result, "same") != 0)
                cosim_ok = 0;
        }
        if (!cosim_ok)
            warn("co-simulation did not pass for each run (see the run list)");
    }
    if (verify && device) {
        printf("Android device (TC-33): %u runs\n", nruns);
        if (sp_android_device_prepare(work, image_sha, why, sizeof why) != 0) {
            fprintf(stderr, "sallyport: --device: %s\n", why);
            return 1;
        }
        for (i = 0; i < nruns; i++) {
            char dmsg[160];
            int rc = sp_android_device_verify(image_sha, runs[i].rec_path, runs[i].resume ? resume_path : NULL, frames,
                                              &runs[i].d_all, &runs[i].d_audio, dmsg, sizeof dmsg);
            if (rc == 0)
                snprintf(runs[i].d_result, sizeof runs[i].d_result, "%s",
                         (runs[i].d_all == runs[i].all && runs[i].d_audio == runs[i].audio) ? "same" : "different");
            else
                snprintf(runs[i].d_result, sizeof runs[i].d_result, "%s", dmsg);
            printf("  %-24s %s\n", runs[i].name, runs[i].d_result);
            if (strcmp(runs[i].d_result, "same") != 0)
                device_ok = 0;
        }
        if (!device_ok)
            warn("the device check (TC-33) did not pass for each run");
    }

    memset(&ri, 0, sizeof ri);
    ri.image_path = image;
    ri.out = out;
    ri.target = target;
    ri.cross = !android_target && os != HOST_OS;
    ri.os_path = os_path;
    ri.pal = pal;
    ri.os_override = os_override;
    ri.touch_keyboard = touch_keyboard;
    ri.verified = verify;
    ri.key_text = key_text;
    ri.keys_on = keys_on;
    ri.frames = frames;
    ri.rom_seen = rom_seen;
    ri.ram_seen = ram_seen;
    ri.rom_flow_added = added;
    ri.rom_scan_added = scanned;
    ri.ram_scan_added = ram_scanned;
    ri.ram_flow_added = ram_flowed;
    ri.conflicts = conflicts;
    ri.db_path = db_path;
    ri.db_before = db_before;
    ri.db_after = sp_capdb_seen(&db);
    ri.db_merges = db.merges;
    snprintf(txt, sizeof txt, "%s.report.txt", out);
    snprintf(json, sizeof json, "%s.report.json", out);
    if (write_report(&ri, txt, json, cosim_ok, device_ok)) {
        fprintf(stderr, "sallyport: cannot write the report\n");
        return 1;
    }
    printf("report: %s\n", txt);
    printf("co-simulation: %s\n", !verify ? "not run" : cosim_ok ? "pass" : "FAIL");
    if (verify && device)
        printf("Android device: %s\n", device_ok ? "pass" : "FAIL");
    return verify && (!cosim_ok || !device_ok) ? 3 : 0;
}
