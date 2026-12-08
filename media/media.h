/*
 * media.h - SallyPort image parsers (SR-01, SR-07, ARCHITECTURE section 17).
 *
 * Images are untrusted input. Each parser checks the
 * image size against its quota before all other steps, checks each length
 * and offset, and rejects a malformed image with an error code. No string
 * from an image goes into a path, a compiler argument or generated code.
 *
 * v0.1 formats: the CART file (16-byte header) and raw 8K and 16K
 * cartridge dumps, for the standard 8K and 16K cartridges (CART types 1
 * and 2).
 */
#ifndef SALLY_MEDIA_H
#define SALLY_MEDIA_H

#include <stddef.h>
#include <stdint.h>

/* SR-07 quotas (ARCHITECTURE section 17). */
#define SALLY_QUOTA_CART ((size_t)1 << 20)
#define SALLY_QUOTA_XEX ((size_t)1 << 20)
#define SALLY_QUOTA_ATR ((size_t)16 << 20)
#define SALLY_QUOTA_CAS ((size_t)2 << 20)

typedef enum sally_media_err {
    SALLY_MEDIA_OK = 0,
    SALLY_MEDIA_EQUOTA,    /* image larger than the quota */
    SALLY_MEDIA_EEMPTY,    /* no data */
    SALLY_MEDIA_ESIZE,     /* size is not a supported cartridge size */
    SALLY_MEDIA_EHEADER,   /* CART header too short or data length wrong */
    SALLY_MEDIA_ETYPE,     /* CART type not supported at v0.1 */
    SALLY_MEDIA_ECHECKSUM, /* CART checksum does not agree with the data */
    SALLY_MEDIA_EOPEN,     /* the file did not open */
    SALLY_MEDIA_EREAD,     /* read error, or the file changed during the read */
    SALLY_MEDIA_EARG,      /* incorrect argument */
    SALLY_MEDIA_EXEX,      /* XEX: bad header, a segment end before its start, or a cut segment */
    SALLY_MEDIA_ESEGS,     /* XEX: more segments than SALLY_XEX_MAX_SEGS */
    SALLY_MEDIA_EREPORT    /* missed-code report: bad magic, version, length, field or check value */
} sally_media_err;

/* Image formats, detected from the content (FR-02). */
typedef enum sally_media_format {
    SALLY_FMT_UNKNOWN = 0,
    SALLY_FMT_CART, /* "CART" header */
    SALLY_FMT_ATR,  /* $96 $02 */
    SALLY_FMT_CAS,  /* "FUJI" chunk */
    SALLY_FMT_XEX,  /* $FF $FF */
    SALLY_FMT_RAW   /* raw cartridge dump (8K or 16K) */
} sally_media_format;

/* FR-02 sequence: CART header, ATR signature, CAS FUJI chunk, XEX header,
 * then the raw cartridge size. */
sally_media_format sally_media_detect(const uint8_t *img, size_t n);

/* XEX (Atari DOS binary load file). Each segment: an optional $FF $FF, the
 * start and end addresses (little-endian, end included), then the data. */
#define SALLY_XEX_MAX_SEGS 512u

typedef struct sally_xex_seg {
    uint16_t start, end; /* end included */
    uint32_t offset;     /* offset of the first data byte in the image */
} sally_xex_seg;

typedef struct sally_xex {
    sally_xex_seg seg[SALLY_XEX_MAX_SEGS];
    unsigned nseg;
    size_t trailing; /* 1 to 3 bytes after the last segment (not a full header) */
} sally_xex;

/* Parses an XEX image in memory. n is checked against SALLY_QUOTA_XEX
 * first. On an error, out is not complete. */
sally_media_err sally_xex_parse(const uint8_t *img, size_t n, sally_xex *out);

/* CART types (the CART file format of atari800 and Altirra). */
enum { SALLY_CART_STD8 = 1, SALLY_CART_STD16 = 2 };

typedef struct sally_cart {
    uint8_t data[16384];
    size_t len;          /* 8192 or 16384 */
    unsigned type;       /* SALLY_CART_STD8 or SALLY_CART_STD16 */
    int had_header;      /* 1: a CART file, 0: a raw dump */
} sally_cart;

/* Parses a cartridge image in memory. n is checked against
 * SALLY_QUOTA_CART first. On an error, out is not changed. */
sally_media_err sally_cart_parse(const uint8_t *img, size_t n, sally_cart *out);

/* Reads a whole file into buf (cap bytes). The size is checked against
 * quota before the read. *len gets the number of bytes. */
sally_media_err sally_media_read_file(const char *path, uint8_t *buf, size_t cap, size_t quota, size_t *len);

/* A short English text for an error code. */
const char *sally_media_error(sally_media_err e);

#endif
