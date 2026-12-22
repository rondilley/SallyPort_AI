/*
 * state.c - save and load of the full machine state. Refer to state.h.
 * This file models no hardware behavior; it copies the state that the
 * chip files keep.
 */
#include "state.h"

#include <string.h>

#define MAGIC "SALLYST1"
#define MAGIC_LEN 8u
#define HDR_LEN (MAGIC_LEN + 8u)
#define BLK_HDR 8u
#define MACH_LEN 40u
#define NBLOCKS 7u

enum { B_MACH, B_CPU, B_BUS, B_ANTC, B_GTIA, B_POKY, B_PIA, B_COUNT };

static const char tags[B_COUNT][5] = {"MACH", "CPU_", "BUS_", "ANTC", "GTIA", "POKY", "PIA_"};

static size_t blk_len(unsigned k)
{
    switch (k) {
    case B_MACH: return MACH_LEN;
    case B_CPU: return sizeof(sally_cpu);
    case B_BUS: return sizeof(sally_bus);
    case B_ANTC: return sizeof(sally_antic);
    case B_GTIA: return sizeof(sally_gtia);
    case B_POKY: return sizeof(sally_pokey);
    default: return sizeof(sally_pia);
    }
}

static uint64_t fnv(uint64_t h, const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

#define FNV_INIT 0xcbf29ce484222325ull
#define LAY(h, v)                                                                                       \
    do {                                                                                                \
        uint64_t v_ = (uint64_t)(v);                                                                    \
        (h) = fnv((h), &v_, sizeof v_);                                                                 \
    } while (0)

/* A check value of the struct layouts of this build: a snapshot of a
 * different layout does not load. */
static uint64_t layout(void)
{
    uint64_t h = FNV_INIT;
    LAY(h, SALLY_STATE_VERSION);
    LAY(h, sizeof(sally_cpu));
    LAY(h, offsetof(sally_cpu, halted));
    LAY(h, sizeof(sally_bus));
    LAY(h, offsetof(sally_bus, ram));
    LAY(h, offsetof(sally_bus, page_version));
    LAY(h, offsetof(sally_bus, repoll_at));
    LAY(h, offsetof(sally_bus, xl_cart_len));
    LAY(h, offsetof(sally_bus, xram));
    LAY(h, sizeof(sally_antic));
    LAY(h, offsetof(sally_antic, pat));
    LAY(h, offsetof(sally_antic, video));
    LAY(h, offsetof(sally_antic, rnmi));
    LAY(h, sizeof(sally_gtia));
    LAY(h, offsetof(sally_gtia, queue));
    LAY(h, offsetof(sally_gtia, fb));
    LAY(h, sizeof(sally_pokey));
    LAY(h, offsetof(sally_pokey, p17));
    LAY(h, offsetof(sally_pokey, keys));
    LAY(h, offsetof(sally_pokey, bus));
    LAY(h, sizeof(sally_pia));
    LAY(h, offsetof(sally_pia, cb2_state));
    return h;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get64(const uint8_t *p)
{
    return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}

/* The OS image, and on the XL the BASIC image and the machine type. */
static uint64_t os_hash(const sally_machine *m)
{
    uint64_t h = fnv(FNV_INIT, m->os, m->os_len <= sizeof m->os ? m->os_len : sizeof m->os);
    h = fnv(h, m->basic, m->basic_len <= sizeof m->basic ? m->basic_len : sizeof m->basic);
    LAY(h, m->xl);
    LAY(h, m->xe);
    LAY(h, m->cart_type);
    return h;
}

static uint64_t cart_hash(const sally_machine *m)
{
    return fnv(FNV_INIT, m->cart, m->cart_len <= sizeof m->cart ? m->cart_len : sizeof m->cart);
}

size_t sally_state_size(void)
{
    size_t n = HDR_LEN;
    unsigned k;
    for (k = 0; k < B_COUNT; k++)
        n += BLK_HDR + blk_len(k);
    return n;
}

#define ZERO(base, type, field) memset((base) + offsetof(type, field), 0, sizeof(((type *)0)->field))

size_t sally_state_save(const sally_machine *m, uint8_t *buf, size_t cap)
{
    size_t pos = HDR_LEN;
    unsigned k;
    if (buf == NULL || cap < sally_state_size())
        return 0;
    memcpy(buf, MAGIC, MAGIC_LEN);
    put32(buf + MAGIC_LEN, SALLY_STATE_VERSION);
    put32(buf + MAGIC_LEN + 4, NBLOCKS);
    for (k = 0; k < B_COUNT; k++) {
        uint8_t *d = buf + pos + BLK_HDR;
        memcpy(buf + pos, tags[k], 4);
        put32(buf + pos + 4, (uint32_t)blk_len(k));
        switch (k) {
        case B_MACH:
            put64(d, os_hash(m));
            put64(d + 8, cart_hash(m));
            put64(d + 16, (uint64_t)m->cart_len);
            put32(d + 24, (uint32_t)(m->pal != 0));
            put32(d + 28, 0);
            put64(d + 32, layout());
            break;
        case B_CPU:
            memcpy(d, &m->cpu, sizeof m->cpu);
            break;
        case B_BUS:
            memcpy(d, &m->bus, sizeof m->bus);
            ZERO(d, sally_bus, page_rom);
            ZERO(d, sally_bus, io);
            ZERO(d, sally_bus, trace);
            ZERO(d, sally_bus, trace_cap);
            ZERO(d, sally_bus, trace_len);
            ZERO(d, sally_bus, sync);
            ZERO(d, sally_bus, sync_ctx);
            ZERO(d, sally_bus, clock);
            ZERO(d, sally_bus, clock_ctx);
            ZERO(d, sally_bus, xl_os);
            ZERO(d, sally_bus, xl_basic);
            ZERO(d, sally_bus, xl_cart);
            ZERO(d, sally_bus, cart_img);
            break;
        case B_ANTC:
            memcpy(d, &m->antic, sizeof m->antic);
            ZERO(d, sally_antic, video);
            ZERO(d, sally_antic, log);
            break;
        case B_GTIA:
            memcpy(d, &m->gtia, sizeof m->gtia);
            ZERO(d, sally_gtia, antic);
            ZERO(d, sally_gtia, log);
            break;
        case B_POKY:
            memcpy(d, &m->pokey, sizeof m->pokey);
            ZERO(d, sally_pokey, audio);
            ZERO(d, sally_pokey, chan_audio);
            ZERO(d, sally_pokey, log);
            ZERO(d, sally_pokey, antic);
            ZERO(d, sally_pokey, bus);
            break;
        default:
            memcpy(d, &m->pia, sizeof m->pia);
            break;
        }
        pos += BLK_HDR + blk_len(k);
    }
    return pos;
}

/* Reads one field of a block at its offset in the struct. */
#define FIELD(dst, blk, type, field) memcpy(&(dst), (blk) + offsetof(type, field), sizeof(dst))

static int fail(const char **err, const char *text)
{
    if (err != NULL)
        *err = text;
    return -1;
}

/* Pass 1: examines all of the file. blk[k] gets the data of block k. */
static int check(const sally_machine *m, const uint8_t *buf, size_t len, const uint8_t *blk[B_COUNT],
                 const char **err)
{
    size_t pos = HDR_LEN;
    uint32_t n, i;
    unsigned k;
    if (buf == NULL || len < HDR_LEN || memcmp(buf, MAGIC, MAGIC_LEN) != 0)
        return fail(err, "not a SallyPort machine snapshot");
    if (get32(buf + MAGIC_LEN) != SALLY_STATE_VERSION)
        return fail(err, "snapshot version not supported");
    n = get32(buf + MAGIC_LEN + 4);
    if (n != NBLOCKS)
        return fail(err, "snapshot block count not correct");
    for (k = 0; k < B_COUNT; k++)
        blk[k] = NULL;
    for (i = 0; i < n; i++) {
        uint32_t bl;
        if (len - pos < BLK_HDR)
            return fail(err, "snapshot cut short");
        for (k = 0; k < B_COUNT; k++)
            if (memcmp(buf + pos, tags[k], 4) == 0)
                break;
        if (k == B_COUNT)
            return fail(err, "snapshot has an unknown block");
        if (blk[k] != NULL)
            return fail(err, "snapshot has a block two times");
        bl = get32(buf + pos + 4);
        if (bl != blk_len(k))
            return fail(err, "snapshot block length not correct (different SallyPort build)");
        if (len - pos - BLK_HDR < bl)
            return fail(err, "snapshot cut short");
        blk[k] = buf + pos + BLK_HDR;
        pos += BLK_HDR + bl;
    }
    if (pos != len)
        return fail(err, "snapshot has data after the last block");

    {
        const uint8_t *d = blk[B_MACH];
        if (get64(d + 32) != layout())
            return fail(err, "snapshot from a different SallyPort build");
        if (get64(d) != os_hash(m) || get64(d + 8) != cart_hash(m) || get64(d + 16) != (uint64_t)m->cart_len)
            return fail(err, "snapshot is for a different image");
        if (get32(d + 24) != (uint32_t)(m->pal != 0))
            return fail(err, "snapshot is for a different video standard");
    }
    {
        uint8_t kind[256], xl, xe, banks, bank, off;
        size_t cart_len;
        FIELD(kind, blk[B_BUS], sally_bus, page_kind);
        FIELD(xl, blk[B_BUS], sally_bus, xl);
        FIELD(xe, blk[B_BUS], sally_bus, xe);
        FIELD(cart_len, blk[B_BUS], sally_bus, xl_cart_len);
        FIELD(banks, blk[B_BUS], sally_bus, cart_banks);
        FIELD(bank, blk[B_BUS], sally_bus, cart_bank);
        FIELD(off, blk[B_BUS], sally_bus, cart_off);
        if (xl != m->bus.xl || xe != m->bus.xe || (xl && cart_len != m->bus.xl_cart_len))
            return fail(err, "snapshot machine type does not agree with the machine");
        if (banks != m->bus.cart_banks || (banks && bank >= banks) || off > 1u || (off && !m->bus.cart_switchable))
            return fail(err, "snapshot cartridge bank does not agree with the cartridge");
        /* The 800 map is fixed, except the XEGS window. The XL map comes
         * from port B after the load. */
        if (!xl && !banks && memcmp(kind, m->bus.page_kind, sizeof kind) != 0)
            return fail(err, "snapshot memory map does not agree with the machine");
    }
    {
        uint32_t lines, x, y;
        FIELD(lines, blk[B_ANTC], sally_antic, lines);
        FIELD(x, blk[B_ANTC], sally_antic, x);
        FIELD(y, blk[B_ANTC], sally_antic, y);
        if (lines != (m->pal ? 312u : 262u) || x >= SALLY_ANTIC_CYCLES || y >= lines)
            return fail(err, "snapshot ANTIC beam position not valid");
    }
    {
        uint32_t head, count, cursor;
        uint8_t size[8], st[8];
        FIELD(head, blk[B_GTIA], sally_gtia, q_head);
        FIELD(count, blk[B_GTIA], sally_gtia, q_count);
        FIELD(cursor, blk[B_GTIA], sally_gtia, cursor);
        FIELD(size, blk[B_GTIA], sally_gtia, size);
        FIELD(st, blk[B_GTIA], sally_gtia, state);
        if (head >= SALLY_GTIA_QUEUE || count > SALLY_GTIA_QUEUE || cursor > SALLY_ANTIC_CC)
            return fail(err, "snapshot GTIA queue or position not valid");
        for (i = 0; i < 8; i++)
            if (size[i] > 3u || st[i] > 3u)
                return fail(err, "snapshot GTIA object state not valid");
    }
    {
        uint8_t irqen_n;
        FIELD(irqen_n, blk[B_POKY], sally_pokey, irqen_n);
        if (irqen_n > 4u)
            return fail(err, "snapshot POKEY state not valid");
    }
    return 0;
}

int sally_state_load(sally_machine *m, const uint8_t *buf, size_t len, const char **err)
{
    const uint8_t *blk[B_COUNT];
    if (m == NULL)
        return fail(err, "no machine");
    if (check(m, buf, len, blk, err) != 0)
        return -1;

    memcpy(&m->cpu, blk[B_CPU], sizeof m->cpu);
    memcpy(&m->pia, blk[B_PIA], sizeof m->pia);
    {
        /* The pointers and the trace of the live bus stay. */
        const uint8_t *page_rom[256];
        sally_io_dev io[SALLY_IO_PAGES];
        sally_bus_cycle *trace = m->bus.trace;
        size_t trace_cap = m->bus.trace_cap, trace_len = m->bus.trace_len;
        sally_bus_sync_fn sync = m->bus.sync;
        void *sync_ctx = m->bus.sync_ctx;
        sally_bus_clock_fn clock = m->bus.clock;
        void *clock_ctx = m->bus.clock_ctx;
        const uint8_t *xl_os = m->bus.xl_os, *xl_basic = m->bus.xl_basic, *xl_cart = m->bus.xl_cart;
        const uint8_t *cart_img = m->bus.cart_img;
        uint8_t unmapped_ff = m->bus.unmapped_ff; /* a property of the machine model */
        /* The (void *) casts stop MSVC C4090: the elements are pointers to
           const bytes, not const pointers. */
        memcpy((void *)page_rom, m->bus.page_rom, sizeof page_rom);
        memcpy(io, m->bus.io, sizeof io);
        memcpy(&m->bus, blk[B_BUS], sizeof m->bus);
        memcpy((void *)m->bus.page_rom, page_rom, sizeof page_rom);
        memcpy(m->bus.io, io, sizeof io);
        m->bus.trace = trace;
        m->bus.trace_cap = trace_cap;
        m->bus.trace_len = trace_len;
        m->bus.sync = sync;
        m->bus.sync_ctx = sync_ctx;
        m->bus.clock = clock;
        m->bus.clock_ctx = clock_ctx;
        m->bus.xl_os = xl_os;
        m->bus.xl_basic = xl_basic;
        m->bus.xl_cart = xl_cart;
        m->bus.cart_img = cart_img;
        m->bus.unmapped_ff = unmapped_ff;
        if (m->bus.cart_banks)
            /* Maps the saved bank again: the page table of the snapshot
             * has no pointers. */
            sally_bus_cart_write(&m->bus, (uint8_t)(m->bus.cart_bank | (m->bus.cart_off ? 0x80u : 0u)));
        else if (m->bus.xl)
            sally_bus_set_portb(&m->bus, m->bus.portb);
    }
    {
        sally_antic_video video = m->antic.video;
        sally_reglog *log = m->antic.log;
        memcpy(&m->antic, blk[B_ANTC], sizeof m->antic);
        m->antic.video = video;
        m->antic.log = log;
    }
    {
        sally_antic *antic = m->gtia.antic;
        sally_reglog *log = m->gtia.log;
        memcpy(&m->gtia, blk[B_GTIA], sizeof m->gtia);
        m->gtia.antic = antic;
        m->gtia.log = log;
    }
    {
        sally_audio_log *audio = m->pokey.audio, *chan[4];
        sally_reglog *log = m->pokey.log;
        const struct sally_antic *antic = m->pokey.antic;
        sally_bus *bus = m->pokey.bus;
        memcpy(chan, m->pokey.chan_audio, sizeof chan);
        memcpy(&m->pokey, blk[B_POKY], sizeof m->pokey);
        m->pokey.audio = audio;
        memcpy(m->pokey.chan_audio, chan, sizeof chan);
        m->pokey.log = log;
        m->pokey.antic = antic;
        m->pokey.bus = bus;
    }
    return 0;
}
