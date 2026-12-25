/*
 * test_touch.c - the touch controls on the screen (platform/sp_touch.c,
 * FR-56): the layout on a tablet and a phone, the 8 stick directions, the
 * dead zone, the center that follows a far drag, fire, the console keys,
 * several fingers, fingers on the picture, the exit button and the keyboard,
 * and a real keyboard or controller that hides all controls (FR-56a).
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

static int overlap(const sp_rect *a, const sp_rect *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

static void test_layout(void)
{
    static const float sizes[][2] = {{2112, 1320}, {2400, 1080}, {1280, 720}};
    unsigned i;
    for (i = 0; i < 3; i++) {
        sp_touch t;
        float w = sizes[i][0], h = sizes[i][1];
        unsigned b;
        sp_touch_layout(&t, w, h, PIC_ASPECT, 0);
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
    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT, 0);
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
    sp_touch_layout(&t, 2400, 1080, PIC_ASPECT, 0);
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
    sp_touch_layout(&t, 0, 0, PIC_ASPECT, 0);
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
        sp_touch_layout(&t, sizes[i][0], sizes[i][1], PIC_ASPECT, 0);
        cx = t.exit_btn.x + t.exit_btn.w / 2;
        cy = t.exit_btn.y + t.exit_btn.h / 2;
        /* Small, at the right of the picture, on the screen, and not on a game control. */
        CHECK(t.exit_btn.w > 0 && t.exit_btn.h <= sizes[i][1] * 0.08f);
        CHECK(t.exit_btn.x >= t.picture.x + t.picture.w && t.exit_btn.x + t.exit_btn.w <= sizes[i][0]);
        CHECK(t.exit_btn.y >= 0 && t.exit_btn.y + t.exit_btn.h <= sizes[i][1]);
        for (b = 0; b < SP_TB_COUNT; b++)
            CHECK(!overlap(&t.buttons[b], &t.exit_btn));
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

static unsigned find_key(const sp_touch *t, const char *label)
{
    unsigned i;
    for (i = 0; i < SP_TOUCH_KEYS; i++)
        if (strcmp(t->keys[i].label, label) == 0)
            return i;
    CHECK(!"key label");
    return 0;
}

static void key_down(sp_touch *t, uint64_t id, const char *label)
{
    const sp_rect *r = &t->keys[find_key(t, label)].r;
    sp_touch_down(t, id, r->x + r->w / 2, r->y + r->h / 2);
}

/* Runs n frames. Returns the count of frames with this key code and modifiers. */
static unsigned frames_with(sp_touch *t, unsigned n, int code, uint8_t mods)
{
    unsigned i, hits = 0;
    for (i = 0; i < n; i++) {
        int c;
        uint8_t m;
        sp_touch_key_frame(t, &c, &m);
        hits += c == code && m == mods;
    }
    return hits;
}

static void open_kbd(sp_touch *t)
{
    sp_touch_down(t, 900, t->kbd_btn.x + t->kbd_btn.w / 2, t->kbd_btn.y + t->kbd_btn.h / 2);
    sp_touch_up(t, 900);
}

static void test_keyboard(void)
{
    static const float sizes[][2] = {{2112, 1320}, {2400, 1080}, {1280, 720}};
    uint8_t s, tr, c, r;
    sp_touch t;
    unsigned i, j, b;
    for (i = 0; i < 3; i++) {
        sp_rect pic, left;
        uint64_t codes = 0;
        float w = sizes[i][0], h = sizes[i][1];
        sp_touch_layout(&t, w, h, PIC_ASPECT, 0);
        CHECK(t.kbd_btn.w == 0.0f);
        open_kbd(&t);
        CHECK(!t.kbd_open); /* a game with no keyboard */
        sp_touch_layout(&t, w, h, PIC_ASPECT, 1);
        pic = t.picture;
        left = t.left;
        CHECK(!t.kbd_open && t.kbd_btn.w > 0 && !overlap(&t.kbd_btn, &t.picture));
        for (b = 0; b < SP_TB_COUNT; b++)
            CHECK(!overlap(&t.kbd_btn, &t.buttons[b]));
        /* The stick finger stays when the keyboard opens. */
        sp_touch_down(&t, 1, t.stick_cx, t.stick_cy);
        sp_touch_move(&t, 1, t.stick_cx + t.stick_r, t.stick_cy);
        open_kbd(&t);
        CHECK(t.kbd_open && t.left.w == left.w);
        state(&t, &s, &tr, &c, &r);
        CHECK(s == 8 && tr == 0 && c == 0 && r == 0);
        sp_touch_up(&t, 1);
        /* The picture keeps its aspect, gets smaller, and no key covers it or a control. */
        CHECK(t.picture.h < pic.h && t.picture.y >= 0 && !overlap(&t.picture, &t.kbd));
        CHECK(t.picture.w / t.picture.h > PIC_ASPECT - 0.01f && t.picture.w / t.picture.h < PIC_ASPECT + 0.01f);
        for (j = 0; j < SP_TOUCH_KEYS; j++) {
            const sp_rect *k = &t.keys[j].r;
            CHECK(k->w > 0 && k->h > 0);
            CHECK(k->x >= t.left.w - 0.5f && k->x + k->w <= t.right.x + 0.5f && k->y + k->h <= h + 0.5f);
            for (b = 0; b < j; b++) {
                sp_rect a = *k;
                a.x += 1;
                a.y += 1;
                a.w -= 2;
                a.h -= 2;
                CHECK(!overlap(&a, &t.keys[b].r));
            }
            if (t.keys[j].mod == 0)
                codes |= (uint64_t)1 << t.keys[j].code;
        }
        /* 54 keys, with Return two times: 53 different codes. */
        for (b = 0, j = 0; j < 64; j++)
            b += (unsigned)((codes >> j) & 1u);
        CHECK(b == 53);
        open_kbd(&t);
        CHECK(!t.kbd_open && t.picture.h == pic.h && t.picture.x == pic.x);
    }

    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT, 1);
    open_kbd(&t);
    /* A short tap with no frame between down and up gives SP_TK_HOLD frames. */
    key_down(&t, 1, "F");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, 20, 0x38, 0) == SP_TK_HOLD);
    /* A held key stays down and gives no joystick, fire or console input. */
    key_down(&t, 1, "G");
    state(&t, &s, &tr, &c, &r);
    CHECK(s == 0 && tr == 0 && c == 0 && r == 0);
    CHECK(sp_touch_key_lit(&t, find_key(&t, "G")));
    CHECK(frames_with(&t, 30, 0x3D, 0) == 30);
    /* A second key before the first comes up: the first goes up, then the second goes down. */
    key_down(&t, 2, "1");
    CHECK(frames_with(&t, SP_TK_GAP, -1, 0) == SP_TK_GAP);
    CHECK(frames_with(&t, 10, 0x1F, 0) == 10);
    sp_touch_up(&t, 1);
    sp_touch_up(&t, 2);
    CHECK(frames_with(&t, 5, -1, 0) == 5);
    /* Two fast taps of one key give two presses. */
    key_down(&t, 1, "A");
    sp_touch_up(&t, 1);
    key_down(&t, 1, "A");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, SP_TK_HOLD, 0x3F, 0) == SP_TK_HOLD);
    CHECK(frames_with(&t, SP_TK_GAP, -1, 0) == SP_TK_GAP);
    CHECK(frames_with(&t, 20, 0x3F, 0) == SP_TK_HOLD);
    /* A tap of Shift is for the next key only. */
    key_down(&t, 1, "SHIFT");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, 3, -1, SP_TK_SHIFT) == 3);
    key_down(&t, 1, "B");
    sp_touch_up(&t, 1);
    key_down(&t, 1, "C");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, SP_TK_HOLD, 0x15, SP_TK_SHIFT) == SP_TK_HOLD);
    CHECK(frames_with(&t, 20, 0x12, 0) == SP_TK_HOLD);
    /* A second tap of Shift sets it off. */
    key_down(&t, 1, "SHIFT");
    sp_touch_up(&t, 1);
    key_down(&t, 1, "SHIFT");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, 3, -1, 0) == 3);
    /* A held Control is for each key until it comes up. */
    key_down(&t, 1, "CTRL");
    key_down(&t, 2, "D");
    sp_touch_up(&t, 2);
    key_down(&t, 2, "E");
    sp_touch_up(&t, 2);
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, SP_TK_HOLD, 0x3A, SP_TK_CTRL) == SP_TK_HOLD);
    CHECK(frames_with(&t, 20, 0x2A, SP_TK_CTRL) == SP_TK_HOLD);
    CHECK(frames_with(&t, 3, -1, 0) == 3);
    /* Break is a modifier bit with no key code. */
    key_down(&t, 1, "BRK");
    sp_touch_up(&t, 1);
    CHECK(frames_with(&t, 20, -1, SP_TK_BREAK) == SP_TK_HOLD);
    /* More taps than the queue holds do no damage, and a close releases a held key. */
    for (i = 0; i < SP_TOUCH_KEYQ + 5; i++) {
        key_down(&t, 1, "Q");
        sp_touch_up(&t, 1);
    }
    CHECK(frames_with(&t, 400, 0x2F, 0) == SP_TOUCH_KEYQ * SP_TK_HOLD);
    key_down(&t, 1, "W");
    CHECK(frames_with(&t, 10, 0x2E, 0) == 10);
    open_kbd(&t);
    CHECK(!t.kbd_open && frames_with(&t, 10, -1, 0) == 10);
}

/* FR-56a: no controls, and the picture is as large as the output permits. */
static void check_hidden(const sp_touch *t, float w, float h)
{
    float pw = h * PIC_ASPECT < w ? h * PIC_ASPECT : w;
    uint8_t s, tr, c, r;
    unsigned i;
    CHECK(t->hidden && !t->kbd_open && !t->kbd_have && t->kbd_btn.w == 0 && t->kbd.h == 0);
    CHECK(t->picture.w > pw - 0.5f && t->picture.w < pw + 0.5f);
    CHECK(t->picture.h > pw / PIC_ASPECT - 0.5f && t->picture.h < pw / PIC_ASPECT + 0.5f);
    CHECK(t->picture.x > (w - pw) / 2 - 0.5f && t->picture.x < (w - pw) / 2 + 0.5f);
    CHECK(t->picture.y > -0.5f && t->picture.y + t->picture.h < h + 0.5f);
    state(t, &s, &tr, &c, &r);
    CHECK(s == 0 && tr == 0 && c == 0 && r == 0 && !sp_touch_exit_down(t));
    for (i = 0; i < SP_TOUCH_FINGERS; i++)
        CHECK(t->f[i].role == SP_ROLE_NONE);
}

/* FR-56a: a real keyboard or controller hides all controls. */
static void test_devices(void)
{
    static const float sizes[][2] = {{2112, 1320}, {2400, 1080}, {1280, 720}, {1000, 1000}};
    static const int devs[][2] = {{1, 0}, {0, 1}, {1, 1}};
    uint8_t s, tr, c, r;
    sp_touch t, shown;
    unsigned i, d;
    for (i = 0; i < 4; i++) {
        for (d = 0; d < 3; d++) {
            float w = sizes[i][0], h = sizes[i][1];
            const sp_rect *start = &t.buttons[SP_TB_START];
            sp_touch_layout(&t, w, h, PIC_ASPECT, 1);
            shown = t;
            CHECK(!t.hidden && t.kbd_have);
            /* The device comes while fingers are down on the controls. */
            sp_touch_down(&t, 1, t.stick_cx, t.stick_cy);
            sp_touch_move(&t, 1, t.stick_cx + t.stick_r, t.stick_cy);
            sp_touch_down(&t, 2, t.fire_cx, t.fire_cy);
            sp_touch_down(&t, 3, start->x + start->w / 2, start->y + start->h / 2);
            sp_touch_down(&t, 4, t.exit_btn.x + t.exit_btn.w / 2, t.exit_btn.y + t.exit_btn.h / 2);
            state(&t, &s, &tr, &c, &r);
            CHECK(s == 8 && tr == 1 && c == 1 && sp_touch_exit_down(&t));
            sp_touch_devices(&t, devs[d][0], devs[d][1]);
            check_hidden(&t, w, h);
            CHECK(t.picture.w >= shown.picture.w);
            /* The fingers come up: no exit. New fingers have no function. */
            sp_touch_up(&t, 1);
            sp_touch_up(&t, 2);
            sp_touch_up(&t, 3);
            CHECK(!sp_touch_up(&t, 4));
            sp_touch_down(&t, 5, t.stick_cx, t.stick_cy);
            sp_touch_down(&t, 6, t.fire_cx, t.fire_cy);
            sp_touch_down(&t, 7, start->x + start->w / 2, start->y + start->h / 2);
            sp_touch_down(&t, 8, shown.kbd_btn.x + 1, shown.kbd_btn.y + 1);
            sp_touch_down(&t, 9, t.exit_btn.x + t.exit_btn.w / 2, t.exit_btn.y + t.exit_btn.h / 2);
            check_hidden(&t, w, h);
            CHECK(!sp_touch_up(&t, 9));
            /* The device goes away: the same layout as before, and it operates. */
            sp_touch_devices(&t, 0, 0);
            CHECK(!t.hidden && t.kbd_have);
            CHECK(memcmp(&t.picture, &shown.picture, sizeof t.picture) == 0);
            CHECK(memcmp(&t.kbd_btn, &shown.kbd_btn, sizeof t.kbd_btn) == 0);
            sp_touch_down(&t, 1, t.stick_cx, t.stick_cy);
            sp_touch_move(&t, 1, t.stick_cx, t.stick_cy - t.stick_r);
            sp_touch_down(&t, 2, t.fire_cx, t.fire_cy);
            state(&t, &s, &tr, &c, &r);
            CHECK(s == 1 && tr == 1);
        }
    }

    /* A device comes while the touch keyboard is open and a key is down: the
     * key plays to its end, then no key. */
    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT, 1);
    open_kbd(&t);
    CHECK(t.kbd_open);
    key_down(&t, 8, "F");
    sp_touch_devices(&t, 0, 1);
    check_hidden(&t, 2112, 1320);
    frames_with(&t, SP_TK_HOLD + SP_TK_GAP, -1, 0);
    CHECK(frames_with(&t, 10, -1, 0) == 10);

    /* A new layout shows the controls until the caller sets the devices again. */
    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT, 1);
    CHECK(!t.hidden);

    /* A game with no keyboard does not get the KEYS button when the device goes away. */
    sp_touch_layout(&t, 2112, 1320, PIC_ASPECT, 0);
    sp_touch_devices(&t, 1, 0);
    sp_touch_devices(&t, 0, 0);
    CHECK(!t.kbd_have && t.kbd_btn.w == 0);
    /* With no layout (no output size), the call changes no rectangle. */
    sp_touch_layout(&t, 0, 0, PIC_ASPECT, 1);
    sp_touch_devices(&t, 0, 1);
    CHECK(t.kbd_btn.w == 0 && t.picture.w == 0);
}

int main(void)
{
    test_layout();
    test_stick();
    test_fire_buttons();
    test_exit();
    test_keyboard();
    test_devices();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("touch: all tests pass\n");
    return 0;
}
