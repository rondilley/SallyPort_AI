/*
 * sp_input.h - the input of one Atari frame (DR-02, ARCHITECTURE section
 * 10). Live play (platform/sp_sdl.c) and each replay of a recording (the
 * executable --verify mode, the port tool) apply the input with
 * sp_input_apply at the start of the frame. Thus a replay gives the same
 * calls into the hardware library, at the same cycle, as the live session.
 */
#ifndef SP_INPUT_H
#define SP_INPUT_H

#include <stdint.h>

#include "machine.h"
#include "rec.h"

enum { SP_MOD_SHIFT = 1, SP_MOD_CTRL = 2, SP_MOD_BREAK = 4 };

typedef struct sp_frame_in {
    sally_input in;
    uint64_t keys; /* bit n: the Atari key with key code n is down */
    uint8_t mods;  /* SP_MOD_* */
} sp_frame_in;

/* The keyboard state that the machine has (after a power-on or a snapshot
 * load), as the "previous" input. */
void sp_input_from_machine(sp_frame_in *prev, const sally_machine *m);

/* Applies cur: the joystick, trigger, console and Reset key state, then
 * each key that changed (lowest key code first), then Shift, Control and
 * Break if they changed. Sets *prev to *cur. */
void sp_input_apply(sally_machine *m, sp_frame_in *prev, const sp_frame_in *cur);

/* Conversions to and from the recording format (joystick 0 only). */
void sp_input_from_rec(const sally_rec_state *s, sp_frame_in *out);
void sp_input_to_rec(const sp_frame_in *in, sally_rec_state *out);

#endif
