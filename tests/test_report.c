/*
 * test_report.c - the missed-code report format (media/report.c, FR-47,
 * v0.3 P2): write and parse, each cut-short length, a changed byte at each
 * position, and bad fields with a correct check value.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "report.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static uint8_t snap[3000];
static uint8_t buf[4096], work[4096];

static uint64_t fnv(const uint8_t *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

/* Sets the check value again after a change, so that only the field check
 * can refuse the file. */
static void reseal(uint8_t *b, size_t n)
{
    uint64_t h = fnv(b, n - 8u);
    unsigned i;
    for (i = 0; i < 8; i++)
        b[n - 8u + i] = (uint8_t)(h >> (8u * i));
}

static void fill(sally_report *r)
{
    unsigned i;
    memset(r, 0, sizeof *r);
    for (i = 0; i < 64; i++)
        r->sha256[i] = "0123456789abcdef"[(i * 7u) & 15u];
    r->pc = 0xA3F0;
    r->code[0] = 0x20;
    r->code[1] = 0x34;
    r->code[2] = 0x12;
    r->mode = SALLY_REPORT_VERIFY;
    r->xex_state = 2;
    r->xex_run_set = 1;
    r->xex_next = 7;
    r->frame = 0x123456789ull;
    for (i = 0; i < sizeof snap; i++)
        snap[i] = (uint8_t)(i * 31u + 5u);
    r->snap = snap;
    r->snap_len = sizeof snap;
}

static void test_round_trip(void)
{
    sally_report r, q;
    size_t n;
    fill(&r);
    n = sally_report_write(&r, buf, sizeof buf);
    CHECK(n == sally_report_size(sizeof snap));
    CHECK(n == SALLY_REPORT_HDR + sizeof snap + 8u);
    CHECK(sally_report_write(&r, buf, n - 1u) == 0);
    CHECK(sally_report_parse(buf, n, &q) == SALLY_MEDIA_OK);
    CHECK(strcmp(q.sha256, r.sha256) == 0);
    CHECK(q.pc == r.pc && q.bank == 0 && memcmp(q.code, r.code, 3) == 0);
    CHECK(q.mode == r.mode && q.xex_state == 2 && q.xex_run_set == 1 && q.xex_next == 7);
    CHECK(q.frame == r.frame);
    CHECK(q.snap == buf + SALLY_REPORT_HDR && q.snap_len == sizeof snap);
    CHECK(memcmp(q.snap, snap, sizeof snap) == 0);
}

static void test_bad_writes(void)
{
    sally_report r;
    fill(&r);
    r.sha256[3] = 'G';
    CHECK(sally_report_write(&r, buf, sizeof buf) == 0);
    fill(&r);
    r.mode = 2;
    CHECK(sally_report_write(&r, buf, sizeof buf) == 0);
    fill(&r);
    r.xex_state = 4;
    CHECK(sally_report_write(&r, buf, sizeof buf) == 0);
    fill(&r);
    r.snap = NULL;
    CHECK(sally_report_write(&r, buf, sizeof buf) == 0);
    CHECK(sally_report_size(SALLY_QUOTA_REPORT) == 0);
}

static void test_bad_files(void)
{
    sally_report r, q;
    size_t n, i;
    int accepted = 0;
    fill(&r);
    n = sally_report_write(&r, buf, sizeof buf);
    for (i = 0; i < n; i++)
        if (sally_report_parse(buf, i, &q) == SALLY_MEDIA_OK)
            accepted++;
    CHECK(accepted == 0);
    CHECK(sally_report_parse(buf, 0, &q) == SALLY_MEDIA_EEMPTY);
    CHECK(sally_report_parse(NULL, n, &q) == SALLY_MEDIA_EARG);
    CHECK(sally_report_parse(buf, SALLY_QUOTA_REPORT + 1u, &q) == SALLY_MEDIA_EQUOTA);
    /* A changed bit at each position. */
    accepted = 0;
    for (i = 0; i < n; i++) {
        memcpy(work, buf, n);
        work[i] ^= 0x10u;
        if (sally_report_parse(work, n, &q) == SALLY_MEDIA_OK)
            accepted++;
    }
    CHECK(accepted == 0);
    /* One byte more. */
    memcpy(work, buf, n);
    work[n] = 0;
    CHECK(sally_report_parse(work, n + 1u, &q) == SALLY_MEDIA_EREPORT);

#define BAD(stmt)                                                              \
    do {                                                                       \
        memcpy(work, buf, n);                                                  \
        stmt;                                                                  \
        reseal(work, n);                                                       \
        CHECK(sally_report_parse(work, n, &q) == SALLY_MEDIA_EREPORT);         \
    } while (0)

    BAD(work[0] = 'X');
    BAD(work[8] = 2);
    BAD(work[12] = 105);
    BAD(work[16] = 'A');
    BAD(work[16 + 63] = ' ');
    BAD(work[86] = 2);
    BAD(work[87] = 4);
    BAD(work[88] = 2);
    BAD(work[89] = 1);
    BAD(work[102] = (uint8_t)(work[102] + 1u));
    BAD(work[105] = 0x80);
    /* The control: reseal with no change gives a good file. */
    memcpy(work, buf, n);
    reseal(work, n);
    CHECK(sally_report_parse(work, n, &q) == SALLY_MEDIA_OK);
}

int main(void)
{
    test_round_trip();
    test_bad_writes();
    test_bad_files();
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("all report tests passed\n");
    return 0;
}
