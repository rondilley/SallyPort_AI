/*
 * antic.c - SallyPort ANTIC. See antic.h for the model and its limits.
 *
 * HWREF: Altirra HRM chapter 4 (4.2 to 4.14) for each rule below. The cycle
 * details follow Altirra 4.40 src/Altirra/source/antic.cpp, the arbiter
 * where the HRM text gives no cycle.
 */
#include "antic.h"

#include <string.h>

/* DMACTL playfield width (bits 0 and 1). */
enum { PF_OFF = 0, PF_NARROW = 1, PF_NORMAL = 2, PF_WIDE = 3 };

/* HWREF: HRM 4.11 "Fetch rates", Table 7: cycles between two fetches. */
static const uint8_t fetch_step[16] = {0, 0, 2, 2, 2, 2, 4, 4, 8, 8, 4, 4, 4, 2, 2, 2};

/* HWREF: HRM 4.6 "Mode lines" (scan lines in each mode line). */
static const uint8_t mode_rows[16] = {1, 1, 8, 10, 8, 16, 8, 16, 8, 4, 4, 2, 1, 2, 1, 1};

static uint16_t dl_inc(uint16_t v)
{
    /* HWREF: HRM 4.6 "Display list counter": only bits 0 to 9 increment. */
    return (uint16_t)((v & 0xFC00u) | ((v + 1u) & 0x03FFu));
}

static uint8_t mode_of(const sally_antic *a)
{
    return (uint8_t)(a->ir & 0x0Fu);
}

/* HWREF: HRM 4.11 "Character sets", "Character mode playfield DMA"
 * (CHACTL bit 2 reflects the rows; modes 5 and 7 are double height). */
static void update_char_row(sally_antic *a)
{
    unsigned reflect = (a->chactl & 0x04u) ? 7u : 0u;
    a->char_mask = 0x7F;
    switch (mode_of(a)) {
    case 2:
    case 3:
    case 4:
        a->char_row_addr = (uint16_t)(a->char_base128 + (reflect ^ (a->row & 7u)));
        break;
    case 5:
        a->char_row_addr = (uint16_t)(a->char_base128 + (reflect ^ (unsigned)(a->row >> 1)));
        break;
    case 6:
        a->char_row_addr = (uint16_t)(a->char_base64 + (reflect ^ (a->row & 7u)));
        a->char_mask = 0x3F;
        break;
    case 7:
        a->char_row_addr = (uint16_t)(a->char_base64 + (reflect ^ (unsigned)(a->row >> 1)));
        a->char_mask = 0x3F;
        break;
    default:
        break;
    }
}

static void update_font(sally_antic *a)
{
    a->char_base128 = (uint16_t)((a->chbase & 0xFCu) << 8);
    a->char_base64 = (uint16_t)((a->chbase & 0xFEu) << 8);
}

/*
 * The steal map of the line from the playfield start and stop.
 * HWREF: HRM 4.14 "Playfield DMA", "Virtual DMA cycles", "Memory refresh
 * DMA", and the DMA timing charts (PDF pages 90 to 96). tools/hrm_dma_charts.py
 * compares this steal map with the charts: no difference on a halt cycle.
 *   - Bitmap and name fetches: every fetch_step cycles from pf_start to
 *     pf_vend - 1. Character data: 3 cycles after each name fetch.
 *   - Fetches on cycles 106 to 114 are virtual.
 *   - Refresh: one request every 4 cycles from 25 to 57. A blocked refresh
 *     moves to the next free cycle (not after 106). Only one waits: a
 *     request that comes while one waits is dropped.
 */
static void update_pattern(sally_antic *a)
{
    uint8_t mode = mode_of(a);
    unsigned step = fetch_step[mode];
    uint8_t text = (mode >= 2 && mode <= 7) ? (uint8_t)(SALLY_DMA_CHAR | SALLY_DMA_HALT) : 0u;
    uint8_t graph = (mode >= 2) ? (uint8_t)(SALLY_DMA_PF | SALLY_DMA_HALT) : 0u;
    int i, x, r;

    memset(a->pat, 0, sizeof a->pat);
    if (!a->pf_enabled)
        graph = 0;
    if (a->pf_start >= a->pf_vend)
        text = graph = 0;
    if ((a->dmactl & 3u) == PF_OFF) {
        /* HWREF: HRM 4.11 "Disabling playfield DMA": after the start,
         * the fetches go on as virtual fetches. */
        if (graph)
            graph = (uint8_t)((graph & ~SALLY_DMA_HALT) | SALLY_DMA_VIRTUAL);
        if (text)
            text = (uint8_t)((text & ~SALLY_DMA_HALT) | SALLY_DMA_VIRTUAL);
    }
    if (a->pf_active && step != 0) {
        if (graph)
            for (i = a->pf_start; i < a->pf_vend && i <= (int)SALLY_ANTIC_CYCLES; i += (int)step)
                a->pat[i] |= graph;
        if (text)
            for (i = a->pf_start + 3; i < a->pf_vend + 3 && i <= (int)SALLY_ANTIC_CYCLES; i += (int)step)
                a->pat[i] |= text;
        for (i = 106; i <= (int)SALLY_ANTIC_CYCLES; i++)
            if (a->pat[i])
                a->pat[i] = (uint8_t)((a->pat[i] & ~SALLY_DMA_HALT) | SALLY_DMA_VIRTUAL);
        if (a->pat[0])
            a->pat[0] = (uint8_t)((a->pat[0] & ~SALLY_DMA_HALT) | SALLY_DMA_VIRTUAL);
    }
    r = 24;
    for (x = 25; x < 61; x += 4) {
        if (r >= x)
            continue;
        r = x;
        while (r < 107) {
            if (!(a->pat[r] & SALLY_DMA_HALT)) {
                a->pat[r] |= SALLY_DMA_HALT | SALLY_DMA_REFRESH;
                r++;
                break;
            }
            r++;
        }
    }
}

/*
 * Playfield start and stop for the mode, width and HSCROL.
 * HWREF: HRM 4.11 "Fetch rates" (first fetch: bitmap 28/20/12, names
 * 26/18/10), 4.14 "Playfield DMA" (window 64/80/96 cycles; HSCROL makes the
 * window one step wider and moves DMA one cycle for each 2), 4.7 "Effects on
 * playfield DMA". A start or stop that is already past stays (latch_*).
 */
static void update_timing(sally_antic *a)
{
    unsigned width = a->dmactl & 3u;
    unsigned fw = width;
    uint8_t mode = mode_of(a);
    int limit;

    if (a->hscroll_en && fw != PF_OFF && fw != PF_WIDE)
        fw++;
    a->pf_start = (int)SALLY_ANTIC_CYCLES;
    a->pf_end = (int)SALLY_ANTIC_CYCLES;
    a->pf_vend = (int)SALLY_ANTIC_CYCLES;
    if (mode >= 2) {
        int bitmap = (mode >= 8) ? 2 : 0;
        switch (fw) {
        case PF_NARROW:
            a->pf_start = 26 + bitmap;
            a->pf_end = a->pf_start + 64;
            break;
        case PF_NORMAL:
            a->pf_start = 18 + bitmap;
            a->pf_end = a->pf_start + 80;
            break;
        case PF_WIDE:
            a->pf_start = 10 + bitmap;
            a->pf_end = a->pf_start + 96;
            break;
        default:
            break;
        }
        a->pf_start += a->hscroll_dma;
        a->pf_end += a->hscroll_dma;
        a->pf_vend = a->pf_end;
        if (a->latch_start)
            a->pf_start = a->latch_start;
        if (a->latch_end)
            a->pf_end = a->latch_end;
        if (a->latch_vend)
            a->pf_vend = a->latch_vend;
        if (a->pf_end > 106)
            a->pf_end = 106;
    }
    limit = a->pf_start - ((mode < 8) ? 2 : 4);
    if (limit < 10)
        limit = 10;
    a->pf_active = (uint8_t)(a->latch_start != 0 || (int)a->x <= limit);
    update_pattern(a);
}

/* HWREF: HRM 4.11 "Dynamic changes to playfield width": a start or
 * stop that the beam passed before the write does not change. */
static void latch_edges(sally_antic *a)
{
    if ((a->dmactl & 3u) != PF_OFF) {
        int range = (int)a->x - a->last_check;
        int offset = (mode_of(a) < 8) ? 1 : 3;
        int d;
        d = a->pf_start - offset - a->last_check;
        if (d >= 0 && d <= range)
            a->latch_start = a->pf_start;
        d = a->pf_end - offset - a->last_check;
        if (d >= 0 && d <= range)
            a->latch_end = a->pf_end;
        d = a->pf_vend - offset - a->last_check;
        if (d >= 0 && d <= range)
            a->latch_vend = a->pf_vend;
    }
    a->last_check = (int)a->x;
}

static int in_display(const sally_antic *a)
{
    return a->y >= 8u && a->y < 248u;
}

/* HWREF: HRM 4.6 "Display list", "Mode lines", 4.7 "Vertical scrolling",
 * 4.14 "Display list DMA" (the instruction fetch at cycle 1 of the first
 * line of a mode line). Returns 1 if ANTIC uses the bus. */
static int cycle1(sally_antic *a, sally_bus *b)
{
    int bus = 0;
    unsigned stop;

    a->pf_enabled = 0;
    a->pf_active = 0;
    a->last_check = 0;
    a->latch_start = 0;
    a->latch_end = 0;
    a->latch_vend = 0;

    if (a->y == 8u) {
        a->dl_active = 1;
        a->row = 0;
        a->row_count = 1;
        a->row_stop_vscroll = 0;
        a->ir = a->ir_prev;
    }

    stop = a->row_stop_vscroll ? a->vscroll_latch : ((a->row_count - 1u) & 15u);
    a->vscroll_latch = a->vscrol;

    if (a->row != stop) {
        a->row = (uint8_t)((a->row + 1u) & 15u);
        a->pf_active = 1;
        /* A jump that vertical scroll makes taller fetches its address again. */
        if (mode_of(a) != 1)
            a->dl_extra = 0;
    } else {
        a->row = 0;
        a->row_stop_vscroll = 0;
        if (a->dl_active) {
            uint8_t mode, prev, cur;
            a->dl_extra = 0;
            a->ir_prev = a->ir;
            if (a->dl_dma_in_time) {
                a->ir = sally_bus_dma_read(b, a->dlist_latch);
                bus = 1;
                a->dlist = dl_inc(a->dlist);
                if (a->phantom_pm)
                    a->phantom_on = 1;
            }
            /* HWREF: HRM 4.6: with DMACTL bit 5 off, ANTIC uses the previous
             * instruction byte again. */
            mode = mode_of(a);
            if (mode == 1 || (mode >= 2 && (a->ir & 0x40u)))
                a->dl_extra = 1;
            a->row = 0;
            a->row_count = (mode == 0) ? (uint8_t)(((a->ir >> 4) & 7u) + 1u) : mode_rows[mode];

            prev = a->ir_prev;
            cur = a->ir;
            if ((prev & 15u) < 2u)
                prev = 0;
            if ((cur & 15u) < 2u)
                cur = 0;
            if ((cur ^ prev) & 0x20u) {
                if (cur & 0x20u)
                    a->row = a->vscrol;
                else
                    a->row_stop_vscroll = 1;
            }
            a->hscroll_en = (uint8_t)(mode != 1 && (cur & 0x10u));
            a->pf_enabled = 1;
            a->pf_active = 1;
            /* HWREF: HRM 6.8 and 6.9 Table 17: modes 2, 3 and F send hires
             * pixel pairs, modes 0 and 1 send no playfield. */
            a->pf_hires = (uint8_t)(mode == 2 || mode == 3 || mode == 15);
            a->pf_blank = (uint8_t)(mode < 2);
        }
    }
    a->hscroll_dma = a->hscroll_en ? (uint8_t)((a->hscrol & 14u) >> 1) : 0u;
    /* HWREF: HRM 4.7 "Horizontal scrolling": HSCROL counts in color clocks;
     * the DMA moves one cycle for each 2, and bit 0 moves the picture. */
    a->hscroll_delay = (uint8_t)(a->hscroll_en && (a->hscrol & 1u));
    update_char_row(a);
    update_timing(a);
    return bus;
}

/* HWREF: HRM 4.6 "Display list" (LMS and jump address at cycles 6 and 7),
 * 4.8 "Reading interrupt status", "Triggering a DLI" (NMIST from cycle 7;
 * the DLI on the last line of the mode line; the VBI at line 248). */
static int cycle7(sally_antic *a, sally_bus *b)
{
    int bus = 0;
    if (a->dl_extra && (a->dmactl & 0x20u)) {
        uint8_t hi = sally_bus_dma_read(b, a->dlist);
        uint16_t addr = (uint16_t)(a->dl_next | ((unsigned)hi << 8));
        bus = 1;
        a->dlist = dl_inc(a->dlist);
        if (mode_of(a) == 1) {
            a->dlist = addr;
            if (a->ir & 0x40u) {
                /* JVB: wait for vertical blank. The DLI bit stays. */
                a->dl_active = 0;
                a->dl_extra = 0;
                a->ir = (uint8_t)(a->ir & ~0x4Fu);
                a->row_count = 1;
            }
        } else {
            a->scan_base = (uint16_t)(addr & 0xF000u);
            a->scan_off = (uint16_t)(addr & 0x0FFFu);
            a->dl_extra = 0;
        }
    }

    a->nmien_early = a->nmien;
    a->nmi_pending = 0;
    if (a->y == 248u) {
        /* HWREF: HRM 4.8 "System Reset NMI": /RNMI held across the start
         * of vertical blank sets NMIST bits 5 and 6 together. */
        a->nmi_pending = (uint8_t)(a->rnmi ? 0x60u : 0x40u);
        a->nmist = (uint8_t)((a->nmist | a->nmi_pending) & ~0x80u);
        a->ir_prev = a->ir;
        a->ir = (uint8_t)(a->ir & 0x20u);
    } else {
        unsigned stop = a->row_stop_vscroll ? a->vscroll_latch2 : ((a->row_count - 1u) & 15u);
        if ((a->ir & 0x80u) && a->row == stop) {
            a->nmi_pending = 0x80;
            a->nmist = (uint8_t)((a->nmist | 0x80u) & ~0x40u);
        }
    }
    a->pf_w = 0;
    a->pf_r = 0;
    a->pf_c = 0;
    return bus;
}

/* GTIA side of P/M DMA with no ANTIC P/M DMA. GTIA takes the bus data at
 * the cycles where it expects the DMA, also if ANTIC does no DMA there.
 * HWREF: HRM 6.5 "Player/missile graphics DMA":
 *   - Missile DMA on, player DMA off: the players get the bus data of
 *     cycles 2 to 5.
 *   - P/M DMA off, display list DMA on: GTIA takes the display list fetch
 *     at cycle 1 as the missile fetch, and the players get the bus data of
 *     cycles 3 to 6.
 * The cycle of each player load is from Altirra 4.40 (src/Altirra/source/
 * antic.cpp, phantom P/M DMA). GTIA applies GRACTL and VDELAY (gtia.c
 * on_pm_dma). b->data is the bus data of the previous cycle, because ANTIC
 * does cycle x before the CPU access of cycle x. */
static void phantom_player(sally_antic *a, sally_bus *b, unsigned i, uint64_t cycle)
{
    if (a->video.pm_dma)
        a->video.pm_dma(a->video.ctx, a, i, b->data, cycle);
}

/* Work at the start of cycle x < 11 of the line. Returns 1 if ANTIC uses
 * the bus. HWREF: HRM 4.13 "P/M DMA timing" (missiles at cycle 0, players
 * at cycles 2 to 5, lines 8 to 247 only; DMACTL bit 4 one-line resolution;
 * player DMA forces missile DMA), 4.14 "Display list DMA". */
static int special(sally_antic *a, sally_bus *b, uint64_t cycle)
{
    int bus = 0;
    unsigned x = a->x;
    if (x == 0) {
        a->phantom_pm = (uint8_t)((a->dmactl & 0x2Cu) == 0x20u && in_display(a));
        a->phantom_on = 0;
        a->phantom_pl = 0;
        if ((a->missile_late || (a->dmactl & 0x0Cu)) && in_display(a)) {
            uint16_t addr;
            a->missile_late = 0;
            if (a->dmactl & 0x10u)
                addr = (uint16_t)(((a->pmbase & 0xF8u) << 8) + 0x300u + a->y);
            else
                addr = (uint16_t)(((a->pmbase & 0xFCu) << 8) + 0x180u + (a->y >> 1));
            a->missile = sally_bus_dma_read(b, addr);
            bus = 1;
            if (a->video.pm_dma)
                a->video.pm_dma(a->video.ctx, a, 4u, a->missile, cycle);
            if (!(a->dmactl & 0x08u))
                a->phantom_pl = 1;
        }
        a->dl_dma_in_time = (uint8_t)((a->dmactl & 0x20u) != 0);
        a->dlist_latch = a->dlist;
    } else if (x == 1) {
        bus = cycle1(a, b);
        if (a->phantom_on && a->video.pm_dma)
            a->video.pm_dma(a->video.ctx, a, 4u, a->ir, cycle);
    } else if (x <= 5) {
        if (x >= 4u && a->phantom_on)
            phantom_player(a, b, x - 4u, cycle);
        else if (x >= 3u && a->phantom_pl)
            phantom_player(a, b, x - 3u, cycle);
        if ((a->dmactl & 0x08u) && in_display(a)) {
            unsigned i = x - 2u;
            uint16_t addr;
            if (a->dmactl & 0x10u)
                addr = (uint16_t)(((a->pmbase & 0xF8u) << 8) + 0x400u + 0x100u * i + a->y);
            else
                addr = (uint16_t)(((a->pmbase & 0xFCu) << 8) + 0x200u + 0x80u * i + (a->y >> 1));
            a->player[i] = sally_bus_dma_read(b, addr);
            bus = 1;
            if (a->video.pm_dma)
                a->video.pm_dma(a->video.ctx, a, i, a->player[i], cycle);
        }
    } else if (x == 6) {
        if (a->phantom_on)
            phantom_player(a, b, 2u, cycle);
        else if (a->phantom_pl)
            phantom_player(a, b, 3u, cycle);
        if (a->dl_extra && (a->dmactl & 0x20u)) {
            a->dl_next = sally_bus_dma_read(b, a->dlist);
            bus = 1;
            a->dlist = dl_inc(a->dlist);
        }
        a->vscroll_latch2 = a->vscrol;
    } else if (x == 7) {
        if (a->phantom_on)
            phantom_player(a, b, 3u, cycle);
        bus = cycle7(a, b);
    } else if (x == 8) {
        /* HWREF: HRM 4.8 "Enabling interrupts", "Interrupt dispatch timing"
         * NMI at cycle 8; an enable written on cycle 7
         * gives the NMI one cycle later. */
        uint8_t now, late;
        a->nmien_early2 = a->nmien;
        a->nmi_late = 0;
        /* The Reset NMI ($20) cannot be masked (HRM 4.8). */
        now = (uint8_t)(a->nmi_pending & (a->nmien_early | 0x20u));
        late = (uint8_t)(a->nmi_pending & a->nmien_early2 & ~a->nmien_early);
        if (now)
            sally_bus_assert_nmi(b, cycle);
        else if (late)
            a->nmi_late = 1;
    } else if (x == 9) {
        if (a->nmi_late)
            sally_bus_assert_nmi(b, cycle);
    } else if (x == 10) {
        uint8_t mode = mode_of(a);
        if (mode >= 2 && mode <= 7)
            memset(a->pf_char, 0, sizeof a->pf_char);
        memset(a->pf_dec, 0, sizeof a->pf_dec);
        a->last_check = 0;
    }
    return bus;
}

static void pf_fetch(sally_antic *a, sally_bus *b, uint8_t kind, int is_virtual)
{
    if (kind & SALLY_DMA_PF) {
        uint8_t v;
        if (is_virtual)
            v = b->data;
        else
            v = sally_bus_dma_read(b, (uint16_t)(a->scan_base + (a->scan_off & 0x0FFFu)));
        a->scan_off = (uint16_t)((a->scan_off + 1u) & 0x0FFFu);
        if (a->pf_w < SALLY_ANTIC_BUF)
            a->pf_data[a->pf_w] = v;
        a->pf_w++;
    }
    if (kind & SALLY_DMA_CHAR) {
        uint8_t c = (a->pf_r < SALLY_ANTIC_BUF) ? a->pf_data[a->pf_r] : 0xFFu;
        uint8_t v;
        a->pf_r++;
        if (is_virtual)
            v = b->data;
        else
            v = sally_bus_dma_read(b, (uint16_t)(a->char_row_addr + ((unsigned)(c & a->char_mask) << 3)));
        if (a->pf_c < SALLY_ANTIC_BUF)
            a->pf_char[a->pf_c] = v;
        a->pf_c++;
    }
}

/* Expansion of 2 bits for each color clock (2 pixels in a nibble) to a
 * pair of PF masks. HWREF: HRM 4.11 (modes 4, 5, D and E: %00 background,
 * %01 PF0, %10 PF1, %11 PF2, or PF3 for a mode 4 or 5 character with bit 7
 * set). */
static uint8_t expand2(unsigned nibble, unsigned pf3)
{
    static const uint8_t m[4] = {0, 1, 2, 4};
    unsigned hi = (nibble >> 2) & 3u, lo = nibble & 3u;
    uint8_t h = (hi == 3u && pf3) ? 8u : m[hi];
    uint8_t l = (lo == 3u && pf3) ? 8u : m[lo];
    return (uint8_t)((h << 4) | l);
}

/* Decodes playfield slot s (a cycle from pf_start to pf_vend - 1) of this
 * line into pf_dec. One pf_dec entry is one display cycle (2 color clocks):
 * lores: high nibble = PF mask of the first color clock, low nibble = the
 * second; hires: 4 bits, 2 bits (2 pixels) for each color clock.
 * HWREF: HRM 4.11 "Character modes", "Mapped modes", "Character sets"
 * (CHACTL invert and blank, mode 3 descenders), HRM 6.9 Table 17. The
 * picture shows 4 cycles after a bitmap fetch and 6 cycles after a name
 * fetch, as Altirra 4.40 (antic.cpp Decode). */
static void decode_slot(sally_antic *a, int s)
{
    uint8_t mode = mode_of(a);
    unsigned shift, k, sub, text, dst;
    uint8_t c, d, v = 0;
    int rel = s - a->pf_start;

    if (mode < 2 || rel < 0 || s >= a->pf_vend)
        return;
    switch (mode) {
    case 6: case 7: case 10: case 11: case 12:
        shift = 2u;
        break;
    case 8: case 9:
        shift = 3u;
        break;
    default:
        shift = 1u;
        break;
    }
    text = (mode <= 7u);
    dst = (unsigned)s + (text ? 6u : 4u);
    if (dst >= sizeof a->pf_dec)
        return;
    k = (unsigned)rel >> shift;
    sub = (unsigned)rel & ((1u << shift) - 1u);
    c = (k < SALLY_ANTIC_BUF) ? a->pf_data[k] : 0u;
    d = (text && k < SALLY_ANTIC_BUF) ? a->pf_char[k] : 0u;

    switch (mode) {
    case 2:
    case 3: {
        uint8_t hi = (c & 0x80u) ? 0xFFu : 0u;
        uint8_t inv = (uint8_t)(hi & a->chr_invert);
        uint8_t mask = 0xFFu;
        if (mode == 2) {
            /* rows 8 and 9 (vertical scroll) show only $60-$7F */
            if ((a->row & 14u) == 8u && (c & 0x60u) != 0x60u)
                mask = 0;
        } else {
            mask = (a->row >= 2u) ? 0xFFu : 0u;
            if ((a->row & 6u) == 0u && (c & 0x60u) != 0x60u)
                mask ^= 0xFFu;
        }
        d = (uint8_t)(d & (uint8_t)(~hi | a->chr_blink) & mask);
        d = (uint8_t)(d ^ inv);
        v = (uint8_t)(sub ? (d & 15u) : (d >> 4));
        break;
    }
    case 4:
    case 5:
        v = expand2(sub ? (d & 15u) : (d >> 4), c & 0x80u);
        break;
    case 6:
    case 7: {
        /* 1 bit for each color clock, color from bits 6 and 7 of the name */
        unsigned m = 1u << (c >> 6);
        unsigned bits = (d >> (6u - 2u * sub)) & 3u;
        v = (uint8_t)(((bits & 2u) ? m << 4 : 0u) | ((bits & 1u) ? m : 0u));
        break;
    }
    case 8: {
        /* 2 bits for each 4 color clocks */
        static const uint8_t m[4] = {0, 1, 2, 4};
        unsigned px = (c >> (6u - 2u * (sub >> 1))) & 3u;
        v = (uint8_t)(m[px] * 0x11u);
        break;
    }
    case 9:
        /* 1 bit for each 2 color clocks, PF0 */
        v = (uint8_t)(((c >> (7u - sub)) & 1u) ? 0x11u : 0u);
        break;
    case 10: {
        static const uint8_t m[4] = {0, 1, 2, 4};
        unsigned px = (c >> (6u - 2u * sub)) & 3u;
        v = (uint8_t)(m[px] * 0x11u);
        break;
    }
    case 11:
    case 12: {
        unsigned bits = (c >> (6u - 2u * sub)) & 3u;
        v = (uint8_t)(((bits & 2u) ? 0x10u : 0u) | ((bits & 1u) ? 0x01u : 0u));
        break;
    }
    case 13:
    case 14:
        v = expand2(sub ? (c & 15u) : (c >> 4), 0);
        break;
    default: /* 15 */
        v = (uint8_t)(sub ? (c & 15u) : (c >> 4));
        break;
    }
    a->pf_dec[dst] = v;
}

/* Sends display cycle d (color clocks 2d and 2d + 1) to pf_out.
 * HWREF: HRM 6.2 "Horizontal positions" (narrow $40-$BF, normal
 * $30-$CF, wide to $DD, ANTIC clips the wide left edge to $2C), 4.7 (odd
 * HSCROL moves the picture 1 color clock). */
static void push(sally_antic *a, unsigned d)
{
    unsigned start, end, i;
    uint8_t cur, prev, out[3];

    switch (a->dmactl & 3u) {
    case PF_NARROW:
        start = 32u;
        end = 96u;
        break;
    case PF_NORMAL:
        start = 24u;
        end = 104u;
        break;
    case PF_WIDE:
        start = 22u;
        end = 112u;
        break;
    default:
        return;
    }
    if (d < start || d >= end || a->pf_blank)
        return;
    cur = a->pf_active ? a->pf_dec[d] : 0u;
    prev = (a->pf_active && d > 0u) ? a->pf_dec[d - 1u] : 0u;
    if (a->pf_hires) {
        out[0] = (uint8_t)((prev & 3u) | SALLY_ANX_HIRES);
        out[1] = (uint8_t)(((cur >> 2) & 3u) | SALLY_ANX_HIRES);
        out[2] = (uint8_t)((cur & 3u) | SALLY_ANX_HIRES);
    } else {
        out[0] = (uint8_t)(prev & 15u);
        out[1] = (uint8_t)(cur >> 4);
        out[2] = (uint8_t)(cur & 15u);
    }
    i = a->hscroll_delay ? 0u : 1u;
    a->pf_out[2u * d] = out[i];
    a->pf_out[2u * d + 1u] = out[i + 1u];
}

static void new_line(sally_antic *a)
{
    a->x = 0;
    a->y++;
    if (a->y >= a->lines) {
        a->y = 0;
        a->frame++;
        a->dl_active = 0;
    } else if (a->y >= 248u) {
        /* HWREF: HRM 4.6 "Valid display list range": no display list from
         * line 248 to the end of the frame. */
        a->dl_active = 0;
        a->dl_extra = 0;
    }
    a->pf_w = 0;
    a->pf_r = 0;
    a->pf_c = 0;
    memset(a->pf_out, 0, sizeof a->pf_out);
}

/* Does the cycle a->next. On entry, b->data is the data bus value of the
 * cycle before. */
static void step(sally_antic *a, sally_bus *b)
{
    uint64_t cycle = a->next;
    uint8_t p;
    int bus = 0;
    unsigned i;

    if (a->post) {
        pf_fetch(a, b, a->post, 1);
        a->post = 0;
    }

    a->x++;
    if (a->x >= SALLY_ANTIC_CYCLES) {
        if (a->video.line_end)
            a->video.line_end(a->video.ctx, a, cycle);
        new_line(a);
        a->line_start = cycle;
    }

    /* HWREF: HRM 4.11 "Character sets": a CHBASE write has its effect 2
     * cycles after the write. */
    for (i = 0; i < 2; i++) {
        if (a->chbase_q_at[i] <= cycle) {
            a->chbase = a->chbase_q_val[i];
            a->chbase_q_at[i] = SALLY_NEVER;
            update_font(a);
            update_char_row(a);
        }
    }

    if (a->x <= 10u)
        bus = special(a, b, cycle);

    /* Playfield output (see antic.h): the bitmap of slot x - 1 and the
     * character data of slot x - 4 are now in the line buffers. */
    if (a->x >= 1u && mode_of(a) >= 8u)
        decode_slot(a, (int)a->x - 1);
    else if (a->x >= 4u)
        decode_slot(a, (int)a->x - 4);
    push(a, a->x);

    p = a->pat[a->x];
    if (p & (SALLY_DMA_PF | SALLY_DMA_CHAR)) {
        if (p & SALLY_DMA_VIRTUAL)
            a->post = (uint8_t)(p & (SALLY_DMA_PF | SALLY_DMA_CHAR));
        else
            pf_fetch(a, b, p, 0);
    }
    /* HWREF: HRM 4.14 "Memory refresh DMA", 2.3: the RAM does not
     * drive the bus during refresh, so b->data does not change. */
    a->halt = (uint8_t)(bus || (p & SALLY_DMA_HALT));
    a->next = cycle + 1u;
}

int sally_antic_clock(void *ctx, sally_bus *b)
{
    sally_antic *a = (sally_antic *)ctx;
    while (a->next <= b->cycle)
        step(a, b);
    return a->halt;
}

void sally_antic_sync(sally_antic *a, sally_bus *b)
{
    while (a->next < b->cycle)
        step(a, b);
}

/* HWREF: HRM 4.2 (power-on: NMIEN, DMACTL cleared; PENV $FF; NMIST $7F;
 * on the 800, only power-on resets ANTIC). */
void sally_antic_power_on(sally_antic *a, sally_bus *b, int pal)
{
    memset(a, 0, sizeof *a);
    a->lines = pal ? SALLY_ANTIC_LINES_PAL : SALLY_ANTIC_LINES_NTSC;
    a->penv = 0xFF;
    a->nmist = 0x7F;
    a->chbase_q_at[0] = SALLY_NEVER;
    a->chbase_q_at[1] = SALLY_NEVER;
    a->chr_blink = 0xFF;
    /* The first step goes to line 0, cycle 0 of frame 0. */
    a->x = SALLY_ANTIC_CYCLES - 1u;
    a->y = a->lines - 1u;
    a->frame = UINT64_MAX;
    a->next = b->cycle;
    update_font(a);
    update_timing(a);
}

void sally_antic_set_video(sally_antic *a, sally_antic_video video)
{
    a->video = video;
}

int sally_antic_attach(sally_antic *a, sally_bus *b)
{
    sally_io_dev dev;
    dev.read = sally_antic_read;
    dev.write = sally_antic_write;
    dev.ctx = a;
    if (sally_bus_attach(b, 0xD4u, dev) != 0)
        return -1;
    sally_bus_set_clock(b, sally_antic_clock, a);
    return 0;
}

/* HWREF: HRM 4.1 (only address bits 0 to 3 decode; other addresses read
 * $FF), 4.10 "VCOUNT" (the new value from cycle 111; $00 from
 * cycle 112 of the last line), 4.8 "Reading interrupt status". */
uint8_t sally_antic_read(void *ctx, sally_bus *b, uint16_t addr)
{
    sally_antic *a = (sally_antic *)ctx;
    (void)b;
    switch (addr & 0x0Fu) {
    case 0x0B: {
        uint32_t y = a->y;
        if (a->x >= 111u) {
            y++;
            if (a->x >= 112u && y >= a->lines)
                y = 0;
        }
        return (uint8_t)(y >> 1);
    }
    case 0x0C:
        return a->penh;
    case 0x0D:
        return a->penv;
    case 0x0F:
        return a->nmist;
    default:
        return 0xFF;
    }
}

/* HWREF: HRM 4.9 "WSYNC". RDY goes low 2 cycles after the
 * write (the CPU gets one more cycle) and goes high at cycle 105 of this
 * line (write on cycle 103 or before) or of the next line (104 or after).
 * The second write of a read-modify-write to WSYNC does not start a new
 * wait, except on cycle 104 after a write on cycle 103. */
static void wsync(sally_antic *a, sally_bus *b)
{
    uint64_t now = b->cycle;
    uint64_t line0 = now - a->x;
    uint64_t from = now + 2u;
    uint64_t until = (a->x <= 103u) ? line0 + 105u : line0 + SALLY_ANTIC_CYCLES + 105u;
    if (b->rdy_until > b->rdy_from && b->rdy_until >= from) {
        if (until > b->rdy_until)
            b->rdy_until = until;
    } else {
        b->rdy_from = from;
        b->rdy_until = until;
    }
}

void sally_antic_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    sally_antic *a = (sally_antic *)ctx;
    uint16_t reg = (uint16_t)(0xD400u | (addr & 0x0Fu));
    if (a->log && sally_reglog_wanted(reg))
        sally_reglog_add(a->log, a->frame, a->y, a->x, reg, value);
    switch (addr & 0x0Fu) {
    case 0x00: /* DMACTL */
        value &= 0x3Fu;
        if (value != a->dmactl) {
            latch_edges(a);
            /* HWREF: HRM 4.13 "P/M DMA enable timing": a write on
             * cycle 113 does not stop the missile DMA of the next line. */
            if (a->x == 113u && !(value & 0x0Cu) && (a->dmactl & 0x0Cu) && a->y >= 7u && a->y < 247u)
                a->missile_late = 1;
            a->dmactl = value;
            update_timing(a);
        }
        break;
    case 0x01: /* CHACTL */
        a->chactl = (uint8_t)(value & 0x07u);
        /* HWREF: HRM 4.11 "Character sets": bit 1 inverts, bit 0 blanks the
         * characters with bit 7 set. */
        a->chr_invert = (value & 2u) ? 0xFFu : 0u;
        a->chr_blink = (value & 1u) ? 0u : 0xFFu;
        update_char_row(a);
        break;
    case 0x02: /* DLISTL */
        a->dlist = (uint16_t)((a->dlist & 0xFF00u) | value);
        break;
    case 0x03: /* DLISTH */
        a->dlist = (uint16_t)((a->dlist & 0x00FFu) | ((unsigned)value << 8));
        break;
    case 0x04: /* HSCROL */
        value &= 0x0Fu;
        if (value != a->hscrol) {
            /* HWREF: HRM 4.7: a change of bit 0 moves the picture at once. */
            if (a->hscroll_en && ((value ^ a->hscrol) & 1u))
                a->hscroll_delay = (uint8_t)(value & 1u);
            if (a->hscroll_en && ((value ^ a->hscrol) & 14u)) {
                latch_edges(a);
                a->hscroll_dma = (uint8_t)((value & 14u) >> 1);
                update_timing(a);
            }
            a->hscrol = value;
        }
        break;
    case 0x05: /* VSCROL */
        a->vscrol = (uint8_t)(value & 0x0Fu);
        /* HWREF: HRM 4.7, 4.8: the end row uses VSCROL up to cycle 108. */
        if (a->x >= 1u && a->x < 109u)
            a->vscroll_latch = a->vscrol;
        break;
    case 0x07: /* PMBASE */
        a->pmbase = (uint8_t)(value & 0xFCu);
        break;
    case 0x09: /* CHBASE */
        if (a->chbase_q_at[0] == SALLY_NEVER) {
            a->chbase_q_val[0] = value;
            a->chbase_q_at[0] = b->cycle + 2u;
        } else {
            a->chbase_q_val[1] = value;
            a->chbase_q_at[1] = b->cycle + 2u;
        }
        break;
    case 0x0A: /* WSYNC */
        wsync(a, b);
        break;
    case 0x0E: /* NMIEN */
        a->nmien = (uint8_t)(value & 0xC0u);
        break;
    case 0x0F: /* NMIRES: clears the status, not a pending NMI (HRM 4.8) */
        a->nmist = 0x1F;
        if (a->x == 7u && a->nmi_pending)
            a->nmist |= a->nmi_pending;
        break;
    default:
        break;
    }
}

void sally_antic_set_reset_key(sally_antic *a, int held)
{
    a->rnmi = (uint8_t)(held != 0);
}
