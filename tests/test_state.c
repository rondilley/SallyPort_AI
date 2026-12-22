/*
 * test_state.c - machine state save and load (core/state.c, v0.3 P1).
 *
 * Round trip: machine A runs to a stop point. The test saves A, loads the
 * snapshot into machine B, and runs A and B on. After each frame the two
 * full snapshots and the audio logs must agree byte for byte. A is the run
 * that did not stop.
 *
 * With no arguments, the test uses a synthetic OS ROM with no Atari code
 * (tests/state_test_os.asm). The stop points are frame ends, points in a
 * frame, a DLI, a VBI, an IRQ and a WSYNC hold. The bad-file part changes
 * each part of a snapshot and examines that the load refuses it and keeps
 * the machine unchanged.
 *
 * Corpus mode (local only, the images are not in the repository):
 *   test_state --os FILE --image FILE [--frames N]
 * runs a cartridge or XEX image with a fixed pseudo-random input, and does
 * the round trip at frames 100, 250, 400 and in the first DLI and VBI
 * after frames 150 and 300.
 *
 * Report mode (v0.3 P2, local only):
 *   test_state --os FILE --image FILE --report FILE --rec FILE [--frames N]
 * The interpreter runs the recording from power-on to the frame and PC of
 * a missed-code report that an executable wrote. Its machine state must
 * agree with the report snapshot. Then the interpreter continues in two
 * machines, one from the snapshot. The two must agree for N frames.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_interp.h"
#include "cpu_ops.h"
#include "machine.h"
#include "media.h"
#include "report.h"
#include "sp_xex.h"
#include "state.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* tests/state_test_os.asm, assembled with MADS 2.1.9: $E000 on, and the
 * vectors at $FFFA. */
static const uint8_t os_code[247] = {
    0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0xA2, 0x00, 0xBD, 0xC6, 0xE0, 0x9D, 0x00,
    0x30, 0xE8, 0xE0, 0x31, 0xD0, 0xF5, 0xA2, 0x00, 0x8A, 0x9D, 0x00, 0x31,
    0x9D, 0x00, 0x32, 0x9D, 0x00, 0x33, 0x9D, 0x00, 0x34, 0xE8, 0xD0, 0xF0,
    0xA9, 0x00, 0x8D, 0x02, 0xD4, 0xA9, 0x30, 0x8D, 0x03, 0xD4, 0xA9, 0x20,
    0x8D, 0x07, 0xD4, 0xA9, 0x3E, 0x8D, 0x00, 0xD4, 0xA9, 0x03, 0x8D, 0x1D,
    0xD0, 0xA9, 0x80, 0x8D, 0x00, 0xD0, 0xA9, 0x60, 0x8D, 0x04, 0xD0, 0xA9,
    0x0F, 0x8D, 0x12, 0xD0, 0xA9, 0x00, 0x8D, 0x0F, 0xD2, 0xA9, 0x03, 0x8D,
    0x0F, 0xD2, 0xA9, 0x40, 0x8D, 0x00, 0xD2, 0xA9, 0xA8, 0x8D, 0x01, 0xD2,
    0xA9, 0x90, 0x8D, 0x02, 0xD2, 0xA9, 0xC6, 0x8D, 0x03, 0xD2, 0xA9, 0x00,
    0x8D, 0x08, 0xD2, 0xA9, 0x01, 0x8D, 0x0E, 0xD2, 0x8D, 0x09, 0xD2, 0xA9,
    0xC0, 0x8D, 0x0E, 0xD4, 0x58, 0xE6, 0x80, 0xA5, 0x80, 0x8D, 0x1A, 0xD0,
    0xAD, 0x0A, 0xD2, 0x85, 0x81, 0xA6, 0x80, 0x9D, 0x00, 0x24, 0x4C, 0x7D,
    0xE0, 0x2C, 0x0F, 0xD4, 0x8D, 0x0F, 0xD4, 0x10, 0x0D, 0x48, 0xE6, 0x82,
    0xA5, 0x82, 0x8D, 0x0A, 0xD4, 0x8D, 0x18, 0xD0, 0x68, 0x40, 0x48, 0xE6,
    0x83, 0xA5, 0x83, 0x8D, 0x00, 0xD0, 0x29, 0x0F, 0x09, 0xA0, 0x8D, 0x01,
    0xD2, 0x68, 0x40, 0x48, 0xA9, 0x00, 0x8D, 0x0E, 0xD2, 0xA9, 0x01, 0x8D,
    0x0E, 0xD2, 0xE6, 0x84, 0x68, 0x40, 0x70, 0x70, 0x70, 0x4D, 0x00, 0x31,
    0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D,
    0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x0D, 0x0D, 0x0D, 0x0D,
    0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D,
    0x0D, 0x0D, 0x0D, 0x0D, 0x41, 0x00, 0x30};
static const uint8_t os_vec[6] = {
    0x91, 0xE0, 0x00, 0xE0, 0xB7, 0xE0};

#define DLI_FIRST 0xE099u
#define DLI_LAST 0xE0A5u
#define VBI_FIRST 0xE0A6u
#define VBI_LAST 0xE0B6u
#define IRQ_FIRST 0xE0B7u

static uint8_t os[SALLY_OS_800_LEN];
static uint8_t img[SALLY_QUOTA_XEX];
static size_t img_len;
static sally_cart cart;
static sally_xex xex;
static sp_xex_seg xseg[SALLY_XEX_MAX_SEGS];
static unsigned nseg;

static sally_machine ma, mb;
static sp_xex xa, xb;
static sp_xex *cur_x;
static sally_audio_step steps_a[65536], steps_b[65536];
static sally_audio_log log_a, log_b;
static uint8_t *snap_a, *snap_b, *work;
static size_t snap_len;

/* One CPU step, with the XEX loader trap at the same point as the port
 * tool (tool/sallyport.c run_step). */
static void step(sally_cpu *c, sally_bus *b)
{
    if (cur_x != NULL && !c->halted && (cur_x->state == SP_XEX_BOOT || cur_x->state == SP_XEX_INIT)) {
        SP_REPOLL;
        if (!c->nmi_pend && !c->irq_pend && sp_xex_at(cur_x, c->pc)) {
            sp_xex_trap(cur_x, c, b);
            return;
        }
    }
    sally_cpu_step(c, b);
}

static void reset(sally_cpu *c, sally_bus *b)
{
    sally_cpu_reset(c, b);
}

static int power_on(sally_machine *m, sally_audio_log *lg, sp_xex *x)
{
    m->pokey.audio = lg;
    lg->count = 0;
    lg->lost = 0;
    if (sally_machine_power_on(m, os, sizeof os, nseg ? NULL : cart.data, nseg ? 0 : cart.len, 0, reset) != 0)
        return -1;
    sp_xex_start(x, img, xseg, nseg);
    return 0;
}

static void run_frame(sally_machine *m, sp_xex *x)
{
    cur_x = x;
    sally_machine_run_frame(m, step);
}

static void run_steps(sally_machine *m, sp_xex *x, unsigned long n)
{
    cur_x = x;
    while (n--)
        step(&m->cpu, &m->bus);
}

/* Input for frame f: the same pseudo-random pattern for A and B. */
static void input(sally_machine *m, unsigned long f)
{
    static const uint8_t dirs[9] = {0, 1, 2, 4, 8, 5, 6, 9, 10};
    sally_input in;
    uint32_t s = (uint32_t)(f / 24u) * 1664525u + 1013904223u;
    memset(&in, 0, sizeof in);
    in.stick[0] = dirs[(s >> 8) % 9u];
    in.trig[0] = (uint8_t)((s >> 16) & 1u);
    in.consol = (uint8_t)(((f % 600u) >= 30u && (f % 600u) < 40u) ? 0x01u : 0x00u);
    sally_machine_set_input(m, &in);
}

static int same_audio(void)
{
    if (log_a.count != log_b.count || log_a.lost || log_b.lost)
        return 0;
    return memcmp(steps_a, steps_b, log_a.count * sizeof steps_a[0]) == 0;
}

/* Saves A, loads into a new B, then runs both for "more" frames. Returns
 * the count of frames that did not agree. */
static int round_trip(unsigned long frame, unsigned long more, const char *what)
{
    const char *err = "";
    unsigned long f;
    int bad = 0;
    CHECK(sally_state_save(&ma, snap_a, snap_len) == snap_len);
    xb = xa;
    CHECK(power_on(&mb, &log_b, &xb) == 0);
    xb = xa; /* the loader state is outside the machine (P2 keeps it in the report) */
    if (sally_state_load(&mb, snap_a, snap_len, &err) != 0) {
        printf("FAIL %s: load: %s\n", what, err);
        failures++;
        return 1;
    }
    CHECK(sally_state_save(&mb, snap_b, snap_len) == snap_len);
    CHECK(memcmp(snap_a, snap_b, snap_len) == 0);
    for (f = 0; f < more; f++) {
        log_a.count = log_b.count = 0;
        input(&ma, frame + f);
        input(&mb, frame + f);
        run_frame(&ma, &xa);
        run_frame(&mb, &xb);
        sally_state_save(&ma, snap_a, snap_len);
        sally_state_save(&mb, snap_b, snap_len);
        if (memcmp(snap_a, snap_b, snap_len) != 0 || !same_audio() ||
            memcmp(ma.gtia.fb, mb.gtia.fb, sizeof ma.gtia.fb) != 0)
            bad++;
    }
    log_a.count = log_b.count = 0;
    if (bad) {
        printf("FAIL %s: %d of %lu frames differ after the load\n", what, bad, more);
        failures++;
    } else {
        printf("ok   %s: %lu frames agree (A pc $%04X line %u cycle %u)\n", what, more, ma.cpu.pc,
               (unsigned)ma.antic.y, (unsigned)ma.antic.x);
    }
    return bad;
}

/* Steps A until its PC is in [lo, hi] (after frame "frame"). */
static int run_until_pc(unsigned lo, unsigned hi, unsigned long limit)
{
    while (limit--) {
        run_steps(&ma, &xa, 1);
        if (ma.cpu.pc >= lo && ma.cpu.pc <= hi)
            return 0;
    }
    return -1;
}

/* Steps A until it is in an NMI handler of the kind in "bit" (NMIST $80
 * DLI, $40 VBI): the NMI sequence, then 3 more instructions. */
static int run_until_nmi(uint8_t bit, unsigned long limit)
{
    while (limit--) {
        int nmi = ma.cpu.nmi_pend != 0;
        run_steps(&ma, &xa, 1);
        if (nmi && (ma.antic.nmist & bit)) {
            run_steps(&ma, &xa, 3);
            return 0;
        }
    }
    return -1;
}

static void synthetic_os(void)
{
    memset(os, 0, sizeof os);
    memcpy(os + (0xE000u - 0xD800u), os_code, sizeof os_code);
    memcpy(os + (0xFFFAu - 0xD800u), os_vec, sizeof os_vec);
    nseg = 0;
    memset(&cart, 0, sizeof cart);
    cart.len = 0;
}

static void test_synthetic_round_trips(void)
{
    unsigned long f;
    synthetic_os();
    CHECK(power_on(&ma, &log_a, &xa) == 0);
    for (f = 0; f < 5; f++)
        run_frame(&ma, &xa);
    log_a.count = 0;
    round_trip(5, 60, "synthetic: frame end 5");
    run_steps(&ma, &xa, 1234);
    round_trip(65, 60, "synthetic: in frame 65");
    CHECK(run_until_pc(DLI_FIRST, DLI_LAST, 200000) == 0);
    round_trip(125, 60, "synthetic: in the DLI");
    CHECK(run_until_pc(VBI_FIRST, VBI_LAST, 200000) == 0);
    round_trip(185, 60, "synthetic: in the VBI");
    CHECK(run_until_pc(IRQ_FIRST, IRQ_FIRST + 16u, 200000) == 0);
    round_trip(245, 60, "synthetic: in the IRQ");
    /* A WSYNC hold: the DLI store to WSYNC, then one more step. */
    CHECK(run_until_pc(0xE0A1u, 0xE0A1u, 200000) == 0);
    CHECK(ma.bus.rdy_until > ma.bus.cycle);
    round_trip(305, 60, "synthetic: RDY low after WSYNC");
    /* Players, missiles, sound and the timer IRQ must be in use. */
    CHECK(ma.bus.ram[0x82] != 0 && ma.bus.ram[0x83] != 0 && ma.bus.ram[0x84] != 0);
}

/* The machine must not change when a load fails. */
static void expect_refused(const uint8_t *buf, size_t len, const char *what)
{
    const char *err = NULL;
    sally_state_save(&mb, snap_b, snap_len);
    if (sally_state_load(&mb, buf, len, &err) == 0) {
        printf("FAIL bad file accepted: %s\n", what);
        failures++;
        return;
    }
    CHECK(err != NULL && err[0] != 0);
    sally_state_save(&mb, work, snap_len);
    if (memcmp(work, snap_b, snap_len) != 0) {
        printf("FAIL bad file changed the machine: %s\n", what);
        failures++;
    }
}

static size_t block_at(const uint8_t *s, const char *tag)
{
    size_t pos = 16;
    while (pos + 8 <= snap_len) {
        uint32_t bl = (uint32_t)s[pos + 4] | ((uint32_t)s[pos + 5] << 8) | ((uint32_t)s[pos + 6] << 16) |
                      ((uint32_t)s[pos + 7] << 24);
        if (memcmp(s + pos, tag, 4) == 0)
            return pos;
        pos += 8u + bl;
    }
    return 0;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

#define FIELD_AT(tag, type, field) (block_at(work, tag) + 8u + offsetof(type, field))

static void test_bad_files(void)
{
    static const char *tags[7] = {"MACH", "CPU_", "BUS_", "ANTC", "GTIA", "POKY", "PIA_"};
    size_t n, k;
    uint8_t *good = snap_a;
    synthetic_os();
    CHECK(power_on(&ma, &log_a, &xa) == 0);
    CHECK(power_on(&mb, &log_b, &xb) == 0);
    for (n = 0; n < 7; n++)
        run_frame(&ma, &xa);
    run_frame(&mb, &xb);
    CHECK(sally_state_save(&ma, good, snap_len) == snap_len);
    CHECK(sally_state_save(&ma, good, snap_len - 1) == 0);

    /* Each cut-short length. */
    {
        int accepted = 0;
        for (n = 0; n < snap_len; n++)
            if (sally_state_load(&mb, good, n, NULL) == 0)
                accepted++;
        CHECK(accepted == 0);
    }
    expect_refused(good, snap_len - 1, "one byte short");
    expect_refused(NULL, snap_len, "NULL buffer");

#define MUTATE(stmt, what)                                                     \
    do {                                                                       \
        memcpy(work, good, snap_len);                                          \
        stmt;                                                                  \
        expect_refused(work, snap_len, what);                                  \
    } while (0)

    MUTATE(work[0] = 'X', "magic");
    MUTATE(put32(work + 8, SALLY_STATE_VERSION + 1u), "version");
    MUTATE(put32(work + 12, 6), "block count");
    MUTATE(put32(work + 12, 0xFFFFFFFFu), "block count max");
    for (k = 0; k < 7; k++) {
        size_t p = block_at(good, tags[k]);
        uint32_t bl = (uint32_t)good[p + 4] | ((uint32_t)good[p + 5] << 8) | ((uint32_t)good[p + 6] << 16) |
                      ((uint32_t)good[p + 7] << 24);
        CHECK(p != 0);
        MUTATE(put32(work + p + 4, bl + 1u), "block length + 1");
        MUTATE(put32(work + p + 4, bl - 1u), "block length - 1");
        MUTATE(put32(work + p + 4, 0xFFFFFFFFu), "block length max");
        MUTATE(memcpy(work + p, "ZZZZ", 4), "unknown tag");
        MUTATE(memcpy(work + p, tags[(k + 1) % 7], 4), "tag two times");
    }
    /* One extra byte after the last block. */
    memcpy(work, good, snap_len);
    work[snap_len] = 0;
    expect_refused(work, snap_len + 1u, "one byte after the last block");
    MUTATE(work[block_at(work, "MACH") + 8 + 32] ^= 1, "layout check");
    MUTATE(work[block_at(work, "MACH") + 8] ^= 1, "OS image check");
    MUTATE(work[block_at(work, "MACH") + 8 + 8] ^= 1, "cartridge image check");
    MUTATE(work[block_at(work, "MACH") + 8 + 16] = 0x20, "cartridge length");
    MUTATE(work[block_at(work, "MACH") + 8 + 24] = 1, "video standard");
    MUTATE(work[FIELD_AT("BUS_", sally_bus, page_kind) + 0xA0] ^= 1, "memory map");
    MUTATE(put32(work + FIELD_AT("ANTC", sally_antic, x), SALLY_ANTIC_CYCLES), "ANTIC x");
    MUTATE(put32(work + FIELD_AT("ANTC", sally_antic, y), 262), "ANTIC y");
    MUTATE(put32(work + FIELD_AT("ANTC", sally_antic, lines), 312), "ANTIC lines");
    MUTATE(put32(work + FIELD_AT("GTIA", sally_gtia, q_head), SALLY_GTIA_QUEUE), "GTIA queue head");
    MUTATE(put32(work + FIELD_AT("GTIA", sally_gtia, q_count), SALLY_GTIA_QUEUE + 1u), "GTIA queue count");
    MUTATE(put32(work + FIELD_AT("GTIA", sally_gtia, cursor), SALLY_ANTIC_CC + 1u), "GTIA cursor");
    MUTATE(work[FIELD_AT("GTIA", sally_gtia, size) + 3] = 4, "GTIA size");
    MUTATE(work[FIELD_AT("GTIA", sally_gtia, state) + 7] = 4, "GTIA state");
    MUTATE(work[FIELD_AT("POKY", sally_pokey, irqen_n)] = 5, "POKEY irqen_n");

    /* The good file loads, and the live pointers stay. */
    {
        sally_bus_cycle trace[4];
        const char *err = "";
        mb.bus.trace = trace;
        mb.bus.trace_cap = 4;
        CHECK(sally_state_load(&mb, good, snap_len, &err) == 0);
        CHECK(mb.bus.trace == trace && mb.bus.trace_cap == 4);
        CHECK(mb.pokey.audio == &log_b && mb.pokey.bus == &mb.bus && mb.gtia.antic == &mb.antic);
        CHECK(mb.bus.clock_ctx == &mb.antic && mb.bus.sync_ctx == &mb.pokey);
        CHECK(mb.bus.page_rom[0xE0] == ma.bus.page_rom[0xE0] - (const uint8_t *)&ma + (const uint8_t *)&mb);
        mb.bus.trace = NULL;
        mb.bus.trace_cap = 0;
        mb.bus.trace_len = 0;
    }
    /* A snapshot for a different OS image does not load. */
    {
        const char *err = "";
        mb.os[0x100] ^= 0xFFu;
        CHECK(sally_state_load(&mb, good, snap_len, &err) != 0);
        mb.os[0x100] ^= 0xFFu;
    }
}

/* Input recording of the runtime --verify mode: "frame stick trig consol". */
#define REC_MAX 8192u
static uint32_t rec_n;
static uint32_t rec_frame[REC_MAX];
static sally_input rec_in[REC_MAX];

static int load_rec(const char *path)
{
    char line[256];
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return -1;
    while (fgets(line, sizeof line, f) != NULL) {
        unsigned long fr;
        unsigned st, tr, co;
        char *p = strchr(line, '#');
        if (p != NULL)
            *p = 0;
        if (sscanf(line, "%lu %x %u %x", &fr, &st, &tr, &co) != 4)
            continue;
        if (rec_n == REC_MAX) {
            fclose(f);
            return -1;
        }
        memset(&rec_in[rec_n], 0, sizeof rec_in[rec_n]);
        rec_frame[rec_n] = (uint32_t)fr;
        rec_in[rec_n].stick[0] = (uint8_t)(st & 0x0Fu);
        rec_in[rec_n].trig[0] = (uint8_t)(tr != 0);
        rec_in[rec_n].consol = (uint8_t)(co & 0x07u);
        rec_n++;
    }
    fclose(f);
    return 0;
}

static void rec_input(sally_machine *m, unsigned long f)
{
    sally_input in;
    uint32_t i;
    memset(&in, 0, sizeof in);
    for (i = 0; i < rec_n && rec_frame[i] <= f; i++)
        in = rec_in[i];
    sally_machine_set_input(m, &in);
}

static uint8_t rep_buf[SALLY_QUOTA_REPORT];

static void report_check(const char *path, unsigned long frames)
{
    sally_report r;
    sally_media_err e;
    size_t n = 0;
    unsigned long f;
    const char *err = "";
    int found = 0, bad = 0;
    e = sally_media_read_file(path, rep_buf, sizeof rep_buf, sizeof rep_buf, &n);
    CHECK(e == SALLY_MEDIA_OK);
    if (e != SALLY_MEDIA_OK || (e = sally_report_parse(rep_buf, n, &r)) != SALLY_MEDIA_OK) {
        printf("FAIL report: %s\n", sally_media_error(e));
        failures++;
        return;
    }
    printf("report: pc $%04X code %02X %02X %02X frame %llu loader %u/%u/%u snapshot %zu bytes\n", r.pc,
           r.code[0], r.code[1], r.code[2], (unsigned long long)r.frame, r.xex_state, r.xex_next, r.xex_run_set,
           r.snap_len);
    CHECK(r.snap_len == snap_len);
    CHECK(power_on(&ma, &log_a, &xa) == 0);
    /* The interpreter run from power-on, to the instruction boundary at the
     * report PC in the report frame. */
    for (f = 0; f <= r.frame && !found; f++) {
        uint64_t f0 = ma.gtia.frames;
        rec_input(&ma, f);
        cur_x = &xa;
        while (ma.gtia.frames == f0) {
            if (ma.gtia.frames == r.frame && ma.cpu.pc == r.pc && !ma.cpu.nmi_pend && !ma.cpu.irq_pend) {
                sally_cpu *c = &ma.cpu;
                sally_bus *b = &ma.bus;
                SP_REPOLL; /* the dispatcher did this before the stop */
                if (!c->nmi_pend && !c->irq_pend) {
                    found = 1;
                    break;
                }
            }
            step(&ma.cpu, &ma.bus);
        }
        if (!found)
            sally_pokey_sync(&ma.pokey);
    }
    if (!found) {
        printf("FAIL report: the interpreter did not get to $%04X in frame %llu\n", r.pc,
               (unsigned long long)r.frame);
        failures++;
        return;
    }
    CHECK(xa.state == r.xex_state && xa.next == r.xex_next && (xa.run_set != 0) == (r.xex_run_set != 0));
    CHECK(sally_bus_peek(&ma.bus, r.pc) == r.code[0]);
    CHECK(power_on(&mb, &log_b, &xb) == 0);
    if (sally_state_load(&mb, r.snap, r.snap_len, &err) != 0) {
        printf("FAIL report snapshot: %s\n", err);
        failures++;
        return;
    }
    xb = xa;
    xb.state = r.xex_state;
    xb.next = r.xex_next;
    xb.run_set = r.xex_run_set;
    mb.cpu.op = ma.cpu.op; /* the stop reads the opcode into op; the next fetch sets it again */
    sally_state_save(&ma, snap_a, snap_len);
    sally_state_save(&mb, snap_b, snap_len);
    if (memcmp(snap_a, snap_b, snap_len) != 0) {
        size_t i = 0;
        while (snap_a[i] == snap_b[i])
            i++;
        printf("FAIL report snapshot differs from the interpreter run at byte %zu\n", i);
        failures++;
        return;
    }
    printf("ok   report snapshot agrees with the interpreter run from power-on\n");
    /* Both machines continue: B is the resume from the report. */
    log_a.count = log_b.count = 0;
    for (f = (unsigned long)r.frame; f < (unsigned long)r.frame + frames; f++) {
        if (f != (unsigned long)r.frame) {
            rec_input(&ma, f);
            rec_input(&mb, f);
        }
        log_a.count = log_b.count = 0;
        run_frame(&ma, &xa);
        run_frame(&mb, &xb);
        sally_state_save(&ma, snap_a, snap_len);
        sally_state_save(&mb, snap_b, snap_len);
        if (memcmp(snap_a, snap_b, snap_len) != 0 || !same_audio())
            bad++;
    }
    if (bad) {
        printf("FAIL report resume: %d of %lu frames differ\n", bad, frames);
        failures++;
    } else {
        printf("ok   report resume: %lu frames agree\n", frames);
    }
}

static int load_image(const char *os_path, const char *path)
{
    sally_media_err e;
    size_t os_len = 0;
    unsigned i;
    e = sally_media_read_file(os_path, os, sizeof os, sizeof os, &os_len);
    if (e != SALLY_MEDIA_OK || os_len != sizeof os) {
        printf("the OS image did not load\n");
        return -1;
    }
    e = sally_media_read_file(path, img, sizeof img, sizeof img, &img_len);
    if (e != SALLY_MEDIA_OK) {
        printf("the image did not load: %s\n", sally_media_error(e));
        return -1;
    }
    nseg = 0;
    if (sally_media_detect(img, img_len) == SALLY_FMT_XEX) {
        if ((e = sally_xex_parse(img, img_len, &xex)) != SALLY_MEDIA_OK) {
            printf("XEX parse: %s\n", sally_media_error(e));
            return -1;
        }
        for (i = 0; i < xex.nseg; i++) {
            xseg[i].start = xex.seg[i].start;
            xseg[i].end = xex.seg[i].end;
            xseg[i].offset = xex.seg[i].offset;
        }
        nseg = xex.nseg;
    } else if ((e = sally_cart_parse(img, img_len, &cart)) != SALLY_MEDIA_OK) {
        printf("cartridge parse: %s\n", sally_media_error(e));
        return -1;
    }
    return 0;
}

static void corpus(unsigned long frames)
{
    unsigned long f = 0;
    char what[64];
    CHECK(power_on(&ma, &log_a, &xa) == 0);
    for (; f < 100; f++) {
        input(&ma, f);
        run_frame(&ma, &xa);
    }
    log_a.count = 0;
    round_trip(f, frames, "frame end 100");
    f += frames;
    for (; f < 250; f++) {
        input(&ma, f);
        run_frame(&ma, &xa);
    }
    log_a.count = 0;
    round_trip(f, frames, "frame end 250");
    f += frames;
    if (run_until_nmi(0x80u, 2000000) == 0)
        round_trip(f, frames, "in a DLI");
    else
        printf("note no DLI in this title\n");
    f += frames;
    CHECK(run_until_nmi(0x40u, 2000000) == 0);
    round_trip(f, frames, "in a VBI");
    f += frames;
    for (; f < 400 + 3 * frames; f++) {
        input(&ma, f);
        run_frame(&ma, &xa);
    }
    log_a.count = 0;
    snprintf(what, sizeof what, "frame end %lu", f);
    round_trip(f, frames, what);
    /* The loader state is outside the machine snapshot: a title can start
     * from its INIT code and never return (state INIT). The P2 report keeps
     * state, next and run_set. */
    if (nseg)
        printf("note XEX loader state %d, next segment %u\n", xa.state, xa.next);
}

int main(int argc, char **argv)
{
    const char *os_path = NULL, *image = NULL, *report = NULL, *rec = NULL;
    unsigned long frames = 120;
    int i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--os") && i + 1 < argc)
            os_path = argv[++i];
        else if (!strcmp(argv[i], "--image") && i + 1 < argc)
            image = argv[++i];
        else if (!strcmp(argv[i], "--report") && i + 1 < argc)
            report = argv[++i];
        else if (!strcmp(argv[i], "--rec") && i + 1 < argc)
            rec = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = strtoul(argv[++i], NULL, 10);
        else {
            printf("usage: test_state [--os FILE --image FILE [--report FILE --rec FILE] [--frames N]]\n");
            return 2;
        }
    }
    snap_len = sally_state_size();
    snap_a = malloc(snap_len);
    snap_b = malloc(snap_len);
    work = malloc(snap_len + 1u);
    if (snap_a == NULL || snap_b == NULL || work == NULL)
        return 1;
    log_a.steps = steps_a;
    log_a.cap = sizeof steps_a / sizeof steps_a[0];
    log_b.steps = steps_b;
    log_b.cap = sizeof steps_b / sizeof steps_b[0];
    if (os_path != NULL || image != NULL) {
        if (os_path == NULL || image == NULL || frames == 0 || frames > 100000ul)
            return 2;
        if (load_image(os_path, image) != 0)
            return 1;
        if (report != NULL) {
            if (rec != NULL && load_rec(rec) != 0)
                return 1;
            report_check(report, frames);
        } else {
            corpus(frames);
        }
    } else {
        printf("snapshot size %zu bytes\n", snap_len);
        test_synthetic_round_trips();
        test_bad_files();
    }
    free(snap_a);
    free(snap_b);
    free(work);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("all state tests passed\n");
    return 0;
}
