/*
 * sp_touch.c - touch controls on the screen (FR-56). See sp_touch.h.
 */
#include "sp_touch.h"

#include <math.h>
#include <string.h>

#define PANEL_MIN 0.17f  /* minimum panel width, a part of the output width */
#define BUTTON_H 0.085f  /* console key height, a part of the output height */
#define BUTTON_W 0.60f   /* console key width, a part of the panel width */
#define DEAD_ZONE 0.25f  /* part of the stick radius with no direction */
#define DIAGONAL 0.414f  /* tan(22.5 degrees): 8 directions of 45 degrees */
#define EXIT_SIZE 0.07f  /* exit button side, a part of the output height */
#define KEY_H 0.075f     /* keyboard row height, a part of the output height */
#define KEY_UNITS 15.0f  /* keyboard width in keys */

/* The Atari 400/800 keyboard, 5 rows of 15 units. Columns: label, key code,
 * modifier, row, width in units. The keys of a row are next to each other.
 * HWREF: HRM 5.8 "Key codes", Table 11 (the same codes as atari_key in
 * sp_sdl.c). */
static const struct {
    const char *label;
    int16_t code;
    uint8_t mod, row;
    float w;
} key_def[SP_TOUCH_KEYS] = {
    {"ESC", 0x1C, 0, 0, 1}, {"1", 0x1F, 0, 0, 1}, {"2", 0x1E, 0, 0, 1}, {"3", 0x1A, 0, 0, 1},
    {"4", 0x18, 0, 0, 1}, {"5", 0x1D, 0, 0, 1}, {"6", 0x1B, 0, 0, 1}, {"7", 0x33, 0, 0, 1},
    {"8", 0x35, 0, 0, 1}, {"9", 0x30, 0, 0, 1}, {"0", 0x32, 0, 0, 1}, {"<", 0x36, 0, 0, 1},
    {">", 0x37, 0, 0, 1}, {"BS", 0x34, 0, 0, 1}, {"BRK", -1, SP_TK_BREAK, 0, 1},
    {"TAB", 0x2C, 0, 1, 1.5f}, {"Q", 0x2F, 0, 1, 1}, {"W", 0x2E, 0, 1, 1}, {"E", 0x2A, 0, 1, 1},
    {"R", 0x28, 0, 1, 1}, {"T", 0x2D, 0, 1, 1}, {"Y", 0x2B, 0, 1, 1}, {"U", 0x0B, 0, 1, 1},
    {"I", 0x0D, 0, 1, 1}, {"O", 0x08, 0, 1, 1}, {"P", 0x0A, 0, 1, 1}, {"-", 0x0E, 0, 1, 1},
    {"=", 0x0F, 0, 1, 1}, {"RET", 0x0C, 0, 1, 1.5f},
    {"CTRL", -1, SP_TK_CTRL, 2, 1.75f}, {"A", 0x3F, 0, 2, 1}, {"S", 0x3E, 0, 2, 1}, {"D", 0x3A, 0, 2, 1},
    {"F", 0x38, 0, 2, 1}, {"G", 0x3D, 0, 2, 1}, {"H", 0x39, 0, 2, 1}, {"J", 0x01, 0, 2, 1},
    {"K", 0x05, 0, 2, 1}, {"L", 0x00, 0, 2, 1}, {";", 0x02, 0, 2, 1}, {"+", 0x06, 0, 2, 1},
    {"*", 0x07, 0, 2, 1}, {"CAPS", 0x3C, 0, 2, 1.25f},
    {"SHIFT", -1, SP_TK_SHIFT, 3, 2.25f}, {"Z", 0x17, 0, 3, 1}, {"X", 0x16, 0, 3, 1}, {"C", 0x12, 0, 3, 1},
    {"V", 0x10, 0, 3, 1}, {"B", 0x15, 0, 3, 1}, {"N", 0x23, 0, 3, 1}, {"M", 0x25, 0, 3, 1},
    {",", 0x20, 0, 3, 1}, {".", 0x22, 0, 3, 1}, {"/", 0x26, 0, 3, 1}, {"INV", 0x27, 0, 3, 1},
    {"SHIFT", -1, SP_TK_SHIFT, 3, 1.75f},
    {"SPACE", 0x21, 0, 4, 11}, {"RETURN", 0x0C, 0, 4, 4},
};

static int inside(const sp_rect *r, float x, float y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static float min2(float a, float b)
{
    return a < b ? a : b;
}

/* The picture and the keyboard, between the panels. The panels do not
 * change when the keyboard opens, so the stick and fire fingers stay. */
static void place_center(sp_touch *t)
{
    float avail_w = t->right.x - t->left.w, pic_h = t->out_h, x[5] = {0}, unit, rh;
    unsigned i;
    memset(&t->kbd, 0, sizeof t->kbd);
    if (t->kbd_open) {
        t->kbd.x = t->left.w;
        t->kbd.w = avail_w;
        t->kbd.h = t->out_h * KEY_H * 5.0f;
        t->kbd.y = t->out_h - t->kbd.h;
        pic_h = t->kbd.y;
    }
    t->picture.h = pic_h;
    t->picture.w = pic_h * t->pic_aspect;
    if (t->picture.w > avail_w) {
        t->picture.w = avail_w;
        t->picture.h = avail_w / t->pic_aspect;
    }
    t->picture.x = (t->out_w - t->picture.w) / 2.0f;
    t->picture.y = (pic_h - t->picture.h) / 2.0f;
    unit = t->kbd.w / KEY_UNITS;
    rh = t->kbd.h / 5.0f;
    for (i = 0; i < SP_TOUCH_KEYS; i++) {
        sp_touch_key *k = &t->keys[i];
        unsigned row = key_def[i].row;
        k->label = key_def[i].label;
        k->code = key_def[i].code;
        k->mod = key_def[i].mod;
        k->r.x = t->kbd.x + x[row] * unit;
        k->r.y = t->kbd.y + (float)row * rh;
        k->r.w = key_def[i].w * unit;
        k->r.h = t->kbd_open ? rh : 0.0f;
        x[row] += key_def[i].w;
    }
}

/* The KEYS button, at the top left corner, if the game has the keyboard and
 * no real keyboard is connected. */
static void place_kbd_btn(sp_touch *t)
{
    memset(&t->kbd_btn, 0, sizeof t->kbd_btn);
    t->kbd_have = t->kbd_game && !t->dev_keyboard;
    if (t->kbd_have) {
        t->kbd_btn.x = t->btn_gap;
        t->kbd_btn.y = t->btn_gap;
        t->kbd_btn.w = t->btn_side * 2.0f;
        t->kbd_btn.h = t->btn_side;
    }
}

void sp_touch_layout(sp_touch *t, float out_w, float out_h, float pic_aspect, int keyboard)
{
    float avail_w, pw, bh, gap, side;
    unsigned i;
    memset(t, 0, sizeof *t);
    t->stick_have = 1;
    t->out_w = out_w;
    t->out_h = out_h;
    if (out_w <= 0.0f || out_h <= 0.0f || pic_aspect <= 0.0f)
        return;
    avail_w = out_w * (1.0f - 2.0f * PANEL_MIN);
    pw = min2(out_h * pic_aspect, avail_w);
    t->pic_aspect = pic_aspect;
    t->kbd_game = keyboard != 0;
    t->left.x = 0.0f;
    t->left.y = 0.0f;
    t->left.w = (out_w - pw) / 2.0f;
    t->left.h = out_h;
    t->right.x = t->left.w + pw;
    t->right.y = 0.0f;
    t->right.w = out_w - t->right.x;
    t->right.h = out_h;
    place_center(t);

    /* The exit button in the top right corner of the screen, and the KEYS
     * button in the top left corner. They are not on the picture. */
    side = min2(out_h * EXIT_SIZE, t->right.w * 0.4f);
    gap = side * 0.25f;
    t->exit_btn.w = side;
    t->exit_btn.h = side;
    t->exit_btn.x = out_w - side - gap;
    t->exit_btn.y = gap;
    t->btn_side = side;
    t->btn_gap = gap;
    place_kbd_btn(t);

    /* Two console keys in each panel, one under the other, below the row of
     * the exit button. */
    bh = out_h * BUTTON_H;
    for (i = 0; i < SP_TB_COUNT; i++) {
        const sp_rect *p = i < 2 ? &t->left : &t->right;
        sp_rect *b = &t->buttons[i];
        b->x = p->x + p->w * (1.0f - BUTTON_W) / 2.0f;
        b->w = p->w * BUTTON_W;
        b->y = side + 2.0f * gap + (float)(i % 2) * (bh + gap);
        b->h = bh;
    }

    t->stick_r = min2(t->left.w * 0.30f, out_h * 0.16f);
    t->stick_cx = t->left.w / 2.0f;
    t->stick_cy = out_h * 0.68f;
    t->fire_r = min2(t->right.w * 0.32f, out_h * 0.17f);
    t->fire_cx = t->right.x + t->right.w / 2.0f;
    t->fire_cy = out_h * 0.68f;
}

static sp_touch_finger *find(sp_touch *t, uint64_t id)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        if (t->f[i].role != SP_ROLE_NONE && t->f[i].id == id)
            return &t->f[i];
    return NULL;
}

/* A queued press of this finger is up (or the finger is gone). */
static void release_press(sp_touch *t, uint64_t id)
{
    unsigned i;
    for (i = 0; i < t->q_count; i++) {
        sp_touch_press *p = &t->q[(t->q_head + i) % SP_TOUCH_KEYQ];
        if (p->id == id)
            p->held = 0;
    }
}

static int mod_held(const sp_touch *t, uint8_t mod)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        if (t->f[i].role == SP_ROLE_KEY && t->keys[t->f[i].button].mod == mod)
            return 1;
    return 0;
}

static void press_key(sp_touch *t, uint64_t id, unsigned i)
{
    const sp_touch_key *k = &t->keys[i];
    sp_touch_press *p;
    if (k->mod == SP_TK_SHIFT || k->mod == SP_TK_CTRL) {
        t->latch ^= k->mod;
        t->latch_used &= (uint8_t)~k->mod;
        return;
    }
    if (t->q_count == SP_TOUCH_KEYQ)
        return;
    p = &t->q[(t->q_head + t->q_count) % SP_TOUCH_KEYQ];
    t->q_count++;
    p->id = id;
    p->code = k->code;
    p->mods = (uint8_t)(k->mod | t->latch);
    p->held = 1;
    t->latch_used = t->latch;
    /* A tap of Shift or Control is for one key only. */
    if (!mod_held(t, SP_TK_SHIFT))
        t->latch &= (uint8_t)~SP_TK_SHIFT;
    if (!mod_held(t, SP_TK_CTRL))
        t->latch &= (uint8_t)~SP_TK_CTRL;
}

/* A finger leaves. A Shift or Control that a finger held for a key goes off. */
static void drop_finger(sp_touch *t, sp_touch_finger *f)
{
    if (f->role == SP_ROLE_KEY) {
        uint8_t mod = t->keys[f->button].mod;
        release_press(t, f->id);
        memset(f, 0, sizeof *f);
        if ((t->latch_used & mod) && !mod_held(t, mod))
            t->latch &= (uint8_t)~mod;
        return;
    }
    memset(f, 0, sizeof *f);
}

static void toggle_keyboard(sp_touch *t)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        if (t->f[i].role == SP_ROLE_KEY)
            drop_finger(t, &t->f[i]);
    t->latch = t->latch_used = 0;
    t->kbd_open = !t->kbd_open;
    place_center(t);
}

void sp_touch_devices(sp_touch *t, int keyboard, int controller)
{
    unsigned i;
    t->dev_keyboard = keyboard != 0;
    t->dev_controller = controller != 0;
    t->stick_have = !t->dev_controller;
    if (!t->stick_have) {
        for (i = 0; i < SP_TOUCH_FINGERS; i++)
            if (t->f[i].role == SP_ROLE_STICK || t->f[i].role == SP_ROLE_FIRE)
                drop_finger(t, &t->f[i]);
    }
    if (t->dev_keyboard && t->kbd_open)
        toggle_keyboard(t); /* close it: the picture gets its full size */
    if (t->out_w > 0.0f)
        place_kbd_btn(t);
}

void sp_touch_key_frame(sp_touch *t, int *code, uint8_t *mods)
{
    sp_touch_press *p = &t->q[t->q_head];
    /* The active key goes up when its finger is up or a newer key waits. */
    if (t->k_active && t->k_frames >= SP_TK_HOLD && (!p->held || t->q_count > 1)) {
        t->k_active = 0;
        t->k_gap = SP_TK_GAP;
        t->q_head = (t->q_head + 1u) % SP_TOUCH_KEYQ;
        t->q_count--;
        p = &t->q[t->q_head];
    }
    if (!t->k_active && t->q_count > 0 && t->k_gap == 0) {
        t->k_active = 1;
        t->k_frames = 0;
    }
    if (t->k_gap > 0)
        t->k_gap--;
    *code = -1;
    *mods = t->latch;
    if (t->k_active) {
        t->k_frames++;
        *code = p->code;
        *mods = p->mods;
    }
}

int sp_touch_key_lit(const sp_touch *t, unsigned i)
{
    unsigned n;
    if (t->keys[i].mod & t->latch)
        return 1;
    for (n = 0; n < SP_TOUCH_FINGERS; n++)
        if (t->f[n].role == SP_ROLE_KEY && t->f[n].button == (int)i)
            return 1;
    return 0;
}

void sp_touch_down(sp_touch *t, uint64_t id, float x, float y)
{
    sp_touch_finger *f = find(t, id);
    unsigned i;
    int role = SP_ROLE_NONE, button = 0;
    for (i = 0; i < SP_TB_COUNT; i++) {
        if (inside(&t->buttons[i], x, y)) {
            role = SP_ROLE_BUTTON;
            button = (int)i;
        }
    }
    if (inside(&t->exit_btn, x, y))
        role = SP_ROLE_EXIT;
    if (inside(&t->kbd_btn, x, y)) {
        toggle_keyboard(t);
        return;
    }
    for (i = 0; t->kbd_open && i < SP_TOUCH_KEYS; i++) {
        if (inside(&t->keys[i].r, x, y)) {
            role = SP_ROLE_KEY;
            button = (int)i;
        }
    }
    if (role == SP_ROLE_NONE) {
        if (!t->stick_have)
            return; /* a real controller: the panels have no stick and fire */
        if (inside(&t->left, x, y))
            role = SP_ROLE_STICK;
        else if (inside(&t->right, x, y))
            role = SP_ROLE_FIRE;
        else
            return; /* on the picture: no function */
    }
    if (role == SP_ROLE_STICK && sp_touch_stick_finger(t) != NULL)
        return; /* one stick finger only */
    if (f == NULL) {
        for (i = 0; i < SP_TOUCH_FINGERS && f == NULL; i++)
            if (t->f[i].role == SP_ROLE_NONE)
                f = &t->f[i];
        if (f == NULL)
            return;
    }
    f->id = id;
    f->role = role;
    f->button = button;
    f->x0 = f->x = x;
    f->y0 = f->y = y;
    if (role == SP_ROLE_KEY)
        press_key(t, id, (unsigned)button);
}

void sp_touch_move(sp_touch *t, uint64_t id, float x, float y)
{
    sp_touch_finger *f = find(t, id);
    float dx, dy, d2, r;
    if (f == NULL)
        return;
    f->x = x;
    f->y = y;
    if (f->role != SP_ROLE_STICK)
        return;
    /* A drag past the travel radius moves the center after the finger, so
     * that a change of direction needs only a short movement back. */
    dx = x - f->x0;
    dy = y - f->y0;
    d2 = dx * dx + dy * dy;
    r = t->stick_r;
    if (r > 0.0f && d2 > r * r) {
        float d = sqrtf(d2);
        f->x0 = x - dx * r / d;
        f->y0 = y - dy * r / d;
    }
}

int sp_touch_up(sp_touch *t, uint64_t id)
{
    sp_touch_finger *f = find(t, id);
    int quit = 0;
    if (f != NULL) {
        quit = f->role == SP_ROLE_EXIT && inside(&t->exit_btn, f->x, f->y);
        drop_finger(t, f);
    }
    return quit;
}

void sp_touch_cancel(sp_touch *t, uint64_t id)
{
    sp_touch_finger *f = find(t, id);
    if (f != NULL)
        drop_finger(t, f);
}

int sp_touch_exit_down(const sp_touch *t)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        if (t->f[i].role == SP_ROLE_EXIT && inside(&t->exit_btn, t->f[i].x, t->f[i].y))
            return 1;
    return 0;
}

const sp_touch_finger *sp_touch_stick_finger(const sp_touch *t)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        if (t->f[i].role == SP_ROLE_STICK)
            return &t->f[i];
    return NULL;
}

void sp_touch_state(const sp_touch *t, uint8_t *stick, uint8_t *trig, uint8_t *consol, uint8_t *reset)
{
    unsigned i;
    *stick = 0;
    *trig = 0;
    *consol = 0;
    *reset = 0;
    for (i = 0; i < SP_TOUCH_FINGERS; i++) {
        const sp_touch_finger *f = &t->f[i];
        if (f->role == SP_ROLE_FIRE) {
            *trig = 1;
        } else if (f->role == SP_ROLE_BUTTON) {
            if (f->button == SP_TB_RESET)
                *reset = 1;
            else
                *consol |= (uint8_t)(1u << f->button);
        } else if (f->role == SP_ROLE_STICK) {
            float dx = f->x - f->x0, dy = f->y - f->y0;
            float ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            float dead = t->stick_r * DEAD_ZONE;
            if (ax * ax + ay * ay < dead * dead)
                continue;
            if (ax > ay * DIAGONAL)
                *stick |= (uint8_t)(dx < 0 ? 4u : 8u);
            if (ay > ax * DIAGONAL)
                *stick |= (uint8_t)(dy < 0 ? 1u : 2u);
        }
    }
}
