/*
 * sp_audio.c - audio output from the POKEY level log (FR-53, FR-68). Refer
 * to sp_audio.h.
 *
 * Stage 1 mixer. HWREF: HRM 5.3 "Audio output" (the mixer is linear up to
 * a sum of volumes of about 15; a sum of 30 gives about 1.5 times and a sum
 * of 60 about 2 times the output of a sum of 15). The curve below is a fit
 * to these three points, not a copy of an emulator table:
 *   f(s) = s                                  for s <= 15
 *   f(s) = 15 + 19.6 * (1 - exp(-(s - 15) / 31.2))  for s > 15
 * f(30) = 22.5 and f(60) = 30.0.
 *
 * The HRM gives no values for the analog output filter. The two filter
 * corners below are parameters (open item in ARCHITECTURE section 10).
 */
#include "sp_audio.h"

#include <math.h>
#include <string.h>

#define GAIN 700.0             /* output units for one volume step */
#define FILTER_LP_HZ 15000.0   /* analog low-pass corner (parameter) */
#define FILTER_HP_HZ 20.0      /* AC coupling high-pass corner (parameter) */
#define KERNEL_CUTOFF 0.90     /* step kernel corner, part of the Nyquist rate */

static float kernel[SP_AUDIO_PHASES][SP_AUDIO_TAPS];
static int kernel_done;

/* A windowed-sinc impulse for each fractional phase, each row with a sum
 * of 1. A level step adds delta times one row; the running sum of the
 * ring then gives a band-limited step. */
static void make_kernel(void)
{
    const double pi = 3.14159265358979323846;
    unsigned p, j;
    for (p = 0; p < SP_AUDIO_PHASES; p++) {
        double sum = 0.0, row[SP_AUDIO_TAPS];
        double frac = (double)p / SP_AUDIO_PHASES;
        for (j = 0; j < SP_AUDIO_TAPS; j++) {
            double x = (double)j - frac - (double)(SP_AUDIO_TAPS / 2u) + 0.5;
            double w = 0.5 + 0.5 * cos(pi * x / ((double)SP_AUDIO_TAPS / 2.0));
            double sinc = fabs(x) < 1e-9 ? 1.0 : sin(pi * KERNEL_CUTOFF * x) / (pi * KERNEL_CUTOFF * x);
            if (fabs(x) >= (double)SP_AUDIO_TAPS / 2.0)
                w = 0.0;
            row[j] = sinc * w;
            sum += row[j];
        }
        for (j = 0; j < SP_AUDIO_TAPS; j++)
            kernel[p][j] = (float)(row[j] / sum);
    }
    kernel_done = 1;
}

double sp_audio_mixer(unsigned sum)
{
    if (sum > 60u)
        sum = 60u;
    if (sum <= 15u)
        return (double)sum;
    return 15.0 + 19.6 * (1.0 - exp(-((double)sum - 15.0) / 31.2));
}

void sp_audio_reset(sp_audio *a, double cpu_hz, double rate, uint64_t start)
{
    if (!kernel_done)
        make_kernel();
    memset(a, 0, sizeof *a);
    a->cpu_hz = cpu_hz;
    a->rate = rate;
    a->base = start;
}

static int16_t clamp16(double v)
{
    return (int16_t)(v > 32767.0 ? 32767 : v < -32768.0 ? -32768 : v);
}

/* Machine cycle of the end of output sample n. */
static double sample_end(const sp_audio *a, uint64_t n)
{
    return (double)a->base + (double)(n + 1u) * a->cpu_hz / a->rate;
}

/* Off mode: the linear sum, averaged over each sample period. */
static size_t render_off(sp_audio *a, const sally_audio_log *log, uint64_t end, int16_t *out, size_t cap)
{
    const double period = a->cpu_hz / a->rate;
    uint8_t level = a->level;
    size_t k = 0, n = 0;
    while (n < cap && sample_end(a, a->box_n) <= (double)end) {
        double e = sample_end(a, a->box_n), t = e - period, acc = 0.0, x, y;
        while (k < log->count && (double)log->steps[k].cycle < e) {
            double sc = (double)log->steps[k].cycle;
            if (sc > t) {
                acc += (double)level * (sc - t);
                t = sc;
            }
            level = log->steps[k].level;
            k++;
        }
        acc += (double)level * (e - t);
        x = acc / period * GAIN;
        y = x - a->dc_x + 0.995 * a->dc_y;
        a->dc_x = x;
        a->dc_y = y;
        out[n++] = clamp16(y);
        a->box_n++;
    }
    return n;
}

/* Stage 1: band-limited steps of the mixer output, then the filter. */
static size_t render_stage1(sp_audio *a, const sally_audio_log *log, uint64_t end, int16_t *out, size_t cap)
{
    const double pi = 3.14159265358979323846;
    const double lp_k = 1.0 - exp(-2.0 * pi * FILTER_LP_HZ / a->rate);
    const double hp_r = exp(-2.0 * pi * FILTER_HP_HZ / a->rate);
    const double scale = a->rate / a->cpu_hz;
    uint8_t level = a->level;
    size_t k, n = 0;
    double end_pos = ((double)end - (double)a->base) * scale;
    for (k = 0; k < log->count; k++) {
        double d = (sp_audio_mixer(log->steps[k].level) - sp_audio_mixer(level)) * GAIN;
        double pos = ((double)log->steps[k].cycle - (double)a->base) * scale;
        uint64_t i;
        unsigned p, j;
        level = log->steps[k].level;
        if (d == 0.0)
            continue;
        if (pos < (double)a->out_n)
            pos = (double)a->out_n; /* not possible with cycles in order */
        i = (uint64_t)pos;
        p = (unsigned)((pos - (double)i) * SP_AUDIO_PHASES);
        if (p >= SP_AUDIO_PHASES)
            p = SP_AUDIO_PHASES - 1u;
        for (j = 0; j < SP_AUDIO_TAPS; j++)
            a->ring[(i + j) & (SP_AUDIO_RING - 1u)] += (float)d * kernel[p][j];
    }
    a->level = level;
    /* A sample is complete when no later step can add to it. */
    while (n < cap && (double)(a->out_n + SP_AUDIO_TAPS) <= end_pos) {
        float *slot = &a->ring[a->out_n & (SP_AUDIO_RING - 1u)];
        double y;
        a->integ += *slot;
        *slot = 0.0f;
        a->lp += lp_k * (a->integ - a->lp);
        y = a->lp - a->hp_x + hp_r * a->hp_y;
        a->hp_x = a->lp;
        a->hp_y = y;
        out[n++] = clamp16(y);
        a->out_n++;
    }
    return n;
}

size_t sp_audio_render(sp_audio *a, const sally_audio_log *log, uint64_t end, int stage1, int16_t *out, size_t cap)
{
    static int16_t spare[4096];
    uint8_t start_level = a->level;
    size_t n_off, n_s1;
    int16_t *off_out = stage1 ? spare : out;
    int16_t *s1_out = stage1 ? out : spare;
    size_t off_cap = stage1 ? sizeof spare / sizeof spare[0] : cap;
    size_t s1_cap = stage1 ? cap : sizeof spare / sizeof spare[0];
    n_off = render_off(a, log, end, off_out, off_cap);
    a->level = start_level;
    n_s1 = render_stage1(a, log, end, s1_out, s1_cap);
    return stage1 ? n_s1 : n_off;
}
