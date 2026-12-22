/*
 * sp_common.c - refer to sp_common.h.
 */
#include "sp_common.h"

#include "cpu_interp.h"
#include "cpu_ops.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_interp.h"

int sp_load_os(const char *path, uint8_t os[SALLY_OS_800_LEN])
{
    size_t len = 0;
    sally_media_err e = sally_media_read_file(path, os, SALLY_OS_800_LEN, SALLY_OS_800_LEN, &len);
    if (e != SALLY_MEDIA_OK || len != SALLY_OS_800_LEN) {
        fprintf(stderr, "OS image %s: %s\n", path, e != SALLY_MEDIA_OK ? sally_media_error(e) : "not 10240 bytes");
        return -1;
    }
    return 0;
}

int sp_load_cart(const char *path, sally_cart *cart)
{
    static uint8_t buf[SALLY_QUOTA_CART];
    size_t len = 0;
    sally_media_err e = sally_media_read_file(path, buf, sizeof buf, SALLY_QUOTA_CART, &len);
    if (e == SALLY_MEDIA_OK)
        e = sally_cart_parse(buf, len, cart);
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "cartridge image: %s\n", sally_media_error(e));
        return -1;
    }
    return 0;
}

int sp_load_xex(const char *path, sp_xex_img *xi)
{
    static uint8_t buf[SALLY_QUOTA_XEX];
    static sally_xex x;
    size_t len = 0;
    unsigned i;
    sally_media_err e = sally_media_read_file(path, buf, sizeof buf, SALLY_QUOTA_XEX, &len);
    if (e == SALLY_MEDIA_OK)
        e = sally_xex_parse(buf, len, &x);
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "XEX image: %s\n", sally_media_error(e));
        return -1;
    }
    xi->data = buf;
    xi->len = len;
    xi->nseg = x.nseg;
    for (i = 0; i < x.nseg; i++) {
        xi->seg[i].start = x.seg[i].start;
        xi->seg[i].end = x.seg[i].end;
        xi->seg[i].offset = (uint32_t)x.seg[i].offset;
    }
    return 0;
}

int sp_write_xex_table(const sp_xex_img *xi, const char *path)
{
    FILE *f = fopen(path, "w");
    unsigned i;
    if (f == NULL)
        return -1;
    for (i = 0; i < xi->nseg; i++)
        fprintf(f, "%04X %04X %lu\n", xi->seg[i].start, xi->seg[i].end, (unsigned long)xi->seg[i].offset);
    return fclose(f) == 0 ? 0 : -1;
}

void sp_xex_step(sally_cpu *c, sally_bus *b)
{
    if (!c->halted && (sp_xex_state.state == SP_XEX_BOOT || sp_xex_state.state == SP_XEX_INIT)) {
        SP_REPOLL;
        if (!c->nmi_pend && !c->irq_pend && sp_xex_at(&sp_xex_state, c->pc)) {
            sp_xex_trap(&sp_xex_state, c, b);
            return;
        }
    }
    if (!c->halted && sp_sio_at(&sp_sio_state, b, c->pc)) {
        SP_REPOLL;
        if (!c->nmi_pend && !c->irq_pend) {
            /* The SIO service (FR-31), then an RTS at SIOV: the same
             * steps as run_step of the port tool. */
            sp_sio_service(&sp_sio_state, c, b);
            sally_cpu_step_as(c, b, 0x60);
            return;
        }
    }
    sally_cpu_step(c, b);
}

int sp_load_atr(const char *path, sally_atr *atr)
{
    static uint8_t buf[SALLY_QUOTA_ATR];
    size_t len = 0;
    sally_media_err e = sally_media_read_file(path, buf, sizeof buf, SALLY_QUOTA_ATR, &len);
    if (e == SALLY_MEDIA_OK)
        e = sally_atr_parse(buf, len, atr);
    if (e != SALLY_MEDIA_OK) {
        fprintf(stderr, "disk image: %s\n", sally_media_error(e));
        return -1;
    }
    return 0;
}

int sp_rec_load(const char *path, sp_rec *r)
{
    char line[256];
    FILE *f = fopen(path, "r");
    r->n = 0;
    if (f == NULL) {
        fprintf(stderr, "recording %s: cannot open\n", path);
        return -1;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        unsigned long fr;
        unsigned st, tr, co;
        char *p = strchr(line, '#');
        if (p != NULL)
            *p = 0;
        if (sscanf(line, "%lu %x %u %x", &fr, &st, &tr, &co) != 4)
            continue;
        if (r->n == SP_REC_MAX || fr > 0xFFFFFFFFul || (r->n > 0 && fr < r->frame[r->n - 1])) {
            fprintf(stderr, "recording %s: too many events or not in frame order\n", path);
            fclose(f);
            return -1;
        }
        memset(&r->in[r->n], 0, sizeof r->in[r->n]);
        r->frame[r->n] = (uint32_t)fr;
        r->in[r->n].stick[0] = (uint8_t)(st & 0x0Fu);
        r->in[r->n].trig[0] = (uint8_t)(tr != 0);
        r->in[r->n].consol = (uint8_t)(co & 0x07u);
        r->n++;
    }
    fclose(f);
    return 0;
}

void sp_rec_input(const sp_rec *r, uint32_t f, sally_input *in)
{
    uint32_t i;
    memset(in, 0, sizeof *in);
    if (r == NULL)
        return;
    for (i = 0; i < r->n && r->frame[i] <= f; i++)
        *in = r->in[i];
}

uint64_t sp_fnv(uint64_t h, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

uint64_t sp_hash_frame(const sally_machine *m)
{
    uint64_t h = SP_FNV_INIT;
    unsigned r;
    for (r = 0; r < SALLY_FB_H; r++)
        h = sp_fnv(h, &m->gtia.fb[r][SP_COL_FIRST], SP_COL_LAST - SP_COL_FIRST + 1u);
    return h;
}

uint64_t sp_hash_ram(const sally_machine *m, unsigned top)
{
    return sp_fnv(SP_FNV_INIT, m->bus.ram, top);
}

unsigned sp_ram_top(size_t cart_len)
{
    return cart_len == 16384u ? 0x8000u : cart_len == 8192u ? 0xA000u : 0xC000u;
}

void sp_cpu_step(sally_cpu *c, sally_bus *b)
{
    sally_cpu_step(c, b);
}

void sp_cpu_reset(sally_cpu *c, sally_bus *b)
{
    sally_cpu_reset(c, b);
}
