/*
 * file.c - read an image file with the size quota check first (SR-07).
 */
#include "media.h"

#include <stdio.h>

sally_media_err sally_media_read_file(const char *path, uint8_t *buf, size_t cap, size_t quota, size_t *len)
{
    FILE *f;
    long sz;
    size_t n, got;
    int extra;

    if (path == NULL || len == NULL || (buf == NULL && cap != 0))
        return SALLY_MEDIA_EARG;
    f = fopen(path, "rb");
    if (f == NULL)
        return SALLY_MEDIA_EOPEN;
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return SALLY_MEDIA_EREAD;
    }
    n = (size_t)sz;
    if (n > quota) {
        fclose(f);
        return SALLY_MEDIA_EQUOTA;
    }
    if (n > cap) {
        fclose(f);
        return SALLY_MEDIA_EARG;
    }
    got = fread(buf, 1, n, f);
    extra = fgetc(f); /* the file must not have grown */
    fclose(f);
    if (got != n || extra != EOF)
        return SALLY_MEDIA_EREAD;
    *len = n;
    return SALLY_MEDIA_OK;
}
