/* fuzz_xex.c - fuzz target for the XEX parser and the format detection
 * (TC-20, SR-01). libFuzzer calls LLVMFuzzerTestOneInput with each input;
 * fuzz_replay.c calls it for each file of a folder (the UBSan replay).
 *
 * Next to "no crash", the target checks that a parse result agrees with
 * the input: each segment is inside the image, its end is not before its
 * start, and the segments do not overlap in the image. A failed check
 * calls abort(), and the fuzzer records the input as a crash.
 */
#include "media.h"

#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static sally_xex xex; /* 6 KB: not on the stack */

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    sally_media_err e;
    size_t prev_end = 2;
    unsigned i;
    (void)sally_media_detect(data, size);
    e = sally_xex_parse(data, size, &xex);
    if (e != SALLY_MEDIA_OK)
        return 0;
    if (xex.nseg == 0 || xex.nseg > SALLY_XEX_MAX_SEGS || xex.trailing > 3u)
        abort();
    for (i = 0; i < xex.nseg; i++) {
        const sally_xex_seg *s = &xex.seg[i];
        size_t len;
        if (s->end < s->start)
            abort();
        len = (size_t)(s->end - s->start) + 1u;
        if (s->offset < prev_end + 4u || s->offset > size || len > size - s->offset)
            abort();
        prev_end = s->offset + len;
    }
    if (prev_end + xex.trailing > size)
        abort();
    return 0;
}
