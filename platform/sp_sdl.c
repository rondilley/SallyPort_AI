/*
 * sp_sdl.c - SDL3 platform layer of an output executable and of
 * `sallyport play` (ARCHITECTURE section 10, sp_platform.h): window, stage
 * 1 picture (palette, scaling, CRT scan lines), keyboard and gamepad input,
 * audio and frame pacing. It reads the machine state (frame buffer, audio
 * log) and writes only the input (AR-05), with sp_input_apply at the start
 * of each frame, as each replay does.
 *
 * Keys (F1 shows them in the executable):
 *   arrows = joystick; Left Ctrl, Space or Z = fire
 *   F2 or Enter = START, F3 = SELECT, F4 = OPTION, F5 = Atari Reset key
 *   letters, digits and punctuation = Atari keys (HRM 5.8 Table 11);
 *   Space, Z and P are not Atari keys (fire and pause), except with Right
 *   Alt held (many games use the Atari Space key as their pause key);
 *   Shift = Atari Shift, Right Ctrl = Atari Control, Pause = Break,
 *   ` = Atari Esc, Backspace, Tab, Caps Lock, keypad Enter = Atari Return
 *   F1 help, F6 audio stage 1 on/off, F7 CRT scan lines on/off, F8 scale
 *   mode, F9 cold restart, F11 or Alt+Enter full screen, P pause, Esc quit
 * Gamepad: D-pad or left stick = joystick, A = fire, Start = START,
 * Back = SELECT, X = OPTION.
 * Other joystick (a device that SDL has no gamepad mapping for, for example
 * an Atari-style USB stick): axes 0 and 1 or hat 0 = joystick, each button =
 * fire.
 * Touch screen (FR-56, sp_touch.h): movement on the left of the picture,
 * fire on the right, START and SELECT at the top left, OPTION and Reset at
 * the top right, a small exit button (X) at the top right corner of the
 * screen. A port with --touch-keyboard also has a KEYS button at the top left
 * corner, which opens and closes an Atari keyboard. On Android the touch controls are on from the start and
 * the window is full screen in landscape. On other systems they come on
 * with the first touch.
 * Real devices on Android (FR-56a): SallyActivity.java finds a connected
 * keyboard and a connected game controller or joystick (USB, Bluetooth or
 * a network input device). Each of them hides all touch controls, and the
 * picture gets the full screen. This layer reads the result four times in
 * each second, so that a device that comes or goes during the game changes
 * the controls. Back, held for 1.5 seconds, closes the game (FR-56b).
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>
#ifdef SDL_PLATFORM_ANDROID
#include <jni.h>
#endif

#include "sp_audio.h"
#include "sp_input.h"
#include "sp_platform.h"
#include "sp_touch.h"

#define VIEW_COL0 24u /* the TC-03 window: frame buffer columns 24 to 359 */
#define VIEW_W 336
#define VIEW_H 240
#define AUDIO_RATE 48000
/* HWREF: HRM 4.2 "Display timing": machine clock NTSC 1.789773 MHz with
 * 262 lines of 114 cycles; PAL 1.773447 MHz with 312 lines (35568 cycles). */
#define NTSC_CPU_HZ 1789772.5
#define PAL_CPU_HZ 1773447.0
#define NTSC_FRAME_NS 16688154ull /* 29868 / NTSC_CPU_HZ */
#define PAL_FRAME_NS 20055857ull  /* 35568 / PAL_CPU_HZ */
/* Pixel aspect of a hires pixel (FR-60): NTSC about 0.857, PAL about 1.04. */
#define NTSC_ASPECT (6.0 / 7.0)
#define PAL_ASPECT 1.04

/* ---- Stage 1 palette ------------------------------------------------------- */
/* A GTIA color byte: bits 4-7 hue, bits 1-3 luminance. The palette comes
 * from parameters (FR-60, ARCHITECTURE section 10): a YIQ model with hue 0
 * gray and hues 1 to 15 at equal angle steps. It is not a copy of an
 * emulator table. PAL uses a different hue start and step. */

static uint32_t palette[256];

static void make_palette(int pal)
{
    const double pi = 3.14159265358979323846;
    const double start_deg = pal ? -30.0 : -15.0, step_deg = pal ? 23.0 : 24.0, sat = pal ? 0.20 : 0.22;
    unsigned v;
    for (v = 0; v < 256u; v++) {
        unsigned hue = v >> 4, lum = (v >> 1) & 7u;
        double y = 0.06 + 0.94 * (double)lum / 7.0;
        double i = 0.0, q = 0.0, r, g, b;
        if (hue != 0) {
            double a = (start_deg + step_deg * (double)(hue - 1)) * pi / 180.0;
            i = sat * cos(a);
            q = sat * sin(a);
        }
        r = y + 0.956 * i + 0.621 * q;
        g = y - 0.272 * i - 0.647 * q;
        b = y - 1.106 * i + 1.703 * q;
        r = r < 0 ? 0 : r > 1 ? 1 : r;
        g = g < 0 ? 0 : g > 1 ? 1 : g;
        b = b < 0 ? 0 : b > 1 ? 1 : b;
        palette[v] = 0xFF000000u | ((uint32_t)(r * 255.0 + 0.5) << 16) | ((uint32_t)(g * 255.0 + 0.5) << 8) |
                     (uint32_t)(b * 255.0 + 0.5);
    }
}

/* ---- Audio ---------------------------------------------------------------- */

static sally_audio_step steps[65536];
static sally_audio_log alog;
static sp_audio aud;
static int16_t samples[4096];

/* ---- Input ---------------------------------------------------------------- */

/* All connected gamepads, and all joysticks that are not gamepads (SDL sends
 * no gamepad events for those). The input is the OR of all of them. On Android
 * SDL also gives a gamepad mapping to a keyboard with a DPAD source (FR-56a),
 * thus the first gamepad is not always the real controller. */
enum { MAX_PADS = 8 };
static SDL_Gamepad *pads[MAX_PADS];
static SDL_Joystick *joys[MAX_PADS];

/* A console key press stays on for a minimum number of frames. Some games
 * read CONSOL only every few frames (Asteroids needs about 9), so a short
 * tap of the key must not get lost. */
#define CONSOL_HOLD_FRAMES 20
static unsigned consol_hold[3];

static void press_console(unsigned bit)
{
    consol_hold[bit] = CONSOL_HOLD_FRAMES;
}

/* Touch controls (FR-56). touch_on: the controls are shown and the picture
 * is between the two panels. */
static sp_touch touch;
static int touch_on;
static float touch_aspect; /* width / height of the picture */
/* 1: the game has the keyboard on the screen (port option --touch-keyboard). */
#ifndef SP_TOUCH_KEYBOARD
#define SP_TOUCH_KEYBOARD 0
#endif
static int touch_code = -1; /* the Atari key that the touch keyboard holds down */
/* FR-56a: the real devices, bit 0 a keyboard, bit 1 a game controller or joystick.
 * Bit 2: the device has no touchscreen (a TV or a projector, FR-56b). */
enum { DEV_KEYBOARD = 1, DEV_CONTROLLER = 2, DEV_NO_TOUCH = 4 };
static int touch_devs;

/* A new layout for the output size, with the real devices. */
static void touch_relayout(int out_w, int out_h)
{
    sp_touch_layout(&touch, (float)out_w, (float)out_h, touch_aspect, SP_TOUCH_KEYBOARD);
    sp_touch_devices(&touch, touch_devs & DEV_KEYBOARD, touch_devs & DEV_CONTROLLER);
}

#ifdef SDL_PLATFORM_ANDROID
/* The DEV_* bits from SallyActivity.sallyInputDevices() (Java). On an
 * error, no device: the touch controls stay. */
static int android_input_devices(void)
{
    static jclass cls;
    static jmethodID mid;
    static int failed;
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    int bits;
    if (env == NULL || failed)
        return 0;
    if (cls == NULL) {
        jobject act = (jobject)SDL_GetAndroidActivity();
        jclass local;
        if (act == NULL)
            return 0;
        /* The class of the activity object: FindClass on this thread does
         * not see the classes of the app. */
        local = (*env)->GetObjectClass(env, act);
        (*env)->DeleteLocalRef(env, act);
        mid = (*env)->GetStaticMethodID(env, local, "sallyInputDevices", "()I");
        if (mid == NULL) {
            (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, local);
            failed = 1;
            return 0;
        }
        cls = (jclass)(*env)->NewGlobalRef(env, local);
        (*env)->DeleteLocalRef(env, local);
        if (cls == NULL) {
            failed = 1;
            return 0;
        }
    }
    bits = (int)(*env)->CallStaticIntMethod(env, cls, mid);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return 0;
    }
    return bits & (DEV_KEYBOARD | DEV_CONTROLLER | DEV_NO_TOUCH);
}

/* FR-56b: with no touchscreen, or with a controller (FR-56a), there is no
 * exit button. Back (also on a TV remote) held for this time closes the game.
 * Returns 1 to close it. */
#define BACK_EXIT_NS 1500000000ull
static int back_held(void)
{
    static uint64_t since;
    int i, down = 0;
    for (i = 0; i < (int)MAX_PADS; i++)
        if (pads[i] != NULL && SDL_GetGamepadButton(pads[i], SDL_GAMEPAD_BUTTON_BACK))
            down = 1;
    if (!down) {
        since = 0;
        return 0;
    }
    if (since == 0)
        since = SDL_GetTicksNS();
    return SDL_GetTicksNS() - since >= BACK_EXIT_NS;
}
#endif
_Static_assert((int)SP_TK_SHIFT == (int)SP_MOD_SHIFT && (int)SP_TK_CTRL == (int)SP_MOD_CTRL &&
                   (int)SP_TK_BREAK == (int)SP_MOD_BREAK,
               "the touch keyboard uses the modifier bits of sp_input.h");

/* Atari key events go to a queue. Each Atari frame takes a maximum of one
 * event, so a press and a release in one host frame get to POKEY in two
 * different frames (ARCHITECTURE section 10, "Keyboard"). */
#define KEYQ_LEN 64u
static struct { uint8_t code, down; } keyq[KEYQ_LEN];
static unsigned keyq_head, keyq_count;

static void key_event(unsigned code, int down)
{
    if (keyq_count == KEYQ_LEN)
        return;
    keyq[(keyq_head + keyq_count) % KEYQ_LEN].code = (uint8_t)code;
    keyq[(keyq_head + keyq_count) % KEYQ_LEN].down = (uint8_t)(down != 0);
    keyq_count++;
}

/* The input of the previous frame, and Shift, Control and Break as the
 * key events set them. */
static sp_frame_in prev_in;
static uint8_t live_mods;

/* The touch keyboard goes into the key state of this frame. */
static void touch_key_frame(sp_frame_in *cur)
{
    int code;
    uint8_t mods;
    if (!touch_on)
        return;
    sp_touch_key_frame(&touch, &code, &mods);
    if (touch_code >= 0)
        cur->keys &= ~((uint64_t)1u << ((unsigned)touch_code & 0x3Fu));
    if (code >= 0)
        cur->keys |= (uint64_t)1u << ((unsigned)code & 0x3Fu);
    touch_code = code;
    cur->mods |= mods;
}

/* One queued key event goes into the key state of this frame. */
static void key_frame(sp_frame_in *cur)
{
    uint64_t bit;
    if (keyq_count == 0)
        return;
    bit = (uint64_t)1u << (keyq[keyq_head].code & 0x3Fu);
    if (keyq[keyq_head].down)
        cur->keys |= bit;
    else
        cur->keys &= ~bit;
    keyq_head = (keyq_head + 1u) % KEYQ_LEN;
    keyq_count--;
}

/* Space and Z are fire keys and P is the host pause key. They go to the
 * Atari keyboard only with Right Alt held. Without this, a Space tap gives
 * fire and also the Atari Space key, which many games (Joust) use as their
 * pause key. */
static int reserved_key(SDL_Scancode s)
{
    return s == SDL_SCANCODE_SPACE || s == SDL_SCANCODE_Z || s == SDL_SCANCODE_P;
}

/* 1 for each scan code whose Atari key is down (the release goes to POKEY
 * also if Right Alt is released first). */
static uint8_t atari_down[SDL_SCANCODE_COUNT];

/* Atari 400/800 key codes. HWREF: HRM 5.8 "Key codes", Table 11. */
static int atari_key(SDL_Scancode s)
{
    static const uint8_t letters[26] = {0x3F, 0x15, 0x12, 0x3A, 0x2A, 0x38, 0x3D, 0x39, 0x0D,
                                        0x01, 0x05, 0x00, 0x25, 0x23, 0x08, 0x0A, 0x2F, 0x28,
                                        0x3E, 0x2D, 0x0B, 0x10, 0x2E, 0x16, 0x2B, 0x17};
    static const uint8_t digits[10] = {0x1F, 0x1E, 0x1A, 0x18, 0x1D, 0x1B, 0x33, 0x35, 0x30, 0x32};
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z)
        return letters[s - SDL_SCANCODE_A];
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0)
        return digits[s - SDL_SCANCODE_1];
    switch (s) {
    case SDL_SCANCODE_SPACE: return 0x21;
    case SDL_SCANCODE_KP_ENTER: return 0x0C;
    case SDL_SCANCODE_TAB: return 0x2C;
    case SDL_SCANCODE_GRAVE: return 0x1C;        /* Esc */
    case SDL_SCANCODE_BACKSPACE: return 0x34;
    case SDL_SCANCODE_MINUS: return 0x0E;
    case SDL_SCANCODE_EQUALS: return 0x0F;
    case SDL_SCANCODE_SEMICOLON: return 0x02;
    case SDL_SCANCODE_APOSTROPHE: return 0x06;   /* + */
    case SDL_SCANCODE_BACKSLASH: return 0x07;    /* * */
    case SDL_SCANCODE_COMMA: return 0x20;
    case SDL_SCANCODE_PERIOD: return 0x22;
    case SDL_SCANCODE_SLASH: return 0x26;
    case SDL_SCANCODE_LEFTBRACKET: return 0x36;  /* < */
    case SDL_SCANCODE_RIGHTBRACKET: return 0x37; /* > */
    case SDL_SCANCODE_CAPSLOCK: return 0x3C;
    case SDL_SCANCODE_END: return 0x27;          /* inverse video key */
    default: return -1;
    }
}

static void read_input(sally_input *in)
{
    const bool *k = SDL_GetKeyboardState(NULL);
    uint8_t st = 0;
    unsigned i;
    memset(in, 0, sizeof *in);
    if (k[SDL_SCANCODE_UP])
        st |= 1;
    if (k[SDL_SCANCODE_DOWN])
        st |= 2;
    if (k[SDL_SCANCODE_LEFT])
        st |= 4;
    if (k[SDL_SCANCODE_RIGHT])
        st |= 8;
    in->trig[0] = (uint8_t)(k[SDL_SCANCODE_LCTRL] ||
                            (!k[SDL_SCANCODE_RALT] && (k[SDL_SCANCODE_SPACE] || k[SDL_SCANCODE_Z])));
    in->consol = (uint8_t)((k[SDL_SCANCODE_F2] || k[SDL_SCANCODE_RETURN] ? 1 : 0) | (k[SDL_SCANCODE_F3] ? 2 : 0) |
                           (k[SDL_SCANCODE_F4] ? 4 : 0));
    in->reset = (uint8_t)(k[SDL_SCANCODE_F5] ? 1 : 0);
    for (i = 0; i < 3; i++) {
        if (consol_hold[i]) {
            in->consol |= (uint8_t)(1u << i);
            consol_hold[i]--;
        }
    }
    for (i = 0; i < MAX_PADS; i++) {
        SDL_Gamepad *pad = pads[i];
        if (pad == NULL)
            continue;
        Sint16 ax = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        Sint16 ay = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) || ay < -16000)
            st |= 1;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ay > 16000)
            st |= 2;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax < -16000)
            st |= 4;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax > 16000)
            st |= 8;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH))
            in->trig[0] = 1;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START))
            in->consol |= 1;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK))
            in->consol |= 2;
        if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST))
            in->consol |= 4;
    }
    for (i = 0; i < MAX_PADS; i++) {
        SDL_Joystick *joy = joys[i];
        if (joy == NULL)
            continue;
        int nb = SDL_GetNumJoystickButtons(joy), b;
        Sint16 ax = SDL_GetNumJoystickAxes(joy) >= 2 ? SDL_GetJoystickAxis(joy, 0) : 0;
        Sint16 ay = SDL_GetNumJoystickAxes(joy) >= 2 ? SDL_GetJoystickAxis(joy, 1) : 0;
        Uint8 hat = SDL_GetNumJoystickHats(joy) >= 1 ? SDL_GetJoystickHat(joy, 0) : SDL_HAT_CENTERED;
        if ((hat & SDL_HAT_UP) || ay < -16000)
            st |= 1;
        if ((hat & SDL_HAT_DOWN) || ay > 16000)
            st |= 2;
        if ((hat & SDL_HAT_LEFT) || ax < -16000)
            st |= 4;
        if ((hat & SDL_HAT_RIGHT) || ax > 16000)
            st |= 8;
        for (b = 0; b < nb; b++) {
            if (SDL_GetJoystickButton(joy, b))
                in->trig[0] = 1;
        }
    }
    if (touch_on) {
        uint8_t ts, tt, tc, tr;
        sp_touch_state(&touch, &ts, &tt, &tc, &tr);
        st |= ts;
        in->trig[0] |= tt;
        in->consol |= tc;
        in->reset |= tr;
    }
    /* Up and down (or left and right) together are not possible on a stick. */
    if ((st & 3u) == 3u)
        st &= (uint8_t)~3u;
    if ((st & 12u) == 12u)
        st &= (uint8_t)~12u;
    in->stick[0] = st;
}

/* ---- Picture ---------------------------------------------------------------- */

enum { SCALE_ASPECT, SCALE_SQUARE, SCALE_FILL, SCALE_MODES };
static const char *const scale_names[SCALE_MODES] = {"integer, correct aspect", "integer, square pixels",
                                                     "fill the window, correct aspect"};
static uint32_t pixels[VIEW_W * VIEW_H];

/* The destination rectangle of the picture in the output (FR-60). In the
 * integer modes the height is a whole multiple of 240 lines. */
static SDL_FRect dest_rect(int out_w, int out_h, int mode, double aspect)
{
    SDL_FRect r;
    double w, h;
    int k = out_h / VIEW_H;
    if (mode == SCALE_FILL || k < 1) {
        h = (double)out_h;
        w = h * VIEW_W * aspect / VIEW_H;
        if (w > out_w) {
            w = (double)out_w;
            h = w * VIEW_H / (VIEW_W * aspect);
        }
    } else {
        double px = mode == SCALE_SQUARE ? 1.0 : aspect;
        while (k > 1 && VIEW_W * px * k > out_w)
            k--;
        h = (double)(VIEW_H * k);
        w = floor(VIEW_W * px * k + 0.5);
        if (w > out_w)
            w = (double)out_w;
    }
    r.w = (float)w;
    r.h = (float)h;
    r.x = (float)floor((out_w - w) / 2.0);
    r.y = (float)floor((out_h - h) / 2.0);
    return r;
}

/* CRT-style scan lines (FR-61): a dark band at the bottom of each line.
 * It changes only the output picture, not the machine. */
static void draw_scanlines(SDL_Renderer *ren, SDL_FRect r)
{
    static SDL_FRect bands[VIEW_H];
    float line_h = r.h / VIEW_H;
    unsigned i;
    if (line_h < 2.0f)
        return;
    for (i = 0; i < VIEW_H; i++) {
        bands[i].x = r.x;
        bands[i].w = r.w;
        bands[i].h = line_h * 0.4f;
        bands[i].y = r.y + line_h * (float)i + line_h - bands[i].h;
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 110);
    SDL_RenderFillRects(ren, bands, VIEW_H);
}

/* ---- Touch controls (FR-56) ------------------------------------------------ */

static void fill_circle(SDL_Renderer *ren, float cx, float cy, float r, SDL_FColor col)
{
    enum { SEG = 40 };
    SDL_Vertex v[SEG + 2];
    int idx[SEG * 3], i;
    v[0].position.x = cx;
    v[0].position.y = cy;
    v[0].color = col;
    for (i = 0; i <= SEG; i++) {
        double a = 2.0 * 3.14159265358979323846 * i / SEG;
        v[i + 1].position.x = cx + r * (float)cos(a);
        v[i + 1].position.y = cy + r * (float)sin(a);
        v[i + 1].color = col;
    }
    for (i = 0; i < SEG; i++) {
        idx[i * 3] = 0;
        idx[i * 3 + 1] = i + 1;
        idx[i * 3 + 2] = i + 2;
    }
    SDL_RenderGeometry(ren, NULL, v, SEG + 2, idx, SEG * 3);
}

/* Text with the SDL debug font (8 x 8 pixels), centered in r. */
static void draw_label(SDL_Renderer *ren, const SDL_FRect *r, const char *text)
{
    float k = r->h / 8.0f * 0.45f, len = (float)strlen(text) * 8.0f;
    if (k * len > r->w * 0.85f)
        k = r->w * 0.85f / len;
    if (k < 1.0f)
        k = 1.0f;
    SDL_SetRenderScale(ren, k, k);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, 200);
    SDL_RenderDebugText(ren, (r->x + (r->w - len * k) / 2.0f) / k, (r->y + (r->h - 8.0f * k) / 2.0f) / k, text);
    SDL_SetRenderScale(ren, 1.0f, 1.0f);
}

static void draw_touch(SDL_Renderer *ren, int trig, uint8_t consol, int reset)
{
    static const char *const names[SP_TB_COUNT] = {"START", "SELECT", "OPTION", "RESET"};
    const sp_touch_finger *sf = sp_touch_stick_finger(&touch);
    float cx = sf ? sf->x0 : touch.stick_cx, cy = sf ? sf->y0 : touch.stick_cy;
    float kx = cx, ky = cy;
    SDL_FColor base = {1.0f, 1.0f, 1.0f, 0.14f}, knob = {1.0f, 1.0f, 1.0f, 0.38f};
    SDL_FColor fire = {0.85f, 0.15f, 0.10f, trig ? 0.75f : 0.40f};
    unsigned i;
    if (sf != NULL) {
        float dx = sf->x - cx, dy = sf->y - cy, d = sqrtf(dx * dx + dy * dy);
        if (d > touch.stick_r) {
            dx *= touch.stick_r / d;
            dy *= touch.stick_r / d;
        }
        kx = cx + dx;
        ky = cy + dy;
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    {
        SDL_FRect fr = {touch.fire_cx - touch.fire_r, touch.fire_cy - touch.fire_r * 0.5f, touch.fire_r * 2.0f,
                        touch.fire_r};
        fill_circle(ren, cx, cy, touch.stick_r, base);
        fill_circle(ren, kx, ky, touch.stick_r * 0.45f, knob);
        fill_circle(ren, touch.fire_cx, touch.fire_cy, touch.fire_r, fire);
        draw_label(ren, &fr, "FIRE");
    }
    for (i = 0; i < SP_TB_COUNT; i++) {
        const sp_rect *b = &touch.buttons[i];
        SDL_FRect r = {b->x, b->y, b->w, b->h};
        int down = i == SP_TB_RESET ? reset : (int)((consol >> i) & 1u);
        SDL_SetRenderDrawColor(ren, 255, 255, 255, down ? 110 : 40);
        SDL_RenderFillRect(ren, &r);
        draw_label(ren, &r, names[i]);
    }
    {
        const sp_rect *b = &touch.exit_btn;
        SDL_FRect r = {b->x, b->y, b->w, b->h};
        SDL_SetRenderDrawColor(ren, 255, 255, 255, sp_touch_exit_down(&touch) ? 110 : 40);
        SDL_RenderFillRect(ren, &r);
        draw_label(ren, &r, "X");
    }
    if (touch.kbd_have) {
        const sp_rect *b = &touch.kbd_btn;
        SDL_FRect r = {b->x, b->y, b->w, b->h};
        SDL_SetRenderDrawColor(ren, 255, 255, 255, touch.kbd_open ? 110 : 40);
        SDL_RenderFillRect(ren, &r);
        draw_label(ren, &r, "KEYS");
    }
    for (i = 0; touch.kbd_open && i < SP_TOUCH_KEYS; i++) {
        /* The touch area of a key has no gap to the next key; the drawing has. */
        const sp_rect *b = &touch.keys[i].r;
        float in = b->h * 0.04f;
        SDL_FRect r = {b->x + in, b->y + in, b->w - 2.0f * in, b->h - 2.0f * in};
        SDL_SetRenderDrawColor(ren, 255, 255, 255, sp_touch_key_lit(&touch, i) ? 130 : 40);
        SDL_RenderFillRect(ren, &r);
        draw_label(ren, &r, touch.keys[i].label);
    }
}

/* ---- Main loop ------------------------------------------------------------ */

static double cpu_hz;

static const sp_host *host;

static int start_machine(sally_machine *m)
{
    alog.steps = steps;
    alog.cap = sizeof steps / sizeof steps[0];
    alog.count = 0;
    alog.lost = 0;
    m->pokey.audio = &alog;
    if (host->power_on(host->ctx, m) != 0)
        return -1;
    sp_audio_reset(&aud, cpu_hz, AUDIO_RATE, m->bus.cycle);
    memset(consol_hold, 0, sizeof consol_hold);
    keyq_head = keyq_count = 0;
    sp_input_from_machine(&prev_in, m);
    live_mods = prev_in.mods;
    return 0;
}

static void show_help(SDL_Window *win, const char *title, int audio_on, int crt_on, int scale)
{
    char text[4096];
    snprintf(text, sizeof text,
             "%s\n\n"
             "Arrows: joystick. Left Ctrl, Space or Z: fire.\n"
             "F2 or Enter: START. F3: SELECT. F4: OPTION. F5: Atari Reset key.\n"
             "Letters, digits and punctuation: Atari keys. Shift: Shift. Right Ctrl: Control.\n"
             "Right Alt + Space, Z or P: the Atari Space, Z or P key.\n"
             "Pause: Break. `: Atari Esc. Keypad Enter: Atari Return. End: inverse video key.\n"
             "Gamepad: D-pad or left stick, A fire, Start START, Back SELECT, X OPTION.\n"
             "Other joystick: stick or hat, each button fire.\n\n"
             "F1: this help. %sP: pause. Esc: quit.\n"
             "F6: audio stage 1 (now %s). F7: CRT scan lines (now %s).\n"
             "F8: scale mode (now %s). F11 or Alt+Enter: full screen.",
             host->help, host->allow_restart ? "F9: cold restart. " : "", audio_on ? "on" : "off",
             crt_on ? "on" : "off", scale_names[scale]);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title, text, win);
}

int sp_platform_main(sally_machine *m, const char *title, int pause_on_focus_loss, const sp_host *h)
{
    SDL_Window *win = NULL;
    SDL_Renderer *ren = NULL;
    SDL_Texture *tex = NULL;
    SDL_AudioStream *audio = NULL;
    SDL_AudioSpec spec;
    uint64_t next_ns, frame_ns = h->pal ? PAL_FRAME_NS : NTSC_FRAME_NS;
#ifdef SDL_PLATFORM_ANDROID
    uint64_t next_dev_ns = 0;
#endif
    double aspect = h->pal ? PAL_ASPECT : NTSC_ASPECT;
    unsigned long frames_done = 0;
    int running = 1, focused = 1, paused = 0, background = 0, rc = 0;
    int audio_stage1 = 1, crt = 0, scale = SCALE_ASPECT;
    bool fullscreen = false;
    SDL_WindowFlags win_flags = SDL_WINDOW_RESIZABLE;
    char win_title[256];

    host = h;
    cpu_hz = h->pal ? PAL_CPU_HZ : NTSC_CPU_HZ;
    snprintf(win_title, sizeof win_title, "%s - SallyPort (F1: help)", title);
#ifdef SDL_PLATFORM_ANDROID
    /* FR-56: landscape, full screen, touch controls from the start. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    touch_on = 1;
#endif
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    touch_aspect = (float)(VIEW_W * aspect / VIEW_H);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, SDL_GetError(), NULL);
        return 1;
    }
#ifdef SDL_PLATFORM_ANDROID
    fullscreen = true;
#endif
#ifdef SDL_PLATFORM_MACOS
    /* Without this, macOS makes the picture at half size on a Retina display
     * and stretches it, so the pixels are not sharp (FR-60). */
    win_flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
    if (!SDL_CreateWindowAndRenderer(win_title, (int)(VIEW_W * aspect * 3 + 0.5), VIEW_H * 3,
                                     win_flags | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0), &win, &ren)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, SDL_GetError(), NULL);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(ren, 1);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, VIEW_W, VIEW_H);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART);
    spec.format = SDL_AUDIO_S16;
    spec.channels = 1;
    spec.freq = AUDIO_RATE;
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (audio != NULL)
        SDL_ResumeAudioStreamDevice(audio);
    make_palette(h->pal);
    if (start_machine(m) != 0) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, "power-on failed", win);
        running = 0;
        rc = 1;
    }

    next_ns = SDL_GetTicksNS();
    while (running) {
        SDL_Event e;
        uint64_t now;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT:
                running = 0;
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                focused = 0;
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                focused = 1;
                next_ns = SDL_GetTicksNS();
                break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
            case SDL_EVENT_DID_ENTER_BACKGROUND:
                /* FR-57: the game and the audio stop in the background. */
                background = 1;
                if (audio != NULL)
                    SDL_PauseAudioStreamDevice(audio);
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                background = 0;
                if (audio != NULL) {
                    SDL_ClearAudioStream(audio);
                    SDL_ResumeAudioStreamDevice(audio);
                }
                next_ns = SDL_GetTicksNS();
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED: {
                int ow = 0, oh = 0;
                float x, y;
                SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
                if (!touch_on || touch.out_w != (float)ow || touch.out_h != (float)oh) {
                    touch_on = 1;
                    touch_relayout(ow, oh);
                }
                x = e.tfinger.x * (float)ow;
                y = e.tfinger.y * (float)oh;
                if (e.type == SDL_EVENT_FINGER_DOWN) {
                    uint8_t s0, t0, c0, r0, s1, t1, c1, r1;
                    unsigned b;
                    sp_touch_state(&touch, &s0, &t0, &c0, &r0);
                    sp_touch_down(&touch, (uint64_t)e.tfinger.fingerID, x, y);
                    sp_touch_state(&touch, &s1, &t1, &c1, &r1);
                    for (b = 0; b < 3; b++)
                        if ((c1 & ~c0) & (1u << b))
                            press_console(b); /* a short tap must not get lost */
                } else if (e.type == SDL_EVENT_FINGER_MOTION) {
                    sp_touch_move(&touch, (uint64_t)e.tfinger.fingerID, x, y);
                } else if (e.type == SDL_EVENT_FINGER_UP) {
                    if (sp_touch_up(&touch, (uint64_t)e.tfinger.fingerID))
                        running = 0; /* the exit button */
                } else {
                    sp_touch_cancel(&touch, (uint64_t)e.tfinger.fingerID);
                }
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                SDL_Scancode s = e.key.scancode;
                int down = e.type == SDL_EVENT_KEY_DOWN;
                int ralt = (e.key.mod & SDL_KMOD_RALT) != 0;
                int code = atari_key(s);
                if (code >= 0 && !e.key.repeat && (unsigned)s < SDL_SCANCODE_COUNT) {
                    if (down && (!reserved_key(s) || ralt)) {
                        key_event((unsigned)code, 1);
                        atari_down[s] = 1;
                    } else if (!down && atari_down[s]) {
                        key_event((unsigned)code, 0);
                        atari_down[s] = 0;
                    }
                }
                /* Shift, Control and Break go to POKEY at the start of the
                 * next frame, with the rest of the input (sp_input_apply). */
                if (s == SDL_SCANCODE_LSHIFT || s == SDL_SCANCODE_RSHIFT)
                    live_mods = (uint8_t)(down ? (live_mods | SP_MOD_SHIFT) : (live_mods & ~SP_MOD_SHIFT));
                else if (s == SDL_SCANCODE_RCTRL)
                    live_mods = (uint8_t)(down ? (live_mods | SP_MOD_CTRL) : (live_mods & ~SP_MOD_CTRL));
                else if (s == SDL_SCANCODE_PAUSE)
                    live_mods = (uint8_t)(down ? (live_mods | SP_MOD_BREAK) : (live_mods & ~SP_MOD_BREAK));
                if (!down || e.key.repeat)
                    break;
                if (s == SDL_SCANCODE_ESCAPE) {
                    running = 0;
                } else if (s == SDL_SCANCODE_F11 || (s == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT))) {
                    fullscreen = !fullscreen;
                    SDL_SetWindowFullscreen(win, fullscreen);
                } else if (s == SDL_SCANCODE_F2 || s == SDL_SCANCODE_RETURN) {
                    press_console(0);
                } else if (s == SDL_SCANCODE_F3) {
                    press_console(1);
                } else if (s == SDL_SCANCODE_F4) {
                    press_console(2);
                } else if (s == SDL_SCANCODE_F9 && h->allow_restart) {
                    start_machine(m);
                } else if (s == SDL_SCANCODE_F6) {
                    audio_stage1 = !audio_stage1;
                } else if (s == SDL_SCANCODE_F7) {
                    crt = !crt;
                } else if (s == SDL_SCANCODE_F8) {
                    scale = (scale + 1) % SCALE_MODES;
                } else if (s == SDL_SCANCODE_P && !ralt) {
                    paused = !paused;
                    next_ns = SDL_GetTicksNS();
                } else if (s == SDL_SCANCODE_F1) {
                    show_help(win, title, audio_stage1, crt, scale);
                    next_ns = SDL_GetTicksNS();
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (e.gbutton.button == SDL_GAMEPAD_BUTTON_START)
                    press_console(0);
                else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK)
                    press_console(1);
                else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_WEST)
                    press_console(2);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                for (int i = 0; i < MAX_PADS; i++) {
                    if (pads[i] == NULL) {
                        pads[i] = SDL_OpenGamepad(e.gdevice.which);
                        break;
                    }
                }
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                for (int i = 0; i < MAX_PADS; i++) {
                    if (pads[i] != NULL && SDL_GetGamepadID(pads[i]) == e.gdevice.which) {
                        SDL_CloseGamepad(pads[i]);
                        pads[i] = NULL;
                    }
                }
                break;
            case SDL_EVENT_JOYSTICK_ADDED:
                /* A gamepad also sends this event; it uses the gamepad path. */
                for (int i = 0; i < MAX_PADS && !SDL_IsGamepad(e.jdevice.which); i++) {
                    if (joys[i] == NULL) {
                        joys[i] = SDL_OpenJoystick(e.jdevice.which);
                        break;
                    }
                }
                break;
            case SDL_EVENT_JOYSTICK_REMOVED:
                for (int i = 0; i < MAX_PADS; i++) {
                    if (joys[i] != NULL && SDL_GetJoystickID(joys[i]) == e.jdevice.which) {
                        SDL_CloseJoystick(joys[i]);
                        joys[i] = NULL;
                    }
                }
                break;
            default:
                break;
            }
        }
        if (!running)
            break;
#ifdef SDL_PLATFORM_ANDROID
        /* FR-56a: four times in each second, the real keyboard and controller. */
        if (SDL_GetTicksNS() >= next_dev_ns) {
            int devs = android_input_devices();
            next_dev_ns = SDL_GetTicksNS() + 250000000ull;
            if (devs != touch_devs) {
                touch_devs = devs;
                if (touch_devs & DEV_NO_TOUCH)
                    touch_on = 0; /* FR-56b: the picture gets the full screen */
                if (touch_on)
                    sp_touch_devices(&touch, touch_devs & DEV_KEYBOARD, touch_devs & DEV_CONTROLLER);
            }
        }
#endif
#ifdef SDL_PLATFORM_ANDROID
        if ((touch_devs & (DEV_NO_TOUCH | DEV_CONTROLLER)) && back_held())
            break;
#endif
        if (paused || background || (!focused && pause_on_focus_loss)) {
            /* A pause stops the Atari frame clock (FR-55). */
            SDL_Delay(20);
            continue;
        }

        now = SDL_GetTicksNS();
        if (now + 2000000ull < next_ns) {
            SDL_DelayNS(next_ns - now - 1000000ull);
            continue;
        }
        if (now > next_ns + 5 * frame_ns)
            next_ns = now; /* far behind: do not run fast to catch up */
        next_ns += frame_ns;

        {
            sp_frame_in cur;
            size_t n;
            memset(&cur, 0, sizeof cur);
            read_input(&cur.in);
            cur.keys = prev_in.keys;
            key_frame(&cur);
            cur.mods = live_mods;
            touch_key_frame(&cur);
            if (h->frame_input != NULL)
                h->frame_input(h->ctx, m, &cur);
            sp_input_apply(m, &prev_in, &cur);
            if (h->run_frame(h->ctx, m) != 0) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, h->error(h->ctx), win);
                rc = 3;
                break;
            }
            if (h->max_frames != 0 && ++frames_done >= h->max_frames)
                running = 0;
            n = sp_audio_render(&aud, &alog, m->bus.cycle, audio_stage1, samples,
                                sizeof samples / sizeof samples[0]);
            alog.count = 0;
            alog.lost = 0;
            /* Keep at most about 100 ms of sound in the queue. */
            if (audio != NULL && SDL_GetAudioStreamQueued(audio) < AUDIO_RATE / 10 * 2)
                SDL_PutAudioStreamData(audio, samples, (int)(n * 2u));
        }
        {
            unsigned r, c;
            int out_w = 0, out_h = 0;
            SDL_FRect dst;
            for (r = 0; r < VIEW_H; r++)
                for (c = 0; c < VIEW_W; c++)
                    pixels[r * VIEW_W + c] = palette[m->gtia.fb[r][VIEW_COL0 + c]];
            SDL_UpdateTexture(tex, NULL, pixels, VIEW_W * 4);
            SDL_GetCurrentRenderOutputSize(ren, &out_w, &out_h);
            if (touch_on && (touch.out_w != (float)out_w || touch.out_h != (float)out_h))
                touch_relayout(out_w, out_h);
            if (touch_on) {
                dst.x = touch.picture.x;
                dst.y = touch.picture.y;
                dst.w = touch.picture.w;
                dst.h = touch.picture.h;
            } else {
                dst = dest_rect(out_w, out_h, scale, aspect);
            }
            SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
            SDL_RenderClear(ren);
            SDL_RenderTexture(ren, tex, NULL, &dst);
            if (crt)
                draw_scanlines(ren, dst);
            if (touch_on && !touch.hidden) {
                uint8_t ts, tt, tc, tr;
                sp_touch_state(&touch, &ts, &tt, &tc, &tr);
                draw_touch(ren, tt, tc, tr);
            }
            SDL_RenderPresent(ren);
        }
    }

    for (int i = 0; i < MAX_PADS; i++) {
        if (pads[i] != NULL)
            SDL_CloseGamepad(pads[i]);
        if (joys[i] != NULL)
            SDL_CloseJoystick(joys[i]);
    }
    if (audio != NULL)
        SDL_DestroyAudioStream(audio);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
