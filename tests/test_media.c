/*
 * test_media.c - slice S7: cartridge parser (SR-01), size quotas (SR-07)
 * and a fuzz smoke test (TC-20 at v0.1). v0.2: format detection (FR-02)
 * and the XEX parser (FR-11), with a fuzz smoke test.
 *
 * All images in this test are made by the test. The optional corpus check
 * (argument 1: a folder) parses the 5 reference cartridges if the folder
 * has them. It prints file names only (ROM hygiene).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static uint8_t img[SALLY_QUOTA_ATR + 64]; /* the largest quota (ATR) */
static sally_cart cart;

/* Deterministic generator for the fuzz test (no host random source). */
static uint32_t rng = 0x12345678u;
static uint32_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static size_t make_cart(uint32_t type, size_t len, int bad_sum)
{
    size_t i;
    uint32_t sum = 0;
    memcpy(img, "CART", 4);
    img[4] = (uint8_t)(type >> 24);
    img[5] = (uint8_t)(type >> 16);
    img[6] = (uint8_t)(type >> 8);
    img[7] = (uint8_t)type;
    memset(img + 12, 0, 4);
    for (i = 0; i < len; i++) {
        img[16 + i] = (uint8_t)(i * 7u + 3u);
        sum += img[16 + i];
    }
    if (bad_sum)
        sum++;
    img[8] = (uint8_t)(sum >> 24);
    img[9] = (uint8_t)(sum >> 16);
    img[10] = (uint8_t)(sum >> 8);
    img[11] = (uint8_t)sum;
    return 16 + len;
}

static void test_valid(void)
{
    size_t n;
    memset(img, 0xA5, 8192);
    CHECK(sally_cart_parse(img, 8192, &cart) == SALLY_MEDIA_OK);
    CHECK(cart.len == 8192 && cart.type == SALLY_CART_STD8 && !cart.had_header);
    CHECK(cart.data[100] == 0xA5);

    CHECK(sally_cart_parse(img, 16384, &cart) == SALLY_MEDIA_OK);
    CHECK(cart.len == 16384 && cart.type == SALLY_CART_STD16);

    n = make_cart(1, 8192, 0);
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_OK);
    CHECK(cart.had_header && cart.type == 1 && cart.len == 8192 && cart.data[1] == 10);
    n = make_cart(2, 16384, 0);
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_OK);
    CHECK(cart.type == 2 && cart.len == 16384);

    /* v0.5: the XEGS types of FR-12. */
    {
        static const unsigned types[6] = {12, 13, 14, 33, 34, 35};
        static const size_t lens[6] = {32768, 65536, 131072, 32768, 65536, 131072};
        unsigned i;
        for (i = 0; i < 6; i++) {
            n = make_cart(types[i], lens[i], 0);
            CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_OK);
            CHECK(cart.type == types[i] && cart.len == lens[i] && cart.had_header);
            CHECK(cart.data[lens[i] - 1] == (uint8_t)((lens[i] - 1) * 7u + 3u));
            CHECK(sally_cart_type_len(types[i]) == lens[i]);
        }
        CHECK(sally_cart_type_len(0) == 0 && sally_cart_type_len(23) == 0 && sally_cart_type_len(67) == 0);
    }

    /* A raw image that starts with "CAR" but not "CART" is raw data. */
    memset(img, 0xA5, 8192);
    memcpy(img, "CARX", 4);
    CHECK(sally_cart_parse(img, 8192, &cart) == SALLY_MEDIA_OK);
    CHECK(!cart.had_header && cart.len == 8192 && cart.data[0] == 'C');
}

static void test_invalid(void)
{
    size_t n;
    static sally_cart before; /* 128 KB: not on the stack */
    memset(&cart, 0x5A, sizeof cart);
    before = cart;
    memset(img, 0xA5, 40000); /* no "CART" magic */

    CHECK(sally_cart_parse(img, 0, &cart) == SALLY_MEDIA_EEMPTY);
    {
        /* A short "CART" header in a buffer of exactly that size: the
         * parser must not read past it (the sanitizer build sees a read). */
        uint8_t *s = (uint8_t *)malloc(6);
        if (s != NULL) {
            memcpy(s, "CART\0\0", 6);
            CHECK(sally_cart_parse(s, 6, &cart) == SALLY_MEDIA_EHEADER);
            free(s);
        }
    }
    CHECK(sally_cart_parse(img, 8191, &cart) == SALLY_MEDIA_ESIZE);
    CHECK(sally_cart_parse(img, 8193, &cart) == SALLY_MEDIA_ESIZE);
    CHECK(sally_cart_parse(img, 32768, &cart) == SALLY_MEDIA_ESIZE);
    CHECK(sally_cart_parse(NULL, 10, &cart) == SALLY_MEDIA_EARG);
    CHECK(sally_cart_parse(img, 10, NULL) == SALLY_MEDIA_EARG);
    /* The quota is checked before all other steps, also the arguments. */
    CHECK(sally_cart_parse(NULL, SALLY_QUOTA_CART + 1, &cart) == SALLY_MEDIA_EQUOTA);
    CHECK(sally_cart_parse(img, SALLY_QUOTA_CART + 1, &cart) == SALLY_MEDIA_EQUOTA);

    n = make_cart(1, 8192, 0);
    CHECK(sally_cart_parse(img, 15, &cart) == SALLY_MEDIA_EHEADER);
    CHECK(sally_cart_parse(img, 4, &cart) == SALLY_MEDIA_EHEADER);
    CHECK(sally_cart_parse(img, n - 1, &cart) == SALLY_MEDIA_EHEADER);
    CHECK(sally_cart_parse(img, n + 1, &cart) == SALLY_MEDIA_EHEADER);
    n = make_cart(1, 8192, 1);
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_ECHECKSUM);
    n = make_cart(2, 8192, 0); /* type 2 with 8K of data */
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_EHEADER);
    n = make_cart(0, 8192, 0);
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_ETYPE);
    n = make_cart(23, 32768, 0); /* XEGS 256K: not in FR-12 */
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_ETYPE);
    n = make_cart(12, 65536, 0); /* XEGS 32K type with 64K of data */
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_EHEADER);
    n = make_cart(0x01000001u, 8192, 0);
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_ETYPE);
    CHECK(memcmp(&cart, &before, sizeof cart) == 0); /* no change on error */
    CHECK(strlen(sally_media_error(SALLY_MEDIA_ECHECKSUM)) > 0);
}

/* SR-01 smoke test: random data and mutations of good images. The parser
 * must return an error code or a correct result, and never read or write
 * outside the buffers (run the sanitizer build to see that). */
static void test_fuzz(void)
{
    unsigned iter, ok = 0;
    for (iter = 0; iter < 20000; iter++) {
        size_t n, k, i;
        sally_media_err e;
        switch (iter % 4) {
        case 0: /* random length and data */
            n = next_rand() % 20000u;
            for (i = 0; i < n; i++)
                img[i] = (uint8_t)next_rand();
            break;
        case 1: /* a good CART with random byte changes */
            n = make_cart((iter & 8) ? 2u : 1u, (iter & 8) ? 16384u : 8192u, 0);
            for (k = 0; k < 1 + next_rand() % 4u; k++)
                img[next_rand() % 16u] = (uint8_t)next_rand();
            break;
        case 2: /* a good CART cut or extended */
            n = make_cart(1, 8192, 0);
            n = (size_t)((long)n + (long)(next_rand() % 64u) - 32);
            break;
        default: /* a "CART" header with random fields */
            n = 16 + next_rand() % 20000u;
            for (i = 0; i < n; i++)
                img[i] = (uint8_t)next_rand();
            memcpy(img, "CART", 4);
            img[4] = img[5] = img[6] = 0;
            img[7] = (uint8_t)(next_rand() % 40u);
            break;
        }
        e = sally_cart_parse(img, n, &cart);
        if (e == SALLY_MEDIA_OK) {
            ok++;
            CHECK(cart.len == sally_cart_type_len(cart.type) && cart.len != 0);
        }
    }
    CHECK(ok > 0);
}

static void test_file(void)
{
    const char *path = "sally_media_test.bin";
    FILE *f;
    size_t len = 0;
    memset(img, 0x11, 8192);
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f == NULL)
        return;
    CHECK(fwrite(img, 1, 8192, f) == 8192);
    fclose(f);
    memset(img, 0, 8192);
    CHECK(sally_media_read_file(path, img, sizeof img, SALLY_QUOTA_CART, &len) == SALLY_MEDIA_OK);
    CHECK(len == 8192 && img[8191] == 0x11);
    CHECK(sally_media_read_file(path, img, sizeof img, 8191, &len) == SALLY_MEDIA_EQUOTA);
    CHECK(sally_media_read_file(path, img, 100, SALLY_QUOTA_CART, &len) == SALLY_MEDIA_EARG);
    remove(path);
    CHECK(sally_media_read_file(path, img, sizeof img, SALLY_QUOTA_CART, &len) == SALLY_MEDIA_EOPEN);
}

/* Optional: the 5 reference cartridges, from the local corpus. */
static void test_corpus(const char *dir)
{
    static const char *names[5] = {"Asteroids (1981)(Atari).bin", "Galaxian (1982)(Atari).bin",
                                   "Gridrunner (1983)(Human Engineered).bin", "Ant-Eater (1982)(Romox).bin",
                                   "Defender (1982)(Atari).bin"};
    char path[1024];
    unsigned i;
    for (i = 0; i < 5; i++) {
        size_t len = 0;
        sally_media_err e;
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        e = sally_media_read_file(path, img, sizeof img, SALLY_QUOTA_CART, &len);
        if (e == SALLY_MEDIA_EOPEN) {
            printf("SKIP corpus: %s not found\n", names[i]);
            continue;
        }
        CHECK(e == SALLY_MEDIA_OK);
        e = sally_cart_parse(img, len, &cart);
        printf("corpus: %s: %u bytes, %s\n", names[i], (unsigned)len, sally_media_error(e));
        CHECK(e == SALLY_MEDIA_OK);
    }
}

/* ---- XEX (FR-11) ---------------------------------------------------------- */

static sally_xex xex;

static size_t put_seg(size_t pos, unsigned start, unsigned end, int marker)
{
    unsigned a;
    if (marker) {
        img[pos++] = 0xFF;
        img[pos++] = 0xFF;
    }
    img[pos++] = (uint8_t)start;
    img[pos++] = (uint8_t)(start >> 8);
    img[pos++] = (uint8_t)end;
    img[pos++] = (uint8_t)(end >> 8);
    for (a = start; a <= end; a++)
        img[pos++] = (uint8_t)(a * 3u);
    return pos;
}

static void test_detect(void)
{
    static const uint8_t atr[2] = {0x96, 0x02}, xexh[2] = {0xFF, 0xFF};
    CHECK(sally_media_detect((const uint8_t *)"CART", 4) == SALLY_FMT_CART);
    CHECK(sally_media_detect(atr, 2) == SALLY_FMT_ATR);
    CHECK(sally_media_detect((const uint8_t *)"FUJI", 4) == SALLY_FMT_CAS);
    CHECK(sally_media_detect(xexh, 2) == SALLY_FMT_XEX);
    memset(img, 0, 8192);
    CHECK(sally_media_detect(img, 8192) == SALLY_FMT_RAW);
    CHECK(sally_media_detect(img, 16384) == SALLY_FMT_RAW);
    CHECK(sally_media_detect(img, 1000) == SALLY_FMT_UNKNOWN);
    CHECK(sally_media_detect(NULL, 4) == SALLY_FMT_UNKNOWN);
    /* A CART header comes before the raw size. */
    memcpy(img, "CART", 4);
    CHECK(sally_media_detect(img, 8192) == SALLY_FMT_CART);
}

static void test_xex_valid(void)
{
    size_t n = put_seg(0, 0x2000, 0x20FF, 1);
    n = put_seg(n, 0x02E2, 0x02E3, 1); /* with a $FF $FF marker */
    n = put_seg(n, 0x3000, 0x3000, 0); /* one byte, no marker */
    n = put_seg(n, 0x02E0, 0x02E1, 0);
    CHECK(sally_xex_parse(img, n, &xex) == SALLY_MEDIA_OK);
    CHECK(xex.nseg == 4);
    CHECK(xex.seg[0].start == 0x2000 && xex.seg[0].end == 0x20FF && xex.seg[0].offset == 6);
    CHECK(xex.seg[1].start == 0x02E2 && xex.seg[1].offset == 6 + 256 + 6);
    CHECK(xex.seg[2].start == 0x3000 && xex.seg[2].end == 0x3000);
    CHECK(xex.seg[3].start == 0x02E0);
    CHECK(xex.trailing == 0);
    /* 1 to 3 bytes after the last segment: accepted, and counted. */
    img[n] = 0x12;
    img[n + 1] = 0x34;
    CHECK(sally_xex_parse(img, n + 2, &xex) == SALLY_MEDIA_OK && xex.trailing == 2 && xex.nseg == 4);
    /* A $FF $FF marker at the end is not a segment. */
    img[n] = 0xFF;
    img[n + 1] = 0xFF;
    CHECK(sally_xex_parse(img, n + 2, &xex) == SALLY_MEDIA_OK && xex.trailing == 0 && xex.nseg == 4);
}

static void test_xex_invalid(void)
{
    size_t n = put_seg(0, 0x2000, 0x200F, 1);
    CHECK(sally_xex_parse(img, 0, &xex) == SALLY_MEDIA_EEMPTY);
    CHECK(sally_xex_parse(NULL, 4, &xex) == SALLY_MEDIA_EARG);
    CHECK(sally_xex_parse(img, SALLY_QUOTA_XEX + 1u, &xex) == SALLY_MEDIA_EQUOTA);
    /* Cut segment: the data is one byte short. */
    CHECK(sally_xex_parse(img, n - 1, &xex) == SALLY_MEDIA_EXEX);
    /* Header only. */
    CHECK(sally_xex_parse(img, 2, &xex) == SALLY_MEDIA_EXEX);
    /* End before start. */
    put_seg(0, 0x2000, 0x2000, 1);
    img[4] = 0xFF;
    img[5] = 0x1F;
    CHECK(sally_xex_parse(img, 7, &xex) == SALLY_MEDIA_EXEX);
    /* No $FF $FF header. */
    put_seg(0, 0x2000, 0x200F, 1);
    img[0] = 0x00;
    CHECK(sally_xex_parse(img, n, &xex) == SALLY_MEDIA_EXEX);
    /* Too many segments. */
    {
        size_t pos = 2;
        unsigned i;
        img[0] = img[1] = 0xFF;
        for (i = 0; i <= SALLY_XEX_MAX_SEGS; i++)
            pos = put_seg(pos, 0x4000, 0x4000, 0);
        CHECK(sally_xex_parse(img, pos, &xex) == SALLY_MEDIA_ESEGS);
    }
}

/* Random bytes after the header: the parser must give OK or an error, and
 * each segment it gives must be inside the image. */
static void test_xex_fuzz(void)
{
    unsigned iter;
    for (iter = 0; iter < 20000u; iter++) {
        size_t n = 2u + next_rand() % 600u, i;
        img[0] = img[1] = 0xFF;
        for (i = 2; i < n; i++)
            img[i] = (uint8_t)next_rand();
        /* Make short segments frequent. */
        if (n > 6 && (iter & 1u)) {
            img[3] = img[2] = (uint8_t)next_rand();
            img[5] = img[3];
            img[4] = (uint8_t)(img[2] + next_rand() % 8u);
        }
        if (sally_xex_parse(img, n, &xex) == SALLY_MEDIA_OK) {
            for (i = 0; i < xex.nseg; i++) {
                CHECK(xex.seg[i].end >= xex.seg[i].start);
                CHECK((size_t)xex.seg[i].offset + (size_t)(xex.seg[i].end - xex.seg[i].start) + 1u <= n);
            }
            CHECK(xex.trailing < 4);
        }
    }
}

/* v0.5: the ATR parser (FR-02, FR-13a). */
static size_t make_atr(unsigned ssize, size_t data_len, size_t file_extra)
{
    size_t i, par = data_len / 16u;
    memset(img, 0, 16);
    img[0] = 0x96;
    img[1] = 0x02;
    img[2] = (uint8_t)par;
    img[3] = (uint8_t)(par >> 8);
    img[4] = (uint8_t)ssize;
    img[5] = (uint8_t)(ssize >> 8);
    img[6] = (uint8_t)(par >> 16);
    for (i = 0; i < data_len + file_extra; i++)
        img[16 + i] = (uint8_t)(i / 128u);
    return 16u + data_len + file_extra;
}

static void test_atr(void)
{
    static sally_atr a, before;
    static uint8_t sec[256];
    size_t n;
    unsigned len = 0;

    /* Single density: 720 x 128. */
    n = make_atr(128, 720u * 128u, 0);
    CHECK(sally_media_detect(img, n) == SALLY_FMT_ATR);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK);
    CHECK(a.sectors == 720 && a.sector_size == 128 && a.data == img + 16 && a.image_boot == 3 && !a.packed);
    CHECK(sally_atr_read(&a, 1, sec, &len) == 0 && len == 128 && sec[0] == 0);
    CHECK(sally_atr_read(&a, 720, sec, &len) == 0 && len == 128 && sec[0] == (719u & 0xFFu));
    CHECK(sally_atr_read(&a, 0, sec, &len) != 0 && sally_atr_read(&a, 721, sec, &len) != 0);

    /* Double density, 3 x 128 boot sectors then 717 x 256 (HRM 10.1). */
    n = make_atr(256, 384u + 717u * 256u, 0);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK);
    CHECK(a.sectors == 720 && a.sector_size == 256 && a.image_boot == 3);
    CHECK(sally_atr_read(&a, 3, sec, &len) == 0 && len == 128 && sec[0] == 2);
    CHECK(sally_atr_read(&a, 4, sec, &len) == 0 && len == 256 && sec[0] == 3 && sec[255] == 4);
    CHECK(sally_atr_read(&a, 720, sec, &len) == 0 && len == 256 && sec[0] == (((384u + 716u * 256u) / 128u) & 0xFFu));

    /* Double density with full 256-byte boot slots: the low 4 bits of the
     * header length are 0 (HRM 10.3, the oracle rule). */
    n = make_atr(256, 720u * 256u, 0);
    CHECK((img[2] & 0x0F) == 0);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK);
    CHECK(a.sectors == 720 && a.image_boot == 0 && a.boot == 3 && !a.packed);
    CHECK(sally_atr_read(&a, 2, sec, &len) == 0 && len == 128 && sec[0] == 2);
    CHECK(sally_atr_read(&a, 4, sec, &len) == 0 && len == 256 && sec[0] == 6);

    /* The same with the 3 boot sectors back to back (packed). */
    memset(img + 16 + 512, 0, 256);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK && a.packed);
    CHECK(sally_atr_read(&a, 2, sec, &len) == 0 && len == 128 && sec[0] == 1);

    /* The header length is not used: a header that gives two times the
     * file length (a fault of some tools), and a partial last sector with
     * zeros after the end of the file. */
    n = make_atr(128, 4u * 128u, 0);
    img[2] = 0x40; /* 1024 bytes in the header, 512 in the file */
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK && a.sectors == 4 && a.data_len == 512);
    n = make_atr(128, 4u * 128u, 100);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK && a.sectors == 5 && a.data_len == 612);
    CHECK(sally_atr_read(&a, 5, sec, &len) == 0 && len == 128 && sec[0] == 4 && sec[99] == 4 && sec[100] == 0);

    /* Errors, and no change to the result. */
    memset(&a, 0x5A, sizeof a);
    before = a;
    n = make_atr(512, 64u * 512u, 0);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_EATR); /* sector size */
    n = make_atr(128, 0, 0);
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_EEMPTY);
    n = make_atr(128, 128, 0);
    img[0] = 0x97;
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_EATR);
    CHECK(sally_atr_parse(img, 15, &a) == SALLY_MEDIA_EATR);
    CHECK(sally_atr_parse(img, 0, &a) == SALLY_MEDIA_EEMPTY);
    CHECK(sally_atr_parse(NULL, 20, &a) == SALLY_MEDIA_EARG);
    CHECK(sally_atr_parse(img, SALLY_QUOTA_ATR + 1u, &a) == SALLY_MEDIA_EQUOTA);
    n = make_atr(128, 65536u * 128u, 0); /* 65536 sectors */
    CHECK(sally_atr_parse(img, n, &a) == SALLY_MEDIA_EATR);
    CHECK(memcmp(&a, &before, sizeof a) == 0);
    CHECK(strlen(sally_media_error(SALLY_MEDIA_EATR)) > 0);
}

/* SR-01 smoke test of the ATR parser: random headers and lengths. Each
 * sector that the parser gives must be inside the data. */
static void test_atr_fuzz(void)
{
    unsigned iter, ok = 0;
    for (iter = 0; iter < 20000; iter++) {
        sally_atr a;
        size_t n = 16u + next_rand() % 4000u, i;
        for (i = 0; i < n; i++)
            img[i] = (uint8_t)next_rand();
        img[0] = 0x96;
        img[1] = 0x02;
        if (iter & 1) {
            img[4] = (iter & 2) ? 0x80 : 0x00;
            img[5] = (iter & 2) ? 0x00 : 0x01;
            img[6] = 0;
            img[3] = (uint8_t)(next_rand() % 2u);
        }
        if (sally_atr_parse(img, n, &a) == SALLY_MEDIA_OK) {
            unsigned s, len = 0;
            uint8_t sec[256];
            ok++;
            CHECK(a.data_len == n - 16u && a.sectors > 0);
            for (s = 1; s <= a.sectors; s++)
                CHECK(sally_atr_read(&a, s, sec, &len) == 0 && (len == 128 || len == 256));
            CHECK(sally_atr_read(&a, a.sectors + 1u, sec, &len) != 0);
        }
    }
    CHECK(ok > 0);
}

int main(int argc, char **argv)
{
    test_atr();
    test_atr_fuzz();
    test_detect();
    test_xex_valid();
    test_xex_invalid();
    test_xex_fuzz();
    test_valid();
    test_invalid();
    test_fuzz();
    test_file();
    if (argc > 1)
        test_corpus(argv[1]);
    if (failures) {
        printf("test_media: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_media: all tests passed\n");
    return 0;
}
