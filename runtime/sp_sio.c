/*
 * sp_sio.c - the SIO disk service. Refer to sp_sio.h.
 *
 * The OS addresses are the OS equates of the Atari OS (DCB $0300-$030B,
 * STATUS $30, CHKSUM $31, BUFRLO $32, BUFRHI $33, CHKSNT $3B, CRITIC $42,
 * POKMSK $10, CDTMA1 $0226, SSKCTL $0232, TIMFLG $0317).
 * HWREF: Altirra HRM 9.1 "Basic SIO protocol" (the command frame, ACK,
 * complete and error, the data frame checksum), 10.2 "Read ($52)" (a
 * sector number that is not on the disk gives a NAK), 10.1 "Boot sectors".
 */
#include "sp_sio.h"

#include <string.h>

sp_sio sp_sio_state;

enum {
    DDEVIC = 0x0300, DUNIT = 0x0301, DCOMND = 0x0302, DSTATS = 0x0303, DBUFLO = 0x0304,
    DBYTLO = 0x0308, DAUX1 = 0x030A, DAUX2 = 0x030B,
    STATUS = 0x30, CHKSUM = 0x31, BUFRLO = 0x32, BUFRHI = 0x33, CHKSNT = 0x3B, CRITIC = 0x42,
    POKMSK = 0x10, CDTMA1 = 0x0226, SSKCTL = 0x0232, TIMFLG = 0x0317
};

enum { ST_OK = 0x01, ST_TIMEOUT = 0x8A, ST_NAK = 0x8B, ST_CHECKSUM = 0x8F, ST_DEVICE = 0x90 };

/* The drive state of the oracle (Altirra 4.40 src/Altirra/source/disk.cpp,
 * the generic drive, read as an oracle only):
 *   - FDC status $DF after a cold reset, $FF after a good sector read, $BF
 *     after a write to a write-protected disk;
 *   - the error flag: set by a NAK and by a write to a write-protected
 *     disk, clear after a good read;
 *   - the motor: a read or a write starts it, and it stops 3.06 s
 *     (5476704 cycles of 4/7159090 s) after the start of the last command.
 * The disk is write-protected: the port does not change the image, and the
 * oracle runs with /bootro. */
#define FDC_RESET 0xDFu
#define FDC_OK 0xFFu
#define FDC_WRITE_PROTECT 0xBFu
#define MOTOR_CYCLES 5476704u

void sp_sio_start(sp_sio *s, const sally_atr *atr)
{
    memset(s, 0, sizeof *s);
    s->fdc = FDC_RESET;
    if (atr != NULL) {
        s->atr = *atr;
        s->active = 1;
    }
}

/* The OS variables are in main RAM (pages 0 to 3). */
static uint8_t get(const sally_bus *b, uint16_t a)
{
    return b->ram[a];
}

static void put(sally_bus *b, uint16_t a, uint8_t v)
{
    b->ram[a] = v;
    b->page_version[a >> 8]++;
}

/* A byte of the data frame into the buffer, as a memory write: RAM (main
 * or the 130XE window) only. */
static void put_mem(sally_bus *b, uint16_t a, uint8_t v)
{
    unsigned p = a >> 8;
    if (b->page_kind[p] == SALLY_PAGE_RAM)
        b->ram[a] = v;
    else if (b->page_kind[p] == SALLY_PAGE_XRAM)
        b->xram[(((unsigned)b->portb >> 2) & 3u) * 16384u + (a & 0x3FFFu)] = v;
    else
        return;
    b->page_version[p]++;
}

/* A POKEY register write with no bus cycle, at the current cycle. */
static void pokey(sally_bus *b, uint16_t a, uint8_t v)
{
    const sally_io_dev *d = &b->io[0xD2u - SALLY_IO_FIRST_PAGE];
    if (d->write != NULL)
        d->write(d->ctx, b, a, v);
}

/* HWREF: HRM 9.1: the SIO checksum is the sum of the bytes with the carry
 * added back each time. */
static uint8_t checksum(const uint8_t *d, unsigned n)
{
    unsigned i, sum = 0;
    for (i = 0; i < n; i++) {
        sum += d[i];
        sum = (sum & 0xFFu) + (sum >> 8);
    }
    return (uint8_t)sum;
}

/* The data frame from the device to the computer: the bytes go into the
 * buffer if the read bit ($40) of DSTATS is set. */
static uint8_t data_in(sally_bus *b, const uint8_t *src, unsigned len, uint8_t status)
{
    uint8_t mode = get(b, DSTATS);
    uint16_t buf = (uint16_t)(get(b, DBUFLO) | (get(b, DBUFLO + 1) << 8));
    unsigned req = (unsigned)get(b, DBYTLO) | ((unsigned)get(b, DBYTLO + 1) << 8);
    unsigned n, i;
    uint8_t sum;
    if (!(mode & 0x40u))
        return status;
    n = len < req ? len : req;
    for (i = 0; i < n; i++)
        put_mem(b, (uint16_t)(buf + i), src[i]);
    sum = checksum(src, n);
    if (len < req)
        status = ST_TIMEOUT; /* less data than the OS waits for */
    else if (len > req && checksum(src, req) != src[req])
        status = ST_CHECKSUM;
    put(b, CHKSUM, sum);
    put(b, BUFRLO, (uint8_t)(buf + n));
    put(b, BUFRHI, (uint8_t)((buf + n) >> 8));
    return status;
}

static uint8_t disk_command(sp_sio *s, sally_bus *b)
{
    uint8_t cmd = get(b, DCOMND);
    unsigned sector = (unsigned)get(b, DAUX1) | ((unsigned)get(b, DAUX2) << 8);
    switch (cmd) {
    case 0x52: { /* read sector */
        unsigned len;
        uint8_t sec[257];
        if (sally_atr_read(&s->atr, sector, sec, &len) != 0) {
            s->last_error = 1;
            return ST_NAK;
        }
        s->fdc = FDC_OK;
        s->last_error = 0;
        s->motor_off = b->cycle + MOTOR_CYCLES;
        sec[len] = checksum(sec, len);
        return data_in(b, sec, len, ST_OK);
    }
    case 0x53: { /* status: drive status, FDC status, format timeout, 0 */
        uint8_t st[5];
        st[0] = (uint8_t)(0x08u /* write-protected */ | (s->atr.sector_size == 256u ? 0x20u : 0u) |
                          (s->atr.sectors == 1040u ? 0x80u : 0u) | (s->last_error ? 0x04u : 0u) |
                          (b->cycle < s->motor_off ? 0x10u : 0u));
        st[1] = s->fdc;
        st[2] = 0xE0;
        st[3] = 0x00;
        st[4] = checksum(st, 4);
        return data_in(b, st, 4, ST_OK);
    }
    case 0x50:
    case 0x57: /* put, write: the disk is write-protected */
        s->last_error = 1;
        if (sector == 0 || sector > s->atr.sectors)
            return ST_NAK;
        s->fdc = FDC_WRITE_PROTECT;
        s->motor_off = b->cycle + MOTOR_CYCLES;
        return ST_DEVICE;
    default:
        return ST_NAK;
    }
}

void sp_sio_service(sp_sio *s, sally_cpu *c, sally_bus *b)
{
    uint8_t dev = (uint8_t)(get(b, DDEVIC) + get(b, DUNIT) - 1u);
    uint8_t status = dev == 0x31u ? disk_command(s, b) : ST_TIMEOUT;
    uint8_t mask;
    s->calls++;
    pokey(b, 0xD204, 0x28); /* AUDF3 */
    pokey(b, 0xD206, 0x00); /* AUDF4 */
    pokey(b, 0xD20F, 0x13); /* SKCTL */
    put(b, SSKCTL, 0x13);
    pokey(b, 0xD201, 0x00); /* AUDC1 to AUDC4 */
    pokey(b, 0xD203, 0x00);
    pokey(b, 0xD205, 0x00);
    pokey(b, 0xD207, 0x00);
    mask = (uint8_t)(get(b, POKMSK) & 0xC7u); /* the serial interrupts off */
    put(b, POKMSK, mask);
    pokey(b, 0xD20E, mask); /* IRQEN */
    pokey(b, 0xD208, 0x28); /* AUDCTL */
    if (get(b, CDTMA1) == 0 && get(b, CDTMA1 + 1) == 0) {
        put(b, CDTMA1, 0xC0);
        put(b, CDTMA1 + 1, 0xE4);
    }
    put(b, CHKSNT, 0xFF);
    put(b, CRITIC, 0x00);
    put(b, STATUS, status);
    put(b, DSTATS, status);
    put(b, TIMFLG, status == ST_TIMEOUT ? 0u : 1u);
    /* The OS SIO compares the status with $01 and then with $8A: C is set
     * unless the status is below $8A and not $01. */
    c->p = (uint8_t)((c->p & ~SP_FLAG_C) | ((status != ST_OK && status < ST_TIMEOUT) ? 0u : SP_FLAG_C));
    c->a = 0;
    c->x = 0xFE;
    c->y = status;
    c->p = (uint8_t)((c->p & ~(SP_FLAG_N | SP_FLAG_Z)) | (status & 0x80u ? SP_FLAG_N : 0u) |
                     (status == 0 ? SP_FLAG_Z : 0u));
}
