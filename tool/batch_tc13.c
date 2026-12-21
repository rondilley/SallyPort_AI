/* batch_tc13.c - see batch_tc13.h. */
#include "batch_tc13.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TC13_MAX_FILE (1024ul * 1024ul)

/* The number after "key": in obj (up to the closing brace). */
static int field(const char *obj, const char *end, const char *key, unsigned long long *v)
{
    char pat[48];
    const char *p;
    char *stop;
    snprintf(pat, sizeof pat, "\"%s\":", key);
    p = strstr(obj, pat);
    if (p == NULL || p >= end)
        return -1;
    p += strlen(pat);
    while (p < end && (*p == ' ' || *p == '\t'))
        p++;
    if (p >= end || !isdigit((unsigned char)*p))
        return -1;
    *v = strtoull(p, &stop, 10);
    return stop <= end ? 0 : -1;
}

int sp_batch_tc13_parse(const char *text, sp_batch_tc13 *t)
{
    const char *obj, *end;
    sp_batch_tc13 r;
    obj = strstr(text, "\"tc13\":");
    if (obj == NULL)
        return -1;
    obj = strchr(obj, '{');
    if (obj == NULL)
        return -1;
    end = strchr(obj, '}');
    if (end == NULL)
        return -1;
    if (field(obj, end, "instructions", &r.instructions) || field(obj, end, "ram_instructions", &r.ram_instructions) ||
        field(obj, end, "executions", &r.executions) || field(obj, end, "ram_executions", &r.ram_executions) ||
        field(obj, end, "ram_not_in_image", &r.not_in_image) ||
        field(obj, end, "ram_written_after_execution", &r.written) ||
        field(obj, end, "variant_addresses", &r.variants))
        return -1;
    if (r.ram_instructions > r.instructions || r.ram_executions > r.executions)
        return -1;
    *t = r;
    return 0;
}

int sp_batch_tc13_read(const char *path, sp_batch_tc13 *t)
{
    FILE *f;
    char *buf;
    size_t n;
    int rc;
    f = fopen(path, "rb");
    if (f == NULL)
        return -1;
    buf = malloc(TC13_MAX_FILE + 1u);
    if (buf == NULL) {
        fclose(f);
        return -1;
    }
    n = fread(buf, 1, TC13_MAX_FILE, f);
    fclose(f);
    buf[n] = 0;
    rc = sp_batch_tc13_parse(buf, t);
    free(buf);
    return rc;
}
