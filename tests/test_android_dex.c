/*
 * test_android_dex.c - the check for an old classes.dex (tool/android.c,
 * sp_android_dex_stale). argv[1]: a folder for two temporary files.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/types.h>
#ifdef _WIN32
#include <sys/utime.h>
#define SP_UTIMBUF struct _utimbuf
#define SP_UTIME _utime
#else
#include <utime.h>
#define SP_UTIMBUF struct utimbuf
#define SP_UTIME utime
#endif

#include "android.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static int make_file(const char *path, time_t t)
{
    SP_UTIMBUF u;
    FILE *f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    fputs("x", f);
    if (fclose(f) != 0)
        return -1;
    u.actime = t;
    u.modtime = t;
    return SP_UTIME(path, &u);
}

int main(int argc, char **argv)
{
    char dex[1024], java[1024];
    if (argc < 2) {
        printf("usage: test_android_dex FOLDER\n");
        return 2;
    }
    snprintf(dex, sizeof dex, "%s/test_android.dex", argv[1]);
    snprintf(java, sizeof java, "%s/test_android.java", argv[1]);
    remove(dex);
    remove(java);

    /* No files: no warning. */
    CHECK(sp_android_dex_stale(dex, java) == 0);

    /* Only the Java file: no warning (the copy step gives the error). */
    CHECK(make_file(java, (time_t)2000000000) == 0);
    CHECK(sp_android_dex_stale(dex, java) == 0);

    /* The dex is newer than the Java file. */
    CHECK(make_file(dex, (time_t)2000000100) == 0);
    CHECK(sp_android_dex_stale(dex, java) == 0);

    /* The same time (a tar copy gives all files one time). */
    CHECK(make_file(java, (time_t)2000000100) == 0);
    CHECK(sp_android_dex_stale(dex, java) == 0);

    /* The Java file is newer: the dex is old. */
    CHECK(make_file(java, (time_t)2000000200) == 0);
    CHECK(sp_android_dex_stale(dex, java) == 1);

    remove(dex);
    remove(java);
    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("android_dex: all checks pass\n");
    return 0;
}
