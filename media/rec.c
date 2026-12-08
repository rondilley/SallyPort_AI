/*
 * rec.c - the input recording format. Refer to rec.h.
 */
#include "rec.h"

#include <stdio.h>
#include <string.h>

/* Reads one field: decimal (base 10) or hexadecimal (base 16), with a
 * maximum. Returns 0, or -1 if there is no number or it is too large. */
static int field(const char **p, const char *end, unsigned base, uint64_t max, uint64_t *out)
{
    const char *s = *p;
    uint64_t v = 0;
    int digits = 0;
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    while (s < end) {
        unsigned d;
        char c = *s;
        if (c >= '0' && c <= '9')
            d = (unsigned)(c - '0');
        else if (base == 16 && c >= 'a' && c <= 'f')
            d = (unsigned)(c - 'a' + 10);
        else if (base == 16 && c >= 'A' && c <= 'F')
            d = (unsigned)(c - 'A' + 10);
        else
            break;
        if (v > max / base)
            return -1;
        v *= base;
        if (d > max - v)
            return -1;
        v += d;
        s++;
        if (++digits > 20)
            return -1;
    }
    if (digits == 0)
        return -1;
    *p = s;
    *out = v;
    return 0;
}

sally_media_err sally_rec_parse(const char *text, size_t n, sally_rec *r, unsigned long *line_out)
{
    size_t pos = 0;
    unsigned long line = 0;
    if (text == NULL || r == NULL)
        return SALLY_MEDIA_EARG;
    if (n > SALLY_QUOTA_REC)
        return SALLY_MEDIA_EQUOTA;
    r->n = 0;
    r->cursor = 0;
    while (pos < n) {
        const char *s = text + pos, *end;
        const char *nl = memchr(s, '\n', n - pos);
        const char *hash;
        uint64_t v[7] = {0, 0, 0, 0, 0, 0, 0};
        static const unsigned base[7] = {10, 16, 10, 16, 10, 16, 16};
        static const uint64_t max[7] = {0xFFFFFFFFull, 15, 1, 7, 1, 0xFFFFFFFFFFFFFFFFull, 7};
        unsigned k, got = 0;
        end = nl != NULL ? nl : text + n;
        pos = (size_t)(end - text) + (nl != NULL ? 1u : 0u);
        line++;
        hash = memchr(s, '#', (size_t)(end - s));
        if (hash != NULL)
            end = hash;
        while (end > s && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))
            end--;
        while (s < end && (*s == ' ' || *s == '\t'))
            s++;
        if (s == end)
            continue;
        for (k = 0; k < 7; k++) {
            const char *t = s;
            while (t < end && (*t == ' ' || *t == '\t'))
                t++;
            if (t == end)
                break;
            if (k > 0 && t == s)
                goto bad; /* no space between two fields */
            s = t;
            if (field(&s, end, base[k], max[k], &v[k]) != 0)
                goto bad;
            got++;
        }
        if (s != end || (got != 4 && got != 7))
            goto bad;
        if (r->n == SALLY_REC_MAX || (r->n > 0 && v[0] < r->frame[r->n - 1u]))
            goto bad;
        r->frame[r->n] = (uint32_t)v[0];
        r->st[r->n].stick = (uint8_t)v[1];
        r->st[r->n].trig = (uint8_t)v[2];
        r->st[r->n].consol = (uint8_t)v[3];
        r->st[r->n].reset = (uint8_t)v[4];
        r->st[r->n].keys = v[5];
        r->st[r->n].mods = (uint8_t)v[6];
        r->n++;
        continue;
    bad:
        if (line_out != NULL)
            *line_out = line;
        r->n = 0;
        return SALLY_MEDIA_EARG;
    }
    return SALLY_MEDIA_OK;
}

void sally_rec_at(sally_rec *r, uint32_t f, sally_rec_state *out)
{
    uint32_t i;
    memset(out, 0, sizeof *out);
    if (r == NULL || r->n == 0)
        return;
    i = r->cursor;
    if (i >= r->n || r->frame[i] > f)
        i = 0; /* a frame before the cursor: start again */
    while (i + 1u < r->n && r->frame[i + 1u] <= f)
        i++;
    r->cursor = i;
    if (r->frame[i] <= f)
        *out = r->st[i];
}

size_t sally_rec_format(uint32_t frame, const sally_rec_state *s, char *buf, size_t cap)
{
    int k = snprintf(buf, cap, "%lu %X %u %X %u %llX %X\n", (unsigned long)frame, (unsigned)(s->stick & 15u),
                     (unsigned)(s->trig != 0), (unsigned)(s->consol & 7u), (unsigned)(s->reset != 0),
                     (unsigned long long)s->keys, (unsigned)(s->mods & 7u));
    return (k < 0 || (size_t)k >= cap) ? 0 : (size_t)k;
}
