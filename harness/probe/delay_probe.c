/*
 * delay_probe.c - v0.1 entry gate E1 probe (SallyPort harness only).
 *
 * Links libatari800 (GPL-2.0-or-later). This file lives in harness/, which
 * never links into a SallyPort output (AR-06, OPR-05).
 *
 * Runs a test program (XEX) in the oracle for N frames and prints each
 * change of color index along one buffer row: column, horizontal position
 * ($20 + column / 2, docs/frame_contract.md), old index, new index.
 *
 * Usage: delay_probe file.xex [row] [frames]
 */
#include <stdio.h>
#include <stdlib.h>
#include "libatari800.h"
#include "oracle_config.h"

enum { W = 384, H = 240 };

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: delay_probe file.xex [row] [frames]\n");
        return 2;
    }
    int row = argc > 2 ? atoi(argv[2]) : 100;
    int frames = argc > 3 ? atoi(argv[3]) : 200;
    char *args[] = { SP_ORACLE_ARGS, "-ntsc", "-atari", "-nobasic", "-run", argv[1], NULL };
    input_template_t in;

    if (row < 0 || row >= H) {
        fprintf(stderr, "row out of range\n");
        return 2;
    }
    if (sp_oracle_cfg_check() != 0)
        return 1;
    if (!libatari800_init(SP_ORACLE_NARGS + 5, args)) {
        fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message());
        return 1;
    }
    libatari800_clear_input_array(&in);
    for (int f = 0; f < frames; f++)
        (void)libatari800_next_frame(&in);
    const unsigned char *s = libatari800_get_screen_ptr() + row * W;
    printf("row %d start index %02x\n", row, s[0]);
    for (int x = 1; x < W; x++)
        if (s[x] != s[x - 1])
            printf("col %3d hpos $%02X%s %02x -> %02x\n", x, 0x20 + x / 2, (x & 1) ? ".5" : "  ", s[x - 1], s[x]);
    libatari800_exit();
    return 0;
}
