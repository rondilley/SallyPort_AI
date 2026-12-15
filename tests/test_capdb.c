/*
 * test_capdb.c - the capture database (tool/capdb.c, FR-48, v0.3 P3):
 * merge rules, a second merge of the same data, write and parse, file
 * save and load, damaged or cut-short files, the opcode sets of the
 * variants (FR-49, format version 2) and a version 1 file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capdb.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static const char *SHA = "1111111111111111111111111111111111111111111111111111111111111111";
static const char *OS = "2222222222222222222222222222222222222222222222222222222222222222";
static const char *OTHER = "3333333333333333333333333333333333333333333333333333333333333333";

static sp_capdb a, b, c, d;
static uint8_t buf[SP_CAPDB_MAX + 16], buf2[SP_CAPDB_MAX + 16];

static void sample(sp_capdb *x, unsigned base, uint8_t op, uint32_t count, uint32_t frame)
{
    unsigned i;
    sp_capdb_init(x, SHA, OS);
    for (i = 0; i < 300; i++) {
        unsigned ad = (base + i * 3u) & 0xFFFFu;
        x->flags[ad] = SP_CAP_SEEN | SP_CAP_CODEBYTE | (i % 5 == 0 ? SP_CAP_ENTERED : 0);
        x->opcode[ad] = op;
        x->exec_count[ad] = count + i;
        x->first_frame[ad] = frame + i;
        x->flags[(ad + 1u) & 0xFFFFu] |= SP_CAP_CODEBYTE;
        if (i % 7 == 0)
            x->indirect[ad] = 4;
    }
    x->flags[0xFFFF] |= SP_CAP_WRITTEN | SP_CAP_CODEBYTE;
}

/* The opcode sets of the SEEN addresses agree. */
static int same_sets(const sp_capdb *x, const sp_capdb *y)
{
    unsigned ad;
    for (ad = 0; ad < 65536u; ad++) {
        uint8_t sx[32], sy[32];
        if (!(x->flags[ad] & SP_CAP_SEEN))
            continue;
        sp_capdb_opset(x, ad, sx);
        sp_capdb_opset(y, ad, sy);
        if (memcmp(sx, sy, 32) != 0)
            return 0;
    }
    return 1;
}

static int same(const sp_capdb *x, const sp_capdb *y)
{
    return x->merges == y->merges && memcmp(x->flags, y->flags, sizeof x->flags) == 0 &&
           memcmp(x->opcode, y->opcode, sizeof x->opcode) == 0 && same_sets(x, y) &&
           memcmp(x->indirect, y->indirect, sizeof x->indirect) == 0 &&
           memcmp(x->exec_count, y->exec_count, sizeof x->exec_count) == 0 &&
           memcmp(x->first_frame, y->first_frame, sizeof x->first_frame) == 0;
}

static void test_sets_file(void);

static void test_merge(void)
{
    sample(&a, 0x3000, 0xA9, 10, 100);
    sp_capdb_init(&c, SHA, OS);
    sp_capdb_merge(&c, &a);
    sp_capdb_init(&d, SHA, OS);
    sp_capdb_merge(&d, &a);
    sp_capdb_merge(&d, &a);
    /* A second merge of the same run: the same data (only the count). */
    d.merges = c.merges;
    CHECK(same(&c, &d));
    CHECK(sp_capdb_seen(&c) == 300);
    /* Merge rules: larger count, smaller first frame, OR of flags. */
    sample(&b, 0x3000, 0xA9, 50, 7);
    sp_capdb_merge(&c, &b);
    CHECK(c.exec_count[0x3000] == 50 && c.first_frame[0x3000] == 7);
    CHECK((c.flags[0x3000] & SP_CAP_CONFLICT) == 0);
    /* A different opcode at a SEEN address gives a conflict. */
    sample(&b, 0x3000, 0x8D, 1, 1);
    sp_capdb_merge(&c, &b);
    CHECK((c.flags[0x3000] & SP_CAP_CONFLICT) != 0 && c.opcode[0x3000] == 0xA9);
    {
        uint8_t s[32];
        CHECK(sp_capdb_opset(&c, 0x3000, s) == 2 && (s[0xA9 >> 3] & (1u << (0xA9 & 7))) &&
              (s[0x8D >> 3] & (1u << (0x8D & 7))));
        /* A third opcode joins the set; the same opcode again does not. */
        sample(&b, 0x3000, 0x60, 1, 1);
        sp_capdb_merge(&c, &b);
        sp_capdb_merge(&c, &b);
        CHECK(sp_capdb_opset(&c, 0x3000, s) == 3);
        CHECK(sp_capdb_opset(&c, 0x3003, s) == 3);
        CHECK(sp_capdb_opset(&c, 0x3002, s) == 1); /* no capture there: only the record opcode */
        c.merges -= 2;
    }
    /* New addresses add. */
    sample(&b, 0x5000, 0xEA, 1, 1);
    sp_capdb_merge(&c, &b);
    CHECK(sp_capdb_seen(&c) == 600);
    CHECK(c.merges == 4);
    test_sets_file();
}

static void test_file_form(const char *dir)
{
    size_t n, i;
    const char *err = "";
    char path[1024];
    int accepted = 0;
    sample(&a, 0x2000, 0x20, 3, 9);
    a.merges = 5;
    n = sp_capdb_write(&a, buf, sizeof buf);
    CHECK(n > SP_CAPDB_HDR);
    CHECK(sp_capdb_write(&a, buf, SP_CAPDB_MAX - 1u) == 0);
    CHECK(sp_capdb_parse(&b, buf, n, SHA, OS, &err) == 0);
    CHECK(same(&a, &b));
    /* The same data gives the same bytes. */
    CHECK(sp_capdb_write(&b, buf2, sizeof buf2) == n && memcmp(buf, buf2, n) == 0);
    CHECK(sp_capdb_parse(&b, buf, n, OTHER, OS, &err) != 0);
    CHECK(sp_capdb_parse(&b, buf, n, SHA, OTHER, &err) != 0);
    for (i = 0; i < n; i++)
        if (sp_capdb_parse(&b, buf, i, SHA, OS, &err) == 0)
            accepted++;
    CHECK(accepted == 0);
    for (i = 0; i < n; i += 1 + i / 64) {
        memcpy(buf2, buf, n);
        buf2[i] ^= 0x04u;
        if (sp_capdb_parse(&b, buf2, n, SHA, OS, &err) == 0)
            accepted++;
    }
    CHECK(accepted == 0);
    memcpy(buf2, buf, n);
    buf2[n] = 0;
    CHECK(sp_capdb_parse(&b, buf2, n + 1u, SHA, OS, &err) != 0);

    /* Save and load. */
    snprintf(path, sizeof path, "%s/test_capdb.db", dir);
    remove(path);
    CHECK(sp_capdb_load(&b, path, SHA, OS, &err) == 1 && sp_capdb_seen(&b) == 0);
    CHECK(sp_capdb_save(&a, path) == 0);
    CHECK(sp_capdb_load(&b, path, SHA, OS, &err) == 0 && same(&a, &b));
    /* A cut-short file gives a clean error and an empty database. */
    {
        FILE *f = fopen(path, "wb");
        CHECK(f != NULL);
        if (f != NULL) {
            fwrite(buf, 1, n / 2u, f);
            fclose(f);
        }
        err = "";
        CHECK(sp_capdb_load(&b, path, SHA, OS, &err) == -1 && err[0] != 0 && sp_capdb_seen(&b) == 0);
        printf("cut-short file: %s\n", err);
    }
    remove(path);
}

/* Version 2 keeps the opcode sets. A version 1 file (before v0.4) loads
 * with one opcode for each address. A bad set is refused. */
static void test_sets_file(void)
{
    size_t n, n1;
    const char *err = "";
    uint8_t s[32];
    static sp_capdb x;
    n = sp_capdb_write(&c, buf, sizeof buf); /* c has sets from test_merge */
    CHECK(sp_capdb_parse(&x, buf, n, SHA, OS, &err) == 0);
    CHECK(same(&c, &x));
    CHECK(sp_capdb_opset(&x, 0x3000, s) == 3);
    /* The version 1 form of the same records: no set section. */
    {
        uint32_t count = (uint32_t)buf[144] | ((uint32_t)buf[145] << 8) | ((uint32_t)buf[146] << 16) |
                         ((uint32_t)buf[147] << 24);
        uint64_t h = 0xcbf29ce484222325ull;
        size_t i;
        n1 = SP_CAPDB_HDR + (size_t)count * SP_CAPDB_REC;
        memcpy(buf2, buf, n1);
        buf2[8] = 1;
        for (i = 0; i < n1; i++) {
            h ^= buf2[i];
            h *= 0x100000001b3ull;
        }
        for (i = 0; i < 8; i++)
            buf2[n1 + i] = (uint8_t)(h >> (8u * i));
        CHECK(sp_capdb_parse(&x, buf2, n1 + 8u, SHA, OS, &err) == 0);
        CHECK((x.flags[0x3000] & SP_CAP_CONFLICT) != 0 && sp_capdb_opset(&x, 0x3000, s) == 1);
    }
    /* A set without the record opcode, with a correct check value. */
    {
        size_t at = n - 8u - SP_CAPDB_SET, i;
        uint64_t h = 0xcbf29ce484222325ull;
        uint8_t op = c.opcode[buf[at] | (buf[at + 1] << 8)];
        memcpy(buf2, buf, n);
        buf2[at + 2 + (op >> 3)] &= (uint8_t)~(1u << (op & 7u));
        buf2[at + 2 + 31] |= 0x80u; /* keep a minimum of 2 opcodes */
        for (i = 0; i < n - 8u; i++) {
            h ^= buf2[i];
            h *= 0x100000001b3ull;
        }
        for (i = 0; i < 8; i++)
            buf2[n - 8u + i] = (uint8_t)(h >> (8u * i));
        err = "";
        CHECK(sp_capdb_parse(&x, buf2, n, SHA, OS, &err) == -1 && err[0] != 0 && sp_capdb_seen(&x) == 0);
    }
}

int main(int argc, char **argv)
{
    test_merge();
    test_file_form(argc > 1 ? argv[1] : ".");
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("all capture database tests passed\n");
    return 0;
}
