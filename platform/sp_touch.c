/*
 * sp_touch.c - touch controls on the screen (FR-56). See sp_touch.h.
 */
#include "sp_touch.h"

#include <math.h>
#include <string.h>

#define PANEL_MIN 0.17f  /* minimum panel width, a part of the output width */
#define BUTTON_H 0.12f   /* console key height, a part of the output height */
#define DEAD_ZONE 0.25f  /* part of the stick radius with no direction */
#define DIAGONAL 0.414f  /* tan(22.5 degrees): 8 directions of 45 degrees */
#define EXIT_SIZE 0.07f  /* exit button side, a part of the output height */

static int inside(const sp_rect *r, float x, float y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static float min2(float a, float b)
{
    return a < b ? a : b;
}

void sp_touch_layout(sp_touch *t, float out_w, float out_h, float pic_aspect)
{
    float avail_w, pw, ph, bh, gap;
    unsigned i;
    memset(t, 0, sizeof *t);
    t->out_w = out_w;
    t->out_h = out_h;
    if (out_w <= 0.0f || out_h <= 0.0f || pic_aspect <= 0.0f)
        return;
    avail_w = out_w * (1.0f - 2.0f * PANEL_MIN);
    ph = out_h;
    pw = ph * pic_aspect;
    if (pw > avail_w) {
        pw = avail_w;
        ph = pw / pic_aspect;
    }
    t->picture.w = pw;
    t->picture.h = ph;
    t->picture.x = (out_w - pw) / 2.0f;
    t->picture.y = (out_h - ph) / 2.0f;
    t->left.x = 0.0f;
    t->left.y = 0.0f;
    t->left.w = t->picture.x;
    t->left.h = out_h;
    t->right.x = t->picture.x + pw;
    t->right.y = 0.0f;
    t->right.w = out_w - t->right.x;
    t->right.h = out_h;

    /* Two console keys at the top of each panel, one under the other. */
    bh = out_h * BUTTON_H;
    gap = bh * 0.15f;
    for (i = 0; i < SP_TB_COUNT; i++) {
        const sp_rect *p = i < 2 ? &t->left : &t->right;
        sp_rect *b = &t->buttons[i];
        b->x = p->x + p->w * 0.12f;
        b->w = p->w * 0.76f;
        b->y = gap + (float)(i % 2) * (bh + gap);
        b->h = bh;
    }

    /* The exit button: small, in the top right corner of the picture. A
     * touch on the picture has no other function, so the button does not
     * take space from the game controls. */
    {
        float side = min2(out_h * EXIT_SIZE, pw * 0.15f), margin = side * 0.25f;
        t->exit_btn.w = side;
        t->exit_btn.h = side;
        t->exit_btn.x = t->picture.x + pw - side - margin;
        t->exit_btn.y = t->picture.y + margin;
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
    if (role == SP_ROLE_NONE) {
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
        memset(f, 0, sizeof *f);
    }
    return quit;
}

void sp_touch_cancel(sp_touch *t, uint64_t id)
{
    sp_touch_finger *f = find(t, id);
    if (f != NULL)
        memset(f, 0, sizeof *f);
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
