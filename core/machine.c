/*
 * machine.c - the 800 48K machine. Refer to machine.h.
 */
#include "machine.h"

#include <string.h>

int sally_machine_power_on(sally_machine *m, const uint8_t *os, size_t os_len, const uint8_t *cart,
                           size_t cart_len, int pal, sally_cpu_fn reset_fn)
{
    sally_audio_log *audio;
    if (os == NULL || os_len != SALLY_OS_800_LEN || reset_fn == NULL)
        return -1;
    if (cart_len != 0 && (cart == NULL || (cart_len != 8192u && cart_len != 16384u)))
        return -1;
    audio = m->pokey.audio;
    memset(m, 0, sizeof *m);
    m->pokey.audio = audio;
    memcpy(m->os, os, os_len);
    if (cart_len != 0)
        memcpy(m->cart, cart, cart_len);
    m->cart_len = cart_len;
    m->pal = pal;

    sally_bus_init(&m->bus);
    m->bus.trace = NULL;
    if (sally_bus_map_800(&m->bus, m->os, os_len, cart_len ? m->cart : NULL, cart_len) != 0)
        return -1;
    sally_antic_power_on(&m->antic, &m->bus, pal);
    if (sally_antic_attach(&m->antic, &m->bus) != 0)
        return -1;
    sally_gtia_power_on(&m->gtia, &m->bus, pal);
    if (sally_gtia_attach(&m->gtia, &m->bus, &m->antic) != 0)
        return -1;
    sally_pokey_power_on(&m->pokey, &m->bus);
    if (sally_pokey_attach(&m->pokey, &m->bus) != 0)
        return -1;
    m->pokey.antic = &m->antic;
    sally_pia_power_on(&m->pia, &m->bus);
    sally_pia_attach(&m->pia, &m->bus);
    reset_fn(&m->cpu, &m->bus);
    return 0;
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
    sally_pia_set_port(&m->pia, 1, b);
    for (i = 0; i < 4; i++)
        sally_gtia_set_trigger(&m->gtia, i, in->trig[i] != 0);
    for (i = 0; i < 3; i++)
        sally_gtia_set_console(&m->gtia, i, (in->consol >> i) & 1u);
    sally_antic_set_reset_key(&m->antic, in->reset);
}
