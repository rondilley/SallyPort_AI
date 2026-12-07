/*
 * reglog.h - SallyPort register log (REQUIREMENTS FR-62, ARCHITECTURE
 * section 4).
 *
 * The log records each CPU write to the color, position, graphics, size,
 * scroll, CHBASE, PMBASE, PRIOR, DMACTL and display list registers, and
 * (FR-69) each write to AUDF1-4, AUDC1-4, AUDCTL, STIMER and SKCTL, with
 * the frame, scan line and cycle of the write. The renderer (stage 2) reads
 * it. The log only records: it does not change the hardware state (AR-05).
 *
 * The owner of the log calls sally_reglog_clear, for example at the end of
 * each frame after the renderer reads it. When the log is full, it counts
 * the lost entries in "lost" and keeps the entries that it has.
 */
#ifndef SALLY_REGLOG_H
#define SALLY_REGLOG_H

#include <stddef.h>
#include <stdint.h>

typedef struct sally_reglog_entry {
    uint64_t frame;  /* ANTIC frame counter */
    uint16_t line;   /* scan line 0 to 311 */
    uint8_t cycle;   /* cycle 0 to 113 of the line */
    uint8_t value;   /* the value that the CPU wrote */
    uint16_t addr;   /* canonical address: $D000-$D01F or $D400-$D40F */
} sally_reglog_entry;

typedef struct sally_reglog {
    sally_reglog_entry *entries; /* storage that the owner gives */
    size_t cap;
    size_t count;
    uint64_t lost;
} sally_reglog;

void sally_reglog_init(sally_reglog *log, sally_reglog_entry *storage, size_t cap);
void sally_reglog_clear(sally_reglog *log);
void sally_reglog_add(sally_reglog *log, uint64_t frame, uint32_t line, uint32_t cycle,
                      uint16_t addr, uint8_t value);

/* 1 if the register at canonical address addr goes in the log (FR-62). */
int sally_reglog_wanted(uint16_t addr);

#endif
