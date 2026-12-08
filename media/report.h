/*
 * report.h - the missed-code report (FR-47, FR-48, ARCHITECTURE section 6).
 *
 * An output executable writes this report when it gets to code that the
 * port tool did not capture. `sallyport port --resume-capture` reads it.
 * The executable and the tool use this same file. The report comes from
 * the user data folder, so the parse treats it as untrusted input (SR-01).
 *
 * Format (little-endian):
 *     0  "SPMISS01"        8-byte magic
 *     8  u32 version       SALLY_REPORT_VERSION
 *    12  u32 header length SALLY_REPORT_HDR
 *    16  64 bytes          image SHA-256, lowercase hexadecimal digits
 *    80  u16 pc, u8 bank key, u8 code[3], u8 mode, u8 loader state,
 *        u8 loader RUNAD flag, u8 0
 *    90  u32 loader next segment
 *    94  u64 frame
 *   102  u32 snapshot length
 *   106  snapshot (core/state.h)
 *   end  u64 FNV-1a check value of all bytes before it
 */
#ifndef SALLY_REPORT_H
#define SALLY_REPORT_H

#include <stddef.h>
#include <stdint.h>

#include "media.h"

#define SALLY_REPORT_VERSION 1u
#define SALLY_REPORT_HDR 106u
#define SALLY_QUOTA_REPORT ((size_t)1 << 20)

enum { SALLY_REPORT_WINDOW = 0, SALLY_REPORT_VERIFY = 1 };

typedef struct sally_report {
    char sha256[65];     /* image SHA-256, lowercase hexadecimal digits */
    uint16_t pc;         /* address of the missed code */
    uint8_t bank;        /* bank key (0: the machine has no banks) */
    uint8_t code[3];     /* the bytes at pc, pc + 1 and pc + 2, with no bus cycle */
    uint8_t mode;        /* SALLY_REPORT_WINDOW or SALLY_REPORT_VERIFY */
    uint8_t xex_state;   /* XEX loader (runtime/sp_xex.h): state, 0 to 3 */
    uint8_t xex_run_set; /* 0 or 1 */
    uint32_t xex_next;   /* next segment */
    uint64_t frame;      /* frames that GTIA completed since power-on */
    const uint8_t *snap; /* machine snapshot; after a parse, it points into the buffer */
    size_t snap_len;
} sally_report;

/* Length of a report with a snapshot of snap_len bytes. */
size_t sally_report_size(size_t snap_len);

/* Writes r into buf. Returns the length, or 0 if cap is too small or a
 * field is not valid. */
size_t sally_report_write(const sally_report *r, uint8_t *buf, size_t cap);

/* Parses a report. On success, out->snap points into buf. The parse does
 * not examine the snapshot itself: sally_state_load does that. The XEX
 * loader next segment is examined against the segment count by the
 * caller. */
sally_media_err sally_report_parse(const uint8_t *buf, size_t n, sally_report *out);

#endif
