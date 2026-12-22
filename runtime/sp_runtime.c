/*
 * sp_runtime.c - main of an output executable, the native reset sequence,
 * the missed-code stop and the verify mode (ARCHITECTURE sections 6 and 15).
 *
 *   game.exe [--run-in-background]   plays the game in a window (SDL3);
 *                                    the option stops the pause when the
 *                                    window is not active
 *   game.exe --about                 image hash and the owner notice (OPR-04)
 *   game.exe --verify --frames N [--rec FILE] [--resume REPORT]
 *                                    headless: prints the frame, RAM and
 *                                    audio hashes in the format of
 *                                    harness/sp_run, for the co-simulation
 *                                    check (TC-04). --resume starts from
 *                                    the snapshot of a missed-code report
 *                                    (the resume runs of --resume-capture)
 *
 * At missed code, both modes write a report (media/report.h) to the user
 * data folder: the SDL preference path "SallyPort/<image SHA-256>" (SR-03).
 * On Android it is the app external files folder, so that `adb pull` can
 * get it. Then they stop with exit code 3 (FR-47).
 *
 * With SP_HEADLESS defined, the file compiles with no SDL: only --verify and
 * --about operate, and the report goes into the current folder. The port
 * tool uses this build to run --verify on an Android device (TC-33).
 */
#include "sp_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SP_HEADLESS
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#endif

#include "cpu_ops.h"
#include "rec.h"
#include "report.h"
#include "sp_gen.h"
#include "sp_sio.h"
#include "sp_input.h"
#include "sp_platform.h"
#include "state.h"

static char err_text[1024];
static int report_mode = SALLY_REPORT_WINDOW;
static char report_path[768];

static void native_reset(sally_cpu *c, sally_bus *b)
{
    SP_RESET;
}

static sally_reglog_entry reglog_store[16384];
static sally_reglog reglog;
static sally_audio_step chan_store[4][16384];
static sally_audio_log chan_log[4];

static void clear_logs(void)
{
    unsigned i;
    sally_reglog_clear(&reglog);
    for (i = 0; i < 4; i++) {
        chan_log[i].count = 0;
        chan_log[i].lost = 0;
    }
}

int sp_rt_power_on(sally_machine *m)
{
    unsigned i;
    sally_machine_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.os = sp_gen_os;
    cfg.os_len = sp_gen_os_len;
    cfg.cart = sp_gen_cart_len ? sp_gen_cart : NULL;
    cfg.cart_len = sp_gen_cart_len;
    cfg.cart_type = sp_gen_cart_type;
    cfg.pal = sp_gen_pal;
    cfg.xl = sp_gen_xl;
    cfg.xe = sp_gen_xe;
    if (sally_machine_power_on_cfg(m, &cfg, native_reset) != 0)
        return -1;
    sp_xex_start(&sp_xex_state, sp_gen_xex, sp_gen_xex_seg, sp_gen_xex_nseg);
    {
        /* The port tool parsed the same bytes; a parse error here is a
         * defect, not an image error. */
        static sally_atr disk;
        if (sp_gen_disk_len != 0 && sally_atr_parse(sp_gen_disk, sp_gen_disk_len, &disk) != SALLY_MEDIA_OK)
            return -1;
        sp_sio_start(&sp_sio_state, sp_gen_disk_len != 0 ? &disk : NULL);
    }
    sally_reglog_init(&reglog, reglog_store, sizeof reglog_store / sizeof reglog_store[0]);
    for (i = 0; i < 4; i++) {
        chan_log[i].steps = chan_store[i];
        chan_log[i].cap = sizeof chan_store[i] / sizeof chan_store[i][0];
        m->pokey.chan_audio[i] = &chan_log[i];
    }
    clear_logs();
    m->antic.log = &reglog;
    m->gtia.log = &reglog;
    m->pokey.log = &reglog;
    return 0;
}

const sally_reglog *sp_rt_reglog(void)
{
    return &reglog;
}

const sally_audio_log *sp_rt_channel_log(unsigned ch)
{
    return &chan_log[ch & 3u];
}

/* The folder for the missed-code report, with a separator at the end, in a
 * buffer from malloc. NULL with the cause in report_path. */
static char *report_dir(void)
{
    char *dir = NULL;
#if defined(SP_HEADLESS)
    dir = malloc(3);
    if (dir != NULL)
        memcpy(dir, "./", 3);
#elif defined(SDL_PLATFORM_ANDROID)
    const char *ext = SDL_GetAndroidExternalStoragePath();
    if (ext != NULL && (dir = malloc(strlen(ext) + 2)) != NULL) {
        memcpy(dir, ext, strlen(ext));
        memcpy(dir + strlen(ext), "/", 2);
    }
#else
    char *p = SDL_GetPrefPath("SallyPort", sp_gen_image_sha256);
    if (p != NULL && (dir = malloc(strlen(p) + 1)) != NULL)
        memcpy(dir, p, strlen(p) + 1);
    SDL_free(p);
#endif
    if (dir == NULL) {
#ifdef SP_HEADLESS
        snprintf(report_path, sizeof report_path, "(no report: out of memory)");
#else
        snprintf(report_path, sizeof report_path, "(no report: no user data folder: %s)", SDL_GetError());
#endif
    }
    return dir;
}

/* Writes the missed-code report (FR-47). The machine is at the instruction
 * boundary of the missed code: the dispatcher and the RAM guard stop before
 * the opcode fetch. Returns 0, or -1 with the cause in report_path. */
static int write_report(const sally_machine *m)
{
    sally_report r;
    size_t snap_cap = sally_state_size(), len;
    uint8_t *snap = NULL, *buf = NULL;
    char *dir;
    FILE *f;
    int rc = -1;
    unsigned i;
    memset(&r, 0, sizeof r);
    memcpy(r.sha256, sp_gen_image_sha256, sizeof r.sha256);
    r.pc = m->cpu.pc;
    for (i = 0; i < 3; i++)
        r.code[i] = sally_bus_peek(&m->bus, (uint16_t)(m->cpu.pc + i));
    r.mode = (uint8_t)report_mode;
    r.xex_state = (uint8_t)sp_xex_state.state;
    r.xex_run_set = (uint8_t)(sp_xex_state.run_set != 0);
    r.xex_next = sp_xex_state.next;
    r.frame = m->gtia.frames;
    snap = malloc(snap_cap);
    buf = malloc(sally_report_size(snap_cap));
    if (snap == NULL || buf == NULL || sally_report_size(snap_cap) == 0) {
        snprintf(report_path, sizeof report_path, "(no report: out of memory)");
        goto done;
    }
    r.snap = snap;
    r.snap_len = sally_state_save(m, snap, snap_cap);
    len = sally_report_write(&r, buf, sally_report_size(snap_cap));
    if (r.snap_len == 0 || len == 0) {
        snprintf(report_path, sizeof report_path, "(no report: internal error)");
        goto done;
    }
    dir = report_dir();
    if (dir == NULL)
        goto done;
    i = (unsigned)snprintf(report_path, sizeof report_path, "%smissed-code-f%llu-%04X.sprep", dir,
                           (unsigned long long)r.frame, (unsigned)r.pc);
    free(dir);
    if (i >= sizeof report_path) {
        snprintf(report_path, sizeof report_path, "(no report: the path is too long)");
        goto done;
    }
    f = fopen(report_path, "wb");
    if (f == NULL) {
        snprintf(report_path + strlen(report_path), sizeof report_path - strlen(report_path), " (cannot open)");
        goto done;
    }
    if (fwrite(buf, 1, len, f) != len) {
        fclose(f);
        snprintf(report_path + strlen(report_path), sizeof report_path - strlen(report_path), " (write error)");
        goto done;
    }
    if (fclose(f) != 0)
        snprintf(report_path + strlen(report_path), sizeof report_path - strlen(report_path), " (write error)");
    else
        rc = 0;
done:
    free(snap);
    free(buf);
    return rc;
}

int sp_rt_run_frame(sally_machine *m)
{
    clear_logs();
    if (sp_gen_run_frame(m) == 0)
        return 0;
    write_report(m);
    snprintf(err_text, sizeof err_text,
             "The game got to 6502 code at $%04X (opcode $%02X, frame %llu) that the port tool did not capture.\n"
             "Report: %s\n"
             "Run 'sallyport port --resume-capture' with this report to add the code and build the game again.",
             m->cpu.pc, m->cpu.op, (unsigned long long)m->gtia.frames, report_path);
    return -1;
}

/* AltirraOS is by Avery Lee, with this all-permissive notice, which each
 * executable with the pinned AltirraOS image keeps. An OS image that the
 * owner gave with --os (FR-06) can be proprietary (invariant 3). */
const char *sp_rt_os_notice(void)
{
    if (!sp_gen_os_altirra)
        return "The OS is not AltirraOS. It is an OS image that the owner of this executable gave to "
               "'sallyport port --os'. The executable is for the owner of that OS image only.";
    return "The OS is AltirraOS 3.11. Copyright (C) 2008-2020 Avery Lee. Copying and distribution of this "
           "file, with or without modification, are permitted in any medium without royalty provided the "
           "copyright notice and this notice are preserved. This file is offered as-is, without any "
           "warranty.";
}

const char *sp_rt_error(void)
{
    return err_text;
}

/* ---- Verify mode ---------------------------------------------------------- */

#define FNV_INIT 0xcbf29ce484222325ull
#define COL_FIRST 24u
#define COL_LAST 359u

static sally_rec rec;
static int have_rec;

/* The recording is untrusted input: media/rec.c checks it (SR-01). */
static int load_rec(const char *path)
{
    static char text[SALLY_QUOTA_REC + 1u];
    unsigned long line = 0;
    size_t n;
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "recording %s: cannot open\n", path);
        return -1;
    }
    n = fread(text, 1, sizeof text, f);
    fclose(f);
    if (n > SALLY_QUOTA_REC || sally_rec_parse(text, n, &rec, &line) != SALLY_MEDIA_OK) {
        fprintf(stderr, "recording %s: not correct (line %lu)\n", path, line);
        return -1;
    }
    have_rec = 1;
    return 0;
}

static uint64_t fnv(uint64_t h, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

static sally_audio_step steps[65536];
static sally_audio_log alog;

/* Loads the snapshot of a missed-code report into a machine after its
 * power-on. The report is untrusted: the parse and the state load check
 * it. Returns the frame of the snapshot, or -1. */
static long long resume_from(sally_machine *m, const char *path)
{
    static uint8_t buf[SALLY_QUOTA_REPORT + 1u];
    sally_report r;
    sally_media_err e;
    const char *err = "";
    size_t n;
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "report %s: cannot open\n", path);
        return -1;
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    e = sally_report_parse(buf, n, &r);
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "report %s: not a correct missed-code report (error %d)\n", path, (int)e);
        return -1;
    }
    if (memcmp(r.sha256, sp_gen_image_sha256, 64) != 0 || r.xex_next > sp_gen_xex_nseg ||
        (sp_gen_xex_nseg == 0) != (r.xex_state == SP_XEX_OFF) || r.frame > 0x7FFFFFFFull) {
        fprintf(stderr, "report %s: not for this executable\n", path);
        return -1;
    }
    if (sally_state_load(m, r.snap, r.snap_len, &err) != 0) {
        fprintf(stderr, "report %s: %s\n", path, err);
        return -1;
    }
    sp_xex_state.state = r.xex_state;
    sp_xex_state.next = r.xex_next;
    sp_xex_state.run_set = r.xex_run_set;
    return (long long)r.frame;
}

static int verify(sally_machine *m, unsigned long frames, const char *resume)
{
    uint64_t all = FNV_INIT, audio = FNV_INIT;
    unsigned top = sp_gen_xl                   ? 0x10000u /* the tool's ram_top */
                   : sp_gen_cart_len == 16384u ? 0x8000u
                   : sp_gen_cart_len == 8192u  ? 0xA000u
                                               : 0xC000u;
    unsigned long f, f_first = 0;
    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    m->pokey.audio = &alog;
    if (sp_rt_power_on(m) != 0)
        return 1;
    sp_frame_in prev, cur;
    if (resume != NULL) {
        long long r = resume_from(m, resume);
        if (r < 0)
            return 1;
        f_first = (unsigned long)r;
    }
    sp_input_from_machine(&prev, m);
    for (f = f_first; f < f_first + frames; f++) {
        sally_rec_state st;
        uint64_t hf = FNV_INIT, hr;
        size_t k;
        unsigned r;
        sally_rec_at(have_rec ? &rec : NULL, (uint32_t)f, &st);
        sp_input_from_rec(&st, &cur);
        sp_input_apply(m, &prev, &cur);
        if (sp_rt_run_frame(m) != 0) {
            printf("missed code at frame %lu: %s\n", f, sp_rt_error());
            printf("report %s\n", report_path);
            return 3;
        }
        for (k = 0; k < alog.count; k++) {
            audio = fnv(audio, &steps[k].cycle, sizeof steps[k].cycle);
            audio = fnv(audio, &steps[k].level, 1);
        }
        if (alog.lost) {
            fprintf(stderr, "audio log overflow\n");
            return 1;
        }
        alog.count = 0;
        for (r = 0; r < SALLY_FB_H; r++)
            hf = fnv(hf, &m->gtia.fb[r][COL_FIRST], COL_LAST - COL_FIRST + 1u);
        hr = fnv(FNV_INIT, m->bus.ram, top);
        if (sp_gen_xe)
            hr = fnv(hr, m->bus.xram, sizeof m->bus.xram); /* the tool's ram_hash */
        all = fnv(all, &hf, sizeof hf);
        all = fnv(all, &hr, sizeof hr);
    }
    printf("frames %lu all_hash %016llx audio_hash %016llx\n", frames, (unsigned long long)all,
           (unsigned long long)audio);
    return 0;
}

static sally_machine machine;

#ifndef SP_HEADLESS
/* The host of the platform layer: translated code (sp_platform.h). */
static char help_text[2048];

static int host_power_on(void *ctx, sally_machine *m)
{
    (void)ctx;
    return sp_rt_power_on(m);
}

static int host_run_frame(void *ctx, sally_machine *m)
{
    (void)ctx;
    return sp_rt_run_frame(m);
}

static const char *host_error(void *ctx)
{
    (void)ctx;
    return sp_rt_error();
}
#endif

int main(int argc, char **argv)
{
    int do_verify = 0, pause_on_focus_loss = 1, i;
    const char *resume = NULL;
    unsigned long frames = 600;
    const char *title = "SallyPort";
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--verify"))
            do_verify = 1;
        else if (!strcmp(argv[i], "--run-in-background"))
            pause_on_focus_loss = 0; /* FR-55: the pause is configurable */
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--about")) {
            printf("SallyPort output executable. Image sha256 %s. %u translated instructions.\n"
                   "It contains translated game code and is only for the owner of the image.\n%s\n",
                   sp_gen_image_sha256, sp_gen_instructions, sp_rt_os_notice());
            return 0;
        } else if (!strcmp(argv[i], "--resume") && i + 1 < argc) {
            resume = argv[++i];
        } else if (!strcmp(argv[i], "--rec") && i + 1 < argc) {
            if (load_rec(argv[++i]) != 0)
                return 1;
        }
    }
    if (do_verify) {
        report_mode = SALLY_REPORT_VERIFY;
        return verify(&machine, frames, resume);
    }
#ifdef SP_HEADLESS
    (void)pause_on_focus_loss;
    (void)title;
    fprintf(stderr, "this headless build has only --verify and --about\n");
    return 2;
#else
    if (argc > 0 && argv[0] != NULL) {
        const char *s = strrchr(argv[0], '\\');
        const char *t = strrchr(argv[0], '/');
        title = s && (!t || s > t) ? s + 1 : t ? t + 1 : argv[0];
    }
    {
        sp_host h;
        memset(&h, 0, sizeof h);
        snprintf(help_text, sizeof help_text,
                 "This executable contains translated game code. It is only for the owner of the game image.\n"
                 "Image SHA-256: %s\n%u translated 6502 instructions. Machine: Atari 800, %s.\n\n%s",
                 sp_gen_image_sha256, sp_gen_instructions, sp_gen_pal ? "PAL" : "NTSC", sp_rt_os_notice());
        h.pal = sp_gen_pal;
        h.help = help_text;
        h.allow_restart = 1;
        h.power_on = host_power_on;
        h.run_frame = host_run_frame;
        h.error = host_error;
        return sp_platform_main(&machine, title, pause_on_focus_loss, &h);
    }
#endif
}
