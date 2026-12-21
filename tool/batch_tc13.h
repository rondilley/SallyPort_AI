/*
 * batch_tc13.h - the TC-13 run-time code statistics of one port, for the
 * status rows and the class report of `sallyport batch` (FR-05, TC-13).
 *
 * The port command writes the statistics into the "tc13" object of its
 * JSON report (tool/sallyport.c). The batch item process reads them from
 * that file. The parser reads only the numbers of the known keys.
 */
#ifndef SP_BATCH_TC13_H
#define SP_BATCH_TC13_H

#include <stddef.h>

typedef struct sp_batch_tc13 {
    unsigned long long instructions;     /* executed instruction addresses */
    unsigned long long ram_instructions; /* of these, on RAM pages */
    unsigned long long executions;       /* all executions */
    unsigned long long ram_executions;   /* executions on RAM pages */
    unsigned long long not_in_image;     /* RAM instructions with bytes not from the image */
    unsigned long long written;          /* RAM instructions written after execution in the same run */
    unsigned long long variants;         /* RAM addresses with code variants (FR-49) */
} sp_batch_tc13;

/* Reads the "tc13" object from the text of a port JSON report. Returns 0,
 * or -1 if the object or one of its 7 keys is not there. */
int sp_batch_tc13_parse(const char *text, sp_batch_tc13 *t);

/* Reads the port JSON report at path (at most 1 MiB) with
 * sp_batch_tc13_parse. Returns 0 or -1. */
int sp_batch_tc13_read(const char *path, sp_batch_tc13 *t);

#endif
