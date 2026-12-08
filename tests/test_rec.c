/*
 * test_rec.c - the input recording format (media/rec.c, DR-02, v0.3 P5):
 * lines with 4 and 7 fields, comments, CR characters, the state lookup,
 * the line writer, and lines that are not correct.
 */
#include <stdio.h>
#include <string.h>

#include "rec.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static sally_rec rec;

static int parse(const char *s, unsigned long *line)
{
    return sally_rec_parse(s, strlen(s), &rec, line) == SALLY_MEDIA_OK ? 0 : -1;
}

static void test_good(void)
{
    sally_rec_state st;
    unsigned long line = 0;
    const char *text = "# comment\r\n"
                       "0 0 0 0\n"
                       "  30 F 1 7   # four fields, then a comment\n"
                       "\n"
                       "40 a 0 1 1 8000000000000001 7\r\n"
                       "40 0 0 0 0 0 0\n"
                       "100 5 1 2 0 FFFFFFFFFFFFFFFF 2";
    CHECK(parse(text, &line) == 0);
    CHECK(rec.n == 5);
    sally_rec_at(&rec, 0, &st);
    CHECK(st.stick == 0 && st.trig == 0 && st.keys == 0);
    sally_rec_at(&rec, 35, &st);
    CHECK(st.stick == 15 && st.trig == 1 && st.consol == 7 && st.reset == 0 && st.keys == 0 && st.mods == 0);
    sally_rec_at(&rec, 40, &st);
    CHECK(st.stick == 0 && st.keys == 0); /* the last change at frame 40 */
    sally_rec_at(&rec, 99, &st);
    CHECK(st.stick == 0);
    sally_rec_at(&rec, 5000, &st);
    CHECK(st.stick == 5 && st.consol == 2 && st.keys == 0xFFFFFFFFFFFFFFFFull && st.mods == 2);
    /* A frame before the cursor. */
    sally_rec_at(&rec, 31, &st);
    CHECK(st.stick == 15);
    /* An empty recording gives all 0. */
    CHECK(parse("# only a comment\n", &line) == 0 && rec.n == 0);
    sally_rec_at(&rec, 10, &st);
    CHECK(st.stick == 0 && st.keys == 0);
}

static void test_format(void)
{
    sally_rec_state s, t;
    char buf[96];
    unsigned long line = 0;
    memset(&s, 0, sizeof s);
    s.stick = 9;
    s.trig = 1;
    s.consol = 4;
    s.reset = 1;
    s.keys = 0x0123456789ABCDEFull;
    s.mods = 5;
    CHECK(sally_rec_format(4000000000u, &s, buf, sizeof buf) > 0);
    CHECK(strcmp(buf, "4000000000 9 1 4 1 123456789ABCDEF 5\n") == 0);
    CHECK(parse(buf, &line) == 0 && rec.n == 1);
    sally_rec_at(&rec, 4000000000u, &t);
    CHECK(memcmp(&s, &t, sizeof s) == 0);
    CHECK(sally_rec_format(1, &s, buf, 8) == 0);
}

static void test_bad(void)
{
    static const char *bad[] = {
        "0 0 0\n",                      /* 3 fields */
        "0 0 0 0 0\n",                  /* 5 fields */
        "0 0 0 0 0 0 0 0\n",            /* 8 fields */
        "0 10 0 0\n",                   /* stick > F */
        "0 0 2 0\n",                    /* trig > 1 */
        "0 0 0 8\n",                    /* consol > 7 */
        "0 0 0 0 2 0 0\n",              /* reset > 1 */
        "0 0 0 0 0 10000000000000000 0\n", /* keys > 64 bits */
        "0 0 0 0 0 0 8\n",              /* mods > 7 */
        "4294967296 0 0 0\n",           /* frame > 32 bits */
        "10 0 0 0\n5 0 0 0\n",          /* frame order */
        "x 0 0 0\n",                    /* not a number */
        "0 0 0 0x\n",                   /* trailing character */
        "-1 0 0 0\n",                   /* sign */
        "0 0 0 0 0 0 0 junk\n",
    };
    unsigned i;
    unsigned long line = 0;
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        line = 0;
        if (parse(bad[i], &line) == 0) {
            printf("FAIL bad recording accepted: %s", bad[i]);
            failures++;
        }
        CHECK(rec.n == 0);
    }
    CHECK(parse("0 0 0 0\n1 0 0 0\n2 0 0 9\n", &line) != 0 && line == 3);
    CHECK(sally_rec_parse("0 0 0 0\n", SALLY_QUOTA_REC + 1u, &rec, &line) == SALLY_MEDIA_EQUOTA);
    CHECK(sally_rec_parse(NULL, 0, &rec, &line) == SALLY_MEDIA_EARG);
}

static char big[SALLY_QUOTA_REC];

static void test_limit(void)
{
    size_t pos = 0;
    unsigned i;
    unsigned long line = 0;
    for (i = 0; i <= SALLY_REC_MAX; i++)
        pos += (size_t)snprintf(big + pos, sizeof big - pos, "%u 0 0 0\n", i);
    CHECK(sally_rec_parse(big, pos, &rec, &line) != SALLY_MEDIA_OK && line == SALLY_REC_MAX + 1u);
    pos = 0;
    for (i = 0; i < SALLY_REC_MAX; i++)
        pos += (size_t)snprintf(big + pos, sizeof big - pos, "%u 0 0 0\n", i);
    CHECK(sally_rec_parse(big, pos, &rec, &line) == SALLY_MEDIA_OK && rec.n == SALLY_REC_MAX);
}

int main(void)
{
    test_good();
    test_format();
    test_bad();
    test_limit();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("all recording format tests passed\n");
    return 0;
}
