/*
 * sp_audio.h - audio output of an output executable (FR-53, FR-68). It reads
 * the mixed POKEY level log (FR-69) and writes 16-bit samples at the device
 * rate. It reads the machine state only (AR-05). No SDL in this file, so the
 * unit test can use it.
 *
 * Two modes, with the same sample clock:
 *   - off (FR-53, owner selection): the linear sum of the channel levels,
 *     averaged over each sample period.
 *   - stage 1 (FR-68): band-limited steps (a windowed-sinc step for each
 *     level change at its exact cycle), the POKEY non-linear mixer of HRM 5.3
 *     and a model of the analog output filter.
 */
#ifndef SP_AUDIO_H
#define SP_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "pokey.h"

#define SP_AUDIO_TAPS 16u
#define SP_AUDIO_PHASES 64u
#define SP_AUDIO_RING 8192u

typedef struct sp_audio {
    double cpu_hz, rate;   /* machine clock and output rate */
    uint64_t base;         /* machine cycle of output sample 0 */
    uint8_t level;         /* the mixed level (0-60) after the last step */
    /* off mode */
    uint64_t box_n;        /* index of the next sample */
    /* stage 1 */
    float ring[SP_AUDIO_RING];
    uint64_t out_n;        /* index of the next sample */
    double integ;          /* running sum of the step deltas */
    double lp, hp_x, hp_y; /* analog filter state */
    double dc_x, dc_y;     /* off mode DC blocker state */
} sp_audio;

/* The mixer curve: output amplitude for a sum of channel volumes 0-60. */
double sp_audio_mixer(unsigned sum);

/* Start at machine cycle start, with level 0. */
void sp_audio_reset(sp_audio *a, double cpu_hz, double rate, uint64_t start);

/* Makes the samples up to machine cycle end from the steps of log (cycles
 * in order, all before end). Writes at most cap samples to out; returns the
 * count. Both modes advance, so a mode change has no gap. */
size_t sp_audio_render(sp_audio *a, const sally_audio_log *log, uint64_t end, int stage1, int16_t *out, size_t cap);

#endif
