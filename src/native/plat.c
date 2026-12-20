/*
 * plat.c - host (POSIX) platform layer for the native test build.
 */
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "lisp/lisp.h"

/* Host-only heap probe for tests and debugging. */
static value prim_free_space(value args)
{
    (void)args;
    return FIXNUM((intptr_t)L.free_words);
}

static const LispPrim plat_prims[] = {
    { "free-space", prim_free_space, 0, 0 },
};

void lisp_plat_init(void)
{
    lisp_define_prims(plat_prims, sizeof(plat_prims) / sizeof(plat_prims[0]));
}

void lisp_plat_fatal(void)
{
    abort();
}

void lisp_plat_exit(int code)
{
    exit(code);
}

void lisp_plat_idle(void)
{
}

int lisp_plat_break_requested(void)
{
    return 0;
}

void lisp_plat_gc_scan(void)
{
}

int lisp_plat_console_read(void *buf, int len)
{
    return (int)read(0, buf, (size_t)len);
}

int lisp_plat_console_write(const void *buf, int len)
{
    return (int)write(1, buf, (size_t)len);
}

int lisp_plat_console_pending(void)
{
    return 0;
}

int lisp_plat_open(const char *path, int for_write, int append)
{
    int flags;
    if (for_write)
        flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
    else
        flags = O_RDONLY;
    return open(path, flags, 0644);
}

int lisp_plat_read(int fd, void *buf, int len)
{
    return (int)read(fd, buf, (size_t)len);
}

int lisp_plat_write(int fd, const void *buf, int len)
{
    return (int)write(fd, buf, (size_t)len);
}

int lisp_plat_close(int fd)
{
    return close(fd);
}

int lisp_plat_unlink(const char *path)
{
    return unlink(path);
}

int lisp_plat_rename(const char *from, const char *to)
{
    return rename(from, to);
}

long lisp_plat_size(int fd)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return -1;
    return (long)st.st_size;
}

int lisp_plat_list(const char *dir,
                   void (*cb)(const char *name, uint32_t size, void *ud),
                   void *ud)
{
    DIR *d = opendir(dir);
    if (!d)
        return -1;
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
            continue;
        cb(e->d_name, (uint32_t)(stat(path, &st) == 0 ? st.st_size : 0), ud);
        n++;
    }
    closedir(d);
    return n;
}
