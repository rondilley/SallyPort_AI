/*
 * sp_rows.c - core side of the Altirra compare (harness only, no GPL code).
 * Runs the core with the interpreter and writes 240 FNV-1a 32-bit row
 * hashes for each frame over the TC-03 window (frame buffer columns
 * 24-359), in the same layout as the Altirra .sp_run command.
 *
 * Usage: sp_rows --os FILE (--cart FILE | --xex FILE | --atr FILE) --rec FILE
 *                --frames N --out FILE [--rnd-feed FILE] [--xl] [--xe] [--pal]
 *        sp_rows --xex FILE --seg-out FILE
 *
 * --xex: a XEX title, loaded by the loader trap of the ports
 * (runtime/sp_xex.c). --seg-out writes the segment table for the Altirra
 * hook (SP_XEX) and stops.
 *
 * --xl: the XL/XE 64K model (FR-25b) with a 16K XL OS image and no BASIC,
 * as Altirra /hardware:800xl /memsize:64K /nobasic.
 * --xe: the 130XE (FR-25c, v0.5), as Altirra /hardware:130xe
 * /memsize:128K. Implies --xl.
 * --pal: a PAL machine (FR-25c, v0.5), as Altirra /pal.
 * --atr: a disk title (v0.5, FR-13a): the OS boots from the disk through
 * the SIO service of the ports (runtime/sp_sio.c), as Altirra /disk with
 * /siopatch.
 * A CART file of an XEGS type (FR-12, v0.5) gets the XEGS banks.
 *
 * --rnd-feed: a RANDOM log from the Altirra oracle (lines "R <tick> <hex>").
 * Each RANDOM read of the core returns the next value from the log, so that
 * the compare does not depend on the POKEY polynomial counters. The other
 * POKEY registers stay in the core.
 *
 * Output: one text line "SPCORE1 <frames>", then the row hashes
 * (little-endian uint32).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sp_common.h"

#define COL_FIRST 24u
#define COL_LAST 359u
#define RANDOM_REG 0x0Au

static sally_machine m;
static sp_rec rec;
static sally_cart cart;
static sally_atr disk;
static sp_xex_img xi;
static uint8_t os[SALLY_OS_XL_LEN];
static int xl, xe, pal;
static sally_io_dev core_pokey;
static int hold_option;

static uint8_t *feed;
static size_t feed_n, feed_i, feed_short;

static uint8_t feed_read(void *ctx, sally_bus *b, uint16_t addr)
{
    uint8_t v = core_pokey.read(core_pokey.ctx, b, addr);
    (void)ctx;
    if ((addr & 0x0Fu) == RANDOM_REG) {
        if (feed_i < feed_n)
            v = feed[feed_i++];
        else
            feed_short++;
    }
    return v;
}

static void feed_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    (void)ctx;
    core_pokey.write(core_pokey.ctx, b, addr, value);
}

static int load_feed(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[128];
    size_t cap = 1u << 16;
    if (!f) {
        fprintf(stderr, "rnd-feed %s: cannot open\n", path);
        return 1;
    }
    feed = malloc(cap);
    if (!feed) {
        fclose(f);
        return 1;
    }
    while (fgets(line, sizeof line, f)) {
        unsigned long long t;
        unsigned v;
        if (line[0] != 'R' || sscanf(line + 1, "%llu %x", &t, &v) != 2 || v > 0xFFu)
            continue;
        if (feed_n == cap) {
            uint8_t *nf = realloc(feed, cap * 2);
            if (!nf) {
                fclose(f);
                return 1;
            }
            feed = nf;
            cap *= 2;
        }
        feed[feed_n++] = (uint8_t)v;
    }
    fclose(f);
    return 0;
}

/* Altirra 4.40 on XL hardware also releases the held OPTION key when a
 * port B write maps the self-test ROM (bit 7 = 0): by then the XL OS has read
 * OPTION (src/Altirra/source/simulator.cpp, UpdateBanking). The step after
 * the write is the same instruction boundary. */
static void rows_step(sally_cpu *c, sally_bus *b)
{
    sp_xex_step(c, b);
    if (hold_option && xl && !(b->portb & 0x80u)) {
        sally_gtia_set_console(&m.gtia, 2, 0);
        hold_option = 0;
    }
}

int main(int argc, char **argv)
{
    const char *os_path = NULL, *cart_path = NULL, *rec_path = NULL, *out_path = NULL, *feed_path = NULL;
    const char *xex_path = NULL, *seg_out = NULL, *atr_path = NULL;
    unsigned long frames = 0, f;
    FILE *o;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--os") && i + 1 < argc)
            os_path = argv[++i];
        else if (!strcmp(argv[i], "--cart") && i + 1 < argc)
            cart_path = argv[++i];
        else if (!strcmp(argv[i], "--rec") && i + 1 < argc)
            rec_path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc)
            out_path = argv[++i];
        else if (!strcmp(argv[i], "--rnd-feed") && i + 1 < argc)
            feed_path = argv[++i];
        else if (!strcmp(argv[i], "--xl"))
            xl = 1;
        else if (!strcmp(argv[i], "--xe"))
            xl = xe = 1;
        else if (!strcmp(argv[i], "--pal"))
            pal = 1;
        else if (!strcmp(argv[i], "--xex") && i + 1 < argc)
            xex_path = argv[++i];
        else if (!strcmp(argv[i], "--atr") && i + 1 < argc)
            atr_path = argv[++i];
        else if (!strcmp(argv[i], "--seg-out") && i + 1 < argc)
            seg_out = argv[++i];
        else {
            fprintf(stderr, "sp_rows: unknown argument %s\n", argv[i]);
            return 2;
        }
    }
    if (xex_path && seg_out) {
        if (sp_load_xex(xex_path, &xi) || sp_write_xex_table(&xi, seg_out)) {
            fprintf(stderr, "sp_rows: cannot write the segment table %s\n", seg_out);
            return 1;
        }
        return 0;
    }
    if (!os_path || (!!cart_path + !!xex_path + !!atr_path) != 1 || !rec_path || !out_path || frames == 0) {
        fprintf(stderr, "usage: sp_rows --os FILE (--cart FILE | --xex FILE | --atr FILE) --rec FILE --frames N --out FILE [--rnd-feed FILE] [--xl] [--xe] [--pal]\n"
                        "       sp_rows --xex FILE --seg-out FILE\n");
        return 2;
    }
    if (xl) {
        size_t n = 0;
        if (sally_media_read_file(os_path, os, SALLY_OS_XL_LEN, SALLY_OS_XL_LEN, &n) != SALLY_MEDIA_OK ||
            n != SALLY_OS_XL_LEN) {
            fprintf(stderr, "sp_rows: cannot read the XL OS image (16384 bytes): %s\n", os_path);
            return 1;
        }
    } else if (sp_load_os(os_path, os)) {
        return 1;
    }
    if ((cart_path ? sp_load_cart(cart_path, &cart) : atr_path ? sp_load_atr(atr_path, &disk) : sp_load_xex(xex_path, &xi)) ||
        sp_rec_load(rec_path, &rec))
        return 1;
    {
        sally_machine_cfg cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.os = os;
        cfg.os_len = xl ? SALLY_OS_XL_LEN : SALLY_OS_800_LEN;
        cfg.cart = cart.len ? cart.data : NULL;
        cfg.cart_len = cart.len;
        cfg.cart_type = sally_xegs_len(cart.type, NULL) ? cart.type : 0u;
        cfg.xl = xl;
        cfg.xe = xe;
        cfg.pal = pal;
        if (sally_machine_power_on_cfg(&m, &cfg, sp_cpu_reset) != 0) {
            fprintf(stderr, "sp_rows: power-on failed\n");
            return 1;
        }
    }
    if (feed_path) {
        sally_io_dev d;
        if (load_feed(feed_path))
            return 1;
        core_pokey = m.bus.io[0xD2u - SALLY_IO_FIRST_PAGE];
        d.read = feed_read;
        d.write = feed_write;
        d.ctx = NULL;
        if (sally_bus_attach(&m.bus, 0xD2u, d) != 0)
            return 1;
    }
    o = fopen(out_path, "wb");
    if (!o) {
        fprintf(stderr, "sp_rows: cannot write %s\n", out_path);
        return 1;
    }
    /* Altirra 4.40 with internal BASIC disabled holds OPTION from power-on
     * to the end of the first frame with playfield DMA on, except with a
     * diagnostic cartridge ($BFFD bit 7) (src/Altirra/source/simulator.cpp,
     * SetupAutoHeldButtons and the frame-end code). The core gets the same
     * CONSOL input in --xl mode, and the release at a port B write
     * (rows_step). */
    hold_option = xl && (cart.len == 0 || cart.data[cart.len - 3] < 0x80u);
    sp_xex_start(&sp_xex_state, xi.data, xi.seg, xex_path ? xi.nseg : 0u);
    sp_sio_start(&sp_sio_state, atr_path ? &disk : NULL);
    fprintf(o, "SPCORE1 %lu\n", frames);
    for (f = 0; f < frames; f++) {
        sally_input in;
        unsigned r, c;
        sp_rec_input(&rec, (uint32_t)f, &in);
        sally_machine_set_input(&m, &in);
        if (hold_option)
            sally_gtia_set_console(&m.gtia, 2, 1);
        sally_machine_run_frame(&m, rows_step);
        if (hold_option && (m.antic.dmactl & 0x03u))
            hold_option = 0;
        for (r = 0; r < SALLY_FB_H; r++) {
            uint32_t h = 0x811C9DC5u;
            uint8_t le[4];
            for (c = COL_FIRST; c <= COL_LAST; c++) {
                h ^= m.gtia.fb[r][c];
                h *= 0x01000193u;
            }
            le[0] = (uint8_t)h;
            le[1] = (uint8_t)(h >> 8);
            le[2] = (uint8_t)(h >> 16);
            le[3] = (uint8_t)(h >> 24);
            fwrite(le, 1, 4, o);
        }
    }
    if (fclose(o) != 0)
        return 1;
    if (feed)
        printf("rnd-feed %zu values, %zu used, %zu reads past the end\n", feed_n, feed_i, feed_short);
    free(feed);
    return 0;
}
