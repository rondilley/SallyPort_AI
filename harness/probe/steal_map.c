/*
 * steal_map.c - prints the ANTIC steal map of one scan line, one character
 * for each cycle 0 to 113. Used by tools/hrm_dma_charts.py to compare the
 * core with the DMA charts of HRM 4.14 (docs/timing_contract.md open item 10).
 *
 * Usage: sally_steal_map MODE WIDTH HSCROL FIRST
 *   MODE    ANTIC mode, hexadecimal 2 to F
 *   WIDTH   DMACTL bits 0 and 1: 1 narrow, 2 normal, 3 wide
 *   HSCROL  0 to 15 (the mode line has horizontal scroll), or -1 (no scroll)
 *   FIRST   1: first line of the mode line, 0: the second line
 * P/M DMA and display list DMA are on. The mode line starts at line 8.
 *
 * Output characters: P P/M DMA, D display list DMA, C character name fetch,
 * F character data or bitmap fetch, R refresh, V virtual fetch, . CPU cycle.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "antic.h"
#include "bus.h"

static sally_bus bus;
static sally_antic an;

int main(int argc, char **argv)
{
    long mode, width, hs, first;
    uint8_t pat[SALLY_ANTIC_CYCLES + 1];
    uint8_t halt[SALLY_ANTIC_CYCLES];
    char out[SALLY_ANTIC_CYCLES + 1];
    unsigned x, line;
    if (argc != 5) {
        fprintf(stderr, "usage: sally_steal_map MODE WIDTH HSCROL FIRST\n");
        return 2;
    }
    mode = strtol(argv[1], NULL, 16);
    width = strtol(argv[2], NULL, 10);
    hs = strtol(argv[3], NULL, 10);
    first = strtol(argv[4], NULL, 10);
    if (mode < 2 || mode > 15 || width < 1 || width > 3 || hs < -1 || hs > 15) {
        fprintf(stderr, "sally_steal_map: argument out of range\n");
        return 2;
    }

    sally_bus_init(&bus);
    bus.page_kind[0xD4] = SALLY_PAGE_IO;
    sally_antic_power_on(&an, &bus, 0);
    if (sally_antic_attach(&an, &bus) != 0)
        return 1;
    /* Display list at $1000: the mode line with LMS $2000, then JVB. */
    bus.ram[0x1000] = (uint8_t)(mode | 0x40 | (hs >= 0 ? 0x10 : 0));
    bus.ram[0x1001] = 0x00;
    bus.ram[0x1002] = 0x20;
    bus.ram[0x1003] = 0x41;
    bus.ram[0x1004] = 0x00;
    bus.ram[0x1005] = 0x10;
    sally_antic_write(&an, &bus, 0xD402, 0x00);
    sally_antic_write(&an, &bus, 0xD403, 0x10);
    sally_antic_write(&an, &bus, 0xD400, (uint8_t)(width | 0x20 | 0x0C));
    sally_antic_write(&an, &bus, 0xD404, (uint8_t)(hs < 0 ? 0 : hs));

    line = first ? 8u : 9u;
    for (bus.cycle = 0; bus.cycle < (uint64_t)line * SALLY_ANTIC_CYCLES; bus.cycle++)
        (void)sally_antic_clock(&an, &bus);
    for (x = 0; x < SALLY_ANTIC_CYCLES; x++) {
        bus.cycle = (uint64_t)line * SALLY_ANTIC_CYCLES + x;
        halt[x] = (uint8_t)sally_antic_clock(&an, &bus);
    }
    memcpy(pat, an.pat, sizeof pat);

    for (x = 0; x < SALLY_ANTIC_CYCLES; x++) {
        char ch = '.';
        uint8_t p = pat[x];
        if (x == 0 || (x >= 2 && x <= 5)) {
            if (halt[x])
                ch = 'P';
        } else if (x == 1 || x == 6 || x == 7) {
            if (halt[x])
                ch = 'D';
        }
        if (ch == '.') {
            if (p & SALLY_DMA_REFRESH)
                ch = 'R';
            else if (p & SALLY_DMA_VIRTUAL)
                ch = 'V';
            else if (p & SALLY_DMA_PF)
                ch = (mode <= 7) ? 'C' : 'F';
            else if (p & SALLY_DMA_CHAR)
                ch = 'F';
        }
        out[x] = ch;
    }
    out[SALLY_ANTIC_CYCLES] = '\0';
    puts(out);
    return 0;
}
