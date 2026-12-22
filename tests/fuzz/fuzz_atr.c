/* fuzz_atr.c - fuzz target for the ATR parser (TC-20, SR-01, v0.5).
 * libFuzzer calls LLVMFuzzerTestOneInput with each input; fuzz_replay.c
 * calls it for each file of a folder (the UBSan replay).
 *
 * Next to "no crash", the target checks each parse result: the data is in
 * the input, and each sector on the disk reads. A failed check calls abort().
 */
#include "media.h"

#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    sally_atr a;
    unsigned s;
    (void)sally_media_detect(data, size);
    if (sally_atr_parse(data, size, &a) != SALLY_MEDIA_OK)
        return 0;
    if (a.data != data + 16 || a.data_len != size - 16u || a.sectors == 0)
        abort();
    for (s = 0; s <= a.sectors + 1u; s++) {
        uint8_t sec[256];
        unsigned len = 0;
        int r = sally_atr_read(&a, s, sec, &len);
        if ((s == 0 || s > a.sectors) ? r == 0 : (r != 0 || (len != 128u && len != 256u)))
            abort();
    }
    return 0;
}
