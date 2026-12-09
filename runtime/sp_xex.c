/*
 * sp_xex.c - the XEX loader trap. Refer to sp_xex.h.
 */
#include "sp_xex.h"

sp_xex sp_xex_state;

void sp_xex_start(sp_xex *x, const uint8_t *img, const sp_xex_seg *seg, unsigned nseg)
{
    x->img = img;
    x->seg = seg;
    x->nseg = nseg;
    x->next = 0;
    x->run_set = 0;
    x->state = nseg ? SP_XEX_BOOT : SP_XEX_OFF;
}

static int covers(const sp_xex_seg *s, unsigned a)
{
    return a >= s->start && a <= s->end;
}

static void push(sally_cpu *c, sally_bus *b, uint8_t v)
{
    b->ram[0x100u | c->s] = v;
    c->s = (uint8_t)(c->s - 1u);
}

static uint16_t word(const sally_bus *b, unsigned a)
{
    return (uint16_t)(b->ram[a] | (b->ram[a + 1u] << 8));
}

/* The first RTS byte ($60) in the OS ROM, or 0. */
static uint16_t os_rts(const sally_bus *b)
{
    unsigned a;
    for (a = 0xD800u; a < 0x10000u; a++)
        if (b->page_kind[a >> 8] == SALLY_PAGE_ROM && b->page_rom[a >> 8][a & 0xFFu] == 0x60u)
            return (uint16_t)a;
    return 0;
}

void sp_xex_trap(sp_xex *x, sally_cpu *c, sally_bus *b)
{
    if (x->state == SP_XEX_BOOT) {
        /* The state after a disk boot that worked: BOOT? ($09) bit 0 set
         * (the OS warm start then calls DOSINI), COLDST ($0244) 0 (a warm
         * start stays a warm start), and DOSINI ($0C) at an RTS, as a DOS
         * that has no init work. A segment or INIT code can change these. */
        uint16_t rts = os_rts(b);
        b->ram[0x09] = 0x01;
        b->ram[0x244] = 0x00;
        b->ram[0x0C] = (uint8_t)(rts & 0xFFu);
        b->ram[0x0D] = (uint8_t)(rts >> 8);
    }
    while (x->next < x->nseg) {
        const sp_xex_seg *s = &x->seg[x->next++];
        unsigned a;
        /* A byte for a RAM page goes into RAM. A byte for a hardware
         * register page ($D000-$D7FF) goes to the device write, as the
         * write of a DOS loader does (for example $D301 or $D400), with no
         * bus cycle. A byte for a ROM page has no effect (HRM 2.6 "Writes
         * to ROM"). */
        for (a = s->start; a <= s->end; a++) {
            unsigned p = a >> 8;
            uint8_t v = x->img[s->offset + (a - s->start)];
            if (b->page_kind[p] == SALLY_PAGE_RAM) {
                b->ram[a] = v;
            } else if (b->page_kind[p] == SALLY_PAGE_IO && p >= SALLY_IO_FIRST_PAGE &&
                       p < SALLY_IO_FIRST_PAGE + SALLY_IO_PAGES) {
                const sally_io_dev *d = &b->io[p - SALLY_IO_FIRST_PAGE];
                if (d->write != NULL)
                    d->write(d->ctx, b, (uint16_t)a, v);
            }
        }
        if (covers(s, 0x2E0u) || covers(s, 0x2E1u))
            x->run_set = 1;
        if (covers(s, 0x2E2u) || covers(s, 0x2E3u)) {
            /* JSR (INITAD): the return address is the trap address - 1. */
            push(c, b, (uint8_t)((SP_XEX_TRAP_INIT - 1u) >> 8));
            push(c, b, (uint8_t)((SP_XEX_TRAP_INIT - 1u) & 0xFFu));
            c->pc = word(b, 0x2E2u);
            x->state = SP_XEX_INIT;
            return;
        }
    }
    x->state = SP_XEX_DONE;
    c->pc = x->run_set ? word(b, 0x2E0u) : x->seg[0].start;
}
