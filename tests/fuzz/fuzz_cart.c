/* fuzz_cart.c - fuzz target for the cartridge parser (CART file and raw
 * 8K and 16K dumps) and the format detection (TC-20, SR-01). libFuzzer
 * calls LLVMFuzzerTestOneInput with each input; fuzz_replay.c calls it for
 * each file of a folder (the UBSan replay).
 *
 * Next to "no crash", the target checks that a parse result agrees with
 * the input: the length agrees with the type, and the data is the same as
 * the data bytes of the input. A failed check calls abort().
 */
#include "media.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static sally_cart cart; /* 16 KB: not on the stack */

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    sally_media_err e;
    size_t skip;
    (void)sally_media_detect(data, size);
    e = sally_cart_parse(data, size, &cart);
    if (e != SALLY_MEDIA_OK)
        return 0;
    if (!((cart.type == SALLY_CART_STD8 && cart.len == 8192u) || (cart.type == SALLY_CART_STD16 && cart.len == 16384u)))
        abort();
    skip = cart.had_header ? 16u : 0u;
    if (size != skip + cart.len || memcmp(cart.data, data + skip, cart.len) != 0)
        abort();
    return 0;
}
