/* sp_path.c - see sp_path.h. */
#include "sp_path.h"

#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define SP_MKDIR(p) _mkdir(p)
#else
#define SP_MKDIR(p) mkdir((p), 0777)
#endif

#define SP_PATH_CAP 4096u

static int is_sep(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static int is_dir(const char *p)
{
#ifdef _WIN32
    struct _stat64 st;
    return _stat64(p, &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

int sp_make_parents(const char *path)
{
    char buf[SP_PATH_CAP];
    size_t n = strlen(path), i, end = 0;
    if (n == 0 || n >= sizeof buf)
        return -1;
    for (i = 0; i < n; i++)
        if (is_sep(path[i]))
            end = i;
    if (end == 0)
        return 0; /* no parent part, or the root folder */
    memcpy(buf, path, end);
    buf[end] = 0;
    /* Each prefix that ends before a separator. A prefix such as "C:" or a
     * UNC server name gives an error from mkdir, and the loop continues:
     * the last check finds out if the parent is there. */
    for (i = 1; i < end; i++) {
        if (is_sep(buf[i]) && !is_sep(buf[i - 1])) {
            buf[i] = 0;
            (void)SP_MKDIR(buf);
            buf[i] = path[i];
        }
    }
    (void)SP_MKDIR(buf);
    return is_dir(buf) ? 0 : -1;
}
