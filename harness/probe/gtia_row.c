/*
 * gtia_row.c - slice S5 probe (SallyPort harness only): the core side of
 * the delay_probe compare.
 *
 * Loads a test program XEX that the harness makes (harness/probe/delay/,
 * our own code, not a user image) into a flat 64K RAM machine with the
 * CPU, ANTIC and GTIA of the core. Runs it from its run address for N
 * frames with no OS, and prints each change of color index along one
 * frame buffer row, in the format of delay_probe.c.
 *
 * The test programs do not use the OS: they write their own display list
 * and registers. Thus the oracle (after an OS boot) and the core give the
 * same steady picture.
 *
 * Usage: sally_gtia_row file.xex [row] [frames]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "antic.h"
#include "bus.h"
#include "cpu.h"
#include "cpu_interp.h"
#include "gtia.h"

static sally_bus bus;
static sally_antic an;
static sally_gtia gt;
static sally_cpu cpu;
static uint8_t file[65536 + 1024];

/* Loads the XEX segments into RAM. Returns the run address, or -1. Each
 * length is checked against the file size. */
static long load_xex(const uint8_t *d, size_t n)
{
    size_t i = 0;
    long run = -1;
    if (n < 2 || d[0] != 0xFF || d[1] != 0xFF)
        return -1;
    i = 2;
    while (i + 4 <= n) {
        unsigned start, end;
        if (d[i] == 0xFF && d[i + 1] == 0xFF) {
            i += 2;
            continue;
        }
        start = (unsigned)d[i] | ((unsigned)d[i + 1] << 8);
        end = (unsigned)d[i + 2] | ((unsigned)d[i + 3] << 8);
        i += 4;
        if (end < start || i + (end - start + 1u) > n)
            return -1;
        memcpy(&bus.ram[start], &d[i], end - start + 1u);
        if (start <= 0x2E0u && end >= 0x2E1u)
            run = (long)(bus.ram[0x2E0] | ((unsigned)bus.ram[0x2E1] << 8));
        i += end - start + 1u;
    }
    return run;
}

int main(int argc, char **argv)
{
    FILE *f;
    size_t n;
    long run;
    int row, frames, x;
    const uint8_t *s;

    if (argc < 2) {
        fprintf(stderr, "usage: sally_gtia_row file.xex [row] [frames]\n");
        return 2;
    }
    row = argc > 2 ? atoi(argv[2]) : 100;
    frames = argc > 3 ? atoi(argv[3]) : 10;
    if (row < 0 || row >= (int)SALLY_FB_H || frames < 1 || frames > 10000) {
        fprintf(stderr, "row or frames out of range\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", argv[1]);
        return 1;
    }
    n = fread(file, 1, sizeof file, f);
    fclose(f);

    sally_bus_init(&bus);
    bus.trace = NULL;
    bus.page_kind[0xD0] = SALLY_PAGE_IO;
    bus.page_kind[0xD4] = SALLY_PAGE_IO;
    run = load_xex(file, n);
    if (run < 0) {
        fprintf(stderr, "not a valid XEX with a run address\n");
        return 1;
    }
    sally_antic_power_on(&an, &bus, 0);
    sally_gtia_power_on(&gt, &bus, 0);
    if (sally_antic_attach(&an, &bus) != 0 || sally_gtia_attach(&gt, &bus, &an) != 0) {
        fprintf(stderr, "attach failed\n");
        return 1;
    }
    memset(&cpu, 0, sizeof cpu);
    cpu.s = 0xFF;
    cpu.p = SP_FLAG_U | SP_FLAG_I;
    cpu.pc = (uint16_t)run;
    while (gt.frames < (uint64_t)frames)
        sally_cpu_step(&cpu, &bus);

    s = gt.fb[row];
    printf("row %d start index %02x\n", row, s[0]);
    for (x = 1; x < (int)SALLY_FB_W; x++)
        if (s[x] != s[x - 1])
            printf("col %3d hpos $%02X%s %02x -> %02x\n", x, 0x20 + x / 2, (x & 1) ? ".5" : "  ",
                   s[x - 1], s[x]);
    return 0;
}
