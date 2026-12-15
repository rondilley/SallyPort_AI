/*
 * test_touch.c - the touch controls on the screen (platform/sp_touch.c,
 * FR-56): the layout on a tablet and a phone, the 8 stick directions, the
 * dead zone, the center that follows a far drag, fire, the console keys,
 * several fingers, fingers on the picture, and the exit button.
 */
#include <stdio.h>
#include <string.h>

#include "sp_touch.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* 336 x 240 picture with NTSC pixels (6/7). */
#define PIC_ASPECT (336.0f * 6.0f / 7.0f / 240.0f)

static void state(const sp_touch *t, uint8_t *stick, uint8_t *trig, uint8_t *consol, uint8_t *reset)
{
    sp_touch_state(t, stick, trig, consol, reset);
}

static void test_layout(void)
{
    static const float sizes[][2] = {{2112, 1320}, {2400, 1080}, {1280, 720}};
    unsigned i;
    for (i = 0; i < 3; i++) {
        sp_touch t;
        float w = sizes[i][0], h = sizes[i][1];
        unsigned b;
        sp_touch_layout(&t, w, h, PIC_ASPECT);
        /* The picture keeps its aspect and the panels are on the left and right. */
        CHECK(t.picture.w > 0 && t.picture.h > 0 && t.picture.h <= h);
        CHECK(t.picture.w / t.picture.h > PIC_ASPECT - 0.01f && t.picture.w / t.picture.h < PIC_ASPECT + 0.01f);
        CHECK(t.left.w >= w * 0.17f - 0.5f && t.right.w >= w * 0.17f - 0.5f);
        CHECK(t.left.x == 0.0f && t.right.x + t.right.w > w - 0.5f && t.right.x + t.right.w < w + 0.5f);
        CHECK(t.left.w + t.picture.w + t.right.w > w - 0.5f);
        /* The console keys are in the panels and do not overlap the stick or the fire button. */
        for (b = 0; b < SP_TB_COUNT; b++) {
            const sp_rect *p = b < 2 ? &t.left : &t.right;
            CHECK(t.buttons[b].x >= p->x && t.buttons[b].x + t.buttons[b].w <= p->x + p->w);
            CHECK(t.buttons[b].y + t.buttons[b].h < t.stick_cy - t.stick_r);
            CHECK(t.buttons[b].y + t.buttons[b].h < t.fire_cy - t.fire_r);
        }
        CHECK(t.stick_r > 0 && t.fire_r > 0);
    }
}

static void test_stick(void)
{
    static const struct {
        float dx, dy;
        uint8_t want;
    } dirs[] = {{0, -1, 1}, {0, 1, 2}, {-1, 0, 4}, {1, 0, 8},       {-1, -1, 5}, {1, -1, 9},
                {-1, 1, 6}, {1, 1, 10}, {1, -0.3f, 8}, {0.3f, 1, 2}, {-1, 0.35f, 4}};
    sp_touch t;
    uint8_t s, tr, c, r;
    unsigned i;
    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT);
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        float x = t.stick_cx, y = t.stick_cy;
        sp_touch_down(&t, 7, x, y);
        state(&t, &s, &tr, &c, &r);
        CHECK(s == 0); /* down: the center is under the finger */
        sp_touch_move(&t, 7, x + dirs[i].dx * t.stick_r * 0.8f, y + dirs[i].dy * t.stick_r * 0.8f);
        state(&t, &s, &tr, &c, &r);
        if (s != dirs[i].want)
            printf("  direction %u: got %u, want %u\n", i, s, dirs[i].want);
        CHECK(s == dirs[i].want);
        CHECK(tr == 0 && c == 0 && r == 0);
        sp_touch_up(&t, 7);
        state(&t, &s, &tr, &c, &r);
        CHECK(s == 0);
    }
    /* Dead zone. */
    sp_touch_down(&t, 1, t.stick_cx, t.stick_cy);
    sp_touch_move(&t, 1, t.stick_cx + t.stick_r * 0.2f, t.stick_cy);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 0);
    /* A far drag right moves the center; a short movement back gives left. */
    sp_touch_move(&t, 1, t.stick_cx + t.stick_r * 3.0f, t.stick_cy);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 8);
    sp_touch_move(&t, 1, t.stick_cx + t.stick_r * 1.6f, t.stick_cy);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 4);
    /* A second finger on the left panel is not a second stick. */
    sp_touch_down(&t, 2, t.stick_cx + 10, t.stick_cy + 10);
    sp_touch_up(&t, 1);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 0 && sp_touch_stick_finger(&t) == NULL);
}

static void test_fire_buttons(void)
{
    sp_touch t;
    uint8_t s, tr, c, r;
    unsigned b;
    sp_touch_layout(&t, 2400, 1080, PIC_ASPECT);
    /* Fire anywhere in the right panel under the keys, with the stick at the same time. */
    sp_touch_down(&t, 10, t.fire_cx, t.fire_cy);
    sp_touch_down(&t, 11, t.stick_cx, t.stick_cy);
    sp_touch_move(&t, 11, t.stick_cx, t.stick_cy - t.stick_r);
    state(&t, &s, &tr, &c, &r);
    CHECK(tr == 1 && s == 1 && c == 0 && r == 0);
    sp_touch_up(&t, 10);
    state(&t, &s, &tr, &c, &r);
    CHECK(tr == 0 && s == 1);
    sp_touch_down(&t, 12, t.right.x + 2, t.out_h - 2);
    state(&t, &s, &tr, &c, &r);
    CHECK(tr == 1);
    sp_touch_up(&t, 12);
    sp_touch_up(&t, 11);
    /* Console keys. */
    for (b = 0; b < SP_TB_COUNT; b++) {
        const sp_rect *k = &t.buttons[b];
        sp_touch_down(&t, 20 + b, k->x + k->w / 2, k->y + k->h / 2);
        state(&t, &s, &tr, &c, &r);
        if (b == SP_TB_RESET)
            CHECK(r == 1 && c == 0);
        else
            CHECK(c == (1u << b) && r == 0);
        CHECK(s == 0 && tr == 0);
        sp_touch_up(&t, 20 + b);
    }
    /* A finger on the picture has no function. */
    sp_touch_down(&t, 30, t.picture.x + t.picture.w / 2, t.picture.y + t.picture.h / 2);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 0 && tr == 0 && c == 0 && r == 0);
    /* An up for an unknown finger, and more fingers than slots. */
    sp_touch_up(&t, 999);
    for (b = 0; b < SP_TOUCH_FINGERS + 3; b++)
        sp_touch_down(&t, 100 + b, t.fire_cx, t.fire_cy);
    state(&t, &s, &tr, &c, &r);
    CHECK(tr == 1);
    for (b = 0; b < SP_TOUCH_FINGERS + 3; b++)
        sp_touch_up(&t, 100 + b);
    state(&t, &s, &tr, &c, &r);
    CHECK(tr == 0);
    /* A zero-size output gives no controls. */
    sp_touch_layout(&t, 0, 0, PIC_ASPECT);
    sp_touch_down(&t, 1, 5, 5);
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 0 && tr == 0 && c == 0 && r == 0);
}

static void test_exit(void)
{
    static const float sizes[][2] = {{2112, 1320}, {2400, 1080}, {1280, 720}};
    unsigned i;
    for (i = 0; i < 3; i++) {
        sp_touch t;
        uint8_t s, tr, c, r;
        float cx, cy;
        unsigned b;
        sp_touch_layout(&t, sizes[i][0], sizes[i][1], PIC_ASPECT);
        cx = t.exit_btn.x + t.exit_btn.w / 2;
        cy = t.exit_btn.y + t.exit_btn.h / 2;
        /* Small, in the picture, and not on a game control. */
        CHECK(t.exit_btn.w > 0 && t.exit_btn.h <= sizes[i][1] * 0.08f);
        CHECK(t.exit_btn.x >= t.picture.x && t.exit_btn.x + t.exit_btn.w <= t.picture.x + t.picture.w);
        CHECK(t.exit_btn.y >= t.picture.y && t.exit_btn.y + t.exit_btn.h <= t.picture.y + t.picture.h);
        for (b = 0; b < SP_TB_COUNT; b++)
            CHECK(t.buttons[b].x + t.buttons[b].w <= t.exit_btn.x || t.buttons[b].x >= t.exit_btn.x + t.exit_btn.w);
        /* A tap exits, and gives no game input. */
        sp_touch_down(&t, 1, cx, cy);
        state(&t, &s, &tr, &c, &r);
        CHECK(s == 0 && tr == 0 && c == 0 && r == 0);
        CHECK(sp_touch_exit_down(&t) == 1);
        CHECK(sp_touch_up(&t, 1) == 1);
        CHECK(sp_touch_exit_down(&t) == 0);
        /* A finger that slides off the button does not exit. */
        sp_touch_down(&t, 2, cx, cy);
        sp_touch_move(&t, 2, t.picture.x + t.picture.w / 2, t.picture.y + t.picture.h / 2);
        CHECK(sp_touch_exit_down(&t) == 0);
        CHECK(sp_touch_up(&t, 2) == 0);
        /* A finger that comes down elsewhere and slides onto it does not exit. */
        sp_touch_down(&t, 3, t.fire_cx, t.fire_cy);
        sp_touch_move(&t, 3, cx, cy);
        CHECK(sp_touch_up(&t, 3) == 0);
        sp_touch_down(&t, 4, t.picture.x + 1, t.picture.y + 1);
        sp_touch_move(&t, 4, cx, cy);
        CHECK(sp_touch_up(&t, 4) == 0);
        /* A cancelled finger does not exit, and its slot is free again. */
        sp_touch_down(&t, 5, cx, cy);
        sp_touch_cancel(&t, 5);
        CHECK(sp_touch_exit_down(&t) == 0);
        CHECK(sp_touch_up(&t, 5) == 0);
        /* Stick and fire still operate. */
        sp_touch_down(&t, 6, t.fire_cx, t.fire_cy);
        state(&t, &s, &tr, &c, &r);
        CHECK(tr == 1);
        sp_touch_up(&t, 6);
    }
}

int main(void)
{
    test_layout();
    test_stick();
    test_fire_buttons();
    test_exit();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("touch: all tests pass\n");
    return 0;
}
