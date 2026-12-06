/*
 * test_version.c - libsally links, and its version agrees with the build.
 */
#include <stdio.h>
#include <string.h>
#include "sally.h"

int main(void)
{
    const char *v = sally_version();
    if (v == NULL || strcmp(v, SALLY_EXPECTED_VERSION) != 0) {
        fprintf(stderr, "sally_version() = \"%s\", expected \"%s\"\n",
                v ? v : "(null)", SALLY_EXPECTED_VERSION);
        return 1;
    }
    printf("libsally %s\n", v);
    return 0;
}
