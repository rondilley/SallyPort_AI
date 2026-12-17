/*
 * keys.h - keyboard use of a game, and the key presses of the capture (FR-59).
 *
 * 1. Detection. The development emulator gives the bus cycles of each CPU
 *    step to sp_keyuse_step. The game reads the keyboard if code that is not
 *    in the OS ROM reads KBCODE, SKSTAT while a key is down, or the OS key
 *    variables CH and BRKKEY after the OS put a key press into them, or if the
 *    OS gives a key to a K: read. Only the last cycle of an instruction
 *    counts, so a store with an index (which reads the address first) does
 *    not. A search for instructions in memory (sp_keyuse_scan) finds code that
 *    did not run. It can find data, so it is only a possible use.
 * 2. Key presses. SP_KEY_PRESSES presses: each key of the keyboard alone, with
 *    Shift and with Control, and Break. sp_keys_write_rec makes a recording
 *    that does all of them, in a random sequence, again and again. For the
 *    branch capture, sp_key_branch_input gives the input of one branch: from a
 *    saved state of a game, one key press.
 *
 * HWREF: HRM 5.8 "Key codes", Table 11; HRM 5.8 KBCODE, SKSTAT. The OS
 * variables: Atari OS database names CH, BRKKEY.
 */
#ifndef SP_KEYS_H
#define SP_KEYS_H

#include <stddef.h>
#include <stdint.h>

#include "bus.h"
#include "sp_input.h"

enum { SP_KU_KBCODE = 0, SP_KU_SKSTAT, SP_KU_CH, SP_KU_BREAK, SP_KU_KDEV, SP_KU_COUNT };

typedef struct sp_keyuse {
    unsigned kinds;                /* bit n: SP_KU_n was seen */
    uint16_t pc[SP_KU_COUNT];      /* the first instruction of each kind */
    int key_seen, break_seen;      /* this run pressed a key, Break */
    unsigned ch_read;              /* steps left after an OS read of a key in CH */
    int ch_os, brk_os;             /* CH and BRKKEY have a value from the OS after a press */
} sp_keyuse;

/* Starts a run: the kinds stay, the run data goes to 0. */
void sp_keyuse_run(sp_keyuse *u);

/* The input of the next frame. */
void sp_keyuse_input(sp_keyuse *u, const sp_frame_in *in);

/* One CPU step: its bus cycles, its PC, and 1 if the PC is in the OS ROM. */
void sp_keyuse_step(sp_keyuse *u, const sally_bus_cycle *t, size_t n, uint16_t pc, int os_code);

/* Count of instructions in mem that read KBCODE or CH with an absolute
 * address. skip has 1 for each page that is not game memory. */
unsigned sp_keyuse_scan(const uint8_t *mem, const uint8_t skip[256], uint16_t *first);

/* "KBCODE at $A75C, CH at $1CCD" into out. */
void sp_keyuse_text(const sp_keyuse *u, char *out, size_t cap);

#define SP_KEY_CODES 53u
#define SP_KEY_PRESSES (3u * SP_KEY_CODES + 1u)

/* The keys and modifiers of press i (0 to SP_KEY_PRESSES - 1). */
void sp_key_press(unsigned i, uint64_t *keys, uint8_t *mods);

/* Writes a recording with key presses. stick 1: also random joystick and fire
 * input. Returns 0, or -1. */
int sp_keys_write_rec(const char *path, uint32_t seed, int stick, unsigned long frames);

#define SP_KEY_BRANCH_FRAMES 90u

/* The input of frame f (0 to SP_KEY_BRANCH_FRAMES - 1) of a branch: the press
 * i, then joystick input, the same press again (a second press ends a pause),
 * and a different key. START is not used. */
void sp_key_branch_input(unsigned i, uint32_t seed, unsigned f, sp_frame_in *out);

#endif
