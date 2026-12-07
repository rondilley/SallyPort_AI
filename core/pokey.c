/*
 * pokey.c - SallyPort POKEY. Refer to pokey.h for the model.
 *
 * Cycle convention. step(p, c) does machine cycle c. A register access on
 * cycle c sees the cycles before c (done == c). A change that step(c) makes
 * shows to the CPU from cycle c + 1.
 */
#include "pokey.h"

#include "antic.h"

#include <string.h>

/* IRQST and IRQEN bits (HRM chapter 14, IRQEN and IRQST) */
#define IRQ_T1 0x01u
#define IRQ_T2 0x02u
#define IRQ_T4 0x04u
#define IRQ_SERDONE 0x08u
#define IRQ_KEY 0x40u
#define IRQ_BREAK 0x80u

static void catch_up(sally_pokey *p, uint64_t until);

/* AUDF value for a reload on cycle r. HWREF: HRM 5.3 "Reload timing" (a
 * write must occur a minimum of 1 cycle before the reload). */
static uint8_t audf_for(const sally_pokey *p, unsigned i, uint64_t r)
{
    return (p->audf_at[i] < r) ? p->audf[i] : p->audf_old[i];
}

/* IRQEN as written on or before cycle x. */
static uint8_t irqen_as_of(const sally_pokey *p, uint64_t x)
{
    unsigned i = p->irqen_n;
    while (i > 0u) {
        i--;
        if (p->irqen_cyc[i] <= x)
            return p->irqen_val[i];
    }
    return p->irqen_base;
}

/* IRQEN bits in effect for an interrupt that shows on cycle v.
 * HWREF: HRM 5.7 "Enable/disable timing": an enable must occur a minimum of
 * 4 cycles before the source shows, a disable a minimum of 2 cycles
 * before. The model: a bit latches only if it is
 * set in IRQEN as of v - 4 and as of v - 2. The HRM does not give the case
 * of two writes in 4 cycles; this model gives one result for it. */
static uint8_t irqen_for(const sally_pokey *p, uint64_t v)
{
    uint64_t a = v >= 4u ? v - 4u : 0u, b = v >= 2u ? v - 2u : 0u;
    return (uint8_t)(irqen_as_of(p, a) & irqen_as_of(p, b));
}

static void irqen_push(sally_pokey *p, uint8_t value, uint64_t w)
{
    unsigned i;
    if (p->irqen_n == 4u) {
        p->irqen_base = p->irqen_val[0];
        for (i = 0; i < 3u; i++) {
            p->irqen_val[i] = p->irqen_val[i + 1u];
            p->irqen_cyc[i] = p->irqen_cyc[i + 1u];
        }
        p->irqen_n = 3;
    }
    p->irqen_val[p->irqen_n] = value;
    p->irqen_cyc[p->irqen_n] = w;
    p->irqen_n++;
}

/* HWREF: HRM 5.7 "Interrupt enable/status": the IRQ line stays asserted
 * while one latched interrupt is pending. Bit 3 has no latch: it follows
 * the serial output state, and the serial output is always idle in this
 * model. */
static void update_line(sally_pokey *p, uint64_t v)
{
    uint8_t line = (uint8_t)(p->pending != 0u || (p->irqen & IRQ_SERDONE) != 0u);
    if (line != p->irq_line) {
        p->irq_line = line;
        sally_bus_set_irq_at(p->bus, SALLY_IRQ_POKEY, line, v);
    }
}

static void raise(sally_pokey *p, uint8_t bit, uint64_t v)
{
    if (irqen_for(p, v) & bit) {
        p->pending = (uint8_t)(p->pending | bit);
        update_line(p, v);
    }
}

/* HWREF: HRM 5.3 "Distortion (waveform) selection", Table 8, and "Audio
 * channel noise delays" (a noise bit arrives at channel 1, 2, 3 and 4 one
 * cycle apart). */
static void audio_clock(sally_pokey *p, unsigned i)
{
    uint8_t a = p->audc[i];
    if (!(a & 0x80u) && !((p->h5 >> i) & 1u))
        return;
    if (a & 0x20u)
        p->ff[i] ^= 1u;
    else if (a & 0x40u)
        p->ff[i] = (uint8_t)((p->h4 >> i) & 1u);
    else
        p->ff[i] = (uint8_t)((p->h17 >> i) & 1u);
}

/* The output level of channel i: its volume if its output is 1, else 0.
 * HWREF: HRM 5.3 "Volume control", "Volume-only mode", "High-pass filter"
 * (the high-pass flip-flop is 1 when the filter is off, and the XOR stays). */
static uint8_t channel_level(const sally_pokey *p, unsigned i)
{
    unsigned o;
    if (p->audc[i] & 0x10u)
        o = 1u;
    else
        o = (unsigned)p->ff[i] ^ (i < 2 ? (unsigned)p->hp[i] : 0u);
    return (uint8_t)(o ? (p->audc[i] & 0x0Fu) : 0u);
}

/* Linear sum of the channel levels. The non-linear mixer of HRM 5.3 is an
 * output stage (audio stage 1), not part of this model. */
static uint8_t compute_level(const sally_pokey *p)
{
    unsigned i, sum = 0;
    for (i = 0; i < 4; i++)
        sum += channel_level(p, i);
    return (uint8_t)sum;
}

static void log_step(sally_audio_log *log, uint64_t cycle, uint8_t level)
{
    if (log->count < log->cap) {
        log->steps[log->count].cycle = cycle;
        log->steps[log->count].level = level;
        log->count++;
    } else {
        log->lost++;
    }
}

/* A timer signal on cycle c: IRQST and the audio pulse show from c + 1.
 * HWREF: HRM 5.3 "Reload timing" (the reload is 1 cycle before the IRQST
 * change), "High-pass filter" (channel 3 clocks the channel 1 flip-flop,
 * channel 4 clocks channel 2). */
static void timer_signal(sally_pokey *p, unsigned i, uint64_t c)
{
    static const uint8_t bit[4] = {IRQ_T1, IRQ_T2, 0u, IRQ_T4};
    if (bit[i])
        raise(p, bit[i], c + 1u);
    audio_clock(p, i);
    if (i == 2u && (p->audctl & 0x04u))
        p->hp[0] = p->ff[0];
    if (i == 3u && (p->audctl & 0x02u))
        p->hp[1] = p->ff[1];
    p->level_dirty = 1;
}

static void reload(sally_pokey *p, unsigned i, uint64_t c)
{
    p->cnt[i] = audf_for(p, i, c);
    p->busy[i] = 0;
    p->skip[i] = 1;
}

/* HWREF: HRM 5.8 "Scan algorithm" (states 0, 1, 3 and 2), "Keyboard
 * overruns", "Control/Shift/Break scan" (scan codes $00, $10 and $30).
 * In state 2, a key that is down again goes back to state 3, as in Altirra
 * 4.40 (pokey.cpp); the HRM text does not give this case. */
static void key_scan(sally_pokey *p, uint64_t c)
{
    uint64_t v = c + 1u;
    unsigned kc, key, match;
    if (!(p->skctl & 0x02u))
        return;
    kc = p->scan_ctr;
    p->scan_ctr = (uint8_t)((p->scan_ctr + 1u) & 0x3Fu);
    if (kc == 0x00u)
        p->ctrl_latch = p->ctrl;
    else if (kc == 0x10u)
        p->shift_latch = p->shift;
    else if (kc == 0x30u) {
        if (p->brk && !p->brk_latch)
            raise(p, IRQ_BREAK, v);
        p->brk_latch = p->brk;
    }
    key = (unsigned)((p->keys >> kc) & 1u);
    match = (kc == p->scan_cmp) || !(p->skctl & 0x01u);
    switch (p->scan_state) {
    case 0:
        if (key) {
            p->scan_cmp = (uint8_t)kc;
            p->scan_state = 1;
        }
        break;
    case 1:
        if (key && match) {
            p->scan_state = 3;
            p->kbcode = (uint8_t)(kc | (p->shift_latch ? 0x40u : 0u) | (p->ctrl_latch ? 0x80u : 0u));
            p->key_down = 1;
            if (irqen_for(p, v) & IRQ_KEY) {
                if (p->pending & IRQ_KEY)
                    p->skstat_err = (uint8_t)(p->skstat_err & ~0x40u);
                else
                    raise(p, IRQ_KEY, v);
            }
        } else if (key || match) {
            p->scan_state = 0;
        }
        break;
    case 3:
        if (match && !key)
            p->scan_state = 2;
        break;
    default: /* 2 */
        if (match) {
            if (key) {
                p->scan_state = 3;
            } else {
                p->key_down = 0;
                p->scan_state = 0;
            }
        }
        break;
    }
}

/* HWREF: HRM 5.9 "Polling mechanism", chapter 14 POT0-POT7 and ALLPOT: the
 * counters count up to the pot value or 228. */
static void pot_tick(sally_pokey *p)
{
    unsigned i;
    if (!p->allpot)
        return;
    p->pot_ctr++;
    for (i = 0; i < 8; i++) {
        uint8_t m = (uint8_t)(1u << i);
        if (!(p->allpot & m))
            continue;
        p->pot[i] = p->pot_ctr;
        if (p->pot_ctr >= p->pot_in[i] || p->pot_ctr >= 228u)
            p->allpot = (uint8_t)(p->allpot & ~m);
    }
}

/* HWREF: HRM 5.5 (the counters shift 1 bit each cycle; RANDOM is the
 * inverse of the shift register; 9-bit polynomial 1+x^4+x^9, 17-bit
 * 1+x^12+x^17, 4-bit 1+x^3+x^4, 5-bit 1+x^3+x^5), "Initialization behavior"
 * (in initialization mode, 1s go into RANDOM from the left).
 * p17 holds the RANDOM view. Its form gives the RANDOM table of HRM
 * chapter 14 and the WSYNC sequence 00 DF EE 16 B9 of HRM 5.5 (test_pokey).
 * p4 and p5 are XNOR registers that start at 0 and give the HRM 5.5 bit
 * patterns. */
static void poly_step(sally_pokey *p, uint64_t c)
{
    if (c >= p->poly_from) {
        p->poly_init = p->poly_init_next;
        p->poly_from = SALLY_NEVER;
    }
    if (p->poly_init) {
        p->p17 = (p->p17 >> 1) | 0x10100u;
        p->p4 = 0;
        p->p5 = 0;
    } else {
        uint32_t nb = (p->p17 ^ (p->p17 >> 5)) & 1u;
        p->p17 >>= 1;
        if (p->audctl & 0x80u)
            p->p17 = (p->p17 & ~0x100u) | (nb << 8);
        else
            p->p17 |= nb << 16;
        p->p4 = (uint8_t)((p->p4 >> 1) | ((1u ^ ((p->p4 ^ (p->p4 >> 1)) & 1u)) << 3));
        p->p5 = (uint8_t)((p->p5 >> 1) | ((1u ^ ((p->p5 ^ (p->p5 >> 2)) & 1u)) << 4));
    }
    p->h4 = (uint8_t)((((unsigned)p->h4 << 1) | (p->p4 & 1u)) & 0x0Fu);
    p->h5 = (uint8_t)((((unsigned)p->h5 << 1) | (p->p5 & 1u)) & 0x0Fu);
    p->h17 = (uint8_t)((((unsigned)p->h17 << 1) | (~p->p17 & 1u)) & 0x0Fu);
}

static void step(sally_pokey *p, uint64_t c)
{
    unsigned i;
    int e64 = 0, e15 = 0, slow;
    int linked12 = (p->audctl & 0x10u) != 0, linked34 = (p->audctl & 0x08u) != 0;

    poly_step(p, c);

    /* HWREF: HRM 5.4, Table 9 (divide by 28 and 114), 5.2 "Clock reset
     * timing". */
    if (c == p->next64) {
        e64 = 1;
        p->next64 += 28u;
    }
    if (c == p->next15) {
        e15 = 1;
        p->next15 += 114u;
    }
    slow = (p->audctl & 0x01u) ? e15 : e64;

    /* HWREF: HRM 5.3 "Resetting the timers" (reload, output flip-flops to
     * 1, no signal), "STIMER preemption". */
    if (c == p->stimer_at) {
        for (i = 0; i < 4; i++) {
            reload(p, i, c);
            p->clk_at[i] = SALLY_NEVER;
            p->ff[i] = 1;
        }
        p->lo_reload_at[0] = p->lo_reload_at[1] = SALLY_NEVER;
        p->stimer_at = SALLY_NEVER;
        p->level_dirty = 1;
    }

    /* HWREF: HRM 5.3 "Linked timers": the high timer reloads the two. */
    for (i = 0; i < 2; i++) {
        if (c == p->lo_reload_at[i]) {
            reload(p, 2u * i, c);
            p->lo_reload_at[i] = SALLY_NEVER;
        }
    }
    for (i = 0; i < 4; i++) {
        if (c == p->sig_at[i]) {
            p->sig_at[i] = SALLY_NEVER;
            timer_signal(p, i, c);
            if (p->sig_reload[i])
                reload(p, i, c);
        }
    }

    /* HWREF: HRM 5.3 "Countdown timers", "Timer period", "Linked timers",
     * "Linked timer fire timing". */
    for (i = 0; i < 4; i++) {
        int clk, low = (i == 0u && linked12) || (i == 2u && linked34);
        int high = (i == 1u && linked12) || (i == 3u && linked34);
        if (i == 0u)
            clk = (p->audctl & 0x40u) ? 1 : slow;
        else if (i == 2u)
            clk = (p->audctl & 0x20u) ? 1 : slow;
        else
            clk = high ? (c == p->clk_at[i]) : slow;
        if (!clk || p->busy[i] || p->skip[i])
            continue;
        if (p->cnt[i] != 0u) {
            p->cnt[i]--;
            continue;
        }
        if (p->stimer_at != SALLY_NEVER)
            continue; /* STIMER preemption */
        p->sig_at[i] = c + 3u;
        if (low) {
            p->cnt[i] = 0xFFu;
            p->sig_reload[i] = 0;
            p->clk_at[i + 1u] = c + 3u;
        } else {
            p->busy[i] = 1;
            p->sig_reload[i] = 1;
            if (high)
                p->lo_reload_at[i / 2u] = c + 3u;
        }
    }
    for (i = 0; i < 4; i++)
        p->skip[i] = 0;

    if (c == p->next_scan) {
        p->next_scan += 114u;
        key_scan(p, c);
        if (!(p->skctl & 0x04u))
            pot_tick(p);
    }
    if ((p->skctl & 0x04u) && (p->skctl & 0x03u))
        pot_tick(p);

    if (p->level_dirty) {
        uint8_t l = compute_level(p);
        p->level_dirty = 0;
        if (l != p->level) {
            p->level = l;
            if (p->audio != NULL)
                log_step(p->audio, c + 1u, l);
        }
        for (i = 0; i < 4; i++) {
            uint8_t cl = channel_level(p, i);
            if (cl != p->chan_level[i]) {
                p->chan_level[i] = cl;
                if (p->chan_audio[i] != NULL)
                    log_step(p->chan_audio[i], c + 1u, cl);
            }
        }
    }
}

/* The polynomial counters only, for the n cycles from p->done. The caller
 * makes sure that no mode change (poly_from) is in these cycles. The same
 * operations as poly_step. */
static void poly_run(sally_pokey *p, uint64_t n)
{
    uint32_t p17 = p->p17;
    unsigned p4 = p->p4, p5 = p->p5, h4 = p->h4, h5 = p->h5, h17 = p->h17;
    uint64_t k;
    if (p->poly_init) {
        for (k = 0; k < n && k < 17u; k++) {
            p17 = (p17 >> 1) | 0x10100u;
            h17 = ((h17 << 1) | (~p17 & 1u)) & 0x0Fu;
        }
        p4 = 0;
        p5 = 0;
        h4 = (n >= 4u) ? 0u : (h4 << n) & 0x0Fu;
        h5 = (n >= 4u) ? 0u : (h5 << n) & 0x0Fu;
        if (n > 17u)
            h17 = 0; /* p17 is all 1s after 17 cycles */
    } else {
        int nine = (p->audctl & 0x80u) != 0;
        /* All cycles but the last 4: several bits in one operation. The
         * histories h4, h5 and h17 hold 4 bits, thus the last 4 cycles
         * (below) set them fully. 17-bit: bit t + 17 = bit t XOR bit t + 5
         * (12 bits at a time). 9-bit: the same in bits 0 to 8 with bit t + 9
         * (4 at a time), and bits 9 to 16 shift out. 4-bit: bit t + 4 = NOT
         * (bit t XOR bit t + 1). 5-bit: bit t + 5 = NOT (bit t XOR bit t + 2)
         * (3 at a time). */
        uint64_t m = n > 4u ? n - 4u : 0u;
        n -= m;
        if (m) {
            uint64_t j = m;
            if (nine) {
                uint32_t hi = m < 32u ? (p17 >> m) & ~0x1FFu : 0u, lo = p17 & 0x1FFu;
                for (; j >= 4u; j -= 4u)
                    lo = (lo >> 4) | (((lo ^ (lo >> 5)) & 0xFu) << 5);
                for (; j > 0u; j--)
                    lo = (lo >> 1) | (((lo ^ (lo >> 5)) & 1u) << 8);
                p17 = hi | lo;
            } else {
                for (; j >= 12u; j -= 12u)
                    p17 = (p17 >> 12) | (((p17 ^ (p17 >> 5)) & 0xFFFu) << 5);
                for (; j > 0u; j--)
                    p17 = (p17 >> 1) | (((p17 ^ (p17 >> 5)) & 1u) << 16);
            }
            for (j = m; j >= 3u; j -= 3u) {
                p4 = (p4 >> 3) | ((~(p4 ^ (p4 >> 1)) & 7u) << 1);
                p5 = (p5 >> 3) | ((~(p5 ^ (p5 >> 2)) & 7u) << 2);
            }
            for (; j > 0u; j--) {
                p4 = (p4 >> 1) | ((1u ^ ((p4 ^ (p4 >> 1)) & 1u)) << 3);
                p5 = (p5 >> 1) | ((1u ^ ((p5 ^ (p5 >> 2)) & 1u)) << 4);
            }
        }
        for (k = 0; k < n; k++) {
            uint32_t nb = (p17 ^ (p17 >> 5)) & 1u;
            p17 >>= 1;
            if (nine)
                p17 = (p17 & ~0x100u) | (nb << 8);
            else
                p17 |= nb << 16;
            p4 = (p4 >> 1) | ((1u ^ ((p4 ^ (p4 >> 1)) & 1u)) << 3);
            p5 = (p5 >> 1) | ((1u ^ ((p5 ^ (p5 >> 2)) & 1u)) << 4);
            h4 = ((h4 << 1) | (p4 & 1u)) & 0x0Fu;
            h5 = ((h5 << 1) | (p5 & 1u)) & 0x0Fu;
            h17 = ((h17 << 1) | (~p17 & 1u)) & 0x0Fu;
        }
    }
    p->p17 = p17;
    p->p4 = (uint8_t)p4;
    p->p5 = (uint8_t)p5;
    p->h4 = (uint8_t)h4;
    p->h5 = (uint8_t)h5;
    p->h17 = (uint8_t)h17;
}

static void ev_min(uint64_t *ev, uint64_t x, uint64_t c)
{
    if (x >= c && x < *ev)
        *ev = x;
}

/* The first cycle from c on which step() can do more than the polynomial
 * counters: a clock, a timer event, a scan, a mode change, an audio level
 * change, the borrow of a 1.79 MHz timer, or a fast pot scan. Speed only:
 * catch_up gives the same result as a step on each cycle. */
static uint64_t next_event(const sally_pokey *p, uint64_t c)
{
    uint64_t ev = SALLY_NEVER;
    unsigned i;
    if (p->level_dirty || ((p->skctl & 0x04u) && (p->skctl & 0x03u) && p->allpot))
        return c;
    /* A 1.79 MHz timer (channel 1 or 3, AUDCTL bits 6 and 5) counts down
     * on each cycle and has its borrow on cycle c + cnt. A busy timer has
     * its next event at sig_at. STIMER preemption: a step on each cycle. */
    for (i = 0; i < 2; i++) {
        if (p->audctl & (0x40u >> i)) {
            if (p->stimer_at != SALLY_NEVER)
                return c;
            if (!p->busy[2u * i])
                ev_min(&ev, c + p->cnt[2u * i], c);
        }
    }
    ev_min(&ev, p->next64, c);
    ev_min(&ev, p->next15, c);
    ev_min(&ev, p->next_scan, c);
    ev_min(&ev, p->poly_from, c);
    ev_min(&ev, p->stimer_at, c);
    ev_min(&ev, p->lo_reload_at[0], c);
    ev_min(&ev, p->lo_reload_at[1], c);
    for (i = 0; i < 4; i++) {
        ev_min(&ev, p->sig_at[i], c);
        ev_min(&ev, p->clk_at[i], c);
    }
    return ev;
}

/* Does the cheap work of the cycles cheap_done to done - 1: the 1.79 MHz
 * timers count, the polynomial counters shift. */
static void settle(sally_pokey *p)
{
    uint64_t n = p->done - p->cheap_done;
    unsigned i;
    if (n == 0u)
        return;
    for (i = 0; i < 2; i++)
        if ((p->audctl & (0x40u >> i)) && !p->busy[2u * i])
            p->cnt[2u * i] = (uint8_t)(p->cnt[2u * i] - n);
    poly_run(p, n);
    p->cheap_done = p->done;
}

/* The cycles before "until". A cycle with an event gets a full step. A
 * cycle with no event only moves "done"; settle does its work later. */
static void catch_up(sally_pokey *p, uint64_t until)
{
    while (p->done < until) {
        if (p->done < p->ev_at) {
            p->done = p->ev_at < until ? p->ev_at : until;
            continue;
        }
        settle(p);
        step(p, p->done++);
        p->cheap_done = p->done;
        p->ev_at = next_event(p, p->done);
    }
}

static void sync_hook(void *ctx, sally_bus *b, uint64_t t)
{
    (void)b;
    catch_up((sally_pokey *)ctx, t);
}

void sally_pokey_sync(sally_pokey *p)
{
    catch_up(p, p->bus->cycle);
    settle(p);
}

void sally_pokey_power_on(sally_pokey *p, sally_bus *b)
{
    unsigned i;
    sally_audio_log *audio = p->audio;
    memset(p, 0, sizeof *p);
    p->audio = audio;
    p->bus = b;
    p->done = b->cycle;
    p->cheap_done = b->cycle;
    p->ev_at = 0; /* a full step first */
    p->stimer_at = SALLY_NEVER;
    for (i = 0; i < 4; i++) {
        p->sig_at[i] = SALLY_NEVER;
        p->clk_at[i] = SALLY_NEVER;
    }
    p->lo_reload_at[0] = p->lo_reload_at[1] = SALLY_NEVER;
    p->next64 = p->next15 = p->next_scan = SALLY_NEVER;
    p->poly_from = SALLY_NEVER;
    p->poly_init = p->poly_init_next = 1;
    p->p17 = 0x1FFFFu;
    p->hp[0] = p->hp[1] = 1;
    p->skstat_err = 0xE0u;
    p->allpot = 0xFFu;
    for (i = 0; i < 8; i++)
        p->pot_in[i] = 228u;
}

int sally_pokey_attach(sally_pokey *p, sally_bus *b)
{
    sally_io_dev dev;
    dev.read = sally_pokey_read;
    dev.write = sally_pokey_write;
    dev.ctx = p;
    if (sally_bus_attach(b, 0xD2u, dev) != 0)
        return -1;
    b->sync = sync_hook;
    b->sync_ctx = p;
    return 0;
}

/* HWREF: HRM 5.1 (16 registers, mirrored; an address with no read register
 * gives $FF), chapter 14 POKEY registers. */
uint8_t sally_pokey_read(void *ctx, sally_bus *b, uint16_t addr)
{
    sally_pokey *p = (sally_pokey *)ctx;
    unsigned r = addr & 0x0Fu;
    catch_up(p, b->cycle);
    settle(p);
    if (r < 8u)
        return p->pot[r];
    switch (r) {
    case 0x08:
        return p->allpot;
    case 0x09:
        return p->kbcode;
    case 0x0A:
        return (uint8_t)(p->p17 >> 1);
    case 0x0D:
        return p->serin;
    case 0x0E: /* 0 = pending; bit 3 = 0: serial output idle */
        return (uint8_t)(~(unsigned)p->pending & 0xF7u);
    case 0x0F:
        return (uint8_t)(p->skstat_err | 0x10u | (p->shift_latch ? 0u : 0x08u) | (p->key_down ? 0u : 0x04u) |
                         0x03u);
    default:
        return 0xFFu;
    }
}

void sally_pokey_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    sally_pokey *p = (sally_pokey *)ctx;
    unsigned r = addr & 0x0Fu;
    uint64_t w = b->cycle;
    if (p->log != NULL && p->antic != NULL && sally_reglog_wanted((uint16_t)(0xD200u | r)))
        sally_reglog_add(p->log, p->antic->frame, p->antic->y, p->antic->x, (uint16_t)(0xD200u | r), value);
    catch_up(p, w);
    settle(p);
    /* The write can change the next event: a full step on the next cycle
     * finds it again. */
    p->ev_at = p->done;
    if (r < 8u) {
        unsigned i = r >> 1;
        if (r & 1u) {
            p->audc[i] = value;
            p->level_dirty = 1;
        } else {
            p->audf_old[i] = audf_for(p, i, w);
            p->audf[i] = value;
            p->audf_at[i] = w;
        }
        return;
    }
    switch (r) {
    case 0x08:
        p->audctl = value;
        if (!(value & 0x04u))
            p->hp[0] = 1;
        if (!(value & 0x02u))
            p->hp[1] = 1;
        p->level_dirty = 1;
        break;
    case 0x09: /* STIMER: HRM 5.3 "Reload timing" (first reload on W + 3) */
        p->stimer_at = w + 3u;
        break;
    case 0x0A: /* SKRES: chapter 14 (SKSTAT bits 7 to 5) */
        p->skstat_err = 0xE0u;
        break;
    case 0x0B: /* POTGO: chapter 14 */
        p->pot_ctr = 0;
        memset(p->pot, 0, sizeof p->pot);
        p->allpot = 0xFFu;
        break;
    case 0x0E: /* IRQEN: HRM 5.7, chapter 14 (a disable clears the bit) */
        irqen_push(p, value, w);
        p->irqen = value;
        p->pending = (uint8_t)(p->pending & value);
        update_line(p, w);
        break;
    case 0x0F: { /* SKCTL */
        int was_init = (p->skctl & 0x03u) == 0u, init = (value & 0x03u) == 0u;
        p->skctl = value;
        if (init && !was_init) {
            /* HWREF: HRM 5.2 "Initialization mode" */
            p->next64 = p->next15 = p->next_scan = SALLY_NEVER;
            p->poly_from = w + 1u;
            p->poly_init_next = 1;
        } else if (!init && was_init) {
            /* HWREF: HRM 5.2 "Clock reset timing": a period 0 timer IRQ
             * shows 24 (64 kHz) or 83 (15 kHz) cycles after the write.
             * The keyboard scan uses the 15 kHz clock 2 cycles after the
             * timer clock, as in Altirra 4.40 (pokey.cpp: W + 81). */
            p->next64 = w + 20u;
            p->next15 = w + 79u;
            p->next_scan = w + 81u;
            p->poly_from = w + 1u;
            p->poly_init_next = 0;
        }
        if (!(value & 0x02u)) {
            /* HWREF: HRM 5.8 "Keyboard scan enable" */
            p->scan_state = 0;
            p->scan_ctr = 0;
            p->key_down = 0;
        }
        break;
    }
    default: /* $0C unused, $0D SEROUT: the serial port is not in the model */
        break;
    }
}

void sally_pokey_set_key(sally_pokey *p, unsigned code, int pressed)
{
    uint64_t m = (uint64_t)1u << (code & 0x3Fu);
    catch_up(p, p->bus->cycle);
    p->keys = pressed ? (p->keys | m) : (p->keys & ~m);
}

void sally_pokey_set_shift(sally_pokey *p, int pressed)
{
    catch_up(p, p->bus->cycle);
    p->shift = (uint8_t)(pressed != 0);
}

void sally_pokey_set_ctrl(sally_pokey *p, int pressed)
{
    catch_up(p, p->bus->cycle);
    p->ctrl = (uint8_t)(pressed != 0);
}

void sally_pokey_set_break(sally_pokey *p, int pressed)
{
    catch_up(p, p->bus->cycle);
    p->brk = (uint8_t)(pressed != 0);
}

void sally_pokey_set_pot(sally_pokey *p, unsigned index, uint8_t value)
{
    catch_up(p, p->bus->cycle);
    p->pot_in[index & 7u] = value > 228u ? 228u : value;
}
