/*
 * test_capdb.c - the capture database (tool/capdb.c, FR-48, v0.3 P3):
 * merge rules, a second merge of the same data, write and parse, file
 * save and load, and damaged or cut-short files.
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

static int same(const sp_capdb *x, const sp_capdb *y)
{
    return x->merges == y->merges && memcmp(x->flags, y->flags, sizeof x->flags) == 0 &&
           memcmp(x->opcode, y->opcode, sizeof x->opcode) == 0 &&
           memcmp(x->indirect, y->indirect, sizeof x->indirect) == 0 &&
           memcmp(x->exec_count, y->exec_count, sizeof x->exec_count) == 0 &&
           memcmp(x->first_frame, y->first_frame, sizeof x->first_frame) == 0;
}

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
    /* New addresses add. */
    sample(&b, 0x5000, 0xEA, 1, 1);
    sp_capdb_merge(&c, &b);
    CHECK(sp_capdb_seen(&c) == 600);
    CHECK(c.merges == 4);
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
