/*
 * reglog.c - SallyPort register log. See reglog.h.
 */
#include "reglog.h"

void sally_reglog_init(sally_reglog *log, sally_reglog_entry *storage, size_t cap)
{
    log->entries = storage;
    log->cap = storage ? cap : 0u;
    log->count = 0;
    log->lost = 0;
}

void sally_reglog_clear(sally_reglog *log)
{
    log->count = 0;
    log->lost = 0;
}

void sally_reglog_add(sally_reglog *log, uint64_t frame, uint32_t line, uint32_t cycle,
                      uint16_t addr, uint8_t value)
{
    sally_reglog_entry *e;
    if (log->count >= log->cap) {
        log->lost++;
        return;
    }
    e = &log->entries[log->count++];
    e->frame = frame;
    e->line = (uint16_t)line;
    e->cycle = (uint8_t)cycle;
    e->value = value;
    e->addr = addr;
}

int sally_reglog_wanted(uint16_t addr)
{
    if (addr >= 0xD000u && addr <= 0xD01Bu)
        return 1; /* positions, sizes, graphics, colors, PRIOR */
    if (addr >= 0xD200u && addr <= 0xD207u)
        return 1; /* AUDF1-4 and AUDC1-4 (FR-69) */
    switch (addr) {
    case 0xD400u: /* DMACTL */
    case 0xD402u: /* DLISTL */
    case 0xD403u: /* DLISTH */
    case 0xD404u: /* HSCROL */
    case 0xD405u: /* VSCROL */
    case 0xD407u: /* PMBASE */
    case 0xD409u: /* CHBASE */
    case 0xD208u: /* AUDCTL (FR-69) */
    case 0xD209u: /* STIMER */
    case 0xD20Fu: /* SKCTL */
        return 1;
    default:
        return 0;
    }
}
