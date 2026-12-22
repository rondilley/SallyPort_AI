/*
 * atr.c - ATR disk images (FR-02, FR-13a, invariant 6).
 *
 * The ATR file (the SIO2PC format of Nick Kennedy): a 16-byte header, then
 * the sector data.
 *   bytes 0-1   $96 $02 (the word $0296)
 *   bytes 2-3   the data length / 16, low word (little-endian)
 *   bytes 4-5   the sector size (128 or 256)
 *   byte  6     the data length / 16, high byte
 *   bytes 7-15  not used here
 * HWREF: Altirra HRM 10.1 "Boot sectors" and 10.3 "Double density": on a
 * disk of 256-byte sectors, sectors 1 to 3 are 128-byte boot sectors.
 *
 * Settings parity with the Altirra oracle (Altirra 4.40, src/ATIO/source/
 * diskimage.cpp, LoadATR): the layout comes from the file length, not
 * from the length in the header (some tools write a wrong length):
 *   - the data is the file after the header;
 *   - 256-byte sectors: if the low 4 bits of the header length word are 0,
 *     each boot sector has a full 256-byte slot (HRM 10.3 "Double density
 *     boot sector encoding"), else the 3 boot sectors are 3 x 128 bytes;
 *     a file with 256-byte slots, data in the second half of slot 1 and
 *     zeros in the half of slot 3 (the oracle reads these 128 bytes 16
 *     bytes after the slot starts) keeps the 3 boot sectors back to back;
 *   - a partial last sector counts, with zeros after the end of the file.
 * The parser does not copy the data: the result points into the image.
 */
#include "media.h"

#include <string.h>

/* A data byte, or 0 after the end of the data. */
static uint8_t byte_at(const uint8_t *d, size_t len, size_t i)
{
    return i < len ? d[i] : 0;
}

sally_media_err sally_atr_parse(const uint8_t *img, size_t n, sally_atr *out)
{
    size_t len, whole, part, count;
    unsigned ssize, ibc = 3, bc = 3, i;
    int packed = 0;
    const uint8_t *d;

    if (n > SALLY_QUOTA_ATR)
        return SALLY_MEDIA_EQUOTA;
    if (img == NULL || out == NULL)
        return SALLY_MEDIA_EARG;
    if (n == 0)
        return SALLY_MEDIA_EEMPTY;
    if (n < 16 || img[0] != 0x96u || img[1] != 0x02u)
        return SALLY_MEDIA_EATR;
    ssize = (unsigned)img[4] | ((unsigned)img[5] << 8);
    if (ssize != 128u && ssize != 256u)
        return SALLY_MEDIA_EATR;
    d = img + 16;
    len = n - 16u;
    if (ssize == 256u && (img[2] & 0x0Fu) == 0) {
        int slot2_empty = 1, slot5_empty = 1;
        ibc = 0;
        for (i = 0; i < 128u; i++) {
            if (byte_at(d, len, 16u + 128u + i))
                slot2_empty = 0;
            if (byte_at(d, len, 16u + 512u + i))
                slot5_empty = 0;
        }
        packed = !slot2_empty && slot5_empty;
    }
    if (len < 128u * ibc) {
        ibc = (unsigned)(len >> 7);
        if (bc > ibc)
            bc = ibc;
    }
    whole = (len - 128u * ibc) / ssize;
    part = (len - 128u * ibc) % ssize;
    count = whole + ibc + (part ? 1u : 0u);
    if (count == 0)
        return SALLY_MEDIA_EEMPTY;
    if (count > 65535u)
        return SALLY_MEDIA_EATR;
    out->data = d;
    out->data_len = len;
    out->sector_size = ssize;
    out->sectors = (unsigned)count;
    out->image_boot = ibc;
    out->boot = bc;
    out->packed = packed;
    return SALLY_MEDIA_OK;
}

int sally_atr_read(const sally_atr *a, unsigned s, uint8_t *buf, unsigned *len)
{
    size_t off, i;
    unsigned l, k;
    if (a == NULL || s == 0 || s > a->sectors)
        return -1;
    i = s - 1u;
    if (a->packed && i < 3u)
        off = 128u * i;
    else
        off = i < a->image_boot ? 128u * i : 128u * (size_t)a->image_boot + (size_t)a->sector_size * (i - a->image_boot);
    l = i < a->boot ? 128u : a->sector_size;
    for (k = 0; k < l; k++)
        buf[k] = off + k < a->data_len ? a->data[off + k] : 0;
    *len = l;
    return 0;
}
