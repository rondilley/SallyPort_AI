/* batch.c - `sallyport batch` (FR-05, ARCHITECTURE section 13, TC-05
 * levels a and b, TC-08). See batch.h.
 *
 * Files in DIR (the --out folder):
 *   batch_list.txt     line 1 "root<TAB>FOLDER", then one path relative to
 *                      FOLDER for each image, sorted (byte order)
 *   items/NNNNN.row    the status row of image NNNNN (the item process)
 *   items/NNNNN.log    the output of the item process and of its port
 *   batch_status.tsv   all rows, in list order
 *   batch_report.txt   the counts for each class and level
 * At v0.3 the status rows go to a tab-separated file. The SQLite corpus
 * database of DR-04 is a Scale requirement.
 */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include "batch.h"
#include "batch_tc13.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define SP_MKDIR(p) _mkdir(p)
#define SP_POPEN _popen
#define SP_PCLOSE _pclose
#define SP_RMDIR(p) _rmdir(p)
#else
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define SP_MKDIR(p) mkdir((p), 0777)
#define SP_POPEN popen
#define SP_PCLOSE pclose
#define SP_RMDIR(p) rmdir(p)
#endif

#define B_PATH 1024u
#define B_MAX_FILES 20000u
#define B_ROW 2048u

/* ---- Small helpers ------------------------------------------------------ */

void sp_batch_field(char *s)
{
    for (; *s; s++)
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
}

int sp_batch_cmd_safe(const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c == '"' || c == '%' || c == '$' || c == '`')
            return 0;
#ifndef _WIN32
        if (c == '\\')
            return 0;
#endif
    }
    return 1;
}

int sp_batch_self_path(const char *argv0, char *out, size_t cap)
{
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    (void)argv0;
    return n == 0 || n >= cap ? -1 : 0;
#elif defined(__APPLE__)
    char raw[PATH_MAX], tmp[PATH_MAX];
    uint32_t n = sizeof raw;
    (void)argv0;
    if (_NSGetExecutablePath(raw, &n) != 0 || realpath(raw, tmp) == NULL)
        return -1;
    return snprintf(out, cap, "%s", tmp) >= (int)cap ? -1 : 0;
#else
    char tmp[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", tmp, sizeof tmp - 1u);
    if (n <= 0) {
        if (realpath(argv0, tmp) == NULL)
            return -1;
    } else {
        tmp[n] = 0;
    }
    return snprintf(out, cap, "%s", tmp) >= (int)cap ? -1 : 0;
#endif
}

static int is_dir(const char *p)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int abs_path(const char *in, char *out, size_t cap)
{
#ifdef _WIN32
    return _fullpath(out, in, cap) != NULL ? 0 : -1;
#else
    char tmp[PATH_MAX];
    if (realpath(in, tmp) == NULL)
        return -1;
    return snprintf(out, cap, "%s", tmp) >= (int)cap ? -1 : 0;
#endif
}

/* ---- Folder walk ---------------------------------------------------------- */

static char **files;
static unsigned long nfiles;
static int walk_error;

static void add_file(const char *rel)
{
    char *c;
    if (nfiles == B_MAX_FILES) {
        walk_error = 1;
        return;
    }
    c = malloc(strlen(rel) + 1u);
    if (c == NULL) {
        walk_error = 1;
        return;
    }
    strcpy(c, rel);
    files[nfiles++] = c;
}

/* Adds the regular files below root/rel. Names that start with '.' are
 * not used. */
static void walk(const char *root, const char *rel, int depth)
{
    char dir[B_PATH], sub[B_PATH], full[B_PATH];
    if (depth > 16) {
        walk_error = 1;
        return;
    }
    if (snprintf(dir, sizeof dir, "%s%s%s", root, rel[0] ? "/" : "", rel) >= (int)sizeof dir) {
        walk_error = 1;
        return;
    }
#ifdef _WIN32
    {
        WIN32_FIND_DATAA fd;
        HANDLE h;
        char pat[B_PATH + 4];
        snprintf(pat, sizeof pat, "%s/*", dir);
        h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return;
        do {
            const char *n = fd.cFileName;
            if (n[0] == '.')
                continue;
            if (snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", n) >= (int)sizeof sub) {
                walk_error = 1;
                continue;
            }
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                walk(root, sub, depth + 1);
            else
                add_file(sub);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR *d = opendir(dir);
        struct dirent *e;
        if (d == NULL)
            return;
        while ((e = readdir(d)) != NULL) {
            struct stat st;
            if (e->d_name[0] == '.')
                continue;
            if (snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name) >= (int)sizeof sub ||
                snprintf(full, sizeof full, "%s/%s", dir, e->d_name) >= (int)sizeof full) {
                walk_error = 1;
                continue;
            }
            if (stat(full, &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode))
                walk(root, sub, depth + 1);
            else if (S_ISREG(st.st_mode))
                add_file(sub);
        }
        closedir(d);
    }
#endif
    (void)full;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void sp_batch_rm_dir(const char *dir)
{
    char p[B_PATH];
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;
    snprintf(p, sizeof p, "%s/*", dir);
    h = FindFirstFileA(p, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            if (snprintf(p, sizeof p, "%s/%s", dir, fd.cFileName) < (int)sizeof p)
                remove(p);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR *d = opendir(dir);
    struct dirent *e;
    if (d != NULL) {
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < (int)sizeof p && !is_dir(p))
                remove(p);
        }
        closedir(d);
    }
#endif
    SP_RMDIR(dir);
}

/* ---- The list file ---------------------------------------------------------- */

int sp_batch_list_get(const char *list_path, unsigned long index, char *path, size_t cap, char *rel, size_t rel_cap)
{
    FILE *f = fopen(list_path, "r");
    char line[B_PATH], root[B_PATH];
    unsigned long i = 0;
    int r = -1;
    if (f == NULL)
        return -1;
    if (fgets(line, sizeof line, f) == NULL || strncmp(line, "root\t", 5) != 0) {
        fclose(f);
        return -1;
    }
    line[strcspn(line, "\r\n")] = 0;
    snprintf(root, sizeof root, "%s", line + 5);
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (i++ != index)
            continue;
        if (strstr(line, "..") == NULL && line[0] != '/' && snprintf(path, cap, "%s/%s", root, line) < (int)cap &&
            snprintf(rel, rel_cap, "%s", line) < (int)rel_cap)
            r = 0;
        break;
    }
    fclose(f);
    return r;
}

/* ---- Item processes ------------------------------------------------------------- */

static char b_self[B_PATH], b_out[B_PATH], b_folder[B_PATH];
static unsigned long b_frames = 3600, b_next, b_done;
static int b_keep;
static SDL_Mutex *b_lock;

static void row_path(unsigned long i, const char *ext, char *p, size_t cap)
{
    snprintf(p, cap, "%s/items/%05lu.%s", b_out, i, ext);
}

/* The item process writes the row. If it stops with no row, the batch
 * writes one (TC-08: a SallyPort defect). */
static void run_item(unsigned long i)
{
    char cmd[3 * B_PATH], wrapped[3 * B_PATH + 8], logp[B_PATH + 32], rowp[B_PATH + 32], buf[512];
    FILE *p, *log, *t;
    int rc;
    snprintf(cmd, sizeof cmd, "\"%s\" batch-item \"%s\" %lu %lu%s 2>&1", b_self, b_out, i, b_frames,
             b_keep ? " keep" : "");
#ifdef _WIN32
    snprintf(wrapped, sizeof wrapped, "\"%s\"", cmd);
#else
    snprintf(wrapped, sizeof wrapped, "%s", cmd);
#endif
    row_path(i, "log", logp, sizeof logp);
    row_path(i, "row", rowp, sizeof rowp);
    remove(rowp);
    log = fopen(logp, "w");
    p = SP_POPEN(wrapped, "r");
    if (p == NULL) {
        rc = -1;
    } else {
        while (fgets(buf, sizeof buf, p) != NULL)
            if (log)
                fputs(buf, log);
        rc = SP_PCLOSE(p);
    }
    if (log)
        fclose(log);
    t = fopen(rowp, "r");
    if (t != NULL) {
        fclose(t);
        return;
    }
    t = fopen(rowp, "w");
    if (t != NULL) {
        char rel[B_PATH], full[B_PATH];
        char list[B_PATH + 32];
        snprintf(list, sizeof list, "%s/batch_list.txt", b_out);
        if (sp_batch_list_get(list, i, full, sizeof full, rel, sizeof rel) != 0)
            snprintf(rel, sizeof rel, "?");
        sp_batch_field(rel);
        fprintf(t, "%lu\t%s\t-\t-\t-\t-\tnot run\tnot run\t%s\tthe item process stopped with no row (exit %d)\t%s\t%s\n",
                i, rel, SP_FAIL_DEFECT, rc, "-", SP_BATCH_TC13_NONE);
        fclose(t);
    }
}

static int SDLCALL worker(void *arg)
{
    (void)arg;
    for (;;) {
        unsigned long i, d;
        SDL_LockMutex(b_lock);
        i = b_next++;
        SDL_UnlockMutex(b_lock);
        if (i >= nfiles)
            return 0;
        run_item(i);
        SDL_LockMutex(b_lock);
        d = ++b_done;
        if (d % 50u == 0 || d == nfiles) {
            printf("batch: %lu of %lu images done\n", d, nfiles);
            fflush(stdout);
        }
        SDL_UnlockMutex(b_lock);
    }
}

/* ---- Summary -------------------------------------------------------------------- */

#define B_MAX_CLASS 16u
#define B_MAX_FAIL 12u
typedef struct cls_count {
    char name[32];
    unsigned long n, a, b, port, tc04, xl;
    /* TC-13: titles with data, with RAM code, with RAM code written after
     * execution, with variants; and the sums of the counts of all titles. */
    unsigned long t13, t13_ram, t13_written, t13_variants;
    unsigned long long s_instr, s_ram_instr, s_exec, s_ram_exec;
    char fail[B_MAX_FAIL][32];
    unsigned long nfail[B_MAX_FAIL];
} cls_count;

static cls_count cls[B_MAX_CLASS];
static unsigned ncls;

static cls_count *cls_get(const char *name)
{
    unsigned i;
    for (i = 0; i < ncls; i++)
        if (!strcmp(cls[i].name, name))
            return &cls[i];
    if (ncls == B_MAX_CLASS)
        return &cls[B_MAX_CLASS - 1u];
    snprintf(cls[ncls].name, sizeof cls[ncls].name, "%s", name);
    return &cls[ncls++];
}

static void fail_add(cls_count *c, const char *f)
{
    unsigned i;
    for (i = 0; i < B_MAX_FAIL && c->fail[i][0]; i++)
        if (!strcmp(c->fail[i], f))
            break;
    if (i == B_MAX_FAIL)
        return;
    snprintf(c->fail[i], sizeof c->fail[i], "%s", f);
    c->nfail[i]++;
}

/* Splits a row in place. Returns the number of fields. */
static int split(char *row, char **f, int max)
{
    int n = 0;
    char *s = row;
    row[strcspn(row, "\r\n")] = 0;
    while (n < max) {
        char *t = strchr(s, '\t');
        f[n++] = s;
        if (t == NULL)
            break;
        *t = 0;
        s = t + 1;
    }
    return n;
}

static double share(unsigned long long part, unsigned long long all)
{
    return all ? 100.0 * (double)part / (double)all : 0.0;
}

static void report(FILE *o, unsigned long dup)
{
    unsigned i, k;
    fprintf(o, "SallyPort batch report (FR-05, TC-05 levels a and b, TC-08, TC-13)\n");
    fprintf(o, "folder: %s\n", b_folder);
    fprintf(o, "images: %lu (%lu with the same SHA-256 as an earlier image)\n", nfiles, dup);
    fprintf(o, "capture frames for each port run: %lu\n\n", b_frames);
    fprintf(o, "Levels: a = parses and is classified, b = loads and gets to a stable first frame.\n");
    fprintf(o, "Port = the executable was built. TC-04 = co-simulation gives \"same\" for each run.\n");
    fprintf(o, "The counts are for each class. There is no combined pass (TC-05).\n\n");
    fprintf(o, "%-22s %7s %7s %7s %7s %7s %5s\n", "class", "images", "level a", "level b", "port", "TC-04", "XL");
    for (i = 0; i < ncls; i++)
        fprintf(o, "%-22s %7lu %7lu %7lu %7lu %7lu %5lu\n", cls[i].name, cls[i].n, cls[i].a, cls[i].b, cls[i].port,
                cls[i].tc04, cls[i].xl);
    fprintf(o, "\nRun-time code (TC-13), for each class, from the titles with a port. The capture of a batch\n"
               "port is short (--frames, 1 random run, no key presses), so the counts are lower than in a full port.\n"
               "data = titles with TC-13 data. RAM code = titles with instructions in RAM. written = titles with\n"
               "RAM instructions written after execution. variants = titles with code variants (FR-49).\n"
               "RAM instr and RAM exec = the RAM share of the sums of all titles of the class. No threshold.\n\n");
    fprintf(o, "%-22s %7s %8s %7s %8s %9s %8s\n", "class", "data", "RAM code", "written", "variants", "RAM instr",
            "RAM exec");
    for (i = 0; i < ncls; i++)
        fprintf(o, "%-22s %7lu %8lu %7lu %8lu %8.1f%% %7.1f%%\n", cls[i].name, cls[i].t13, cls[i].t13_ram,
                cls[i].t13_written, cls[i].t13_variants, share(cls[i].s_ram_instr, cls[i].s_instr),
                share(cls[i].s_ram_exec, cls[i].s_exec));
    fprintf(o, "\nFailure classes (TC-08), for each class:\n");
    for (i = 0; i < ncls; i++) {
        for (k = 0; k < B_MAX_FAIL && cls[i].fail[k][0]; k++)
            fprintf(o, "  %-22s %-22s %7lu\n", cls[i].name, cls[i].fail[k], cls[i].nfail[k]);
    }
}

static int collect(void)
{
    char p[B_PATH + 32], row[B_ROW];
    FILE *o, *r;
    unsigned long i, dup = 0;
    char (*shas)[65] = calloc(nfiles ? nfiles : 1u, 65);
    if (shas == NULL)
        return -1;
    snprintf(p, sizeof p, "%s/batch_status.tsv", b_out);
    o = fopen(p, "w");
    if (o == NULL) {
        free(shas);
        return -1;
    }
    fprintf(o, "%s\n", SP_BATCH_ROW_HEADER);
    for (i = 0; i < nfiles; i++) {
        char *f[SP_BATCH_ROW_FIELDS + 1];
        int n;
        unsigned long k;
        cls_count *c;
        row_path(i, "row", p, sizeof p);
        r = fopen(p, "r");
        if (r == NULL || fgets(row, sizeof row, r) == NULL) {
            snprintf(row, sizeof row, "%lu\t%s\t-\t-\t-\t-\tnot run\tnot run\t%s\tno row\t-\t%s\n", i, files[i],
                     SP_FAIL_DEFECT, SP_BATCH_TC13_NONE);
        }
        if (r)
            fclose(r);
        row[strcspn(row, "\r\n")] = 0;
        fprintf(o, "%s\n", row);
        n = split(row, f, SP_BATCH_ROW_FIELDS + 1);
        if (n < 11)
            continue;
        for (k = 0; k < i && strcmp(f[2], "-") != 0; k++)
            if (!strcmp(shas[k], f[2]))
                break;
        if (strcmp(f[2], "-") != 0 && k < i)
            dup++;
        snprintf(shas[i], 65, "%s", f[2]);
        c = cls_get(f[3]);
        c->n++;
        if (!strcmp(f[5], "a") || !strcmp(f[5], "b"))
            c->a++;
        if (!strcmp(f[5], "b"))
            c->b++;
        if (!strcmp(f[6], "ok"))
            c->port++;
        if (!strncmp(f[7], "pass", 4))
            c->tc04++;
        if (!strncmp(f[4], "XL", 2))
            c->xl++;
        fail_add(c, f[8]);
        if (n == SP_BATCH_ROW_FIELDS && strcmp(f[11], "-") != 0) {
            unsigned long long v[7];
            int j;
            for (j = 0; j < 7; j++)
                v[j] = strtoull(f[11 + j], NULL, 10);
            c->t13++;
            c->t13_ram += v[1] != 0;
            c->t13_written += v[5] != 0;
            c->t13_variants += v[6] != 0;
            c->s_instr += v[0];
            c->s_ram_instr += v[1];
            c->s_exec += v[2];
            c->s_ram_exec += v[3];
        }
    }
    fclose(o);
    snprintf(p, sizeof p, "%s/batch_report.txt", b_out);
    o = fopen(p, "w");
    if (o == NULL) {
        free(shas);
        return -1;
    }
    report(o, dup);
    fclose(o);
    report(stdout, dup);
    printf("\nrows: %s/batch_status.tsv\nreport: %s/batch_report.txt\n", b_out, b_out);
    free(shas);
    return 0;
}

/* ---- The batch command ------------------------------------------------------------ */

static int batch_usage(void)
{
    fprintf(stderr, "usage: sallyport batch FOLDER --out DIR [--jobs N] [--frames N] [--keep]\n"
                    "  Ports and tests each image file below FOLDER (FR-05). One status row for each\n"
                    "  image goes to DIR/batch_status.tsv, and the counts for each class and level go\n"
                    "  to DIR/batch_report.txt. --jobs: images at the same time (default: the number of\n"
                    "  logical processors). --frames: frames of each capture and co-simulation run\n"
                    "  (default 3600). --keep: keep the executables and work files.\n");
    return 2;
}

int sp_batch_main(int argc, char **argv, const char *self, int cores)
{
    const char *folder = NULL, *out = NULL;
    unsigned long jobs = cores > 0 ? (unsigned long)cores : 1u, i;
    char p[B_PATH + 32];
    SDL_Thread *th[256];
    FILE *f;
    int k;
    for (k = 2; k < argc; k++) {
        if (!strcmp(argv[k], "--out") && k + 1 < argc)
            out = argv[++k];
        else if (!strcmp(argv[k], "--jobs") && k + 1 < argc)
            jobs = strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--frames") && k + 1 < argc)
            b_frames = strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--keep"))
            b_keep = 1;
        else if (argv[k][0] != '-' && folder == NULL)
            folder = argv[k];
        else
            return batch_usage();
    }
    if (folder == NULL || out == NULL || jobs == 0 || jobs > 256u || b_frames == 0 || b_frames > 36000ul)
        return batch_usage();
    if (abs_path(folder, b_folder, sizeof b_folder) != 0 || !is_dir(b_folder)) {
        fprintf(stderr, "sallyport: batch: %s is not a folder\n", folder);
        return 2;
    }
    if (SP_MKDIR(out) != 0 && errno != EEXIST) {
        fprintf(stderr, "sallyport: batch: cannot make the folder %s\n", out);
        return 1;
    }
    if (abs_path(out, b_out, sizeof b_out) != 0 || strlen(b_out) > 700u) {
        fprintf(stderr, "sallyport: batch: the path of %s is not available or too long\n", out);
        return 2;
    }
    snprintf(b_self, sizeof b_self, "%s", self);
    /* The tool path and DIR go into the command lines of the item
     * processes; the image paths do not. */
    if (!sp_batch_cmd_safe(b_self) || !sp_batch_cmd_safe(b_out)) {
        fprintf(stderr, "sallyport: batch: the tool path or the --out path has a character that a command line "
                        "cannot hold (\" %% $ ` \\ or a control character)\n");
        return 2;
    }
    snprintf(p, sizeof p, "%s/items", b_out);
    if (SP_MKDIR(p) != 0 && errno != EEXIST) {
        fprintf(stderr, "sallyport: batch: cannot make the folder %s\n", p);
        return 1;
    }
    files = malloc(sizeof *files * B_MAX_FILES);
    if (files == NULL)
        return 1;
    walk(b_folder, "", 0);
    if (walk_error)
        fprintf(stderr, "sallyport: batch: some files below %s were not used (path too long, too deep, or more "
                        "than %u files)\n", b_folder, B_MAX_FILES);
    qsort(files, nfiles, sizeof *files, cmp_str);
    snprintf(p, sizeof p, "%s/batch_list.txt", b_out);
    f = fopen(p, "w");
    if (f == NULL) {
        fprintf(stderr, "sallyport: batch: cannot write %s\n", p);
        return 1;
    }
    fprintf(f, "root\t%s\n", b_folder);
    for (i = 0; i < nfiles; i++) {
        if (strchr(files[i], '\n') || strchr(files[i], '\r'))
            files[i][0] = '.'; /* a line end in a name: the item reads no image */
        fprintf(f, "%s\n", files[i]);
    }
    fclose(f);
    if (jobs > nfiles)
        jobs = nfiles ? nfiles : 1u;
    printf("batch: %lu images below %s, %lu at the same time, %lu frames for each run\n", nfiles, b_folder, jobs,
           b_frames);
    fflush(stdout);
    b_lock = SDL_CreateMutex();
    if (b_lock == NULL) {
        fprintf(stderr, "sallyport: batch: %s\n", SDL_GetError());
        return 1;
    }
    for (i = 0; i < jobs; i++) {
        th[i] = SDL_CreateThread(worker, "batch", NULL);
        if (th[i] == NULL) {
            fprintf(stderr, "sallyport: batch: %s\n", SDL_GetError());
            jobs = i;
            break;
        }
    }
    if (jobs == 0)
        worker(NULL);
    for (i = 0; i < jobs; i++)
        SDL_WaitThread(th[i], NULL);
    SDL_DestroyMutex(b_lock);
    if (collect() != 0) {
        fprintf(stderr, "sallyport: batch: cannot write the status rows or the report in %s\n", b_out);
        return 1;
    }
    return 0;
}
