/* fuzz_replay.c - runs a fuzz target on each file of the folders on the
 * command line, with no fuzzer engine (TC-20). The build compiles the
 * target and the parsers with UBSan in trap mode (zig cc), so undefined
 * behavior on an input stops the program. MSVC has no UBSan, so this
 * replay gives the UBSan check of the inputs that libFuzzer saved.
 *
 * Usage: fuzz_replay FOLDER...
 * Exit code 0: each file ran. 1: a folder or a file did not open.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define MAX_INPUT ((size_t)2 << 20)

static uint8_t buf[MAX_INPUT];
static unsigned long nrun;

static int run_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        fprintf(stderr, "fuzz_replay: cannot open %s\n", path);
        return 1;
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    (void)LLVMFuzzerTestOneInput(buf, n);
    nrun++;
    return 0;
}

static int run_folder(const char *dir)
{
    char p[1024];
    int rc = 0;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    snprintf(p, sizeof p, "%s/*", dir);
    h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "fuzz_replay: cannot read the folder %s\n", dir);
        return 1;
    }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        if (snprintf(p, sizeof p, "%s/%s", dir, fd.cFileName) < (int)sizeof p)
            rc |= run_file(p);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    struct dirent *e;
    if (d == NULL) {
        fprintf(stderr, "fuzz_replay: cannot read the folder %s\n", dir);
        return 1;
    }
    while ((e = readdir(d)) != NULL) {
        struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p)
            continue;
        if (stat(p, &st) == 0 && S_ISREG(st.st_mode))
            rc |= run_file(p);
    }
    closedir(d);
#endif
    return rc;
}

int main(int argc, char **argv)
{
    int i, rc = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: fuzz_replay FOLDER...\n");
        return 2;
    }
    for (i = 1; i < argc; i++)
        rc |= run_folder(argv[i]);
    printf("fuzz_replay: %lu inputs, no undefined behavior\n", nrun);
    return rc;
}
