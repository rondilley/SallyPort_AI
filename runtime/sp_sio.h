/*
 * sp_sio.h - the SIO disk service (FR-31, ARCHITECTURE section 7 "SIOV
 * disk and tape service"). The port tool (with the interpreter) and each
 * output executable (with translated code) use this same file, so that the
 * two give the same bus cycles (TC-04).
 *
 * The service takes the place of the OS SIO routine at SIOV ($E459) when
 * the OS ROM is mapped there and the port has a disk image. At an
 * instruction boundary at SIOV (after the interrupt checks), the caller
 * calls sp_sio_service, then runs an RTS (the opcode fetch at SIOV, then
 * the RTS cycles). The service reads the device control block, does the
 * command on the embedded ATR image with no bus cycles, and writes the
 * result where the OS puts it.
 *
 * Settings parity (ARCHITECTURE section 12): the result agrees with the
 * SIO patch of the Altirra oracle (Altirra 4.40, src/Altirra/source/
 * siomanager.cpp TryAccelRequest, and disk.cpp for the disk commands), the
 * observable state only:
 *   - no time for the transfer: the SIOV call costs the RTS cycles only;
 *   - the sector data in the buffer, CHKSUM and BUFRLO/BUFRHI;
 *   - POKEY: AUDF3 $28, AUDF4 0, SKCTL $13, AUDC1-AUDC4 0, IRQEN and
 *     POKMSK with the serial bits off, AUDCTL $28; SSKCTL $13;
 *   - CDTMA1 $E4C0 if it is 0, CHKSNT $FF, CRITIC 0, STATUS and DSTATS,
 *     TIMFLG;
 *   - A 0, X $FE, Y the status (with N and Z), C as the OS SIO sets it.
 * The disk is device D1 ($31). Commands: read sector ($52) and status
 * ($53). A sector number that is not on the disk gives a NAK ($8B). Writes
 * ($50, $57) give a device error ($90): the image is read-only (disk
 * writes are a different milestone). Other commands give a NAK. A
 * different device gives a timeout ($8A).
 */
#ifndef SP_SIO_H
#define SP_SIO_H

#include <stddef.h>
#include <stdint.h>

#include "machine.h"
#include "media.h"

#define SP_SIOV 0xE459u

typedef struct sp_sio {
    sally_atr atr;
    int active; /* 1: a disk image is present */
    unsigned long calls; /* the count of service calls (for the report) */
    /* Drive state for the status command (settings parity with the oracle
     * drive, see sp_sio.c): the FDC status, the error flag of the last
     * command and the bus cycle where the motor stops. */
    uint8_t fdc;
    uint8_t last_error;
    uint64_t motor_off;
} sp_sio;

/* The service of this process. */
extern sp_sio sp_sio_state;

/* Starts the service with a parsed ATR image, or atr NULL: no disk, the
 * service stays off. */
void sp_sio_start(sp_sio *s, const sally_atr *atr);

/* 1 if the service applies at this PC: a disk is present and the OS ROM
 * is at $E400-$E4FF. */
static inline int sp_sio_at(const sp_sio *s, const sally_bus *b, uint16_t pc)
{
    return s->active && pc == SP_SIOV && b->page_kind[0xE4] == SALLY_PAGE_ROM;
}

/* Does the SIO call of the device control block. No bus cycles. The CPU
 * registers get the result; the caller then runs the RTS. */
void sp_sio_service(sp_sio *s, sally_cpu *c, sally_bus *b);

#endif
