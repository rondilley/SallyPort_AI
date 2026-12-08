/*
 * report.c - the missed-code report. Refer to report.h.
 */
#include "report.h"

#include <string.h>

#define MAGIC "SPMISS01"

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

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static void put64(uint8_t *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16);
}

static uint64_t get64(const uint8_t *p)
{
    return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}

static int is_sha(const char *s)
{
    unsigned i;
    for (i = 0; i < 64; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return 1;
}

size_t sally_report_size(size_t snap_len)
{
    if (snap_len > SALLY_QUOTA_REPORT - SALLY_REPORT_HDR - 8u)
        return 0;
    return SALLY_REPORT_HDR + snap_len + 8u;
}

size_t sally_report_write(const sally_report *r, uint8_t *buf, size_t cap)
{
    size_t len;
    if (r == NULL || buf == NULL || (r->snap == NULL && r->snap_len != 0))
        return 0;
    len = sally_report_size(r->snap_len);
    if (len == 0 || cap < len || !is_sha(r->sha256) || r->mode > 1u || r->xex_state > 3u || r->xex_run_set > 1u)
        return 0;
    memcpy(buf, MAGIC, 8);
    put32(buf + 8, SALLY_REPORT_VERSION);
    put32(buf + 12, SALLY_REPORT_HDR);
    memcpy(buf + 16, r->sha256, 64);
    put16(buf + 80, r->pc);
    buf[82] = r->bank;
    memcpy(buf + 83, r->code, 3);
    buf[86] = r->mode;
    buf[87] = r->xex_state;
    buf[88] = r->xex_run_set;
    buf[89] = 0;
    put32(buf + 90, r->xex_next);
    put64(buf + 94, r->frame);
    put32(buf + 102, (uint32_t)r->snap_len);
    if (r->snap_len)
        memcpy(buf + SALLY_REPORT_HDR, r->snap, r->snap_len);
    put64(buf + SALLY_REPORT_HDR + r->snap_len, fnv(buf, SALLY_REPORT_HDR + r->snap_len));
    return len;
}

sally_media_err sally_report_parse(const uint8_t *buf, size_t n, sally_report *out)
{
    size_t snap_len;
    if (buf == NULL || out == NULL)
        return SALLY_MEDIA_EARG;
    if (n > SALLY_QUOTA_REPORT)
        return SALLY_MEDIA_EQUOTA;
    if (n == 0)
        return SALLY_MEDIA_EEMPTY;
    if (n < SALLY_REPORT_HDR + 8u || memcmp(buf, MAGIC, 8) != 0)
        return SALLY_MEDIA_EREPORT;
    if (get32(buf + 8) != SALLY_REPORT_VERSION || get32(buf + 12) != SALLY_REPORT_HDR)
        return SALLY_MEDIA_EREPORT;
    snap_len = get32(buf + 102);
    if (snap_len != n - SALLY_REPORT_HDR - 8u)
        return SALLY_MEDIA_EREPORT;
    if (get64(buf + n - 8u) != fnv(buf, n - 8u))
        return SALLY_MEDIA_EREPORT;
    if (!is_sha((const char *)buf + 16) || buf[86] > 1u || buf[87] > 3u || buf[88] > 1u || buf[89] != 0)
        return SALLY_MEDIA_EREPORT;
    memset(out, 0, sizeof *out);
    memcpy(out->sha256, buf + 16, 64);
    out->sha256[64] = 0;
    out->pc = get16(buf + 80);
    out->bank = buf[82];
    memcpy(out->code, buf + 83, 3);
    out->mode = buf[86];
    out->xex_state = buf[87];
    out->xex_run_set = buf[88];
    out->xex_next = get32(buf + 90);
    out->frame = get64(buf + 94);
    out->snap = buf + SALLY_REPORT_HDR;
    out->snap_len = snap_len;
    return SALLY_MEDIA_OK;
}
