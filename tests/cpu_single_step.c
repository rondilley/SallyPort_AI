/*
 * cpu_single_step.c - TC-02: the SingleStepTests 65x02 "6502" set
 * (docs/cpu_test_set.md) against the interpreter.
 *
 * For each test: load the initial state, run one instruction, and compare the
 * end registers, the end RAM and each bus cycle (address, value, read or
 * write). Scope (docs/cpu_test_set.md section 3):
 *   - KIL opcodes: not run.
 *   - ANE $8B and LXA $AB: bus cycles only (SallyPort follows Altirra).
 *   - SHA $93 $9F, SHX $9E, SHY $9C, TAS $9B: all but the dummy cycle (the
 *     cycle before the write). Altirra reads at PC there.
 *   - TAS $9B with a page cross: also not the write cycle and the RAM.
 *   - All other opcodes: full compare.
 *
 * Usage: test_cpu_single_step DIR [opcode ...]   (opcodes in hex, for example a9)
 * Exit: 0 all pass, 1 a failure, 2 usage or input error, 77 DIR not found (skip).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"

#define SKIP_CODE 77
#define MAX_RAM 64
#define MAX_CYCLES 16
#define MAX_FILE (64L * 1024L * 1024L)
#define MAX_REPORT 5

typedef struct state {
    unsigned pc, s, a, x, y, p;
    unsigned ram_n;
    unsigned ram[MAX_RAM][2];
} state;

typedef struct test_case {
    state init, fin;
    unsigned cyc_n;
    unsigned cyc[MAX_CYCLES][3]; /* address, value, write */
    char name[32];
} test_case;

/* ---- A strict parser for the test file format ---------------------------- */

typedef struct parser {
    const char *p, *end;
    const char *err;
} parser;

static void ws(parser *ps)
{
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\n' || *ps->p == '\r' || *ps->p == '\t'))
        ps->p++;
}

static int expect(parser *ps, char ch)
{
    ws(ps);
    if (ps->p >= ps->end || *ps->p != ch) {
        ps->err = "unexpected character";
        return 0;
    }
    ps->p++;
    return 1;
}

static int peek(parser *ps, char ch)
{
    ws(ps);
    return ps->p < ps->end && *ps->p == ch;
}

/* A string with no escape sequences. Copies at most cap - 1 bytes to out. */
static int str(parser *ps, char *out, size_t cap)
{
    size_t n = 0;
    if (!expect(ps, '"'))
        return 0;
    while (ps->p < ps->end && *ps->p != '"') {
        if (*ps->p == '\\') {
            ps->err = "escape in string";
            return 0;
        }
        if (n + 1 < cap)
            out[n++] = *ps->p;
        ps->p++;
    }
    if (ps->p >= ps->end) {
        ps->err = "string not closed";
        return 0;
    }
    ps->p++;
    out[n] = '\0';
    return 1;
}

static int num(parser *ps, unsigned *out, unsigned max)
{
    unsigned long v = 0;
    int digits = 0;
    ws(ps);
    while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
        v = v * 10u + (unsigned long)(*ps->p - '0');
        if (v > max) {
            ps->err = "number out of range";
            return 0;
        }
        ps->p++;
        digits++;
    }
    if (!digits) {
        ps->err = "number expected";
        return 0;
    }
    *out = (unsigned)v;
    return 1;
}

static int ram_list(parser *ps, state *st)
{
    st->ram_n = 0;
    if (!expect(ps, '['))
        return 0;
    if (peek(ps, ']'))
        return expect(ps, ']');
    do {
        if (st->ram_n >= MAX_RAM) {
            ps->err = "too many ram entries";
            return 0;
        }
        if (!expect(ps, '[') || !num(ps, &st->ram[st->ram_n][0], 0xFFFF) || !expect(ps, ',') ||
            !num(ps, &st->ram[st->ram_n][1], 0xFF) || !expect(ps, ']'))
            return 0;
        st->ram_n++;
    } while (peek(ps, ',') && expect(ps, ','));
    return expect(ps, ']');
}

static int state_obj(parser *ps, state *st)
{
    char key[16];
    unsigned seen = 0;
    if (!expect(ps, '{'))
        return 0;
    do {
        unsigned *dst = NULL, max = 0xFF, bit = 0;
        if (!str(ps, key, sizeof key) || !expect(ps, ':'))
            return 0;
        if (!strcmp(key, "pc")) { dst = &st->pc; max = 0xFFFF; bit = 1; }
        else if (!strcmp(key, "s")) { dst = &st->s; bit = 2; }
        else if (!strcmp(key, "a")) { dst = &st->a; bit = 4; }
        else if (!strcmp(key, "x")) { dst = &st->x; bit = 8; }
        else if (!strcmp(key, "y")) { dst = &st->y; bit = 16; }
        else if (!strcmp(key, "p")) { dst = &st->p; bit = 32; }
        else if (!strcmp(key, "ram")) {
            if (!ram_list(ps, st))
                return 0;
            seen |= 64;
            continue;
        } else {
            ps->err = "unknown state key";
            return 0;
        }
        if (!num(ps, dst, max))
            return 0;
        seen |= bit;
    } while (peek(ps, ',') && expect(ps, ','));
    if (seen != 127) {
        ps->err = "state key missing";
        return 0;
    }
    return expect(ps, '}');
}

static int cycle_list(parser *ps, test_case *t)
{
    char kind[8];
    t->cyc_n = 0;
    if (!expect(ps, '['))
        return 0;
    if (peek(ps, ']'))
        return expect(ps, ']');
    do {
        if (t->cyc_n >= MAX_CYCLES) {
            ps->err = "too many cycles";
            return 0;
        }
        if (!expect(ps, '[') || !num(ps, &t->cyc[t->cyc_n][0], 0xFFFF) || !expect(ps, ',') ||
            !num(ps, &t->cyc[t->cyc_n][1], 0xFF) || !expect(ps, ',') || !str(ps, kind, sizeof kind) ||
            !expect(ps, ']'))
            return 0;
        if (!strcmp(kind, "read"))
            t->cyc[t->cyc_n][2] = 0;
        else if (!strcmp(kind, "write"))
            t->cyc[t->cyc_n][2] = 1;
        else {
            ps->err = "unknown cycle type";
            return 0;
        }
        t->cyc_n++;
    } while (peek(ps, ',') && expect(ps, ','));
    return expect(ps, ']');
}

static int test_obj(parser *ps, test_case *t)
{
    char key[16];
    unsigned seen = 0;
    if (!expect(ps, '{'))
        return 0;
    do {
        if (!str(ps, key, sizeof key) || !expect(ps, ':'))
            return 0;
        if (!strcmp(key, "name")) {
            if (!str(ps, t->name, sizeof t->name))
                return 0;
            seen |= 1;
        } else if (!strcmp(key, "initial")) {
            if (!state_obj(ps, &t->init))
                return 0;
            seen |= 2;
        } else if (!strcmp(key, "final")) {
            if (!state_obj(ps, &t->fin))
                return 0;
            seen |= 4;
        } else if (!strcmp(key, "cycles")) {
            if (!cycle_list(ps, t))
                return 0;
            seen |= 8;
        } else {
            ps->err = "unknown test key";
            return 0;
        }
    } while (peek(ps, ',') && expect(ps, ','));
    if (seen != 15) {
        ps->err = "test key missing";
        return 0;
    }
    return expect(ps, '}');
}

/* ---- Running one test ----------------------------------------------------- */

static sally_bus bus;
static sally_bus_cycle trace[MAX_CYCLES + 8];

typedef enum { FULL, CYCLES_ONLY, SH, SH_NO_WRITE } scope;

/* Returns NULL on a pass, or a short reason. */
static const char *run_one(const test_case *t, scope sc, char *detail, size_t dcap)
{
    sally_cpu cpu;
    unsigned i;
    memset(&cpu, 0, sizeof cpu);
    cpu.pc = (uint16_t)t->init.pc;
    cpu.s = (uint8_t)t->init.s;
    cpu.a = (uint8_t)t->init.a;
    cpu.x = (uint8_t)t->init.x;
    cpu.y = (uint8_t)t->init.y;
    cpu.p = (uint8_t)t->init.p;
    for (i = 0; i < t->init.ram_n; i++)
        bus.ram[t->init.ram[i][0]] = (uint8_t)t->init.ram[i][1];
    bus.cycle = 0;
    bus.trace = trace;
    bus.trace_cap = sizeof trace / sizeof trace[0];
    bus.trace_len = 0;

    sally_cpu_step(&cpu, &bus);

    detail[0] = '\0';
    if (bus.trace_len != t->cyc_n) {
        snprintf(detail, dcap, "%u cycles, expected %u", (unsigned)bus.trace_len, t->cyc_n);
        return "cycle count";
    }
    for (i = 0; i < t->cyc_n; i++) {
        if ((sc == SH || sc == SH_NO_WRITE) && i == t->cyc_n - 2)
            continue;
        if (sc == SH_NO_WRITE && i == t->cyc_n - 1)
            continue;
        if (trace[i].addr != t->cyc[i][0] || trace[i].value != t->cyc[i][1] || trace[i].write != t->cyc[i][2]) {
            snprintf(detail, dcap, "cycle %u: %04X %02X %s, expected %04X %02X %s", i + 1, trace[i].addr,
                     trace[i].value, trace[i].write ? "W" : "R", t->cyc[i][0], t->cyc[i][1],
                     t->cyc[i][2] ? "W" : "R");
            return "bus cycle";
        }
    }
    if (sc == CYCLES_ONLY)
        return NULL;
    if (cpu.pc != t->fin.pc || cpu.s != t->fin.s || cpu.a != t->fin.a || cpu.x != t->fin.x || cpu.y != t->fin.y ||
        cpu.p != t->fin.p) {
        snprintf(detail, dcap, "pc %04X s %02X a %02X x %02X y %02X p %02X, expected pc %04X s %02X a %02X x %02X y %02X p %02X",
                 cpu.pc, cpu.s, cpu.a, cpu.x, cpu.y, cpu.p, t->fin.pc, t->fin.s, t->fin.a, t->fin.x, t->fin.y,
                 t->fin.p);
        return "registers";
    }
    if (sc == SH_NO_WRITE)
        return NULL;
    for (i = 0; i < t->fin.ram_n; i++) {
        if (bus.ram[t->fin.ram[i][0]] != t->fin.ram[i][1]) {
            snprintf(detail, dcap, "ram %04X = %02X, expected %02X", t->fin.ram[i][0], bus.ram[t->fin.ram[i][0]],
                     t->fin.ram[i][1]);
            return "ram";
        }
    }
    return NULL;
}

/* ---- One opcode file ------------------------------------------------------ */

/* A byte of the initial RAM of a test, or -1 if the test does not give it. */
static int init_byte(const test_case *t, unsigned addr)
{
    unsigned i;
    for (i = 0; i < t->init.ram_n; i++)
        if (t->init.ram[i][0] == addr)
            return (int)t->init.ram[i][1];
    return -1;
}

static scope scope_of(unsigned op, const test_case *t)
{
    if (op == 0x8B || op == 0xAB)
        return CYCLES_ONLY;
    if (op == 0x9B) {
        int lo = init_byte(t, (t->init.pc + 1u) & 0xFFFFu);
        return (lo < 0 || (unsigned)lo + t->init.y > 0xFFu) ? SH_NO_WRITE : SH;
    }
    if (op == 0x93 || op == 0x9C || op == 0x9E || op == 0x9F)
        return SH;
    return FULL;
}

static int is_kil(unsigned op)
{
    return (op & 0x0F) == 0x02 && op != 0x82 && op != 0xA2 && op != 0xC2 && op != 0xE2;
}

static char *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    if (f == NULL) {
        fprintf(stderr, "cannot open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (*len = ftell(f)) < 0 || *len > MAX_FILE || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "cannot size %s, or it is larger than %ld bytes\n", path, MAX_FILE);
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)*len + 1);
    if (buf == NULL || fread(buf, 1, (size_t)*len, f) != (size_t)*len) {
        fprintf(stderr, "cannot read %s\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    return buf;
}

/* Returns -1 on an input error, else the number of failed tests. */
static long run_file(const char *dir, unsigned op, unsigned long *ntests)
{
    char path[1024];
    long len, fails = 0, reported = 0;
    char *buf;
    parser ps;
    static test_case t;
    char detail[256];

    snprintf(path, sizeof path, "%s/%02x.json", dir, op);
    buf = read_file(path, &len);
    if (buf == NULL)
        return -1;
    ps.p = buf;
    ps.end = buf + len;
    ps.err = NULL;
    *ntests = 0;
    if (!expect(&ps, '['))
        goto bad;
    if (!peek(&ps, ']')) {
        do {
            const char *why;
            if (!test_obj(&ps, &t))
                goto bad;
            (*ntests)++;
            why = run_one(&t, scope_of(op, &t), detail, sizeof detail);
            if (why != NULL) {
                fails++;
                if (reported++ < MAX_REPORT)
                    printf("FAIL %02x \"%s\": %s: %s\n", op, t.name, why, detail);
            }
        } while (peek(&ps, ',') && expect(&ps, ','));
    }
    if (!expect(&ps, ']'))
        goto bad;
    free(buf);
    return fails;
bad:
    fprintf(stderr, "parse error in %s at byte %ld: %s\n", path, (long)(ps.p - buf), ps.err ? ps.err : "?");
    free(buf);
    return -1;
}

int main(int argc, char **argv)
{
    unsigned ops[256], nops = 0, i;
    unsigned long total = 0, total_fail = 0, files_fail = 0;
    FILE *probe;
    char path[1024];

    if (argc < 2) {
        fprintf(stderr, "usage: test_cpu_single_step DIR [opcode ...]\n");
        return 2;
    }
    snprintf(path, sizeof path, "%s/a9.json", argv[1]);
    probe = fopen(path, "rb");
    if (probe == NULL) {
        printf("SKIP: test data not found in %s (docs/cpu_test_set.md)\n", argv[1]);
        return SKIP_CODE;
    }
    fclose(probe);

    if (argc > 2) {
        for (i = 2; i < (unsigned)argc && nops < 256; i++) {
            char *endp;
            unsigned long v = strtoul(argv[i], &endp, 16);
            if (*endp != '\0' || v > 0xFF) {
                fprintf(stderr, "bad opcode %s\n", argv[i]);
                return 2;
            }
            ops[nops++] = (unsigned)v;
        }
    } else {
        for (i = 0; i < 256; i++)
            if (!is_kil(i))
                ops[nops++] = i;
    }

    sally_bus_init(&bus);
    for (i = 0; i < nops; i++) {
        unsigned long n = 0;
        long f = run_file(argv[1], ops[i], &n);
        if (f < 0)
            return 2;
        total += n;
        total_fail += (unsigned long)f;
        if (f > 0) {
            files_fail++;
            printf("opcode %02x %s: %ld of %lu tests fail\n", ops[i], sally_cpu_mnemonic((uint8_t)ops[i]), f, n);
        }
    }
    printf("TC-02: %u opcode files, %lu tests, %lu fail (%lu files with failures)\n", nops, total, total_fail,
           files_fail);
    return total_fail ? 1 : 0;
}
