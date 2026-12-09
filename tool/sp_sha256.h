/*
 * sp_sha256.h - SHA-256 (FIPS 180-4), for the image hash in the port report
 * and in the executable (DR-01, FR-03). New code from the standard.
 */
#ifndef SP_SHA256_H
#define SP_SHA256_H

#include <stddef.h>
#include <stdint.h>

/* Writes the hash of data as 64 lowercase hexadecimal digits and a 0. */
void sp_sha256_hex(const uint8_t *data, size_t n, char out[65]);

#endif
