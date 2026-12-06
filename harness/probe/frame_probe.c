/*
 * frame_probe.c - v0.1 entry gate E2 probe (SallyPort harness only).
 *
 * Links libatari800 (GPL-2.0-or-later). This file lives in harness/, which
 * never links into a SallyPort output (AR-06, OPR-05).
 *
 * Boots the oracle with its built-in AltirraOS and no image, runs N frames,
 * and prints the facts that docs/frame_contract.md records: frame rate,
 * frames that report an error, and the bounding box of drawn pixels.
 *
 * Usage: frame_probe [-ntsc|-pal] [frames] [out.bin]
 */
#include <stdio.h>
#include <stdlib.h>
#include "libatari800.h"
#include "oracle_config.h"

enum { W = 384, H = 240 };

int main(int argc, char **argv)
{
    char *mode = argc > 1 ? argv[1] : "-ntsc";
    int frames = argc > 2 ? atoi(argv[2]) : 300;
    const char *out = argc > 3 ? argv[3] : NULL;
    char *args[] = { SP_ORACLE_ARGS, mode, "-atari", "-nobasic", NULL };
    input_template_t in;
    int bad = 0, first_good = -1;

    if (sp_oracle_cfg_check() != 0)
        return 1;
    if (!libatari800_init(SP_ORACLE_NARGS + 3, args)) {
        fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message());
        return 1;
    }
    libatari800_clear_input_array(&in);
    for (int f = 0; f < frames; f++) {
        /* libatari800_next_frame returns 1 on success, 0 on an error. */
        if (libatari800_next_frame(&in)) {
            if (first_good < 0) first_good = f;
        } else {
            bad++;
        }
    }
    const unsigned char *s = libatari800_get_screen_ptr();
    int minx = W, maxx = -1, miny = H, maxy = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (s[y * W + x] != s[0]) {
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
    printf("mode %s frames %d fps %.4f\n", mode, libatari800_get_frame_number(), libatari800_get_fps());
    printf("frames with error %d, first good frame %d\n", bad, first_good);
    printf("background index %02x, drawn box x %d..%d y %d..%d\n", s[0], minx, maxx, miny, maxy);
    if (out) {
        FILE *o = fopen(out, "wb");
        if (!o || fwrite(s, 1, W * H, o) != W * H) { fprintf(stderr, "write failed\n"); return 1; }
        fclose(o);
    }
    libatari800_exit();
    return 0;
}
