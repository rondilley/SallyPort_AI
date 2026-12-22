/*
 * cart.c - cartridge images: the CART file and raw 8K and 16K dumps.
 * CART types: refer to media.h.
 *
 * CART file: bytes 0-3 "CART", bytes 4-7 the type (big-endian), bytes 8-11
 * the checksum (big-endian sum of the data bytes), bytes 12-15 not used,
 * then the data. The data length must be the length of the type.
 */
#include "media.h"

#include <string.h>

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

size_t sally_cart_type_len(unsigned type)
{
    switch (type) {
    case SALLY_CART_STD8:
        return 8192u;
    case SALLY_CART_STD16:
        return 16384u;
    case SALLY_CART_XEGS32:
    case SALLY_CART_SWXEGS32:
        return 32768u;
    case SALLY_CART_XEGS64:
    case SALLY_CART_SWXEGS64:
        return 65536u;
    case SALLY_CART_XEGS128:
    case SALLY_CART_SWXEGS128:
        return 131072u;
    default:
        return 0;
    }
}

sally_media_err sally_cart_parse(const uint8_t *img, size_t n, sally_cart *out)
{
    size_t i, len;
    unsigned type;
    const uint8_t *data;

    if (n > SALLY_QUOTA_CART)
        return SALLY_MEDIA_EQUOTA;
    if (img == NULL || out == NULL)
        return SALLY_MEDIA_EARG;
    if (n == 0)
        return SALLY_MEDIA_EEMPTY;

    if (n >= 4 && memcmp(img, "CART", 4) == 0) {
        uint32_t t, sum = 0;
        if (n < 16)
            return SALLY_MEDIA_EHEADER;
        t = be32(img + 4);
        len = t <= 0xFFFFu ? sally_cart_type_len((unsigned)t) : 0;
        if (len == 0)
            return SALLY_MEDIA_ETYPE;
        if (n - 16 != len)
            return SALLY_MEDIA_EHEADER;
        data = img + 16;
        for (i = 0; i < len; i++)
            sum += data[i];
        if (sum != be32(img + 8))
            return SALLY_MEDIA_ECHECKSUM;
        type = (unsigned)t;
        out->had_header = 1;
    } else {
        if (n == 8192)
            type = SALLY_CART_STD8;
        else if (n == 16384)
            type = SALLY_CART_STD16;
        else
            return SALLY_MEDIA_ESIZE;
        len = n;
        data = img;
        out->had_header = 0;
    }
    memcpy(out->data, data, len);
    out->len = len;
    out->type = type;
    return SALLY_MEDIA_OK;
}

const char *sally_media_error(sally_media_err e)
{
    switch (e) {
    case SALLY_MEDIA_OK:
        return "no error";
    case SALLY_MEDIA_EQUOTA:
        return "the image is larger than the size quota (SR-07)";
    case SALLY_MEDIA_EEMPTY:
        return "the image has no data";
    case SALLY_MEDIA_ESIZE:
        return "the image size is not 8192 or 16384 bytes (raw cartridge)";
    case SALLY_MEDIA_EHEADER:
        return "the CART header is too short, or the data length does not agree with the type";
    case SALLY_MEDIA_ETYPE:
        return "the CART type is not supported (standard 8K and 16K, XEGS types 12, 13, 14, 33, 34, 35)";
    case SALLY_MEDIA_ECHECKSUM:
        return "the CART checksum does not agree with the data";
    case SALLY_MEDIA_EOPEN:
        return "the file did not open";
    case SALLY_MEDIA_EREAD:
        return "the file read failed, or the file changed during the read";
    case SALLY_MEDIA_EARG:
        return "incorrect argument";
    case SALLY_MEDIA_EXEX:
        return "the XEX file is not correct: bad header, a segment end before its start, or a cut segment";
    case SALLY_MEDIA_ESEGS:
        return "the XEX file has too many segments";
    case SALLY_MEDIA_EREPORT:
        return "the file is not a correct SallyPort missed-code report";
    case SALLY_MEDIA_EATR:
        return "the ATR image is not correct: bad header, more than 65535 sectors, or a sector size that is not "
               "128 or 256";
    }
    return "unknown error";
}
