/*
 * sp_runtime.h - runtime of an output executable (ARCHITECTURE section 15,
 * runtime/ and platform/). No interpreter (AR-07).
 */
#ifndef SP_RUNTIME_H
#define SP_RUNTIME_H

#include "machine.h"

/* Cold start of the machine with the embedded images and the native reset
 * sequence. It also attaches the register log (FR-62, FR-69) and the level
 * log of each POKEY channel. The mixed level log (m->pokey.audio) stays as
 * the caller set it. Returns 0 or -1. */
int sp_rt_power_on(sally_machine *m);

/* The register log and the channel level logs of the last frame. They are
 * cleared at the start of each frame. Read only (AR-05). */
const sally_reglog *sp_rt_reglog(void);
const sally_audio_log *sp_rt_channel_log(unsigned ch);

/* Runs one frame of translated code. On missed code it shows the error and
 * returns -1. */
int sp_rt_run_frame(sally_machine *m);

/* The text of the missed-code error, for the last failed frame. */
const char *sp_rt_error(void);

/* The owner notice and the AltirraOS notice (OPR-04), for the about text. */
const char *sp_rt_os_notice(void);

/* SDL3 window, input and audio loop (platform/sp_sdl.c). Returns the exit code. */

#endif
