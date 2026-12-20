/*
 * sp_touch.h - touch controls on the screen (FR-56, decision 22).
 *
 * The screen is in landscape. The game picture is in the center. The left
 * panel has the movement control (a virtual joystick) and the START and
 * SELECT keys. The right panel has the fire button and the OPTION and Reset
 * keys. A small exit button is at the top right corner of the screen, not on
 * the picture. A game that needs the Atari keyboard (port option
 * --touch-keyboard) also has a KEYS button at the top left corner. It opens
 * and closes a keyboard under the picture, between the panels; the picture
 * gets smaller, so that the keys do not cover it.
 *
 * Devices (FR-56a): when a game controller or joystick is connected, the
 * movement control and the fire button are not shown and have no function.
 * When a keyboard is connected, the KEYS button and the keyboard are not
 * shown. The console keys and the exit button stay.
 *
 * This module has only the layout and the finger logic, with no SDL calls,
 * so that a unit test can examine it (tests/test_touch.c). The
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
enum { SP_ROLE_NONE, SP_ROLE_STICK, SP_ROLE_FIRE, SP_ROLE_BUTTON, SP_ROLE_EXIT, SP_ROLE_KEY };

#define SP_TOUCH_FINGERS 10

/* The keyboard. The modifier bits are the same as SP_MOD_* (sp_input.h). */
enum { SP_TK_SHIFT = 1, SP_TK_CTRL = 2, SP_TK_BREAK = 4 };
#define SP_TOUCH_KEYS 58u
#define SP_TOUCH_KEYQ 16u
/* An Atari key from a touch is down for a minimum of SP_TK_HOLD frames, and
 * up for SP_TK_GAP frames before the next key. Thus a short tap gets to
 * the game, also if the game reads the keyboard only every few frames. */
#define SP_TK_HOLD 4u
#define SP_TK_GAP 2u

typedef struct sp_touch_key {
    const char *label;
    int16_t code; /* Atari key code, or -1 for Shift, Control and Break */
    uint8_t mod;  /* SP_TK_* for Shift, Control and Break, else 0 */
    sp_rect r;
} sp_touch_key;

typedef struct sp_touch_press {
    uint64_t id;  /* the finger */
    int16_t code;
    uint8_t mods; /* Shift and Control at the time of the press, or Break */
    uint8_t held; /* 1 while the finger is down */
} sp_touch_press;

typedef struct sp_touch_finger {
    uint64_t id;
    int role;     /* SP_ROLE_* */
    int button;   /* SP_TB_* for SP_ROLE_BUTTON, the key index for SP_ROLE_KEY */
    float x0, y0; /* stick: the center, where the finger came down (it follows a far drag) */
    float x, y;
} sp_touch_finger;

typedef struct sp_touch {
    float out_w, out_h;
    sp_rect picture;                /* the game picture */
    sp_rect left, right;            /* the two panels */
    sp_rect buttons[SP_TB_COUNT];   /* console keys, at the top of the panels */
    sp_rect exit_btn;               /* the exit button, at the top right of the screen */
    int kbd_game;                   /* 1: the port gives this game the keyboard */
    int kbd_have;                   /* 1: the KEYS button is shown (kbd_game and no real keyboard) */
    int stick_have;                 /* 1: the stick and fire are shown (no real controller) */
    int dev_keyboard, dev_controller; /* the last values of sp_touch_devices */
    float btn_side, btn_gap;        /* the size of the exit button, and its gap */
    int kbd_open;                   /* 1: the keyboard is on the screen */
    float pic_aspect;
    sp_rect kbd_btn;                /* the KEYS button, at the top left (no size: no keyboard) */
    sp_rect kbd;                    /* the keyboard area (no size when it is closed) */
    sp_touch_key keys[SP_TOUCH_KEYS];
    uint8_t latch, latch_used;      /* SP_TK_SHIFT and SP_TK_CTRL */
    sp_touch_press q[SP_TOUCH_KEYQ];
    unsigned q_head, q_count;       /* q[q_head] is the active key when k_active is 1 */
    int k_active;
    unsigned k_frames, k_gap;
    float stick_cx, stick_cy;       /* the stick center at rest (for the drawing) */
    float fire_cx, fire_cy, fire_r; /* the fire button (for the drawing) */
    float stick_r;                  /* the stick travel radius */
    sp_touch_finger f[SP_TOUCH_FINGERS];
} sp_touch;

/* Makes the layout for an output of out_w x out_h pixels. pic_aspect is the
 * width / height of the game picture. Each panel gets a minimum of 17% of
 * the width. keyboard: 1 if the game has the keyboard (it starts closed).
 * Removes all fingers. It sets no devices: after a layout, call
 * sp_touch_devices again if a keyboard or controller is connected. */
void sp_touch_layout(sp_touch *t, float out_w, float out_h, float pic_aspect, int keyboard);

/* The devices of the system (FR-56a). keyboard: 1 if a real keyboard is
 * connected. controller: 1 if a real game controller or joystick is
 * connected. A controller removes the stick and fire, and their fingers.
 * A keyboard removes the KEYS button, and closes the touch keyboard. When
 * the device goes away, the control comes back. */
void sp_touch_devices(sp_touch *t, int keyboard, int controller);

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

/* The keyboard for one Atari frame: call it one time for each frame. *code is
 * the Atari key that is down, or -1. *mods is SP_TK_* bits. Only one key is
 * down at a time. Shift and Control stay on after a tap, until the next key
 * (or a second tap) sets them off; they also operate while a finger holds
 * them. */
void sp_touch_key_frame(sp_touch *t, int *code, uint8_t *mods);

/* 1 when key i is down or on (for the drawing). */
int sp_touch_key_lit(const sp_touch *t, unsigned i);

/* The finger of the stick, or NULL (for the drawing). */
const sp_touch_finger *sp_touch_stick_finger(const sp_touch *t);

#endif
