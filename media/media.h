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
    SALLY_MEDIA_EREPORT,   /* missed-code report: bad magic, version, length, field or check value */
    SALLY_MEDIA_EATR       /* ATR: bad header, more than 65535 sectors, or a sector size not supported */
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

/* CART types (the CART file format of atari800 and Altirra). v0.5 adds
 * the XEGS types of FR-12: 12, 13, 14 (32K, 64K, 128K) and the switchable
 * XEGS types 33, 34, 35 (the same sizes). An XEGS image needs a CART
 * header: a raw dump of 32K or more does not tell the type. */
enum {
    SALLY_CART_STD8 = 1,
    SALLY_CART_STD16 = 2,
    SALLY_CART_XEGS32 = 12,
    SALLY_CART_XEGS64 = 13,
    SALLY_CART_XEGS128 = 14,
    SALLY_CART_SWXEGS32 = 33,
    SALLY_CART_SWXEGS64 = 34,
    SALLY_CART_SWXEGS128 = 35
};

#define SALLY_CART_MAX_LEN 131072u

/* The data length of a supported CART type, or 0 if not supported. */
size_t sally_cart_type_len(unsigned type);

typedef struct sally_cart {
    uint8_t data[SALLY_CART_MAX_LEN];
    size_t len;          /* the data length of the type */
    unsigned type;       /* a SALLY_CART_ type */
    int had_header;      /* 1: a CART file, 0: a raw dump */
} sally_cart;

/* Parses a cartridge image in memory. n is checked against
 * SALLY_QUOTA_CART first. On an error, out is not changed. */
sally_media_err sally_cart_parse(const uint8_t *img, size_t n, sally_cart *out);

/* ATR disk image (media/atr.c). data points into the parsed image. */
typedef struct sally_atr {
    const uint8_t *data;
    size_t data_len;       /* the file length after the header */
    unsigned sector_size;  /* 128 or 256 */
    unsigned sectors;      /* 1 to 65535 */
    unsigned image_boot;   /* boot sectors kept as 128-byte slots in the file (3, or 0 with 256-byte slots) */
    unsigned boot;         /* sectors with 128 bytes of data (the boot sectors, 3) */
    int packed;            /* 256-byte slots, but the 3 boot sectors back to back */
} sally_atr;

/* Parses an ATR image in memory. n is checked against SALLY_QUOTA_ATR
 * first. On an error, out is not changed. */
sally_media_err sally_atr_parse(const uint8_t *img, size_t n, sally_atr *out);

/* Copies sector s (1 to a->sectors) into buf (256 bytes or more), with
 * zeros after the end of the file. *len gets 128 or 256. Returns 0, or -1
 * if s is not on the disk. */
int sally_atr_read(const sally_atr *a, unsigned s, uint8_t *buf, unsigned *len);

/* Reads a whole file into buf (cap bytes). The size is checked against
 * quota before the read. *len gets the number of bytes. */
sally_media_err sally_media_read_file(const char *path, uint8_t *buf, size_t cap, size_t quota, size_t *len);

/* A short English text for an error code. */
const char *sally_media_error(sally_media_err e);

#endif
