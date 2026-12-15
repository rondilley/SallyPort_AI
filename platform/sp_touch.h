/*
 * sp_touch.h - touch controls on the screen (FR-56, decision 22).
 *
 * The screen is in landscape. The game picture is in the center. The left
 * panel has the movement control (a virtual joystick) and the START and
 * SELECT keys. The right panel has the fire button and the OPTION and Reset
 * keys. A small exit button is at the top right corner of the picture. This module has only the layout and the finger logic, with no SDL
 * calls, so that a unit test can examine it (tests/test_touch.c). The
 * platform layer draws the controls and sends the result through the shared
 * input path (AR-05), as it does for the keyboard and the gamepad.
 */
#ifndef SP_TOUCH_H
#define SP_TOUCH_H

#include <stdint.h>

typedef struct sp_rect {
    float x, y, w, h;
} sp_rect;

enum { SP_TB_START, SP_TB_SELECT, SP_TB_OPTION, SP_TB_RESET, SP_TB_COUNT };
enum { SP_ROLE_NONE, SP_ROLE_STICK, SP_ROLE_FIRE, SP_ROLE_BUTTON, SP_ROLE_EXIT };

#define SP_TOUCH_FINGERS 10

typedef struct sp_touch_finger {
    uint64_t id;
    int role;     /* SP_ROLE_* */
    int button;   /* SP_TB_* for SP_ROLE_BUTTON */
    float x0, y0; /* stick: the center, where the finger came down (it follows a far drag) */
    float x, y;
} sp_touch_finger;

typedef struct sp_touch {
    float out_w, out_h;
    sp_rect picture;                /* the game picture */
    sp_rect left, right;            /* the two panels */
    sp_rect buttons[SP_TB_COUNT];   /* console keys, at the top of the panels */
    sp_rect exit_btn;               /* the exit button, at the top right of the picture */
    float stick_cx, stick_cy;       /* the stick center at rest (for the drawing) */
    float fire_cx, fire_cy, fire_r; /* the fire button (for the drawing) */
    float stick_r;                  /* the stick travel radius */
    sp_touch_finger f[SP_TOUCH_FINGERS];
} sp_touch;

/* Makes the layout for an output of out_w x out_h pixels. pic_aspect is the
 * width / height of the game picture. Each panel gets a minimum of 17% of
 * the width. Removes all fingers. */
void sp_touch_layout(sp_touch *t, float out_w, float out_h, float pic_aspect);

/* Finger events, in output pixels. A finger that comes down on the picture
 * has no function, but a finger on the exit button has. sp_touch_up returns
 * 1 when the finger came down on the exit button and comes up on it (the
 * caller stops the program), otherwise 0. Use sp_touch_cancel for a finger
 * that the system cancels: it never returns an exit. */
void sp_touch_down(sp_touch *t, uint64_t id, float x, float y);
void sp_touch_move(sp_touch *t, uint64_t id, float x, float y);
int sp_touch_up(sp_touch *t, uint64_t id);
void sp_touch_cancel(sp_touch *t, uint64_t id);

/* 1 when a finger is down on the exit button and is still on it (for the drawing). */
int sp_touch_exit_down(const sp_touch *t);

/* The input of the fingers that are down: stick bits (1 up, 2 down, 4 left,
 * 8 right), trigger (0 or 1), console bits (1 START, 2 SELECT, 4 OPTION)
 * and the Reset key (0 or 1). */
void sp_touch_state(const sp_touch *t, uint8_t *stick, uint8_t *trig, uint8_t *consol, uint8_t *reset);

/* The finger of the stick, or NULL (for the drawing). */
const sp_touch_finger *sp_touch_stick_finger(const sp_touch *t);

#endif
