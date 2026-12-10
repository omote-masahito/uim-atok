/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * sandbox.c - confines the engine process with Landlock.
 *
 * The engine runs a closed 2007 binary (ATOK X3) on everything the user
 * types.  It needs to read the system and /opt/atokx3 and to write its own
 * data directory; it gets nothing else.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE            /* O_PATH, syscall() */
#endif
#include <fcntl.h>
#include <stdint.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "sandbox.h"

/* Landlock's user API, spelled out here so that the build does not depend
 * on how new the kernel headers are.  Values are kernel ABI. */
struct ll_ruleset_attr {
    uint64_t handled_access_fs;
    uint64_t handled_access_net;    /* ABI >= 4 */
    uint64_t scoped;                /* ABI >= 6 */
};
struct ll_path_beneath_attr {
    uint64_t allowed_access;
    int32_t parent_fd;
} __attribute__((packed));

#define LL_SYS_CREATE_RULESET   444     /* same number on every architecture */
#define LL_SYS_ADD_RULE         445
#define LL_SYS_RESTRICT_SELF    446
#define LL_CREATE_RULESET_VERSION 1U
#define LL_RULE_PATH_BENEATH    1

#define LL_FS_EXECUTE       (1ULL << 0)
#define LL_FS_WRITE_FILE    (1ULL << 1)
#define LL_FS_READ_FILE     (1ULL << 2)
#define LL_FS_READ_DIR      (1ULL << 3)
#define LL_FS_V1            ((1ULL << 13) - 1)  /* the above plus REMOVE_ and MAKE_ */
#define LL_FS_REFER         (1ULL << 13)        /* ABI >= 2 */
#define LL_FS_TRUNCATE      (1ULL << 14)        /* ABI >= 3 */
#define LL_FS_IOCTL_DEV     (1ULL << 15)        /* ABI >= 5 */
#define LL_FS_FILE_RIGHTS   (LL_FS_EXECUTE | LL_FS_WRITE_FILE | LL_FS_READ_FILE \
                             | LL_FS_TRUNCATE | LL_FS_IOCTL_DEV)
#define LL_FS_READ          (LL_FS_EXECUTE | LL_FS_READ_FILE | LL_FS_READ_DIR)
#define LL_NET_BIND_TCP     (1ULL << 0)
#define LL_NET_CONNECT_TCP  (1ULL << 1)
#define LL_SCOPE_ABSTRACT_UNIX_SOCKET (1ULL << 0)
#define LL_SCOPE_SIGNAL     (1ULL << 1)

const char *sandbox_name(int level)
{
    switch (level) {
    case SB_OFF:  return "off";
    case SB_FS:   return "fs";
    case SB_FULL: return "full";
    default:      return "none";
    }
}

/* Allows ACCESS below PATH.  Paths that do not exist are simply skipped. */
static void ll_allow(int ruleset, const char *path, uint64_t access)
{
    struct stat st;
    struct ll_path_beneath_attr pb;
    int fd = open(path, O_PATH | O_CLOEXEC);
    if (fd < 0) return;
    if (fstat(fd, &st) == 0 && !S_ISDIR(st.st_mode)) access &= LL_FS_FILE_RIGHTS;
    pb.allowed_access = access;
    pb.parent_fd = fd;
    if (access) syscall(LL_SYS_ADD_RULE, ruleset, LL_RULE_PATH_BENEATH, &pb, 0U);
    close(fd);
}

/*
 * Confines this process for good:
 *   - files can be read only below the system directories and /opt/atokx3,
 *     and written only below the directories in WRITABLE (NULL terminated);
 *     the rest of the home directory is out of reach;
 *   - no TCP connect/bind at all (kernel >= 6.7);
 *   - no abstract unix sockets or signals outside this sandbox (>= 6.12).
 * Descriptors that are already open (the listening socket, the log) and
 * connections accepted on them are not affected.
 */
int sandbox_apply(const char *const *writable)
{
    static const char *const read_only[] = {
        "/usr", "/lib", "/lib32", "/lib64", "/libx32", "/bin", "/sbin",
        "/etc", "/opt/atokx3", "/dev/urandom", NULL
    };
    struct ll_ruleset_attr ra = { 0, 0, 0 };
    size_t ra_size = sizeof(uint64_t);
    /* syscall() is variadic: pass pointer- and size-typed arguments as such */
    long abi = syscall(LL_SYS_CREATE_RULESET, (void *)NULL, (size_t)0, LL_CREATE_RULESET_VERSION);
    int ruleset, i;

    if (abi < 1) return SB_NONE;
    ra.handled_access_fs = LL_FS_V1;
    if (abi >= 2) ra.handled_access_fs |= LL_FS_REFER;
    if (abi >= 3) ra.handled_access_fs |= LL_FS_TRUNCATE;
    if (abi >= 4) {
        ra_size = 2 * sizeof(uint64_t);
        ra.handled_access_net = LL_NET_BIND_TCP | LL_NET_CONNECT_TCP;
    }
    if (abi >= 5) ra.handled_access_fs |= LL_FS_IOCTL_DEV;
    if (abi >= 6) {
        ra_size = 3 * sizeof(uint64_t);
        ra.scoped = LL_SCOPE_ABSTRACT_UNIX_SOCKET | LL_SCOPE_SIGNAL;
    }
    ruleset = syscall(LL_SYS_CREATE_RULESET, &ra, ra_size, 0U);
    if (ruleset < 0) return SB_NONE;

    for (i = 0; read_only[i]; i++)
        ll_allow(ruleset, read_only[i], LL_FS_READ & ra.handled_access_fs);
    ll_allow(ruleset, "/dev/null", (LL_FS_READ_FILE | LL_FS_WRITE_FILE) & ra.handled_access_fs);
    for (i = 0; writable && writable[i]; i++)
        ll_allow(ruleset, writable[i], ra.handled_access_fs & ~LL_FS_IOCTL_DEV & ~LL_FS_EXECUTE);

    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0
        || syscall(LL_SYS_RESTRICT_SELF, ruleset, 0U) != 0) {
        close(ruleset);
        return SB_NONE;
    }
    close(ruleset);
    return ra.handled_access_net ? SB_FULL : SB_FS;
}
