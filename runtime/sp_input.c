/*
 * sp_input.c - the input of one Atari frame. Refer to sp_input.h.
 */
#include "sp_input.h"

#include <string.h>

void sp_input_from_machine(sp_frame_in *prev, const sally_machine *m)
{
    memset(prev, 0, sizeof *prev);
    prev->keys = m->pokey.keys;
    prev->mods = (uint8_t)((m->pokey.shift ? SP_MOD_SHIFT : 0) | (m->pokey.ctrl ? SP_MOD_CTRL : 0) |
                           (m->pokey.brk ? SP_MOD_BREAK : 0));
}

void sp_input_apply(sally_machine *m, sp_frame_in *prev, const sp_frame_in *cur)
{
    uint64_t diff = prev->keys ^ cur->keys;
    uint8_t md = (uint8_t)(prev->mods ^ cur->mods);
    unsigned code;
    sally_machine_set_input(m, &cur->in);
    for (code = 0; diff != 0 && code < 64u; code++) {
        uint64_t bit = (uint64_t)1u << code;
        if (diff & bit) {
            sally_pokey_set_key(&m->pokey, code, (cur->keys & bit) != 0);
            diff &= ~bit;
        }
    }
    if (md & SP_MOD_SHIFT)
        sally_pokey_set_shift(&m->pokey, (cur->mods & SP_MOD_SHIFT) != 0);
    if (md & SP_MOD_CTRL)
        sally_pokey_set_ctrl(&m->pokey, (cur->mods & SP_MOD_CTRL) != 0);
    if (md & SP_MOD_BREAK)
        sally_pokey_set_break(&m->pokey, (cur->mods & SP_MOD_BREAK) != 0);
    *prev = *cur;
}

void sp_input_from_rec(const sally_rec_state *s, sp_frame_in *out)
{
    memset(out, 0, sizeof *out);
    out->in.stick[0] = (uint8_t)(s->stick & 0x0Fu);
    out->in.trig[0] = (uint8_t)(s->trig != 0);
    out->in.consol = (uint8_t)(s->consol & 0x07u);
    out->in.reset = (uint8_t)(s->reset != 0);
    out->keys = s->keys;
    out->mods = (uint8_t)(s->mods & 7u);
}

void sp_input_to_rec(const sp_frame_in *in, sally_rec_state *out)
{
    memset(out, 0, sizeof *out);
    out->stick = (uint8_t)(in->in.stick[0] & 0x0Fu);
    out->trig = (uint8_t)(in->in.trig[0] != 0);
    out->consol = (uint8_t)(in->in.consol & 0x07u);
    out->reset = (uint8_t)(in->in.reset != 0);
    out->keys = in->keys;
    out->mods = (uint8_t)(in->mods & 7u);
}
