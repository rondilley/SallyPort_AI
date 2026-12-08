/*
 * gtia.c - SallyPort GTIA. See gtia.h for the model and its limits.
 *
 * HWREF: Altirra HRM chapter 6 (6.1 to 6.11) for each rule below. Where
 * the HRM gives no detail, the code follows Altirra 4.40
 * (src/Altirra/source/gtia.cpp and gtiarenderer.cpp), the arbiter
 * when the sources disagree.
 */
#include "gtia.h"

#include <string.h>

/* Internal queue kinds (register writes use kinds $00 to $1E). */
enum {
    EV_DMA_P0 = 0x20, /* to 0x23: player DMA load */
    EV_DMA_M = 0x24,  /* missile DMA load, mask = missiles to load */
    EV_PRI = 0x30,    /* PRIOR bits 0 to 3 and 5 */
    EV_P5 = 0x31,     /* PRIOR bit 4 */
    EV_MODE = 0x32    /* PRIOR bits 6 and 7 */
};

/* HWREF: HRM 6.10 Table 18. Delays in color clocks. The HRM gives a range
 * for PRIOR bit 4 (2-3) and bits 6-7 (3-5); the core uses 3, the value
 * measured in atari800 with harness/probe/delay/delay.asm. */
enum {
    DELAY_COLOR = 1,
    DELAY_PRI = 2,
    DELAY_P5 = 3,
    DELAY_MODE = 3,
    DELAY_GRAF = 3,
    DELAY_POS = 5,
    DELAY_SIZE = 5,
    DELAY_HITCLR = 3, /* not in the HRM: Altirra 4.40 gtia.cpp */
    DELAY_DMA = 3     /* not in the HRM: Altirra 4.40 gtia.cpp */
};

/* Visible area. HWREF: HRM 6.2 "Horizontal positions", "Vertical
 * positions"; 6.6 "Horizontal and vertical blank". */
enum { VIS_LEFT = 0x22, VIS_RIGHT = 0xDE, FB_LEFT = 0x20, LINE_FIRST = 8, LINE_END = 248 };

/* HWREF: HRM 6.5 "Shift state machine": state' = (state + 1) AND size,
 * with the lockup of size %10 in states %01 and %10 (Table 15). The
 * register shifts when the state goes to %00. */
static const uint8_t next_state[4][4] = {
    {0, 0, 0, 0},
    {1, 0, 1, 0},
    {0, 2, 2, 0},
    {1, 2, 3, 0},
};

static int64_t write_pos(const sally_bus *b, int delay)
{
    return 2 * (int64_t)b->cycle + SALLY_GTIA_WRITE_BASE + delay;
}

/* Index of the lowest set bit of m (m is not 0). */
static unsigned low_bit(unsigned m)
{
    unsigned i = 0;
    while (!(m & 1u)) {
        m >>= 1;
        i++;
    }
    return i;
}

/* A color or priority change: the priority cache is not valid. */
static void new_gen(sally_gtia *g)
{
    if (++g->gen == 0u) {
        memset(g->pgen, 0, sizeof g->pgen);
        g->gen = 1;
    }
}

static void apply(sally_gtia *g, const sally_gtia_event *e)
{
    unsigned i;
    uint8_t v = e->value;
    if ((e->kind >= 0x12u && e->kind <= 0x1Au) || e->kind == EV_PRI)
        new_gen(g);
    switch (e->kind) {
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x04: case 0x05: case 0x06: case 0x07:
        g->hmatch[g->hpos[e->kind]] = (uint8_t)(g->hmatch[g->hpos[e->kind]] & ~(1u << e->kind));
        g->hpos[e->kind] = v;
        g->hmatch[v] = (uint8_t)(g->hmatch[v] | (1u << e->kind));
        break;
    case 0x08: case 0x09: case 0x0A: case 0x0B:
        g->size[e->kind - 0x08] = (uint8_t)(v & 3u);
        break;
    case 0x0C:
        for (i = 0; i < 4; i++)
            g->size[4 + i] = (uint8_t)((v >> (2u * i)) & 3u);
        break;
    case 0x0D: case 0x0E: case 0x0F: case 0x10:
        g->latch[e->kind - 0x0D] = v;
        break;
    case 0x11:
        for (i = 0; i < 4; i++)
            g->latch[4 + i] = (uint8_t)((unsigned)(v << (6u - 2u * i)) & 0xC0u);
        break;
    case 0x12: case 0x13: case 0x14: case 0x15:
        /* HWREF: HRM 6.3 "Color encoding": bit 0 is ignored. */
        g->colpm[e->kind - 0x12] = (uint8_t)(v & 0xFEu);
        break;
    case 0x16: case 0x17: case 0x18: case 0x19:
        g->colpf[e->kind - 0x16] = (uint8_t)(v & 0xFEu);
        break;
    case 0x1A:
        g->colbk = (uint8_t)(v & 0xFEu);
        break;
    case 0x1E:
        /* HWREF: HRM 6.6 "Resetting collision latches". */
        memset(g->mpf, 0, sizeof g->mpf);
        memset(g->ppf, 0, sizeof g->ppf);
        memset(g->mpl, 0, sizeof g->mpl);
        memset(g->ppl, 0, sizeof g->ppl);
        break;
    case EV_DMA_P0: case EV_DMA_P0 + 1: case EV_DMA_P0 + 2: case EV_DMA_P0 + 3:
        g->latch[e->kind - EV_DMA_P0] = v;
        break;
    case EV_DMA_M:
        for (i = 0; i < 4; i++)
            if (e->mask & (1u << i))
                g->latch[4 + i] = (uint8_t)((unsigned)(v << (6u - 2u * i)) & 0xC0u);
        break;
    case EV_PRI:
        g->pri = (uint8_t)(v & 0x2Fu);
        break;
    case EV_P5:
        g->p5 = (uint8_t)(v & 0x10u);
        break;
    case EV_MODE:
        g->mode = (uint8_t)(v & 0xC0u);
        /* HWREF: HRM 6.8 "Pseudo ANTIC mode E": a GTIA mode resets the
         * hires flip-flop until the next horizontal blank. */
        if (g->mode)
            g->hires = 0;
        break;
    default:
        break;
    }
}

static void queue_add(sally_gtia *g, int64_t pos, uint8_t kind, uint8_t value, uint8_t mask)
{
    uint32_t n, j;
    sally_gtia_event e;
    /* Clear the padding bytes too: a machine snapshot (state.c) copies the
     * queue, and the same run must give the same snapshot bytes. */
    memset(&e, 0, sizeof e);
    e.pos = pos;
    e.kind = kind;
    e.value = value;
    e.mask = mask;
    if (g->q_count == SALLY_GTIA_QUEUE) {
        /* Full: the oldest change has its effect now (counted). */
        apply(g, &g->queue[g->q_head]);
        g->q_head = (g->q_head + 1u) % SALLY_GTIA_QUEUE;
        g->q_count--;
        g->q_overflow++;
    }
    /* Insert in position order; equal positions keep the write order. */
    n = g->q_count;
    while (n > 0) {
        uint32_t prev = (g->q_head + n - 1u) % SALLY_GTIA_QUEUE;
        if (g->queue[prev].pos <= pos)
            break;
        g->queue[(g->q_head + n) % SALLY_GTIA_QUEUE] = g->queue[prev];
        n--;
    }
    j = (g->q_head + n) % SALLY_GTIA_QUEUE;
    g->queue[j] = e;
    g->q_count++;
}

/* 2-bit ANx data of color clock j, for the GTIA modes.
 * HWREF: HRM 6.9 "Mixing GTIA modes with low resolution modes", Table 17:
 * lores BAK and PF0 both send %00 on AN0-AN1. */
static unsigned anx2(const sally_antic *a, int j)
{
    uint8_t c;
    if (j < 0 || j >= (int)SALLY_ANTIC_CC)
        return 0;
    c = a->pf_out[j];
    if (c & SALLY_ANX_HIRES)
        return c & 3u;
    switch (c & 15u) {
    case 2:
        return 1;
    case 4:
        return 2;
    case 8:
        return 3;
    default:
        return 0;
    }
}

/*
 * Priority logic. HWREF: HRM 6.7 "Playfield/object priority" (the exact
 * logic equations), "Multiple color player enable", "Conflicting priority
 * bits". p: player inputs (bits 0 to 3), pf: playfield inputs (bits 0 to
 * 3). Returns the color: the OR of the selected color registers, COLBK for
 * no object, or $00 if the logic selects no output.
 */
static uint8_t priority(const sally_gtia *g, unsigned p, unsigned pf)
{
    unsigned pri0 = g->pri & 1u, pri1 = (g->pri >> 1) & 1u;
    unsigned pri2 = (g->pri >> 2) & 1u, pri3 = (g->pri >> 3) & 1u;
    unsigned multi = (g->pri >> 5) & 1u;
    unsigned p0 = p & 1u, p1 = (p >> 1) & 1u, p2 = (p >> 2) & 1u, p3 = (p >> 3) & 1u;
    unsigned f0 = pf & 1u, f1 = (pf >> 1) & 1u, f2 = (pf >> 2) & 1u, f3 = (pf >> 3) & 1u;
    unsigned p01 = p0 | p1, p23 = p2 | p3, pf01 = f0 | f1, pf23 = f2 | f3;
    unsigned pri01 = pri0 | pri1, pri12 = pri1 | pri2, pri23 = pri2 | pri3, pri03 = pri0 | pri3;
    int sp0, sp1, sp2, sp3, sf0, sf1, sf2, sf3;
    uint8_t c = 0;

    if (!p01 && !p23 && !pf01 && !pf23)
        return g->colbk; /* SB */
    sp0 = p0 && !(pf01 && pri23) && !(pri2 && pf23);
    sp1 = p1 && !(pf01 && pri23) && !(pri2 && pf23) && (!p0 || multi);
    sp2 = p2 && !p01 && !(pf23 && pri12) && !(pf01 && !pri0);
    sp3 = p3 && !p01 && !(pf23 && pri12) && !(pf01 && !pri0) && (!p2 || multi);
    sf3 = f3 && !(p23 && pri03) && !(p01 && !pri2);
    sf0 = f0 && !(p23 && pri0) && !(p01 && pri01) && !sf3;
    sf1 = f1 && !(p23 && pri0) && !(p01 && pri01) && !sf3;
    sf2 = f2 && !(p23 && pri03) && !(p01 && !pri2) && !sf3;
    if (sp0)
        c |= g->colpm[0];
    if (sp1)
        c |= g->colpm[1];
    if (sp2)
        c |= g->colpm[2];
    if (sp3)
        c |= g->colpm[3];
    if (sf0)
        c |= g->colpf[0];
    if (sf1)
        c |= g->colpf[1];
    if (sf2)
        c |= g->colpf[2];
    if (sf3)
        c |= g->colpf[3];
    return c;
}

/* priority() through the cache. */
static uint8_t pri_color(sally_gtia *g, unsigned p, unsigned pf)
{
    unsigned k = p | (pf << 4);
    if (g->pgen[k] != g->gen) {
        g->pcache[k] = priority(g, p, pf);
        g->pgen[k] = g->gen;
    }
    return g->pcache[k];
}

/* The two hires pixels of color clock h, in the frame buffer area. */
static void put_pixels(sally_gtia *g, const sally_antic *a, unsigned h, int visible, uint8_t left, uint8_t right)
{
    if (visible && h >= FB_LEFT && h < FB_LEFT + SALLY_FB_W / 2u) {
        uint8_t *row = g->fb[a->y - LINE_FIRST];
        unsigned col = 2u * (h - FB_LEFT);
        if (h >= VIS_LEFT && h < VIS_RIGHT) {
            row[col] = left;
            row[col + 1u] = right;
        } else {
            row[col] = 0;
            row[col + 1u] = 0;
        }
    }
}

/* Does color clock h (0 to 227) of the line that ANTIC does. */
static void do_clock(sally_gtia *g, const sally_antic *a, unsigned h)
{
    int64_t abs_pos = g->line_base + (int64_t)h;
    int visible = a->y >= LINE_FIRST && a->y < LINE_END;
    unsigned i, m, objs, pl = 0, ms = 0, p, pf = 0, pfc = 0, hbits = 0, any_p;
    uint8_t code, left, right;

    while (g->q_count && g->queue[g->q_head].pos <= abs_pos) {
        apply(g, &g->queue[g->q_head]);
        g->q_head = (g->q_head + 1u) % SALLY_GTIA_QUEUE;
        g->q_count--;
    }

    /* HWREF: HRM 6.8: the hires flip-flop is set in horizontal blank,
     * not while a GTIA mode is on. Altirra 4.40 sets it at cycle 16
     * (antic.cpp BeginScanline). ANTIC sends hires codes only on a hires
     * line, so the flip-flop has an effect only there. */
    if (h == 32u)
        g->hires = (uint8_t)(g->mode == 0);

    /* HWREF: HRM 6.5 "Shift triggering and timing", "Overlapping object
     * images": at a position match, the shift register
     * loads (OR) the graphics data, and the state goes to %00. */
    objs = (unsigned)g->hmatch[h] | g->active;
    /* Short path, the same result as the full path below: no object, mode
     * 0, no hires code. No player input, no collision, no state change. */
    if (!objs && g->mode == 0u) {
        code = visible ? a->pf_out[h] : 0u;
        if (!(code & SALLY_ANX_HIRES)) {
            left = pri_color(g, 0u, code & 15u);
            put_pixels(g, a, h, visible, left, left);
            return;
        }
    }
    for (m = objs; m; m &= m - 1u) {
        i = low_bit(m);
        if (g->hpos[i] == h) {
            if (g->state[i]) {
                g->state[i] = 0;
                g->shift[i] = (uint8_t)(g->shift[i] << 1);
            }
            g->shift[i] |= g->latch[i];
        }
        if (g->shift[i] & 0x80u) {
            if (i < 4)
                pl |= 1u << i;
            else
                ms |= 1u << (i - 4u);
        }
    }

    /* HWREF: HRM 6.7 "Fifth player enable": the missiles go to the PF3
     * layer and color; collisions do not change. */
    p = pl | (g->p5 ? 0u : ms);
    code = visible ? a->pf_out[h] : 0u;

    if (g->mode == 0) {
        if (code & SALLY_ANX_HIRES) {
            if (g->hires) {
                /* HWREF: HRM 6.8: the priority logic sees PF2; a 1 bit puts
                 * the PF1 luminance on the output; collisions see PF2 if
                 * either pixel is 1 (HRM 6.6 "Playfield collisions"). */
                pf = 4u;
                hbits = code & 3u;
                pfc = hbits ? 4u : 0u;
            } else {
                /* HWREF: HRM 6.8 "Pseudo ANTIC mode E". */
                pf = 1u << (code & 3u);
                pfc = pf;
            }
        } else {
            pf = code & 15u;
            pfc = pf;
        }
    } else if (g->mode == 0x80u) {
        /* HWREF: HRM 6.9 "Mode 10": 0-3 P0-P3, x100-x111 PF0-PF3, 10xx
         * background; one color clock later than the other modes; lores
         * BAK as the second half mutes the playfield. P codes do not set
         * collisions. */
        int j0 = (h == 0u) ? -2 : (int)((h - 1u) & ~1u);
        unsigned pix;
        uint8_t second;
        pix = (anx2(a, j0) << 2) | anx2(a, j0 + 1);
        second = (j0 + 1 >= 0 && visible) ? a->pf_out[j0 + 1] : 0u;
        if (!visible)
            pix = 0;
        if (pix < 4u) {
            p |= 1u << pix;
        } else if ((pix & 0xCu) != 0x8u) {
            if ((second & SALLY_ANX_HIRES) || (second & 15u))
                pf = 1u << (pix & 3u);
        }
        pfc = pf;
    }
    /* Modes 9 and 11: HWREF: HRM 6.6 "Playfield collisions", 6.9: the
     * playfield is background for priority and collisions (pf = 0). */

    if (g->p5 && ms)
        pf |= 8u;

    any_p = p & 15u;
    left = right = pri_color(g, p, pf);

    if (g->mode == 0) {
        if (hbits & 2u)
            left = (uint8_t)((left & 0xF0u) | (g->colpf[1] & 0x0Fu));
        if (hbits & 1u)
            right = (uint8_t)((right & 0xF0u) | (g->colpf[1] & 0x0Fu));
    } else if (g->mode == 0x40u || g->mode == 0xC0u) {
        unsigned j0 = h & ~1u;
        unsigned pix = visible ? ((anx2(a, (int)j0) << 2) | anx2(a, (int)j0 + 1)) : 0u;
        if (!any_p) {
            if (g->mode == 0x40u) {
                /* HWREF: HRM 6.9 "Mode 9": the luminance ORs into COLBK
                 * (or PF3 of the fifth player); a player removes it. */
                left = (uint8_t)(left | pix);
            } else if (pix) {
                /* HWREF: HRM 6.9 "Mode 11": the hue ORs in. */
                left = (uint8_t)(left | (pix << 4));
            } else {
                /* Mode 11 pixel %0000: luminance 0. */
                left = (uint8_t)(left & 0xF0u);
            }
        }
        right = left;
    }

    put_pixels(g, a, h, visible, left, right);

    /* HWREF: HRM 6.6: collisions only in the visible area. */
    if ((pl | ms) && visible && h >= VIS_LEFT && h < VIS_RIGHT) {
        for (i = 0; i < 4; i++) {
            if (pl & (1u << i)) {
                g->ppf[i] |= (uint8_t)pfc;
                g->ppl[i] |= (uint8_t)(pl & ~(1u << i));
            }
            if (ms & (1u << i)) {
                g->mpf[i] |= (uint8_t)pfc;
                g->mpl[i] |= (uint8_t)pl;
            }
        }
    }

    for (m = objs; m; m &= m - 1u) {
        uint8_t s;
        i = low_bit(m);
        s = next_state[g->size[i]][g->state[i]];
        g->state[i] = s;
        if (s == 0)
            g->shift[i] = (uint8_t)(g->shift[i] << 1);
        if (g->shift[i])
            g->active = (uint8_t)(g->active | (1u << i));
        else
            g->active = (uint8_t)(g->active & ~(1u << i));
    }
}

/* Does the color clocks of the current line before absolute position
 * "target". */
static void render_to(sally_gtia *g, const sally_antic *a, int64_t target)
{
    int64_t limit = target - g->line_base;
    if (limit > (int64_t)SALLY_ANTIC_CC)
        limit = (int64_t)SALLY_ANTIC_CC;
    while ((int64_t)g->cursor < limit) {
        do_clock(g, a, g->cursor);
        g->cursor++;
    }
}

static void on_line_end(void *ctx, sally_antic *a, uint64_t next_cycle)
{
    sally_gtia *g = (sally_gtia *)ctx;
    render_to(g, a, g->line_base + (int64_t)SALLY_ANTIC_CC);
    /* The first step after power-on ends no frame (frame is UINT64_MAX). */
    if (a->y + 1u == a->lines && a->frame != UINT64_MAX)
        g->frames++;
    g->line_base = 2 * (int64_t)next_cycle;
    g->cursor = 0;
}

/* HWREF: HRM 6.5 "Player/missile graphics DMA", "Vertical delay":
 * GRACTL bit 1 (players) and bit 0 (missiles) enable the load; with the
 * VDELAY bit, the load is only on odd lines. */
static void on_pm_dma(void *ctx, sally_antic *a, unsigned obj, uint8_t value, uint64_t cycle)
{
    sally_gtia *g = (sally_gtia *)ctx;
    int odd = (a->y & 1u) != 0;
    int64_t pos = 2 * (int64_t)cycle + SALLY_GTIA_WRITE_BASE + DELAY_DMA;
    if (obj < 4u) {
        if ((g->gractl & 2u) && (odd || !(g->vdelay & (0x10u << obj))))
            queue_add(g, pos, (uint8_t)(EV_DMA_P0 + obj), value, 0);
    } else if (g->gractl & 1u) {
        uint8_t mask = odd ? 0x0Fu : (uint8_t)(~(unsigned)g->vdelay & 0x0Fu);
        if (mask)
            queue_add(g, pos, EV_DMA_M, value, mask);
    }
}

/* HWREF: HRM 6.1 Table 13 (power-on read values: MxPF and PxPF $00, MxPL
 * $0F, PxPL $0F without the self bit, TRIG $01, CONSOL $00). */
void sally_gtia_power_on(sally_gtia *g, sally_bus *b, int pal)
{
    unsigned i;
    memset(g, 0, sizeof *g);
    g->pal = (uint8_t)(pal ? 1 : 0);
    for (i = 0; i < 4; i++) {
        g->mpl[i] = 0x0F;
        g->ppl[i] = (uint8_t)(0x0Fu & ~(1u << i));
        g->trig[i] = 1;
        g->trig_latch[i] = 1;
    }
    g->consol_out = 0x0F;
    g->consol_in = 0x0F;
    g->hmatch[0] = 0xFF; /* all HPOS 0 */
    g->gen = 1;
    /* ANTIC starts with a step from the line before line 0 (antic.h). */
    g->line_base = 2 * (int64_t)b->cycle - (int64_t)SALLY_ANTIC_CC;
}

int sally_gtia_attach(sally_gtia *g, sally_bus *b, sally_antic *a)
{
    sally_io_dev dev;
    sally_antic_video v;
    dev.read = sally_gtia_read;
    dev.write = sally_gtia_write;
    dev.ctx = g;
    if (sally_bus_attach(b, 0xD0u, dev) != 0)
        return -1;
    g->antic = a;
    v.line_end = on_line_end;
    v.pm_dma = on_pm_dma;
    v.ctx = g;
    sally_antic_set_video(a, v);
    return 0;
}

/* HWREF: HRM 6.1 (all bits driven; $D000-$D0FF mirror $D000-$D01F; PAL
 * register $0F NTSC, $01 PAL); 6.6 (collision registers); 6.11 (TRIG,
 * trigger latch with GRACTL bit 2, CONSOL). Registers with no read
 * function give $0F (Altirra 4.40 gtia.cpp). */
uint8_t sally_gtia_read(void *ctx, sally_bus *b, uint16_t addr)
{
    sally_gtia *g = (sally_gtia *)ctx;
    unsigned reg = addr & 0x1Fu;
    if (reg < 0x10u) {
        /* Invariant 3: a collision read sees the line up to now. */
        if (g->antic)
            render_to(g, g->antic, write_pos(b, 2));
        if (reg < 0x04u)
            return g->mpf[reg];
        if (reg < 0x08u)
            return g->ppf[reg - 4u];
        if (reg < 0x0Cu)
            return g->mpl[reg - 8u];
        return g->ppl[reg - 0x0Cu];
    }
    if (reg < 0x14u)
        return (g->gractl & 4u) ? g->trig_latch[reg - 0x10u] : g->trig[reg - 0x10u];
    if (reg == 0x14u)
        return g->pal ? 0x01u : 0x0Fu;
    if (reg == 0x1Fu)
        return (uint8_t)(~g->consol_out & g->consol_in & 0x0Fu);
    return 0x0Fu;
}

void sally_gtia_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    sally_gtia *g = (sally_gtia *)ctx;
    uint8_t reg = (uint8_t)(addr & 0x1Fu);
    const sally_antic *a = g->antic;

    if (g->log && a && sally_reglog_wanted((uint16_t)(0xD000u | reg)))
        sally_reglog_add(g->log, a->frame, a->y, a->x, (uint16_t)(0xD000u | reg), value);

    switch (reg) {
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x04: case 0x05: case 0x06: case 0x07:
        queue_add(g, write_pos(b, DELAY_POS), reg, value, 0);
        break;
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C:
        queue_add(g, write_pos(b, DELAY_SIZE), reg, value, 0);
        break;
    case 0x0D: case 0x0E: case 0x0F: case 0x10: case 0x11:
        queue_add(g, write_pos(b, DELAY_GRAF), reg, value, 0);
        break;
    case 0x12: case 0x13: case 0x14: case 0x15: case 0x16:
    case 0x17: case 0x18: case 0x19: case 0x1A:
        queue_add(g, write_pos(b, DELAY_COLOR), reg, value, 0);
        break;
    case 0x1B:
        queue_add(g, write_pos(b, DELAY_PRI), EV_PRI, value, 0);
        queue_add(g, write_pos(b, DELAY_P5), EV_P5, value, 0);
        queue_add(g, write_pos(b, DELAY_MODE), EV_MODE, value, 0);
        break;
    case 0x1C:
        g->vdelay = value;
        break;
    case 0x1D:
        /* HWREF: HRM 6.11 "Trigger inputs": with latching on, a trigger
         * stays active after release. The latch starts from the current
         * input when latching goes on (Altirra 4.40). */
        if ((value & 4u) && !(g->gractl & 4u))
            memcpy(g->trig_latch, g->trig, sizeof g->trig);
        g->gractl = value;
        break;
    case 0x1E:
        queue_add(g, write_pos(b, DELAY_HITCLR), 0x1E, value, 0);
        break;
    default: /* 0x1F CONSOL. HWREF: HRM 6.11 "Console switches". */
        g->consol_out = (uint8_t)(value & 0x0Fu);
        break;
    }
}

void sally_gtia_set_trigger(sally_gtia *g, unsigned index, int pressed)
{
    if (index >= 4u)
        return;
    g->trig[index] = pressed ? 0u : 1u;
    g->trig_latch[index] &= g->trig[index];
}

void sally_gtia_set_console(sally_gtia *g, unsigned bit, int pressed)
{
    if (bit >= 4u)
        return;
    if (pressed)
        g->consol_in = (uint8_t)(g->consol_in & ~(1u << bit));
    else
        g->consol_in = (uint8_t)(g->consol_in | (1u << bit));
}
