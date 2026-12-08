/*
 * pia.h - SallyPort 6520 PIA (FR-24), 800 configuration.
 *
 * Registers at $D300-$D303, repeated in the full $D3xx page:
 *   $D300 PORTA (ORA or DDRA)  joysticks 1 and 2
 *   $D301 PORTB (ORB or DDRB)  joysticks 3 and 4 on the 400/800
 *   $D302 PACTL                CA1 = SIO proceed, CA2 = SIO motor
 *   $D303 PBCTL                CB1 = SIO interrupt, CB2 = SIO command
 * HWREF: Altirra HRM 2.5 "Addressing", "I/O ports", "Control lines";
 * 7.1 "Joystick"; 14.7 register list.
 *
 * XL/XE (FR-25b): port B selects the memory map (sally_pia_portb_to_bus,
 * sally_bus_set_portb). Port B reads give the output for output bits
 * (HRM 2.5 "I/O direction").
 */
#ifndef SALLY_PIA_H
#define SALLY_PIA_H

#include <stdint.h>

#include "bus.h"

typedef struct sally_pia {
    uint8_t ora, orb;     /* output registers */
    uint8_t ddra, ddrb;   /* data direction registers: 1 = output */
    uint8_t pactl, pbctl; /* control registers; bits 7 and 6 are the IRQ flags */

    /* External state of the port lines: 1 = high (released). The joystick
     * direction bits are active low. */
    uint8_t in_a, in_b;

    /* Input line levels: 1 = high. */
    uint8_t ca1, ca2, cb1;

    /* Edge latches for the spurious CA2 and CB2 interrupts (HRM 2.5
     * "Spurious interrupts"), and the CB2 output state for that rule. */
    uint8_t edge_a, edge_b;
    uint8_t cb2_state;
} sally_pia;

/* Power-on reset: all registers $00 (DDR selected, all bits input, no
 * interrupts). On the 800, only power-on resets the PIA. Port and line
 * inputs go high (released). Clears the PIA IRQ sources of the bus. */
void sally_pia_power_on(sally_pia *p, sally_bus *b);

/* Attaches the PIA to page $D3 of the bus. */
void sally_pia_attach(sally_pia *p, sally_bus *b);

uint8_t sally_pia_read(sally_pia *p, sally_bus *b, uint16_t addr);
void sally_pia_write(sally_pia *p, sally_bus *b, uint16_t addr, uint8_t value);

/* External state of port A (port 0) or port B (port 1). For joysticks: bits
 * 0 to 3 are up, down, left, right of port 1 (or 3), bits 4 to 7 of port 2
 * (or 4), and 0 means pressed. */
/* XL/XE: sends the port B lines to the memory map of the bus. */
void sally_pia_portb_to_bus(const sally_pia *p, sally_bus *b);

void sally_pia_set_port(sally_pia *p, unsigned port, uint8_t value);

/* Input lines CA1, CA2 and CB1 (level 0 or 1). */
void sally_pia_set_ca1(sally_pia *p, sally_bus *b, int level);
void sally_pia_set_ca2(sally_pia *p, sally_bus *b, int level);
void sally_pia_set_cb1(sally_pia *p, sally_bus *b, int level);

/* Output levels of CA2 (SIO motor) and CB2 (SIO command): 0 = low. */
int sally_pia_ca2_out(const sally_pia *p);
int sally_pia_cb2_out(const sally_pia *p);

#endif
