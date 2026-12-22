/*
 * machine.c - the 800 48K machine. Refer to machine.h.
 */
#include "machine.h"

#include <string.h>

/* HWREF: Altirra HRM 2.8 "Cartridge sense (XL/XE only)" and 14 TRIG0-TRIG3:
 * on the XL only two joystick ports are present, TRIG2 always reads 1, and
 * TRIG3 is the RD5 cartridge line: 1 if a cartridge ROM is at $A000-$BFFF,
 * 0 if not (the internal BASIC ROM has no effect). */
static void xl_triggers(sally_machine *m)
{
    sally_gtia_set_trigger(&m->gtia, 2, 0);
    sally_gtia_set_trigger(&m->gtia, 3, !sally_bus_cart_rd5(&m->bus));
}

size_t sally_xegs_len(unsigned cart_type, int *switchable)
{
    int sw = cart_type >= 33u && cart_type <= 35u;
    size_t len = 0;
    if (cart_type == 12u || cart_type == 33u)
        len = 32768u;
    else if (cart_type == 13u || cart_type == 34u)
        len = 65536u;
    else if (cart_type == 14u || cart_type == 35u)
        len = 131072u;
    if (switchable != NULL)
        *switchable = sw;
    return len;
}

/* The cartridge control area $D500-$D5FF (HRM 8.1 "Address regions"). An
 * XEGS bank select is a write; a read has no effect and no device drives
 * the bus. On the XL, a disabled cartridge also changes TRIG3 (HRM 2.8
 * "Cartridge sense (XL/XE only)"). */
static void cctl_write(void *ctx, sally_bus *b, uint16_t addr, uint8_t value)
{
    sally_machine *m = (sally_machine *)ctx;
    (void)addr;
    sally_bus_cart_write(b, value);
    if (m->xl)
        xl_triggers(m);
}

static int power_on(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *basic, size_t basic_len,
                    const uint8_t *cart, size_t cart_len, unsigned cart_type, int pal, int xl, int xe,
                    sally_cpu_fn reset_fn)
{
    sally_audio_log *audio;
    int switchable = 0;
    size_t xegs_len = cart_type ? sally_xegs_len(cart_type, &switchable) : 0;
    if (os == NULL || reset_fn == NULL || os_len != (xl ? SALLY_OS_XL_LEN : SALLY_OS_800_LEN))
        return -1;
    if (xl && basic != NULL && basic_len != SALLY_BASIC_LEN)
        return -1;
    if (xe && !xl)
        return -1;
    if (cart_type != 0) {
        if (xegs_len == 0 || cart == NULL || cart_len != xegs_len)
            return -1;
    } else if (cart_len != 0 && (cart == NULL || (cart_len != 8192u && cart_len != 16384u))) {
        return -1;
    }
    audio = m->pokey.audio;
    memset(m, 0, sizeof *m);
    m->pokey.audio = audio;
    memcpy(m->os, os, os_len);
    m->os_len = os_len;
    if (xl && basic != NULL) {
        memcpy(m->basic, basic, basic_len);
        m->basic_len = basic_len;
    }
    if (cart_len != 0)
        memcpy(m->cart, cart, cart_len);
    m->cart_len = cart_len;
    m->cart_type = cart_type;
    m->pal = pal;
    m->xl = xl;
    m->xe = xl && xe;
    m->reset_fn = reset_fn;

    sally_bus_init(&m->bus);
    m->bus.trace = NULL;
    /* HWREF: Altirra HRM 2.3 "Floating data bus": the XL (the 800XL of
     * FR-25b) has pull-up resistors on the data bus, so a read that no
     * device decodes gives $FF. The 400/800 bus floats. */
    m->bus.unmapped_ff = (uint8_t)(xl != 0);
    {
        size_t std_len = cart_type ? 0 : cart_len;
        const uint8_t *std = std_len ? m->cart : NULL;
        if (xl) {
            if (sally_bus_map_xl(&m->bus, m->os, os_len, m->basic_len ? m->basic : NULL, m->basic_len, std,
                                 std_len) != 0)
                return -1;
            if (m->xe)
                sally_bus_enable_xe(&m->bus);
        } else if (sally_bus_map_800(&m->bus, m->os, os_len, std, std_len) != 0) {
            return -1;
        }
        if (cart_type != 0) {
            sally_io_dev cctl;
            if (sally_bus_map_xegs(&m->bus, m->cart, cart_len, switchable) != 0)
                return -1;
            cctl.read = NULL;
            cctl.write = cctl_write;
            cctl.ctx = m;
            if (sally_bus_attach(&m->bus, 0xD5u, cctl) != 0)
                return -1;
        }
    }
    sally_antic_power_on(&m->antic, &m->bus, pal);
    if (sally_antic_attach(&m->antic, &m->bus) != 0)
        return -1;
    sally_gtia_power_on(&m->gtia, &m->bus, pal);
    if (sally_gtia_attach(&m->gtia, &m->bus, &m->antic) != 0)
        return -1;
    if (xl)
        xl_triggers(m);
    sally_pokey_power_on(&m->pokey, &m->bus);
    if (sally_pokey_attach(&m->pokey, &m->bus) != 0)
        return -1;
    m->pokey.antic = &m->antic;
    sally_pia_power_on(&m->pia, &m->bus);
    sally_pia_attach(&m->pia, &m->bus);
    reset_fn(&m->cpu, &m->bus);
    return 0;
}

int sally_machine_power_on(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *cart,
                           size_t cart_len, int pal, sally_cpu_fn reset_fn)
{
    return power_on(m, os, os_len, NULL, 0, cart, cart_len, 0, pal, 0, 0, reset_fn);
}

int sally_machine_power_on_xl(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *basic,
                              size_t basic_len, const uint8_t *cart, size_t cart_len, int pal, sally_cpu_fn reset_fn)
{
    return power_on(m, os, os_len, basic, basic_len, cart, cart_len, 0, pal, 1, 0, reset_fn);
}

int sally_machine_power_on_cfg(sally_machine *m, const sally_machine_cfg *cfg, sally_cpu_fn reset_fn)
{
    if (cfg == NULL)
        return -1;
    return power_on(m, cfg->os, cfg->os_len, cfg->basic, cfg->basic_len, cfg->cart, cfg->cart_len, cfg->cart_type,
                    cfg->pal, cfg->xl, cfg->xe, reset_fn);
}

void sally_machine_run_frame(sally_machine *m, sally_cpu_fn step_fn)
{
    uint64_t f = m->gtia.frames;
    while (m->gtia.frames == f)
        step_fn(&m->cpu, &m->bus);
    sally_pokey_sync(&m->pokey);
}

/* HWREF: HRM 7.1 "Joystick" (PIA port A, active low), 6.11 triggers and
 * CONSOL (GTIA), 2.4 System Reset key (ANTIC /RNMI). */
void sally_machine_set_input(sally_machine *m, const sally_input *in)
{
    unsigned i;
    uint8_t a = (uint8_t)~((in->stick[0] & 0x0Fu) | ((in->stick[1] & 0x0Fu) << 4));
    uint8_t b = (uint8_t)~((in->stick[2] & 0x0Fu) | ((in->stick[3] & 0x0Fu) << 4));
    sally_pia_set_port(&m->pia, 0, a);
    if (!m->xl)
        sally_pia_set_port(&m->pia, 1, b); /* XL: no joystick ports 3 and 4 */
    for (i = 0; i < 4; i++)
        sally_gtia_set_trigger(&m->gtia, i, in->trig[i] != 0);
    if (m->xl)
        xl_triggers(m);
    for (i = 0; i < 3; i++)
        sally_gtia_set_console(&m->gtia, i, (in->consol >> i) & 1u);
    if (!m->xl) {
        sally_antic_set_reset_key(&m->antic, in->reset);
    } else {
        /* HWREF: Altirra HRM 2.4 "System Reset button": on the XL/XE the key
         * pulls the reset lines of the 6502, ANTIC and the PIA: NMIs are
         * masked, the memory banking goes back to the default and the CPU
         * starts at the reset vector. RNMI stays high (no reset NMI). */
        if (in->reset && !m->bus.xl_reset_held) {
            m->antic.nmien = 0;
            sally_pia_power_on(&m->pia, &m->bus);
            m->reset_fn(&m->cpu, &m->bus);
        }
        m->bus.xl_reset_held = (uint8_t)(in->reset != 0);
    }
}
