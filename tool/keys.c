/*
 * keys.c - keyboard use of a game, and the key presses of the capture.
 * Refer to keys.h.
 */
#include "keys.h"

#include <stdio.h>
#include <string.h>

#define CH_ADDR 0x02FCu
#define BRKKEY_ADDR 0x0011u
#define KDEV_STEPS 16u

/* The keys that the on-screen keyboard (platform/sp_touch.c) and the desktop
 * keyboard (platform/sp_sdl.c) can give. */
static const uint8_t key_codes[SP_KEY_CODES] = {
    0x3F, 0x15, 0x12, 0x3A, 0x2A, 0x38, 0x3D, 0x39, 0x0D, 0x01, 0x05, 0x00, 0x25, /* A to M */
    0x23, 0x08, 0x0A, 0x2F, 0x28, 0x3E, 0x2D, 0x0B, 0x10, 0x2E, 0x16, 0x2B, 0x17, /* N to Z */
    0x1F, 0x1E, 0x1A, 0x18, 0x1D, 0x1B, 0x33, 0x35, 0x30, 0x32,                   /* 1 to 0 */
    0x36, 0x37, 0x0E, 0x0F, 0x02, 0x06, 0x07, 0x20, 0x22, 0x26, 0x21,             /* < > - = ; + * , . / space */
    0x1C, 0x34, 0x2C, 0x0C, 0x3C, 0x27,                                           /* Esc BS Tab Return Caps inverse */
};

void sp_keyuse_run(sp_keyuse *u)
{
    u->key_seen = u->break_seen = 0;
    u->ch_os = u->brk_os = 0;
    u->ch_read = 0;
}

void sp_keyuse_input(sp_keyuse *u, const sp_frame_in *in)
{
    if (in->keys != 0)
        u->key_seen = 1;
    if (in->mods & SP_MOD_BREAK)
        u->break_seen = 1;
}

static void found(sp_keyuse *u, unsigned kind, uint16_t pc)
{
    if (!(u->kinds & (1u << kind))) {
        u->kinds |= 1u << kind;
        u->pc[kind] = pc;
    }
}

void sp_keyuse_step(sp_keyuse *u, const sally_bus_cycle *t, size_t n, uint16_t pc, int os_code)
{
    size_t i;
    if (n == 0 || (!u->key_seen && !u->break_seen))
        return;
    if (!os_code && !t[n - 1u].write) {
        uint16_t a = t[n - 1u].addr;
        uint8_t v = t[n - 1u].value;
        if (a >= 0xD200u && a <= 0xD2FFu) {
            if ((a & 0x0Fu) == 0x09u)
                found(u, SP_KU_KBCODE, pc);
            else if ((a & 0x0Fu) == 0x0Fu && u->key_seen && !(v & 0x04u))
                found(u, SP_KU_SKSTAT, pc);
        } else if (a == CH_ADDR && u->ch_os) {
            found(u, SP_KU_CH, pc);
        } else if (a == BRKKEY_ADDR && u->brk_os) {
            found(u, SP_KU_BREAK, pc);
        }
    }
    if (u->ch_read > 0)
        u->ch_read--;
    for (i = 0; i < n; i++) {
        if (!t[i].write) {
            if (os_code && t[i].addr == CH_ADDR && u->ch_os)
                u->ch_read = KDEV_STEPS;
            continue;
        }
        if (t[i].addr == CH_ADDR) {
            /* The K: handler reads the key from CH and then puts $FF there.
             * The OS reset also puts $FF there, but it does not read CH. */
            if (os_code && u->ch_read > 0 && t[i].value == 0xFFu)
                found(u, SP_KU_KDEV, pc);
            u->ch_os = os_code && u->key_seen && t[i].value != 0xFFu;
        } else if (t[i].addr == BRKKEY_ADDR) {
            u->brk_os = os_code && u->break_seen && t[i].value == 0;
        }
    }
}

unsigned sp_keyuse_scan(const uint8_t *mem, const uint8_t skip[256], uint16_t *first)
{
    unsigned a, n = 0;
    for (a = 0x0200u; a < 0xFFFEu; a++) {
        unsigned t;
        if (skip[a >> 8])
            continue;
        switch (mem[a]) {
        case 0xAD: case 0xAE: case 0xAC: /* LDA LDX LDY */
        case 0xCD: case 0xEC: case 0xCC: /* CMP CPX CPY */
        case 0x2D: case 0x2C: case 0x4D: case 0x0D: /* AND BIT EOR ORA */
            t = mem[a + 1u] | ((unsigned)mem[a + 2u] << 8);
            if (t == 0xD209u || t == CH_ADDR) {
                if (n == 0 && first != NULL)
                    *first = (uint16_t)a;
                n++;
            }
            break;
        default:
            break;
        }
    }
    return n;
}

void sp_keyuse_text(const sp_keyuse *u, char *out, size_t cap)
{
    static const char *const names[SP_KU_COUNT] = {"KBCODE", "SKSTAT", "CH", "BREAK", "K: device"};
    unsigned i;
    size_t n = 0;
    if (cap == 0)
        return;
    out[0] = 0;
    for (i = 0; i < SP_KU_COUNT && n < cap; i++)
        if (u->kinds & (1u << i)) {
            int w = snprintf(out + n, cap - n, "%s%s at $%04X", n ? ", " : "", names[i],
                             (unsigned)u->pc[i]);
            if (w < 0)
                return;
            n += (size_t)w;
        }
}

void sp_key_press(unsigned i, uint64_t *keys, uint8_t *mods)
{
    *keys = 0;
    *mods = 0;
    if (i >= SP_KEY_PRESSES - 1u) {
        *mods = SP_MOD_BREAK;
        return;
    }
    *keys = (uint64_t)1u << key_codes[i % SP_KEY_CODES];
    if (i / SP_KEY_CODES == 1u)
        *mods = SP_MOD_SHIFT;
    else if (i / SP_KEY_CODES == 2u)
        *mods = SP_MOD_CTRL;
}

static uint32_t rnd(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static const uint8_t dirs[9] = {0, 1, 2, 4, 8, 5, 6, 9, 10};

#define PRESS_PERIOD 12u /* frames for each press of a recording */
#define PRESS_HOLD 6u

int sp_keys_write_rec(const char *path, uint32_t seed, int stick, unsigned long frames)
{
    unsigned order[SP_KEY_PRESSES], i, pos = SP_KEY_PRESSES;
    unsigned long f;
    sally_rec_state cur, prev;
    uint32_t ks = seed ^ 0x5A5A5Au, ss = seed;
    char line[64];
    FILE *o = fopen(path, "w");
    if (o == NULL) {
        fprintf(stderr, "sallyport: cannot write %s\n", path);
        return -1;
    }
    fprintf(o, "# SallyPort input recording (media/rec.h): frame stick trig consol reset keys mods\n");
    fprintf(o, "# made by sallyport port: all keys, seed %u\n", (unsigned)seed);
    for (i = 0; i < SP_KEY_PRESSES; i++)
        order[i] = i;
    memset(&cur, 0, sizeof cur);
    memset(&prev, 0xFF, sizeof prev);
    for (f = 0; f < frames; f++) {
        /* START as in the other generated recordings: a key can stop the
         * game, and START then starts it again. */
        cur.consol = (uint8_t)((f >= 30 && f < 60) || (f % 1200u >= 600u && f % 1200u < 630u));
        if (stick && f % 8u == 0) {
            cur.stick = dirs[rnd(&ss) % 9u];
            cur.trig = (uint8_t)(rnd(&ss) & 1u);
        }
        if (f >= 90u && (f - 90u) % PRESS_PERIOD == 0) {
            if (pos == SP_KEY_PRESSES) {
                for (i = SP_KEY_PRESSES - 1u; i > 0; i--) {
                    unsigned j = rnd(&ks) % (i + 1u), x = order[i];
                    order[i] = order[j];
                    order[j] = x;
                }
                pos = 0;
            }
            sp_key_press(order[pos++], &cur.keys, &cur.mods);
        } else if (f >= 90u && (f - 90u) % PRESS_PERIOD == PRESS_HOLD) {
            cur.keys = 0;
            cur.mods = 0;
        }
        if (cur.keys != prev.keys || cur.mods != prev.mods || cur.stick != prev.stick || cur.trig != prev.trig ||
            cur.consol != prev.consol) {
            sally_rec_format((uint32_t)f, &cur, line, sizeof line);
            fputs(line, o);
            prev = cur;
        }
    }
    return fclose(o) == 0 ? 0 : -1;
}

void sp_key_branch_input(unsigned i, uint32_t seed, unsigned f, sp_frame_in *out)
{
    uint32_t s = seed + i * 7919u;
    unsigned other = rnd(&s) % SP_KEY_PRESSES;
    memset(out, 0, sizeof *out);
    if ((f >= 2u && f < 10u) || (f >= 42u && f < 48u))
        sp_key_press(i, &out->keys, &out->mods);
    else if (f >= 66u && f < 72u)
        sp_key_press(other, &out->keys, &out->mods);
    if (f >= 12u) {
        s += (f / 8u) * 104729u;
        (void)rnd(&s);
        out->in.stick[0] = dirs[rnd(&s) % 9u];
        out->in.trig[0] = (uint8_t)(rnd(&s) & 1u);
    }
}
