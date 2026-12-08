/*
 * pia.c - SallyPort 6520 PIA, 800 configuration. See pia.h.
 *
 * HWREF: Altirra HRM 2.5 (all subsections). Where the HRM gives no detail,
 * this file follows Altirra 4.40 src/Altirra/source/pia.cpp (the arbiter,
 * SUCCESS_CRITERIA oracle disagreement policy). The pulse modes 100 and 101
 * of CA2 and CB2 are not modeled, as in Altirra 4.40.
 */
#include "pia.h"

/* Control register bits. */
#define CTL_C1_IRQ_EN 0x01u  /* CA1/CB1 IRQ enable */
#define CTL_C1_RISE 0x02u    /* CA1/CB1 active edge: 1 = low to high */
#define CTL_DATA 0x04u       /* 1 = data register, 0 = DDR */
#define CTL_C2_IRQ_EN 0x08u  /* CA2/CB2 IRQ enable (input mode) */
#define CTL_C2_RISE 0x10u    /* CA2/CB2 active edge (input mode) */
#define CTL_C2_OUT 0x20u     /* CA2/CB2 output mode */
#define CTL_C2_MODE 0x38u    /* bits 3 to 5 */
#define CTL_IRQ2 0x40u       /* CA2/CB2 interrupt flag */
#define CTL_IRQ1 0x80u       /* CA1/CB1 interrupt flag */

enum { CB2_FLOAT = 0, CB2_HIGH = 1, CB2_LOW = 2 };

/* HWREF: Altirra HRM 2.5 "Interrupt status/enable bits": a set flag with
 * its interrupt enabled issues an IRQ. CA2/CB2 interrupts need input mode. */
static int ctl_irq(uint8_t ctl)
{
    return (ctl & (CTL_IRQ1 | CTL_C1_IRQ_EN)) == (CTL_IRQ1 | CTL_C1_IRQ_EN) ||
           (ctl & (CTL_IRQ2 | CTL_C2_IRQ_EN | CTL_C2_OUT)) == (CTL_IRQ2 | CTL_C2_IRQ_EN);
}

static void update_irq(const sally_pia *p, sally_bus *b)
{
    sally_bus_set_irq(b, SALLY_IRQ_PIA_A, ctl_irq(p->pactl));
    sally_bus_set_irq(b, SALLY_IRQ_PIA_B, ctl_irq(p->pbctl));
}

/* HWREF: Altirra HRM 2.5 "Reset behavior". */
void sally_pia_power_on(sally_pia *p, sally_bus *b)
{
    p->ora = p->orb = 0;
    p->ddra = p->ddrb = 0;
    p->pactl = p->pbctl = 0;
    p->in_a = p->in_b = 0xFF; /* HRM 2.5 "Floating inputs": pull-ups on the 800 */
    p->ca1 = p->ca2 = p->cb1 = 1;
    p->edge_a = p->edge_b = 0;
    p->cb2_state = CB2_FLOAT;
    update_irq(p, b);
    sally_pia_portb_to_bus(p, b); /* XL: all inputs, port B lines $FF */
}

static uint8_t dev_read(void *ctx, sally_bus *b, uint16_t addr)
{
    return sally_pia_read((sally_pia *)ctx, b, addr);
}

static void dev_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    sally_pia_write((sally_pia *)ctx, b, addr, value);
}

void sally_pia_attach(sally_pia *p, sally_bus *b)
{
    sally_io_dev d;
    d.read = dev_read;
    d.write = dev_write;
    d.ctx = p;
    (void)sally_bus_attach(b, 0xD3u, d);
}

/*
 * HWREF: Altirra HRM 2.5 "Addressing" (only the low two address bits),
 * "I/O direction" (port A output bits read as output AND external state;
 * port B output bits read as the output state), "Interrupt status/enable
 * bits" (a read of the data register clears bits 7 and 6; a read of the
 * DDR does not).
 */
uint8_t sally_pia_read(sally_pia *p, sally_bus *b, uint16_t addr)
{
    switch (addr & 3u) {
    case 0:
        if (!(p->pactl & CTL_DATA))
            return p->ddra;
        p->pactl &= (uint8_t)(~(CTL_IRQ1 | CTL_IRQ2) & 0xFFu);
        update_irq(p, b);
        return (uint8_t)((p->ora | (uint8_t)~p->ddra) & p->in_a);
    case 1:
        if (!(p->pbctl & CTL_DATA))
            return p->ddrb;
        p->pbctl &= (uint8_t)(~(CTL_IRQ1 | CTL_IRQ2) & 0xFFu);
        update_irq(p, b);
        return (uint8_t)((p->orb & p->ddrb) | (p->in_b & (uint8_t)~p->ddrb));
    case 2:
        return p->pactl;
    default:
        return p->pbctl;
    }
}

/*
 * Control register write. Bits 7 and 6 are read-only. Output mode (bit 5)
 * clears bit 6. The spurious-interrupt rules of HRM 2.5:
 *   CA2: output low (110), then positive edge input (010 or 011) sets bit 6.
 *   CB2: output low (110), then high (111), then any input mode (0xx) sets
 *   bit 6.
 * HWREF: Altirra HRM 2.5 "Interrupt status/enable bits", "Spurious
 * interrupts". The mode transitions that keep or clear the latch follow
 * Altirra 4.40 pia.cpp WriteByte.
 */
static uint8_t write_ctl_a(sally_pia *p, uint8_t value)
{
    uint8_t ctl = p->pactl;
    switch (value & CTL_C2_MODE) {
    case 0x00:
    case 0x08:
    case 0x28:
        p->edge_a = 0;
        break;
    case 0x10:
    case 0x18:
        if (p->edge_a) {
            p->edge_a = 0;
            ctl |= CTL_IRQ2;
        }
        break;
    case 0x30:
        p->edge_a = 1;
        break;
    default: /* 0x20, 0x38: no change */
        break;
    }
    if (value & CTL_C2_OUT)
        ctl &= (uint8_t)(~CTL_IRQ2 & 0xFFu);
    return (uint8_t)((ctl & (CTL_IRQ1 | CTL_IRQ2)) | (value & 0x3Fu));
}

static uint8_t write_ctl_b(sally_pia *p, uint8_t value)
{
    uint8_t ctl = p->pbctl;
    switch (value & CTL_C2_MODE) {
    case 0x00:
    case 0x08:
    case 0x10:
    case 0x18:
        if (p->edge_b) {
            p->edge_b = 0;
            ctl |= CTL_IRQ2;
        }
        p->cb2_state = CB2_FLOAT;
        break;
    case 0x20:
        p->edge_b = 0;
        break;
    case 0x28:
        p->edge_b = 0;
        p->cb2_state = CB2_HIGH;
        break;
    case 0x30:
        p->edge_b = 0;
        p->cb2_state = CB2_LOW;
        break;
    default: /* 0x38 */
        if (p->cb2_state == CB2_LOW)
            p->edge_b = 1;
        p->cb2_state = CB2_HIGH;
        break;
    }
    if (value & CTL_C2_OUT)
        ctl &= (uint8_t)(~CTL_IRQ2 & 0xFFu);
    return (uint8_t)((ctl & (CTL_IRQ1 | CTL_IRQ2)) | (value & 0x3Fu));
}

/* HWREF: Altirra HRM 2.5 "I/O ports": bit 2 of the control register selects
 * the data register (1) or the DDR (0). */
/* XL/XE: the port B lines select the memory map. An output bit drives its
 * line; an input bit reads 1 (the pull-ups on the memory control bits).
 * HWREF: Altirra HRM 2.6 "ROM control" (pull-ups on bits 0, 1 and 7;
 * all bits are inputs after reset, so the OS ROM is on and BASIC and the
 * self-test ROM are off), 2.7 "Window control" (only output bits are in
 * effect; input bits act as 1). No effect on the 800 map. */
void sally_pia_portb_to_bus(const sally_pia *p, sally_bus *b)
{
    sally_bus_set_portb(b, (uint8_t)((p->orb & p->ddrb) | (uint8_t)~p->ddrb));
}

void sally_pia_write(sally_pia *p, sally_bus *b, uint16_t addr, uint8_t value)
{
    switch (addr & 3u) {
    case 0:
        if (p->pactl & CTL_DATA)
            p->ora = value;
        else
            p->ddra = value;
        break;
    case 1:
        if (p->pbctl & CTL_DATA)
            p->orb = value;
        else
            p->ddrb = value;
        sally_pia_portb_to_bus(p, b);
        break;
    case 2:
        p->pactl = write_ctl_a(p, value);
        update_irq(p, b);
        break;
    default:
        p->pbctl = write_ctl_b(p, value);
        update_irq(p, b);
        break;
    }
}

void sally_pia_set_port(sally_pia *p, unsigned port, uint8_t value)
{
    if (port == 0)
        p->in_a = value;
    else
        p->in_b = value;
}

/* Edge detection on CA1, CB1 and CA2 (input mode). A flag that is set stays
 * set; the edge sets it also with the interrupt disabled.
 * HWREF: Altirra HRM 2.5 "Interrupt status/enable bits" ("interrupts can be
 * flagged by edge detection even if interrupts are disabled"); 2.5 note 2
 * (bits 3 to 5 select the CA2 mode). Edge polarity bits as Altirra 4.40
 * pia.cpp SetCA1, SetCA2, SetCB1. */
static int edge_hit(uint8_t old_level, int level, uint8_t rise_bit_set)
{
    if ((uint8_t)(level != 0) == old_level)
        return 0;
    return rise_bit_set ? level != 0 : level == 0;
}

void sally_pia_set_ca1(sally_pia *p, sally_bus *b, int level)
{
    int hit = edge_hit(p->ca1, level, (uint8_t)(p->pactl & CTL_C1_RISE));
    p->ca1 = (uint8_t)(level != 0);
    if (hit && !(p->pactl & CTL_IRQ1)) {
        p->pactl |= CTL_IRQ1;
        update_irq(p, b);
    }
}

void sally_pia_set_cb1(sally_pia *p, sally_bus *b, int level)
{
    int hit = edge_hit(p->cb1, level, (uint8_t)(p->pbctl & CTL_C1_RISE));
    p->cb1 = (uint8_t)(level != 0);
    if (hit && !(p->pbctl & CTL_IRQ1)) {
        p->pbctl |= CTL_IRQ1;
        update_irq(p, b);
    }
}

void sally_pia_set_ca2(sally_pia *p, sally_bus *b, int level)
{
    int hit = edge_hit(p->ca2, level, (uint8_t)(p->pactl & CTL_C2_RISE));
    p->ca2 = (uint8_t)(level != 0);
    if (hit && !(p->pactl & (CTL_IRQ2 | CTL_C2_OUT))) {
        p->pactl |= CTL_IRQ2;
        update_irq(p, b);
    }
}

/* HWREF: Altirra HRM 2.5 "Control lines": 110 = low, 111 = high; input mode
 * is passively pulled high (note 2). */
int sally_pia_ca2_out(const sally_pia *p)
{
    return (p->pactl & CTL_C2_MODE) != 0x30u;
}

int sally_pia_cb2_out(const sally_pia *p)
{
    return (p->pbctl & CTL_C2_MODE) != 0x30u;
}
