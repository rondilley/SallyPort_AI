/*
 * test_audio.c - unit test of the audio output (platform/sp_audio.c, FR-53,
 * FR-68): the HRM 5.3 mixer points, the sample clock of both modes, the
 * step height, and the aliasing of a high square wave.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sp_audio.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

#define CPU_HZ 1789772.5
#define RATE 48000.0
#define SECOND_CYCLES 1789772u

static sp_audio aud;
static sally_audio_step steps[200000];
static int16_t out[2][60000];

/* HRM 5.3: linear up to 15; 30 gives about 1.5 times and 60 about 2 times
 * the output of 15. */
static void test_mixer(void)
{
    unsigned s;
    CHECK(sp_audio_mixer(0) == 0.0);
    CHECK(sp_audio_mixer(15) == 15.0);
    CHECK(fabs(sp_audio_mixer(30) - 22.5) < 0.05);
    CHECK(fabs(sp_audio_mixer(60) - 30.0) < 0.05);
    for (s = 1; s <= 60; s++)
        CHECK(sp_audio_mixer(s) > sp_audio_mixer(s - 1));
}

/* A square wave of level 0 and lvl with a half period of half cycles,
 * for one second. Returns the step count. */
static size_t square(unsigned half, uint8_t lvl)
{
    size_t n = 0;
    uint64_t c;
    for (c = 1000; c < SECOND_CYCLES && n < sizeof steps / sizeof steps[0]; c += half) {
        steps[n].cycle = c;
        steps[n].level = (n & 1u) ? 0 : lvl;
        n++;
    }
    return n;
}

static size_t render(int stage1, size_t nsteps, int16_t *dst)
{
    sally_audio_log log;
    memset(&log, 0, sizeof log);
    log.steps = steps;
    log.cap = sizeof steps / sizeof steps[0];
    log.count = nsteps;
    sp_audio_reset(&aud, CPU_HZ, RATE, 0);
    return sp_audio_render(&aud, &log, SECOND_CYCLES, stage1, dst, sizeof out[0] / sizeof out[0][0]);
}

/* Both modes give one second of samples at the device rate (FR-53); stage 1
 * holds back the last 16 samples for the steps of the next frame. */
static void test_sample_clock(void)
{
    size_t n_off = render(0, 0, out[0]);
    size_t n_s1 = render(1, 0, out[1]);
    CHECK(n_off >= 47999 && n_off <= 48000);
    CHECK(n_s1 + SP_AUDIO_TAPS >= n_off - 1 && n_s1 + SP_AUDIO_TAPS <= n_off + 1);
}

/* One step from 0 to 15: the stage 1 output rises to 15 volume steps
 * (GAIN 700 each, 10500), and then the 20 Hz high-pass makes it decay. */
static void test_step(void)
{
    size_t n, i;
    int peak = 0;
    steps[0].cycle = 100000;
    steps[0].level = 15;
    n = render(1, 1, out[1]);
    for (i = 0; i < 2600 && i < n; i++)
        CHECK(out[1][i] == 0);
    for (i = 2600; i < 3200 && i < n; i++)
        if (out[1][i] > peak)
            peak = out[1][i];
    /* The band-limited step rings: an overshoot of less than 7%. Sample
     * 2800 is about 110 samples after the step (cycle 100000 is sample
     * 2682, and the kernel delay is 8 samples). The high-pass decay there
     * is exp(-2 pi 20 110 / 48000) = 0.750, so the level is about 7875. */
    CHECK(peak > 10500 && peak < 11235);
    CHECK(out[1][2800] > 7700 && out[1][2800] < 8050);
}

/* Amplitude of frequency f in samples from..from+len, Hann window. */
static double tone(const int16_t *x, size_t from, size_t len, double f)
{
    const double pi = 3.14159265358979323846;
    double re = 0.0, im = 0.0;
    size_t i;
    for (i = 0; i < len; i++) {
        double w = 0.5 - 0.5 * cos(2.0 * pi * (double)i / (double)(len - 1u));
        double ph = 2.0 * pi * f * (double)i / RATE;
        re += w * x[from + i] * cos(ph);
        im -= w * x[from + i] * sin(ph);
    }
    return sqrt(re * re + im * im);
}

/* A square wave with a half period of 45 cycles (19886 Hz). Its third
 * harmonic (59659 Hz) folds to 11659 Hz at 48 kHz. Stage 1 must hold that
 * alias 40 dB under the fundamental, and better than the off mode. */
static void test_alias(void)
{
    const double f0 = CPU_HZ / 90.0, alias = 3.0 * f0 - RATE;
    size_t ns = square(45, 8);
    double r_off, r_s1;
    render(0, ns, out[0]);
    render(1, ns, out[1]);
    r_off = 20.0 * log10(tone(out[0], 2000, 32768, alias) / tone(out[0], 2000, 32768, f0));
    r_s1 = 20.0 * log10(tone(out[1], 2000, 32768, alias) / tone(out[1], 2000, 32768, f0));
    printf("alias at %.0f Hz: off %.1f dB, stage 1 %.1f dB\n", alias, r_off, r_s1);
    CHECK(r_s1 < -40.0);
    CHECK(r_s1 < r_off - 10.0);
}

int main(void)
{
    test_mixer();
    test_sample_clock();
    test_step();
    test_alias();
    printf("test_audio: %d failures\n", failures);
    return failures ? 1 : 0;
}
