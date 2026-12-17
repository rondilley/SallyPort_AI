/*
 * test_keys.c - keyboard use and the key presses of the capture (tool/keys.c,
 * FR-59): each kind of keyboard read, the reads that are not keyboard use,
 * the instruction search, the list of presses, the recording and the
 * branch input. argv[1]: a folder for a temporary file.
 */
#include <stdio.h>
#include <string.h>

#include "keys.h"
#include "media.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static sp_keyuse u;

static void start(uint64_t keys, uint8_t mods)
{
    sp_frame_in in;
    memset(&u, 0, sizeof u);
    memset(&in, 0, sizeof in);
    in.keys = keys;
    in.mods = mods;
    sp_keyuse_run(&u);
    sp_keyuse_input(&u, &in);
}

/* One step with one data cycle after an opcode fetch. */
static void step(uint16_t pc, uint16_t addr, uint8_t v, uint8_t write, int os)
{
    sally_bus_cycle t[2];
    memset(t, 0, sizeof t);
    t[0].addr = pc;
    t[1].addr = addr;
    t[1].value = v;
    t[1].write = write;
    sp_keyuse_step(&u, t, 2, pc, os);
}

static void test_detect(void)
{
    sally_bus_cycle t[2];
    char text[100];
    start(0, 0);
    step(0xA000, 0xD209, 0x21, 0, 0);
    CHECK(u.kinds == 0); /* no key was pressed */
    start(2, 0);
    step(0xF000, 0xD209, 0x21, 0, 1);
    CHECK(u.kinds == 0); /* the OS */
    step(0xA000, 0xD219, 0x21, 0, 0); /* a mirror address */
    CHECK(u.kinds == 1u << SP_KU_KBCODE && u.pc[SP_KU_KBCODE] == 0xA000);
    step(0xA100, 0xD209, 0x21, 0, 0);
    CHECK(u.pc[SP_KU_KBCODE] == 0xA000);
    sp_keyuse_text(&u, text, sizeof text);
    CHECK(strcmp(text, "KBCODE at $A000") == 0);
    /* STA $D200,X reads the address first, then writes. */
    start(2, 0);
    memset(t, 0, sizeof t);
    t[0].addr = t[1].addr = 0xD209;
    t[1].write = 1;
    sp_keyuse_step(&u, t, 2, 0xA000, 0);
    CHECK(u.kinds == 0);
    /* SKSTAT counts only while a key is down. */
    step(0xA000, 0xD20F, 0xFF, 0, 0);
    CHECK(u.kinds == 0);
    step(0xA000, 0xD20F, 0xFB, 0, 0);
    CHECK(u.kinds == 1u << SP_KU_SKSTAT);
}

static void test_os_vars(void)
{
    start(2, 0);
    step(0xA000, 0x02FC, 0x01, 0, 0);
    CHECK(u.kinds == 0); /* no value from the OS */
    step(0xF000, 0x02FC, 0x01, 1, 1);
    step(0xA000, 0x02FC, 0x01, 0, 0);
    CHECK(u.kinds == 1u << SP_KU_CH);
    start(2, 0);
    step(0xF000, 0x02FC, 0x01, 1, 1);
    step(0xF100, 0x02FC, 0xFF, 1, 1); /* the OS reset */
    CHECK(u.kinds == 0);
    step(0xF000, 0x02FC, 0x01, 1, 1);
    step(0xF200, 0x02FC, 0x01, 0, 1); /* the K: handler */
    step(0xF203, 0x02FC, 0xFF, 1, 1);
    CHECK(u.kinds == 1u << SP_KU_KDEV);
    /* $11 as an ordinary variable of the game. */
    start(0, SP_MOD_BREAK);
    step(0xF000, 0x0011, 0x00, 1, 1);
    step(0xA000, 0x0011, 0x00, 1, 0);
    step(0xA000, 0x0011, 0x00, 0, 0);
    CHECK(u.kinds == 0);
    step(0xF000, 0x0011, 0x00, 1, 1);
    step(0xA000, 0x0011, 0x00, 0, 0);
    CHECK(u.kinds == 1u << SP_KU_BREAK);
}

static void test_scan(void)
{
    static uint8_t mem[65536];
    uint8_t skip[256] = {0};
    uint16_t first = 0;
    CHECK(sp_keyuse_scan(mem, skip, &first) == 0);
    mem[0x4000] = 0xAD; /* LDA $D209 */
    mem[0x4001] = 0x09;
    mem[0x4002] = 0xD2;
    mem[0x5000] = 0x8D; /* STA $D209 */
    mem[0x5001] = 0x09;
    mem[0x5002] = 0xD2;
    mem[0x6000] = 0xAE; /* LDX $02FC */
    mem[0x6001] = 0xFC;
    mem[0x6002] = 0x02;
    CHECK(sp_keyuse_scan(mem, skip, &first) == 2 && first == 0x4000);
    skip[0x40] = 1;
    CHECK(sp_keyuse_scan(mem, skip, &first) == 1 && first == 0x6000);
}

static sally_rec rec;

static void test_presses(const char *dir)
{
    static char buf[1u << 20];
    static uint8_t done[SP_KEY_PRESSES];
    char path[600];
    size_t n = 0;
    unsigned i, j, found = 0;
    uint64_t all = 0;
    for (i = 0; i < SP_KEY_PRESSES; i++) {
        uint64_t k;
        uint8_t md;
        sp_key_press(i, &k, &md);
        CHECK((k != 0 && (k & (k - 1u)) == 0) || (k == 0 && md == SP_MOD_BREAK));
        all |= k;
        for (j = 0; j < i; j++) {
            uint64_t k2;
            uint8_t md2;
            sp_key_press(j, &k2, &md2);
            CHECK(k != k2 || md != md2);
        }
    }
    for (i = 0, j = 0; i < 64u; i++)
        j += (unsigned)((all >> i) & 1u);
    CHECK(j == SP_KEY_CODES);

    /* One full pass of the recording has each press. */
    snprintf(path, sizeof path, "%s/test_keys.rec", dir);
    CHECK(sp_keys_write_rec(path, 7, 1, 90u + 12u * SP_KEY_PRESSES) == 0);
    CHECK(sally_media_read_file(path, (uint8_t *)buf, sizeof buf, sizeof buf, &n) == SALLY_MEDIA_OK);
    CHECK(sally_rec_parse(buf, n, &rec, NULL) == SALLY_MEDIA_OK);
    for (i = 0; i < rec.n; i++)
        for (j = 0; j < SP_KEY_PRESSES; j++) {
            uint64_t k;
            uint8_t md;
            sp_key_press(j, &k, &md);
            if (rec.st[i].keys == k && rec.st[i].mods == md && !done[j]) {
                done[j] = 1;
                found++;
            }
        }
    CHECK(found == SP_KEY_PRESSES);
    remove(path);
}

static void test_branch(void)
{
    unsigned i, f;
    for (i = 0; i < SP_KEY_PRESSES; i++) {
        uint64_t k;
        uint8_t md;
        unsigned down = 0;
        sp_key_press(i, &k, &md);
        for (f = 0; f < SP_KEY_BRANCH_FRAMES; f++) {
            sp_frame_in a, b;
            sp_key_branch_input(i, 5, f, &a);
            sp_key_branch_input(i, 5, f, &b);
            CHECK(memcmp(&a, &b, sizeof a) == 0);
            if (f < 42u && a.keys == k && a.mods == md)
                down++;
        }
        CHECK(down == 8u);
    }
}

int main(int argc, char **argv)
{
    test_detect();
    test_os_vars();
    test_scan();
    test_presses(argc > 1 ? argv[1] : ".");
    test_branch();
    printf("keys: %d failures\n", failures);
    return failures != 0;
}
