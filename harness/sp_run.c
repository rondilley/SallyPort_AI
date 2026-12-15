/*
 * sp_run.c - SallyPort development emulator, headless (v0.1): runs the
 * core with the interpreter for N frames and prints frame, RAM and audio
 * hashes (TC-01) and the speed (TC-10). No GPL code.
 *
 * Usage: sp_run --os FILE --cart FILE --frames N [--rec FILE] [--every K]
 */
#if defined(__CYGWIN__) && !defined(_POSIX_C_SOURCE)
/* msys and Cygwin have no C11 timespec_get: use POSIX clock_gettime. */
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sp_common.h"

static sally_machine m;
static sp_rec rec;
static sally_cart cart;
static uint8_t os[SALLY_OS_800_LEN];
static sally_audio_step steps[65536];
static sally_audio_log alog;

static double now_s(void)
{
    struct timespec ts;
#if defined(__CYGWIN__)
    clock_gettime(CLOCK_MONOTONIC, &ts);
#else
    timespec_get(&ts, TIME_UTC);
#endif
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv)
{
    const char *os_path = NULL, *cart_path = NULL, *rec_path = NULL;
    unsigned long frames = 600, every = 0, f;
    uint64_t all = SP_FNV_INIT, audio = SP_FNV_INIT;
    unsigned top;
    double t0, t1;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--os") && i + 1 < argc)
            os_path = argv[++i];
        else if (!strcmp(argv[i], "--cart") && i + 1 < argc)
            cart_path = argv[++i];
        else if (!strcmp(argv[i], "--rec") && i + 1 < argc)
            rec_path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--every") && i + 1 < argc)
            every = strtoul(argv[++i], NULL, 10);
        else {
            fprintf(stderr, "usage: sp_run --os FILE --cart FILE --frames N [--rec FILE] [--every K]\n");
            return 2;
        }
    }
    if (os_path == NULL || cart_path == NULL || frames == 0 || frames > 10000000ul)
        return 2;
    if (sp_load_os(os_path, os) || sp_load_cart(cart_path, &cart))
        return 1;
    if (rec_path != NULL && sp_rec_load(rec_path, &rec))
        return 1;

    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    m.pokey.audio = &alog;
    if (sally_machine_power_on(&m, os, sizeof os, cart.data, cart.len, 0, sp_cpu_reset) != 0) {
        fprintf(stderr, "power-on failed\n");
        return 1;
    }
    top = sp_ram_top(cart.len);
    t0 = now_s();
    for (f = 0; f < frames; f++) {
        sally_input in;
        uint64_t hf, hr;
        sp_rec_input(rec_path ? &rec : NULL, (uint32_t)f, &in);
        sally_machine_set_input(&m, &in);
        sally_machine_run_frame(&m, sp_cpu_step);
        {
            size_t k;
            for (k = 0; k < alog.count; k++) {
                audio = sp_fnv(audio, &steps[k].cycle, sizeof steps[k].cycle);
                audio = sp_fnv(audio, &steps[k].level, 1);
            }
        }
        if (alog.lost) {
            fprintf(stderr, "audio log overflow\n");
            return 1;
        }
        alog.count = 0;
        hf = sp_hash_frame(&m);
        hr = sp_hash_ram(&m, top);
        all = sp_fnv(all, &hf, sizeof hf);
        all = sp_fnv(all, &hr, sizeof hr);
        if (every && (f % every == 0 || f + 1 == frames))
            printf("frame %lu frame_hash %016llx ram_hash %016llx\n", f, (unsigned long long)hf,
                   (unsigned long long)hr);
    }
    t1 = now_s();
    printf("frames %lu all_hash %016llx audio_hash %016llx\n", frames, (unsigned long long)all,
           (unsigned long long)audio);
    printf("time %.3f s, %.1f frames/s, speed %.2f x NTSC\n", t1 - t0, (double)frames / (t1 - t0),
           (double)frames / (t1 - t0) / 59.9227);
    return 0;
}
