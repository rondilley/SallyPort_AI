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

static uint8_t img[(1u << 20) + 64];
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

    /* A raw image that starts with "CAR" but not "CART" is raw data. */
    memset(img, 0xA5, 8192);
    memcpy(img, "CARX", 4);
    CHECK(sally_cart_parse(img, 8192, &cart) == SALLY_MEDIA_OK);
    CHECK(!cart.had_header && cart.len == 8192 && cart.data[0] == 'C');
}

static void test_invalid(void)
{
    size_t n;
    sally_cart before;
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
    n = make_cart(12, 32768, 0); /* XEGS: not at v0.1 */
    CHECK(sally_cart_parse(img, n, &cart) == SALLY_MEDIA_ETYPE);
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
            img[7] = (uint8_t)(next_rand() % 4u);
            break;
        }
        e = sally_cart_parse(img, n, &cart);
        if (e == SALLY_MEDIA_OK) {
            ok++;
            CHECK(cart.len == 8192 || cart.len == 16384);
            CHECK(cart.type == SALLY_CART_STD8 || cart.type == SALLY_CART_STD16);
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

int main(int argc, char **argv)
{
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
