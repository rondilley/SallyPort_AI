/*
 * xex.c - format detection (FR-02) and the XEX parser (FR-11, SR-01).
 *
 * XEX is the Atari DOS 2 binary load file: $FF $FF, then segments. Each
 * segment has an optional $FF $FF, the start address and the end address
 * (little-endian, the end is included), then end - start + 1 data bytes.
 * Reference: Atari DOS 2.0S Reference Manual, "Binary file format".
 */
#include "media.h"

#include <string.h>

sally_media_format sally_media_detect(const uint8_t *img, size_t n)
{
    if (img == NULL || n == 0)
        return SALLY_FMT_UNKNOWN;
    if (n >= 4 && memcmp(img, "CART", 4) == 0)
        return SALLY_FMT_CART;
    if (n >= 2 && img[0] == 0x96 && img[1] == 0x02)
        return SALLY_FMT_ATR;
    if (n >= 4 && memcmp(img, "FUJI", 4) == 0)
        return SALLY_FMT_CAS;
    if (n >= 2 && img[0] == 0xFF && img[1] == 0xFF)
        return SALLY_FMT_XEX;
    if (n == 8192 || n == 16384)
        return SALLY_FMT_RAW;
    return SALLY_FMT_UNKNOWN;
}

static unsigned le16(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

sally_media_err sally_xex_parse(const uint8_t *img, size_t n, sally_xex *out)
{
    size_t pos = 2;
    if (n > SALLY_QUOTA_XEX)
        return SALLY_MEDIA_EQUOTA;
    if (img == NULL || out == NULL)
        return SALLY_MEDIA_EARG;
    if (n == 0)
        return SALLY_MEDIA_EEMPTY;
    out->nseg = 0;
    out->trailing = 0;
    if (n < 2 || img[0] != 0xFF || img[1] != 0xFF)
        return SALLY_MEDIA_EXEX;
    while (pos < n) {
        unsigned start, end;
        size_t len;
        if (n - pos >= 2 && le16(img + pos) == 0xFFFFu) {
            pos += 2;
            continue;
        }
        if (n - pos < 4) {
            out->trailing = n - pos;
            break;
        }
        start = le16(img + pos);
        end = le16(img + pos + 2);
        pos += 4;
        if (end < start)
            return SALLY_MEDIA_EXEX;
        len = (size_t)(end - start) + 1u;
        if (len > n - pos)
            return SALLY_MEDIA_EXEX;
        if (out->nseg == SALLY_XEX_MAX_SEGS)
            return SALLY_MEDIA_ESEGS;
        out->seg[out->nseg].start = (uint16_t)start;
        out->seg[out->nseg].end = (uint16_t)end;
        out->seg[out->nseg].offset = (uint32_t)pos;
        out->nseg++;
        pos += len;
    }
    return out->nseg ? SALLY_MEDIA_OK : SALLY_MEDIA_EXEX;
}
