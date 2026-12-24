/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * fop_local.c - "file operation" service for a language engine, served
 * straight from the local file system.
 *
 * iiimd hands an LE this table through iml_if_t.nsc_get_function() and
 * resolves the LE's paths below /var/lib/iiim/le/<le>/users/<user>/.
 * ATOK X3 passes absolute paths, so this version maps one prefix
 * (FOP_MAP_FROM -> FOP_MAP_TO, both set by the host) and otherwise calls
 * libc.  No IIIMP, no client side file operations.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <utime.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>

#include "iml/iml_fop.h"
#include "common.h"

int fop_trace = 0;
const char *fop_map_from = NULL;   /* e.g. /var/lib/iiim/le/atokx3/users/omote */
const char *fop_map_to = NULL;     /* e.g. /home/omote/.atokx3 */

typedef struct { char *le; int type; void *owner; } lfopc_t;

#define TR(...) do { if (fop_trace) { FILE *f_ = engine_log ? engine_log : stderr; \
                                      fprintf(f_, "  fop: " __VA_ARGS__); fputc('\n', f_); fflush(f_); } } while (0)

/* returns path or a mapped copy in buf; "" (ENOENT to every call) rather
 * than the cut-off path of some other file */
static const char *mp(const char *path, char *buf, size_t n)
{
    size_t l;
    if (!path || !fop_map_from || !fop_map_to) return path;
    l = strlen(fop_map_from);
    if (strncmp(path, fop_map_from, l) == 0 && (path[l] == '/' || path[l] == 0)) {
        if ((size_t)snprintf(buf, n, "%s%s", fop_map_to, path + l) >= n) return "";
        return buf;
    }
    return path;
}
#define MP(p) mp((p), pb_##p, sizeof pb_##p)
#define PB(p) char pb_##p[4096]

static void *l_fopc_create(const char *le, int type, void *owner)
{
    lfopc_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->le = strdup(le ? le : ""); c->type = type; c->owner = owner;
    TR("fopc_create le=%s type=%d owner=%p -> %p", le, type, owner, (void *)c);
    return c;
}
static void l_fopc_free(void *c)
{
    TR("fopc_free %p", c);
    if (c) { free(((lfopc_t *)c)->le); free(c); }
}

static int l_close(void *c, int fd) { int r = close(fd); TR("close(%d)=%d", fd, r); return r; }
static int l_creat(void *c, const char *path, mode_t m)
{ PB(path); int r = creat(MP(path), m); TR("creat(%s,%o)=%d%s%s", path, (unsigned)m, r, r < 0 ? " " : "", r < 0 ? strerror(errno) : ""); return r; }
static int l_ftruncate(void *c, int fd, off_t len) { int r = ftruncate(fd, len); TR("ftruncate(%d,%ld)=%d", fd, (long)len, r); return r; }
static off_t l_lseek(void *c, int fd, off_t o, int w) { return lseek(fd, o, w); }
static int l_open(void *c, const char *path, int fl, ...)
{
    PB(path); mode_t m = 0; int r;
    if (fl & O_CREAT) { va_list ap; va_start(ap, fl); m = va_arg(ap, int); va_end(ap); }
    r = open(MP(path), fl, m);
    TR("open(%s,0x%x,%o)=%d%s%s", path, fl, (unsigned)m, r, r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
    return r;
}
static ssize_t l_read(void *c, int fd, void *b, size_t n) { return read(fd, b, n); }
static int l_truncate(void *c, const char *path, off_t len) { PB(path); int r = truncate(MP(path), len); TR("truncate(%s)=%d", path, r); return r; }
static ssize_t l_write(void *c, int fd, const void *b, size_t n) { return write(fd, b, n); }
static int l_link(void *c, const char *a, const char *b) { PB(a); PB(b); int r = link(MP(a), MP(b)); TR("link(%s,%s)=%d", a, b, r); return r; }
static int l_readlink(void *c, const char *path, char *b, size_t n) { PB(path); return readlink(MP(path), b, n); }
static int l_rename(void *c, const char *a, const char *b) { PB(a); PB(b); int r = rename(MP(a), MP(b)); TR("rename(%s,%s)=%d", a, b, r); return r; }
static int l_symlink(void *c, const char *a, const char *b) { PB(a); PB(b); int r = symlink(MP(a), MP(b)); TR("symlink(%s,%s)=%d", a, b, r); return r; }
static int l_unlink(void *c, const char *path) { PB(path); int r = unlink(MP(path)); TR("unlink(%s)=%d", path, r); return r; }
static int l_chmod(void *c, const char *path, mode_t m) { PB(path); int r = chmod(MP(path), m); TR("chmod(%s,%o)=%d", path, (unsigned)m, r); return r; }
static int l_chown(void *c, const char *path, uid_t u, gid_t g) { PB(path); int r = chown(MP(path), u, g); TR("chown(%s)=%d", path, r); return r; }
static int l_fchmod(void *c, int fd, mode_t m) { return fchmod(fd, m); }
static int l_fchown(void *c, int fd, uid_t u, gid_t g) { return fchown(fd, u, g); }
static int l_utime(void *c, const char *path, const struct utimbuf *t) { PB(path); return utime(MP(path), t); }
static int l_utimes(void *c, const char *path, const struct timeval *t) { PB(path); return utimes(MP(path), t); }
static int l_fstat(void *c, int fd, struct stat *st) { int r = fstat(fd, st); TR("fstat(%d)=%d size=%ld", fd, r, r ? -1L : (long)st->st_size); return r; }
static int l_lstat(void *c, const char *path, struct stat *st) { PB(path); int r = lstat(MP(path), st); TR("lstat(%s)=%d", path, r); return r; }
static int l_stat(void *c, const char *path, struct stat *st) { PB(path); int r = stat(MP(path), st); TR("stat(%s)=%d", path, r); return r; }
static int l_access(void *c, const char *path, int m) { PB(path); int r = access(MP(path), m); TR("access(%s,%d)=%d", path, m, r); return r; }
static int l_closedir(void *c, DIR *d) { return closedir(d); }
static DIR *l_opendir(void *c, const char *path) { PB(path); DIR *d = opendir(MP(path)); TR("opendir(%s)=%p", path, (void *)d); return d; }
static struct dirent *l_readdir(void *c, DIR *d) { return readdir(d); }
static void l_rewinddir(void *c, DIR *d) { rewinddir(d); }
static void l_seekdir(void *c, DIR *d, long int p) { seekdir(d, p); }
static long int l_telldir(void *c, DIR *d) { return telldir(d); }
static int l_mkdir(void *c, const char *path, mode_t m) { PB(path); int r = mkdir(MP(path), m); TR("mkdir(%s,%o)=%d%s%s", path, (unsigned)m, r, r < 0 ? " " : "", r < 0 ? strerror(errno) : ""); return r; }
static int l_rmdir(void *c, const char *path) { PB(path); int r = rmdir(MP(path)); TR("rmdir(%s)=%d", path, r); return r; }
static int l_fcntl(void *c, int fd, int cmd, ...)
{
    va_list ap; long a; int r;
    va_start(ap, cmd); a = va_arg(ap, long); va_end(ap);
    r = fcntl(fd, cmd, a);
    if (cmd == F_SETLK || cmd == F_SETLKW || cmd == F_GETLK) {
        struct flock *fl = (struct flock *)a;
        TR("fcntl(%d,%s,type=%d start=%ld len=%ld)=%d%s%s", fd,
           cmd == F_SETLK ? "F_SETLK" : cmd == F_SETLKW ? "F_SETLKW" : "F_GETLK",
           fl ? fl->l_type : -1, fl ? (long)fl->l_start : 0, fl ? (long)fl->l_len : 0,
           r, r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
    } else TR("fcntl(%d,%d,%ld)=%d", fd, cmd, a, r);
    return r;
}

static iml_fop_basic_fopset_t local_fopset = {
    l_close, l_creat, l_ftruncate, l_lseek, l_open, l_read, l_truncate, l_write,
    l_link, l_readlink, l_rename, l_symlink, l_unlink,
    l_chmod, l_chown, l_fchmod, l_fchown, NULL,
    l_utime, l_utimes,
    l_fstat, l_lstat, l_stat, l_access,
    l_closedir, l_opendir, l_readdir, l_rewinddir, l_seekdir, l_telldir,
    l_mkdir, l_rmdir,
    l_fcntl,
};

void *fop_get_function(const char *name)
{
    void *r = NULL;
    if (!strcmp(name, "_fopc_create") || !strcmp(name, "_nsc_create")) r = (void *)l_fopc_create;
    else if (!strcmp(name, "_fopc_free") || !strcmp(name, "_nsc_free")) r = (void *)l_fopc_free;
    else if (!strcmp(name, "_fop_basicfopset")) r = &local_fopset;
    TR("get_function(\"%s\") -> %s", name, r ? "ok" : "NOT PROVIDED");
    return r;
}
