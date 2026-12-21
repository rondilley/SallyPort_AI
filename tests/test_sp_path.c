/*
 * test_sp_path.c - sp_make_parents (tool/sp_path.c): new folders on more
 * than one level, folders that are there, a doubled separator, a path with
 * no parent part, and a file in the place of a folder.
 * argv[1]: a folder for the temporary folders.
 */
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define RMDIR(p) _rmdir(p)
#else
#include <unistd.h>
#define RMDIR(p) rmdir(p)
#endif

#include "sp_path.h"

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond);             \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

int main(int argc, char **argv)
{
    char base[1024], p[1200], f[1200];
    FILE *fp;
    if (argc < 2) {
        printf("usage: test_sp_path FOLDER\n");
        return 2;
    }
    snprintf(base, sizeof base, "%s/sp_path_test", argv[1]);

    /* Three new levels. */
    snprintf(p, sizeof p, "%s/a/b/game.exe", base);
    CHECK(sp_make_parents(p) == 0);
    snprintf(f, sizeof f, "%s/a/b", base);
    CHECK(is_dir(f));
    /* The file itself is not made. */
    CHECK(!is_dir(p));

    /* The folders are there: no error. */
    CHECK(sp_make_parents(p) == 0);

    /* A doubled separator. */
    snprintf(p, sizeof p, "%s/a//c/game.apk", base);
    CHECK(sp_make_parents(p) == 0);
    snprintf(f, sizeof f, "%s/a/c", base);
    CHECK(is_dir(f));

#ifdef _WIN32
    /* The Windows separator. */
    snprintf(p, sizeof p, "%s\\a\\d\\game.exe", base);
    CHECK(sp_make_parents(p) == 0);
    snprintf(f, sizeof f, "%s/a/d", base);
    CHECK(is_dir(f));
#endif

    /* No parent part. */
    CHECK(sp_make_parents("game.exe") == 0);
    CHECK(sp_make_parents("") != 0);

    /* A file with the name of a folder. */
    snprintf(f, sizeof f, "%s/file", base);
    fp = fopen(f, "w");
    CHECK(fp != NULL);
    if (fp != NULL)
        fclose(fp);
    snprintf(p, sizeof p, "%s/file/x/game.exe", base);
    CHECK(sp_make_parents(p) != 0);

    remove(f);
#ifdef _WIN32
    snprintf(f, sizeof f, "%s/a/d", base);
    RMDIR(f);
#endif
    snprintf(f, sizeof f, "%s/a/c", base);
    RMDIR(f);
    snprintf(f, sizeof f, "%s/a/b", base);
    RMDIR(f);
    snprintf(f, sizeof f, "%s/a", base);
    RMDIR(f);
    RMDIR(base);

    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("sp_path: all checks pass\n");
    return 0;
}
