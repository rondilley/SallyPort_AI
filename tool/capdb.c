/*
 * capdb.c - the capture database. Refer to capdb.h.
 */
#include "capdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define MAGIC "SPCAPDB1"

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

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int is_sha(const char *s)
{
    unsigned i;
    for (i = 0; i < 64; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return 1;
}

void sp_capdb_init(sp_capdb *db, const char *sha256, const char *os_sha256)
{
    memset(db, 0, sizeof *db);
    memcpy(db->sha256, sha256, 64);
    memcpy(db->os_sha256, os_sha256, 64);
}

static unsigned popcount32(const uint8_t s[32])
{
    unsigned i, n = 0;
    for (i = 0; i < 32; i++) {
        unsigned v = s[i];
        while (v) {
            n += v & 1u;
            v >>= 1;
        }
    }
    return n;
}

unsigned sp_capdb_opset(const sp_capdb *db, unsigned a, uint8_t out[32])
{
    memcpy(out, db->opset[a & 0xFFFFu], 32);
    out[db->opcode[a & 0xFFFFu] >> 3] |= (uint8_t)(1u << (db->opcode[a & 0xFFFFu] & 7u));
    return popcount32(out);
}

void sp_capdb_merge(sp_capdb *dst, const sp_capdb *src)
{
    unsigned a, i;
    for (a = 0; a < 65536u; a++) {
        uint8_t f = src->flags[a];
        if (f == 0 && src->indirect[a] == 0)
            continue;
        if (f & SP_CAP_SEEN) {
            uint8_t s[32], d[32];
            sp_capdb_opset(src, a, s);
            if (!(dst->flags[a] & SP_CAP_SEEN)) {
                dst->opcode[a] = src->opcode[a];
                memset(d, 0, sizeof d);
            } else {
                sp_capdb_opset(dst, a, d);
            }
            for (i = 0; i < 32; i++)
                d[i] |= s[i];
            memcpy(dst->opset[a], d, 32);
            if (popcount32(d) > 1u)
                dst->flags[a] |= SP_CAP_CONFLICT;
        }
        dst->flags[a] |= f;
        dst->indirect[a] |= src->indirect[a];
        if (src->exec_count[a] > dst->exec_count[a])
            dst->exec_count[a] = src->exec_count[a];
        if (src->first_frame[a] != 0 && (dst->first_frame[a] == 0 || src->first_frame[a] < dst->first_frame[a]))
            dst->first_frame[a] = src->first_frame[a];
    }
    dst->merges++;
}

unsigned sp_capdb_seen(const sp_capdb *db)
{
    unsigned a, n = 0;
    for (a = 0; a < 65536u; a++)
        n += (db->flags[a] & SP_CAP_SEEN) != 0;
    return n;
}

static int has_data(const sp_capdb *db, unsigned a)
{
    return db->flags[a] != 0 || db->indirect[a] != 0 || db->exec_count[a] != 0 || db->first_frame[a] != 0;
}

size_t sp_capdb_write(const sp_capdb *db, uint8_t *buf, size_t cap)
{
    size_t pos = SP_CAPDB_HDR;
    uint32_t count = 0;
    unsigned a;
    if (cap < SP_CAPDB_MAX)
        return 0;
    memcpy(buf, MAGIC, 8);
    put32(buf + 8, SP_CAPDB_VERSION);
    memcpy(buf + 12, db->sha256, 64);
    memcpy(buf + 76, db->os_sha256, 64);
    put32(buf + 140, db->merges);
    for (a = 0; a < 65536u; a++) {
        uint8_t *r;
        if (!has_data(db, a))
            continue;
        r = buf + pos;
        r[0] = (uint8_t)a;
        r[1] = (uint8_t)(a >> 8);
        r[2] = db->flags[a];
        r[3] = db->opcode[a];
        r[4] = db->indirect[a];
        put32(r + 5, db->exec_count[a]);
        put32(r + 9, db->first_frame[a]);
        pos += SP_CAPDB_REC;
        count++;
    }
    put32(buf + 144, count);
    {
        size_t cpos = pos;
        uint32_t sets = 0;
        pos += 4u;
        for (a = 0; a < 65536u; a++) {
            uint8_t s[32];
            if (!(db->flags[a] & SP_CAP_SEEN) || !(db->flags[a] & SP_CAP_CONFLICT) || sp_capdb_opset(db, a, s) < 2u)
                continue;
            buf[pos] = (uint8_t)a;
            buf[pos + 1] = (uint8_t)(a >> 8);
            memcpy(buf + pos + 2, s, 32);
            pos += SP_CAPDB_SET;
            sets++;
        }
        put32(buf + cpos, sets);
    }
    {
        uint64_t h = fnv(buf, pos);
        unsigned i;
        for (i = 0; i < 8; i++)
            buf[pos + i] = (uint8_t)(h >> (8u * i));
    }
    return pos + 8u;
}

static int fail(const char **err, const char *text)
{
    if (err != NULL)
        *err = text;
    return -1;
}

int sp_capdb_parse(sp_capdb *db, const uint8_t *buf, size_t n, const char *sha256, const char *os_sha256,
                   const char **err)
{
    uint32_t count, i, version, sets = 0;
    size_t sets_at = 0;
    uint64_t h = 0;
    long prev = -1;
    if (buf == NULL || n < SP_CAPDB_HDR + 8u || n > SP_CAPDB_MAX || memcmp(buf, MAGIC, 8) != 0)
        return fail(err, "the file is not a SallyPort capture database, or it is cut short");
    version = get32(buf + 8);
    if (version != 1u && version != SP_CAPDB_VERSION)
        return fail(err, "the capture database version is not supported");
    count = get32(buf + 144);
    if (count > 65536u)
        return fail(err, "the capture database length is not correct");
    if (version == 1u) {
        if (n != SP_CAPDB_HDR + (size_t)count * SP_CAPDB_REC + 8u)
            return fail(err, "the capture database length is not correct");
    } else {
        sets_at = SP_CAPDB_HDR + (size_t)count * SP_CAPDB_REC;
        if (n < sets_at + 4u + 8u)
            return fail(err, "the capture database length is not correct");
        sets = get32(buf + sets_at);
        if (sets > 65536u || n != sets_at + 4u + (size_t)sets * SP_CAPDB_SET + 8u)
            return fail(err, "the capture database length is not correct");
    }
    for (i = 0; i < 8; i++)
        h |= (uint64_t)buf[n - 8u + i] << (8u * i);
    if (h != fnv(buf, n - 8u))
        return fail(err, "the capture database is damaged (check value)");
    if (!is_sha((const char *)buf + 12) || !is_sha((const char *)buf + 76))
        return fail(err, "the capture database header is not correct");
    if (memcmp(buf + 12, sha256, 64) != 0)
        return fail(err, "the capture database is for a different image");
    if (memcmp(buf + 76, os_sha256, 64) != 0)
        return fail(err, "the capture database was made with a different OS image");
    for (i = 0; i < count; i++) {
        const uint8_t *r = buf + SP_CAPDB_HDR + (size_t)i * SP_CAPDB_REC;
        long a = (long)(r[0] | (r[1] << 8));
        if (a <= prev || (r[2] & ~SP_CAP_ALL) != 0 || (r[4] & ~SP_CAP_IND_ALL) != 0 ||
            ((r[2] & SP_CAP_SEEN) == 0 && (r[2] & SP_CAP_CONFLICT) != 0))
            return fail(err, "the capture database has a record that is not correct");
        prev = a;
    }
    sp_capdb_init(db, sha256, os_sha256);
    db->merges = get32(buf + 140);
    /* The records first: the check of a set needs the flags and the opcode. */
    for (i = 0; i < count; i++) {
        const uint8_t *r = buf + SP_CAPDB_HDR + (size_t)i * SP_CAPDB_REC;
        unsigned a = (unsigned)(r[0] | (r[1] << 8));
        db->flags[a] = r[2];
        db->opcode[a] = r[3];
        db->indirect[a] = r[4];
        db->exec_count[a] = get32(r + 5);
        db->first_frame[a] = get32(r + 9);
    }
    prev = -1;
    for (i = 0; i < sets; i++) {
        const uint8_t *r = buf + sets_at + 4u + (size_t)i * SP_CAPDB_SET;
        long a = (long)(r[0] | (r[1] << 8));
        uint8_t op = db->opcode[a];
        if (a <= prev || (db->flags[a] & (SP_CAP_SEEN | SP_CAP_CONFLICT)) != (SP_CAP_SEEN | SP_CAP_CONFLICT) ||
            popcount32(r + 2) < 2u || !((r[2 + (op >> 3)] >> (op & 7u)) & 1u)) {
            sp_capdb_init(db, sha256, os_sha256);
            return fail(err, "the capture database has an opcode set that is not correct");
        }
        memcpy(db->opset[a], r + 2, 32);
        prev = a;
    }
    return 0;
}

int sp_capdb_load(sp_capdb *db, const char *path, const char *sha256, const char *os_sha256, const char **err)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    size_t n;
    int rc;
    sp_capdb_init(db, sha256, os_sha256);
    if (f == NULL)
        return 1;
    buf = malloc(SP_CAPDB_MAX + 1u);
    if (buf == NULL) {
        fclose(f);
        return fail(err, "out of memory");
    }
    n = fread(buf, 1, SP_CAPDB_MAX + 1u, f);
    if (ferror(f)) {
        fclose(f);
        free(buf);
        return fail(err, "read error");
    }
    fclose(f);
    rc = sp_capdb_parse(db, buf, n, sha256, os_sha256, err);
    free(buf);
    if (rc != 0)
        sp_capdb_init(db, sha256, os_sha256);
    return rc;
}

int sp_capdb_save(const sp_capdb *db, const char *path)
{
    char tmp[4200];
    uint8_t *buf;
    size_t n;
    FILE *f;
    int ok;
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return -1;
    buf = malloc(SP_CAPDB_MAX);
    if (buf == NULL)
        return -1;
    n = sp_capdb_write(db, buf, SP_CAPDB_MAX);
    f = fopen(tmp, "wb");
    if (f == NULL) {
        free(buf);
        return -1;
    }
    ok = fwrite(buf, 1, n, f) == n;
    ok = (fclose(f) == 0) && ok;
    free(buf);
    if (!ok) {
        remove(tmp);
        return -1;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        remove(tmp);
        return -1;
    }
#else
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
#endif
    return 0;
}
