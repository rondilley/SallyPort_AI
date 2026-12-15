/*
 * capdb.h - the capture database (FR-48, DR-03, ARCHITECTURE section 6).
 *
 * One file for each image: <output folder>/.sallyport-capture/<image
 * SHA-256>.db. Each port, and each resume, merges its capture runs into it.
 * The tool does not delete it. The ROM flow and the scans are not in it:
 * the tool does them again at each port.
 *
 * Data for each address (the capture data of tool/sallyport.c):
 *   flags        SP_CAP_* bits
 *   opcode       the opcode at the first capture
 *   opset        each opcode that a capture found at this address (a
 *                256-bit map; FR-49 variants). An address with more than one
 *                opcode gets SP_CAP_CONFLICT.
 *   indirect     IND_* kinds that got to this address
 *   exec_count   the highest count of one port (a merge keeps the larger
 *                value, so that a second merge of the same runs gives the
 *                same database)
 *   first_frame  frame + 1 of the first capture (0: none); a merge keeps
 *                the smaller value
 *
 * Format (little-endian):
 *     0  "SPCAPDB1"  8-byte magic
 *     8  u32 version (SP_CAPDB_VERSION)
 *    12  64 bytes    image SHA-256, lowercase hexadecimal digits
 *    76  64 bytes    OS image SHA-256
 *   140  u32 merges  count of merges into the database
 *   144  u32 count   count of address records, 0 to 65536
 *   148  records     u16 address (each larger than the one before), u8 flags,
 *                    u8 opcode, u8 indirect, u32 exec_count, u32 first_frame
 *        version 2 only:
 *        u32 sets    count of opcode sets, 0 to 65536
 *        sets        u16 address (each larger than the one before), 32-byte
 *                    opcode map; only for a CONFLICT address, and the map has
 *                    the opcode of the record and a minimum of 2 opcodes
 *   end  u64 FNV-1a check value of all bytes before it
 *
 * The tool reads version 1 too (before v0.4). Then each address gets only
 * its first opcode. This is safe: at run time, an opcode that is not in the
 * set gives the missed-code stop.
 *
 * The tool reads the file from the output folder, so the load treats it as
 * untrusted input: it checks each length and each field (SR-01).
 */
#ifndef SP_CAPDB_H
#define SP_CAPDB_H

#include <stddef.h>
#include <stdint.h>

#define SP_CAPDB_VERSION 2u
#define SP_CAPDB_HDR 148u
#define SP_CAPDB_REC 13u
#define SP_CAPDB_SET 34u
#define SP_CAPDB_MAX (SP_CAPDB_HDR + 65536u * SP_CAPDB_REC + 4u + 65536u * SP_CAPDB_SET + 8u)

enum {
    SP_CAP_SEEN = 0x01,     /* a capture run got to this instruction */
    SP_CAP_CONFLICT = 0x02, /* RAM: a different opcode at a later capture */
    SP_CAP_ENTERED = 0x04,  /* reached by a non-sequential transfer */
    SP_CAP_CODEBYTE = 0x08, /* a byte of a captured instruction */
    SP_CAP_WRITTEN = 0x10,  /* a write to this code byte */
    SP_CAP_ALL = 0x1F
};
#define SP_CAP_IND_ALL 0x0Fu /* IND_RTS | IND_RTI | IND_JMPI | IND_INT */

typedef struct sp_capdb {
    char sha256[65];
    char os_sha256[65];
    uint32_t merges;
    uint8_t flags[65536];
    uint8_t opcode[65536];
    uint8_t opset[65536][32]; /* bit (op & 7) of byte (op >> 3) */
    uint8_t indirect[65536];
    uint32_t exec_count[65536];
    uint32_t first_frame[65536];
} sp_capdb;

/* An empty database for an image and an OS image. */
void sp_capdb_init(sp_capdb *db, const char *sha256, const char *os_sha256);

/* Merges src into dst. The opcode sets are joined. A SEEN address with more
 * than one opcode gets SP_CAP_CONFLICT. */
void sp_capdb_merge(sp_capdb *dst, const sp_capdb *src);

/* The opcode set of a SEEN address into out (32 bytes). It always has the
 * opcode of the record. Returns the count of opcodes in the set. */
unsigned sp_capdb_opset(const sp_capdb *db, unsigned a, uint8_t out[32]);

/* Count of addresses with SP_CAP_SEEN. */
unsigned sp_capdb_seen(const sp_capdb *db);

/* Writes the file form into buf (cap at least SP_CAPDB_MAX). Returns the
 * length. */
size_t sp_capdb_write(const sp_capdb *db, uint8_t *buf, size_t cap);

/* Parses the file form into db. The image and OS hashes must agree with
 * the expected values. Returns 0, or -1 with a fixed text in *err. */
int sp_capdb_parse(sp_capdb *db, const uint8_t *buf, size_t n, const char *sha256, const char *os_sha256,
                   const char **err);

/* Reads the database file. Returns 1 if there is no file (db is empty),
 * 0 if it loaded, or -1 with a fixed text in *err. */
int sp_capdb_load(sp_capdb *db, const char *path, const char *sha256, const char *os_sha256, const char **err);

/* Writes the database file: first to path + ".tmp", then a rename, so
 * that a stop during the write does not damage the database. */
int sp_capdb_save(const sp_capdb *db, const char *path);

#endif
