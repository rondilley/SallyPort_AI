/*
 * sally_version.c - version string of libsally.
 */
#include "sally.h"

#ifndef SALLY_VERSION_STRING
#error "SALLY_VERSION_STRING must come from the build (CMakeLists.txt)"
#endif

const char *sally_version(void)
{
    return SALLY_VERSION_STRING;
}
