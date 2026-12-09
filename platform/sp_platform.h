/*
 * sp_platform.h - the interface of the SDL3 platform layer (sp_sdl.c).
 * The output executable (translated code) and `sallyport play` (the
 * development emulator) use the same platform code (FR-45): the same
 * keys, gamepad, audio and picture. The host gives the machine steps.
 */
#ifndef SP_PLATFORM_H
#define SP_PLATFORM_H

#include <stdint.h>

#include "machine.h"
#include "sp_input.h"

typedef struct sp_host {
    int pal;              /* 1: PAL frame rate and palette */
    const char *help;     /* the first part of the F1 text (image, machine, notice) */
    int allow_restart;    /* 1: F9 does a cold restart */
    unsigned long max_frames; /* 0: no limit; else stop after this count of frames (tests) */
    /* Powers on the machine (or loads a snapshot). Returns 0 or -1. */
    int (*power_on)(void *ctx, sally_machine *m);
    /* Runs one frame. Returns 0, or -1 with a message from error(). */
    int (*run_frame)(void *ctx, sally_machine *m);
    const char *(*error)(void *ctx);
    /* Optional: the input of each frame, before run_frame (recording). */
    void (*frame_input)(void *ctx, const sally_machine *m, const sp_frame_in *in);
    void *ctx;
} sp_host;

/* Opens the window and runs until the user quits. Returns the exit code:
 * 0, 1 (start error) or 3 (run_frame error, for example missed code). */
int sp_platform_main(sally_machine *m, const char *title, int pause_on_focus_loss, const sp_host *h);

#endif
