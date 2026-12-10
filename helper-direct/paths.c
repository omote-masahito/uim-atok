/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* paths.c - directories shared by the relay and the engine */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE            /* struct ucred */
#endif
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"

int make_dirs(const char *path)
{
    char buf[PATH_MAX];
    char *p;
    size_t n = strlen(path);

    if (n == 0 || n >= sizeof(buf)) { errno = ENAMETOOLONG; return -1; }
    memcpy(buf, path, n + 1);
    for (p = buf + 1; ; p++) {
        if (*p == '/' || *p == '\0') {
            char c = *p;
            *p = '\0';
            if (mkdir(buf, 0700) != 0 && errno != EEXIST) return -1;
            *p = c;
            if (c == '\0') break;
        }
    }
    return 0;
}

/* A directory of ours that nobody else can enter or replace. */
static int private_dir(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    return S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077) == 0;
}

int runtime_dir(const char *override, int create, char *buf, size_t size, const char **why)
{
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    int n;

    if (override && override[0] == '/')
        n = snprintf(buf, size, "%s", override);
    else if (xdg && xdg[0] == '/')
        n = snprintf(buf, size, "%s/uim-atok", xdg);
    else
        n = snprintf(buf, size, "/tmp/uim-atok-%lu", (unsigned long)geteuid());
    /* the socket path must fit sockaddr_un.sun_path (108) */
    if (n < 0 || (size_t)n >= size || n > 90) { *why = "the runtime directory path is too long"; return -1; }

    if (create && mkdir(buf, 0700) != 0 && errno != EEXIST) {
        *why = "cannot create the runtime directory";
        return -1;
    }
    if (!private_dir(buf)) {
        if (!create && access(buf, F_OK) != 0) return 0;    /* not there yet */
        /* e.g. somebody else made /tmp/uim-atok-<uid> first */
        *why = "the runtime directory is not a private directory of this user";
        return -1;
    }
    return 0;
}

int data_dir(const char *override, char *buf, size_t size, const char **why)
{
    const char *env = getenv("UIM_ATOK_DATA");
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    int n;

    if (!override && env && env[0] == '/') override = env;
    if (override) {
        if (override[0] != '/') { *why = "the data directory must be an absolute path"; return -1; }
        n = snprintf(buf, size, "%s", override);
    } else if (xdg && xdg[0] == '/') {
        n = snprintf(buf, size, "%s/uim-atok", xdg);
    } else {
        if (!home || home[0] != '/') {
            struct passwd *pw = getpwuid(getuid());
            home = pw ? pw->pw_dir : NULL;
        }
        if (!home || home[0] != '/') { *why = "no home directory"; return -1; }
        n = snprintf(buf, size, "%s/.local/share/uim-atok", home);
    }
    if (n < 0 || (size_t)n >= size) { *why = "the data directory path is too long"; return -1; }
    while (n > 1 && buf[n - 1] == '/') buf[--n] = '\0';
    return 0;
}

int peer_is_me(int fd)
{
    struct ucred cr;
    socklen_t len = sizeof(cr);
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &len) == 0 && cr.uid == geteuid();
}
