/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * uim-atok-helper-iiimd: bridge between uim (64-bit) and ATOK X3 running
 * on IIIMF iiimd (32-bit).  Must be built as a 32-bit binary because it
 * links the IIIMF client library (libiiimcf.so.3) shipped with ATOK X3.
 * (The other helper, uim-atok-helper-direct, loads ATOK itself and needs
 * no iiimd; both speak the same protocol to uim.)
 *
 * Protocol (line oriented, modelled after uim-mozc-helper):
 *   The helper stays silent until it receives a request.  Each request
 *   is one line of whitespace separated tokens; each response is one
 *   line holding a Scheme alist that uim reads with `read'.
 *
 *   hello                      -> ((uim-atok-helper . #t) (version . "...")
 *                                  (sandbox . full|fs|none|off)
 *                                  (engine . iiimd) (aux-relay . #t))
 *                                  aux-relay: passes ATOK's palette to the
 *                                  palette host (0.4.3)
 *   new                        -> ((id . N) <state>...)
 *   free N                     -> ((ok . #t))
 *   key N CODE CHAR MODIFIER   -> state       (IIIMF keycode/keychar/modifier)
 *   on N | off N               -> state       (trigger notify)
 *   reset N                    -> state
 *   focus N | unfocus N        -> state
 *   auxowner N                 -> state       (ATOK's windows are about to be
 *                                              opened from N: what they commit
 *                                              is N's)
 *   poll N                     -> state       (nothing but what is waiting for N)
 *   state N                    -> state       (as it is; takes nothing that waits)
 *
 *   state = (consumed . #t|#f)
 *           (mode . #t|#f)                ; ATOK's conversion mode (on/off)
 *           (commit "str" ...)            ; texts committed by this request
 *           (preedit (ATTR . "str") ...)  ; ATTR: 0 none, 1 reverse, 2 underline,
 *                                         ;       -1 cursor position (with "")
 *           (caret . POS)
 *           (cand (cur . I) (items "c0" "c1" ...) (labels "l0" "l1" ...))
 *                                         ; only while shown; a label is
 *                                         ; ATOK's own, the key that picks
 *                                         ; the candidate
 *           (status . "str") (status-head . "first char")
 *           (palette . #t)                ; ATOK's palette is up for N: ATOK's
 *                                         ; keys for its windows can go to ATOK
 *   errors: ((error . "message") (code . no-server|lost-connection|invalid-context|failure))
 *
 *   Context ids are never reused within one helper process, so an id that
 *   became invalid (iiimd restarted) can never name somebody else's context.
 *
 * Options:
 *   --server PATH       directory holding iiimd's unix socket, or the socket
 *                       itself (default: the client library's own search,
 *                       which ends at /var/run/iiim/.iiimp-unix/9010)
 *   --allow-tcp         let the client library talk IIIMP over TCP
 *   --no-sandbox        don't confine the helper with Landlock
 *   --require-sandbox   refuse to connect unless the sandbox is fully active
 *   --im PREFIX         use the input method whose id starts with PREFIX
 *                       instead of "atok" (for testing with another
 *                       language engine, e.g. "CannaLE")
 *
 * Why a sandbox: when the unix socket cannot be reached, the IIIMF client
 * library silently falls back to TCP localhost:9010 and then hands every
 * key to whoever listens there.  Besides, this is a 2007 library parsing
 * what a server sends: it aborts with a double free when the peer closes
 * during the handshake, and older revisions of it (svn2814) carry out file
 * operations on the server's request.  The helper needs nothing but its
 * pipe to uim and iiimd's socket, so that is all it keeps.
 * See sandbox_apply().
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE            /* O_PATH, syscall() */
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <iiimcf.h>
#include "auxrelay.h"
#include "atokwin.h"

#define HELPER_VERSION "0.9.0"
#define MAX_CTX 256
#define MAX_COMMIT 16
#define DEFAULT_SOCKET_DIR "/var/run/iiim/.iiimp-unix"

typedef struct {
    IIIMCF_context ctx;
    int id;             /* 0: free slot */
    int on;             /* conversion mode uim asked for */
    int lookup_shown;
    AtokCands acand;            /* ATOK's own candidate window, read (atokwin.h) */
    int cand_ask, cand_notes;   /* do what ATOK's object would (atokwin_followup) */
    IIIMP_card16 cand_aux[64];  /* the object's class, and index */
    IIIMP_card32 cand_aux_index;
    /* the palette host (relay below) */
    IIIMP_card16 pend[256];     /* text committed outside a request of the application */
    int pendlen;
    time_t pend_at;
    int pend_told;
    char started[8][48];        /* aux classes iiimd has started on it */
    unsigned relay_gen;
    int relay_mode;
    int app_on;                 /* mode and status as the application last heard them */
    unsigned app_status;
    int focused;                /* the application says it has the focus */
    int refocus;                /* tell iiimd of the focus again once the host's object has answered */
    /* where the application's text cursor is on the screen (atokwin_parse_spot) */
    int spot_known;
    int32_t spot[4];
    unsigned spot_gen;          /* the host connection that was told it */
    int native;                 /* ATOK's windows go to the host and show at the cursor (atokwin.h) */
} Ctx;

static IIIMCF_handle handle = NULL;
static IIIMCF_input_method atok_im = NULL;
static IIIMCF_language ja_lang = NULL;
static Ctx ctxs[MAX_CTX];
static int next_id = 1;
static const char *server_arg = NULL;
static int allow_tcp = 0;
static int sandbox_required = 0;
static const char *im_prefix = "atok";

/* ------------------------------------------------------------------ */
/* sandbox (Landlock)                                                   */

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

enum { SB_OFF, SB_NONE, SB_FS, SB_FULL };
static int sandbox_level = SB_NONE;

static const char *sandbox_name(void) {
    switch (sandbox_level) {
    case SB_OFF:  return "off";
    case SB_FS:   return "fs";
    case SB_FULL: return "full";
    default:      return "none";
    }
}

/* Allows ACCESS below PATH.  Paths that do not exist are simply skipped. */
static void ll_allow(int ruleset, const char *path, uint64_t access) {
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
 *   - no TCP connect/bind at all (kernel >= 6.7), which kills the client
 *     library's fallback to localhost:9010;
 *   - files can be read only below the system directories and written
 *     nowhere.  The home directory is out of reach altogether; the client
 *     library only looks there for ~/.iiim/server and ~/.iiimp, which
 *     would redirect it to another server (use --server for that).
 * Connecting to iiimd's unix socket is not affected.  Already open file
 * descriptors (stdin/stdout to uim) are not affected either.
 */
static int sandbox_apply(void) {
    static const char *const read_only[] = {
        "/usr", "/lib", "/lib32", "/lib64", "/libx32", "/bin", "/sbin",
        "/etc", "/opt/atokx3", "/dev/urandom", NULL
    };
    struct ll_ruleset_attr ra = { 0, 0, 0 };
    size_t ra_size = sizeof(uint64_t);
    /* syscall() is variadic: pass pointer- and size-typed arguments as such */
    long abi = syscall(LL_SYS_CREATE_RULESET, (void *)NULL, (size_t)0, LL_CREATE_RULESET_VERSION);
    int ruleset;

    if (abi < 1) return SB_NONE;
    ra.handled_access_fs = LL_FS_V1;
    if (abi >= 2) ra.handled_access_fs |= LL_FS_REFER;
    if (abi >= 3) ra.handled_access_fs |= LL_FS_TRUNCATE;
    if (abi >= 4) {
        ra_size = 2 * sizeof(uint64_t);
        if (!allow_tcp) ra.handled_access_net = LL_NET_BIND_TCP | LL_NET_CONNECT_TCP;
    }
    if (abi >= 5) ra.handled_access_fs |= LL_FS_IOCTL_DEV;
    if (abi >= 6) {
        ra_size = 3 * sizeof(uint64_t);
        ra.scoped = LL_SCOPE_ABSTRACT_UNIX_SOCKET | LL_SCOPE_SIGNAL;
    }
    ruleset = syscall(LL_SYS_CREATE_RULESET, &ra, ra_size, 0U);
    if (ruleset < 0) return SB_NONE;

    for (int i = 0; read_only[i]; i++)
        ll_allow(ruleset, read_only[i], LL_FS_READ & ra.handled_access_fs);
    ll_allow(ruleset, "/dev/null", (LL_FS_READ_FILE | LL_FS_WRITE_FILE) & ra.handled_access_fs);

    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0
        || syscall(LL_SYS_RESTRICT_SELF, ruleset, 0U) != 0) {
        close(ruleset);
        return SB_NONE;
    }
    close(ruleset);
    return ra.handled_access_net ? SB_FULL : SB_FS;
}

/* uim's process-io forks without closing anything: drop what we inherited
 * from the application (display connections, its own sockets...). */
static void close_inherited_fds(void) {
#ifdef SYS_close_range
    if (syscall(SYS_close_range, 3U, ~0U, 0U) == 0) return;
#endif
    long max = sysconf(_SC_OPEN_MAX);
    if (max < 0 || max > 65536) max = 65536;
    for (int fd = 3; fd < max; fd++) close(fd);
}

/* Is any of our descriptors an IPv4/IPv6 socket?  All inherited ones were
 * closed at startup, so such a socket can only be the client library's. */
static int has_inet_socket(void) {
    for (int fd = 3; fd < 1024; fd++) {
        int domain = 0;
        socklen_t len = sizeof(domain);
        if (getsockopt(fd, SOL_SOCKET, SO_DOMAIN, &domain, &len) == 0
            && (domain == AF_INET || domain == AF_INET6))
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* output helpers                                                       */

static void put_utf8(unsigned cp) {
    if (cp < 0x80) putchar(cp);
    else if (cp < 0x800) { putchar(0xC0 | (cp >> 6)); putchar(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { putchar(0xE0 | (cp >> 12)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
    else { putchar(0xF0 | (cp >> 18)); putchar(0x80 | ((cp >> 12) & 0x3F)); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
}

/* Writes UTF-16 [s, s+len) as a Scheme string literal. len < 0: NUL terminated */
static void put_sstr16(const IIIMP_card16 *s, int len) {
    putchar('"');
    if (s) {
        for (int i = 0; len < 0 ? s[i] != 0 : i < len; i++) {
            unsigned c = s[i];
            if (c >= 0xD800 && c <= 0xDFFF) {
                if (c <= 0xDBFF && (len < 0 ? s[i + 1] != 0 : i + 1 < len)
                    && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
                    i++;
                } else {
                    c = 0xFFFD;         /* unpaired surrogate */
                }
            }
            if (c == '"' || c == '\\') { putchar('\\'); putchar(c); }
            else if (c == '\n') fputs("\\n", stdout);
            else if (c < 0x20) putchar(' ');
            else put_utf8(c);
        }
    }
    putchar('"');
}

/* CODE lets uim tell recoverable errors apart:
 *   no-server        iiimd cannot be reached
 *   lost-connection  iiimd went away; contexts are gone
 *   invalid-context  unknown id (e.g. after a reconnect)
 *   failure          anything else
 * MSG must not contain '"' or '\'. */
static void put_error_code(const char *msg, int st, const char *code) {
    printf("((error . \"%s (status %d)\") (code . %s))\n", msg, st, code);
    fflush(stdout);
}
#define put_error(msg, st) put_error_code(msg, st, "failure")

/* ------------------------------------------------------------------ */
/* connection                                                           */

/* ALIVE: the connection still works (we are just leaving).  The contexts
 * must then be destroyed one by one first: iiimcf_destroy_handle() on a
 * handle that still has contexts sits out two 10 second timeouts. */
static void relay_gone(int id);
static void drop_connection(int alive) {
    for (int i = 0; i < MAX_CTX; i++) {
        if (ctxs[i].id && alive && handle) iiimcf_destroy_context(ctxs[i].ctx);
        if (ctxs[i].id) relay_gone(i);
        ctxs[i].id = 0;
    }
    if (handle) iiimcf_destroy_handle(handle);
    handle = NULL;
    atok_im = NULL;     /* both point into the handle */
    ja_lang = NULL;
}

/* Statuses after which the connection (and every context on it) is unusable.
 * A timeout counts too: the reply may still arrive and would be taken for
 * the answer to the next request. */
static int lost(IIIMF_status st) {
    return st == IIIMF_STATUS_CONNECTION_CLOSED || st == IIIMF_STATUS_STREAM
        || st == IIIMF_STATUS_STREAM_SEND || st == IIIMF_STATUS_STREAM_RECEIVE
        || st == IIIMF_STATUS_PACKET || st == IIIMF_STATUS_TIMEOUT
        || st == IIIMF_STATUS_IM_INVALID || st == IIIMF_STATUS_IC_INVALID;
}

static void report_lost(IIIMF_status st) {
    drop_connection(0);
    put_error_code("connection to iiimd lost", st, "lost-connection");
}

static int all_digits(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) if (*s < '0' || *s > '9') return 0;
    return 1;
}

/*
 * The client library wants the directory of the unix socket as the server
 * address and the file name in it ("9010") as the service; it joins them
 * with '/'.  Accept either the directory or the socket path from the user.
 * Evaluated on each connection attempt because the directory comes and
 * goes with iiimd.
 */
static void server_address(const char **node, const char **service) {
    static char buf[PATH_MAX];
    struct stat st;
    char *slash;
    size_t n;
    int is_dir;

    *node = server_arg;
    *service = NULL;
    if (!server_arg || server_arg[0] != '/' || strlen(server_arg) >= sizeof(buf)) return;
    strcpy(buf, server_arg);
    for (n = strlen(buf); n > 1 && buf[n - 1] == '/'; ) buf[--n] = '\0';
    *node = buf;
    slash = strrchr(buf, '/');
    if (slash == buf) return;
    if (stat(buf, &st) == 0) is_dir = S_ISDIR(st.st_mode);
    else is_dir = !all_digits(slash + 1);
    if (!is_dir) {
        *slash = '\0';
        *service = slash + 1;
    }
}

/* On failure *WHY is a message for uim. */
static IIIMF_status connect_server(const char **why) {
    IIIMCF_attr attr;
    IIIMF_status st;
    const char *node, *service;
    struct stat sb;

    if (handle) return IIIMF_STATUS_SUCCESS;
    if (sandbox_required && sandbox_level != SB_FULL) {
        *why = "the sandbox is required but not available on this kernel";
        return IIIMF_STATUS_FAIL;
    }
    server_address(&node, &service);
    st = iiimcf_create_attr(&attr);
    if (st != IIIMF_STATUS_SUCCESS) { *why = "cannot connect to iiimd"; return st; }
    if (node) iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_SERVER_ADDRESS, node);
    if (service) iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_SERVER_SERVICE, service);
    iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_CLIENT_TYPE, "uim-atok-helper");
    /* iiimd puts the contexts of a user into one "desktop" per X display
     * (the client library says ":0.0" when not told).  ATOK draws its
     * palette for a context only when the palette's program is in the same
     * desktop, and that program names the application's display. */
    {
        const char *d = getenv("DISPLAY");
        if (d && *d) iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_CLIENT_X_DISPLAY_NAME, d);
    }
    /* The library would otherwise reconnect behind our back, which leaves
     * atok_im/ja_lang dangling and the conversion mode off.  We reconnect
     * ourselves, in one place (drop_connection + connect_server). */
    iiimcf_attr_put_integer_value(attr, IIIMCF_ATTR_DISABLE_AUTOMATIC_RESTORATION, 1);
    st = iiimcf_create_handle(attr, &handle);
    iiimcf_destroy_attr(attr);
    if (st != IIIMF_STATUS_SUCCESS) {
        handle = NULL;
        if (stat(node && node[0] == '/' ? node : DEFAULT_SOCKET_DIR, &sb) != 0 && errno == EACCES)
            *why = "cannot connect to iiimd: permission denied on its socket directory"
                   " - not in group iiim yet? log in again";
        else
            *why = "cannot connect to iiimd";
        return st;
    }
    if (!allow_tcp && has_inet_socket()) {
        drop_connection(1);
        *why = "refused to talk to iiimd over TCP - is iiimd running?";
        return IIIMF_STATUS_FAIL;
    }

    int n = 0;
    IIIMCF_input_method *ims = NULL;
    if (iiimcf_get_supported_input_methods(handle, &n, &ims) == IIIMF_STATUS_SUCCESS && ims) {
        for (int i = 0; i < n; i++) {
            const IIIMP_card16 *id = NULL, *hrn = NULL, *dom = NULL;
            if (iiimcf_get_input_method_desc(ims[i], &id, &hrn, &dom) == IIIMF_STATUS_SUCCESS && id) {
                size_t k = 0;
                while (im_prefix[k] && id[k] == (IIIMP_card16)(unsigned char)im_prefix[k]) k++;
                if (!im_prefix[k]) atok_im = ims[i];
            }
        }
    }
    int nl = 0;
    IIIMCF_language *langs = NULL;
    if (iiimcf_get_supported_languages(handle, &nl, &langs) == IIIMF_STATUS_SUCCESS && langs) {
        for (int i = 0; i < nl; i++) {
            const char *lid = NULL;
            if (iiimcf_get_language_id(langs[i], &lid) == IIIMF_STATUS_SUCCESS
                && lid && strcmp(lid, "ja") == 0)
                ja_lang = langs[i];
        }
    }
    return IIIMF_STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* event pump & state                                                   */

/*
 * The spool: text for the application ATOK's window was opened from.
 *
 * ATOK's character palette commits its character on the input context of
 * uim-atok-aux (../aux), which has no text field; uim-atok-aux leaves the
 * text in $XDG_RUNTIME_DIR/uim-atok/aux-commit (UTF-16, machine byte
 * order), and says through uim's helper server that it did.  A helper
 * takes it and commits it with a "poll" or "focus" request, under a lock,
 * as several helpers share the file.  Text older than a minute is
 * dropped.  The file is opened before the sandbox is set up: afterwards
 * this process cannot open anything there.
 *
 * The owner: ATOK's windows belong to the input context they were opened
 * from, and so does what they commit.  atok.scm names the context
 * ("auxowner") before it opens one; it is kept as
 * "<helper's pid> <context id>" in aux-owner beside the spool, and only
 * that context takes the text.  What an owner has not taken is dropped
 * when it goes or another one follows.  With no owner (the window was opened from
 * a shell, or the owner has gone) it is for whoever asks first.
 */
#define SPOOL_MAX 256
#define SPOOL_SECONDS 60
static int spool_fd = -1;
static int owner_fd = -1;

static void spool_open(void) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char path[512];
    struct stat st;
    if (!rt || rt[0] != '/' || snprintf(path, sizeof(path), "%s/uim-atok", rt) >= (int)sizeof(path) - 16) return;
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return;
    if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)) return;
    strcat(path, "/aux-commit");
    spool_fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (spool_fd >= 0 && (fstat(spool_fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid())) {
        close(spool_fd);
        spool_fd = -1;
    }
    if (spool_fd < 0) return;
    strcpy(strrchr(path, '/'), "/aux-owner");
    owner_fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (owner_fd >= 0 && (fstat(owner_fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid())) {
        close(owner_fd);
        owner_fd = -1;
    }
}

/* 1: context ID of this helper owns the spool, 0: another one does,
 * -1: nobody does.  Called with the spool locked. */
static int owner_is(int id) {
    char buf[64];
    long pid = 0;
    int oid = 0;
    ssize_t n;
    if (owner_fd < 0 || (n = pread(owner_fd, buf, sizeof(buf) - 1, 0)) <= 0) return -1;
    buf[n] = 0;
    if (sscanf(buf, "%ld %d", &pid, &oid) != 2 || pid <= 0) return -1;
    return pid == (long)getpid() && oid == id;
}

/* ID > 0: that context is the owner now.  ID == 0: no longer any of ours
 * (ONLY > 0: no longer that one). */
static void owner_set(int id, int only) {
    char buf[64];
    long pid = 0;
    int oid = 0, ours;
    ssize_t got;
    if (spool_fd < 0 || owner_fd < 0 || flock(spool_fd, LOCK_EX) != 0) return;
    got = pread(owner_fd, buf, sizeof(buf) - 1, 0);
    buf[got > 0 ? got : 0] = 0;
    if (sscanf(buf, "%ld %d", &pid, &oid) != 2) pid = 0;
    ours = pid == (long)getpid();
    if (id > 0) {
        int n = snprintf(buf, sizeof(buf), "%ld %d\n", (long)getpid(), id);
        if (pid > 0 && !(ours && oid == id) && ftruncate(spool_fd, 0) != 0) { /* the other's text stays */ }
        if (ftruncate(owner_fd, 0) != 0 || pwrite(owner_fd, buf, (size_t)n, 0) != n) {
            if (ftruncate(owner_fd, 0) != 0) { /* nothing more to try */ }
        }
    } else if (ours && (only <= 0 || oid == only)) {
        if (ftruncate(spool_fd, 0) != 0 || ftruncate(owner_fd, 0) != 0) {
            /* a stale owner: the text then waits for it in vain */
        }
    }
    flock(spool_fd, LOCK_UN);
}


/* ------------------------------------------------------------------ */
/* the palette host (../relay/auxrelay.h)                               */

/*
 * iiimd draws ATOK's palette with aux messages on the application's own
 * context, once the client hosting ATOK's X object for that context has
 * answered the start of GenericAux there.  This helper has no X display;
 * uim-atok-aux in palette mode, one per display, hosts the object for the
 * contexts of all applications on it.  What iiimd sends a context of ours
 * on aux is passed to that host, and what the object answers is sent to
 * iiimd on the context.  A host that comes up later is first told the
 * starts it missed.  The socket is reached after the sandbox is set up:
 * Landlock does not govern connecting to a unix socket by its path.
 */
static struct sockaddr_un relay_sa;
static int relay_ok;                    /* relay_sa is set: there is a display */
static int relay_trace;                 /* $UIM_ATOK_TRACE_AUX: say what passes, on stderr */
static FILE *trace_out;                 /* or in that file, when it names one (opened before the sandbox) */
static int relay_fd = -1;
static unsigned relay_gen;
static RelayBuf relay_in, relay_out;

static void relay_setup(void) {
    char key[48], dir[128];
    const char *t = getenv("UIM_ATOK_TRACE_AUX");
    relay_trace = t != NULL;
    trace_out = stderr;
    if (t && t[0] == '/') {
        FILE *f = fopen(t, "a");
        if (f) { setvbuf(f, NULL, _IOLBF, 0); trace_out = f; }
    }
    relay_ok = relay_display_key(getenv("DISPLAY"), key, sizeof(key))
        && relay_runtime_dir(dir, sizeof(dir)) && relay_socket_path(dir, key, &relay_sa);
}

static void relay_drop(void) {
    if (relay_fd >= 0) close(relay_fd);
    relay_fd = -1;
    relay_in.n = 0;
}

static int relay_put(void) {
    if (relay_fd < 0) return 0;
    if (relay_trace && relay_out.n >= 16) {
        uint32_t op, ctx;
        memcpy(&op, relay_out.p + 4, 4);
        memcpy(&ctx, relay_out.p + 8, 4);
        {
            uint32_t seq = 0;
            if ((op == RELAY_GETREPLY || op == RELAY_DRAW) && relay_out.n >= 28) {
                uint32_t nl, off;
                memcpy(&nl, relay_out.p + 20, 4);
                off = 24 + (2 * nl + 3) / 4 * 4;
                if (relay_out.n >= off + 20) memcpy(&seq, relay_out.p + off + 16, 4);
            }
            fprintf(trace_out, "%ld to host: op %u ctx %u seq %u\n", (long)time(NULL), (unsigned)op, (unsigned)ctx, (unsigned)seq);
        }
    }
    if (!relay_end(&relay_out) || !relay_send(relay_fd, &relay_out)) { relay_drop(); return 0; }
    return 1;
}

/* CONNECT: make the connection if there is none.  1: there is one. */
static int relay_open(int connect) {
    if (relay_fd < 0 && connect && relay_ok) {
        relay_fd = relay_connect(&relay_sa);
        if (relay_fd >= 0) {
            relay_gen++;
            relay_begin(&relay_out, RELAY_HELLO, 0, RELAY_VERSION);
            relay_put();
        }
    }
    return relay_fd >= 0;
}

static void relay_record(const IIIMP_card16 *name, IIIMP_card32 index, int ni, const IIIMP_card32 *iv,
                         int ns, const IIIMP_card16 **sv) {
    relay_u32(&relay_out, index);
    relay_str(&relay_out, name, -1);
    relay_u32(&relay_out, (uint32_t)(ni > 0 ? ni : 0));
    for (int i = 0; i < ni; i++) relay_u32(&relay_out, iv[i]);
    relay_u32(&relay_out, (uint32_t)(ns > 0 ? ns : 0));
    for (int i = 0; i < ns; i++) relay_str(&relay_out, sv[i], -1);
}

static void started_set(Ctx *c, const IIIMP_card16 *name, int on) {
    char a[48];
    int i, slot = -1;
    for (i = 0; i < (int)sizeof(a) - 1 && name && name[i]; i++) a[i] = name[i] < 0x80 ? (char)name[i] : '?';
    a[i] = '\0';
    for (i = 0; i < 8; i++) {
        if (strcmp(c->started[i], a) == 0) { slot = i; break; }
        if (slot < 0 && !c->started[i][0]) slot = i;
    }
    if (slot < 0) return;
    if (on) strcpy(c->started[slot], a);
    else if (strcmp(c->started[slot], a) == 0) c->started[slot][0] = '\0';
}

/* the host learns of C: the starts it missed */
static int relay_intro(Ctx *c) {
    if (c->relay_gen == relay_gen) return 1;
    for (int i = 0; i < 8; i++) {
        IIIMP_card16 name[48];
        int k;
        if (!c->started[i][0]) continue;
        for (k = 0; c->started[i][k]; k++) name[k] = (unsigned char)c->started[i][k];
        name[k] = 0;
        relay_begin(&relay_out, RELAY_START, (uint32_t)c->id, 0);
        relay_record(name, 0, 0, NULL, 0, NULL);
        if (!relay_put()) return 0;
    }
    c->relay_gen = relay_gen;
    c->relay_mode = -1;
    c->refocus = 1;
    c->spot_gen = 0;
    return 1;
}

/* Tells the host where C's text cursor is, if it does not know: before
 * the request that may make ATOK draw at it. */
static void relay_spot(Ctx *c) {
    if (!c->spot_known || !relay_open(1) || !relay_intro(c)) return;
    if (c->spot_gen == relay_gen) return;
    relay_spot_frame(&relay_out, (uint32_t)c->id, c->spot);
    if (relay_put()) c->spot_gen = relay_gen;
}

/* OP about C, without a record */
/* context slot I is going away */
static void relay_gone(int i) {
    Ctx *c = &ctxs[i];
    if (relay_fd >= 0 && c->relay_gen == relay_gen) {
        relay_begin(&relay_out, RELAY_GONE, (uint32_t)c->id, 0);
        relay_put();
    }
    c->relay_gen = 0;
    c->pendlen = 0;
    memset(c->started, 0, sizeof(c->started));
    atokwin_free_all(&c->acand);
}

static void relay_ctx(Ctx *c, int op, int arg, int connect) {
    if (!relay_open(connect) || !relay_intro(c)) return;
    relay_begin(&relay_out, op, (uint32_t)c->id, (uint32_t)arg);
    if (op == RELAY_FOCUS) c->relay_mode = arg;
    relay_put();
}

/* string I of an aux event (atokwin.h) */
static const uint16_t *aux_str(const void *strs, int i, int *len) {
    const IIIMP_card16 *s = ((const IIIMP_card16 *const *)strs)[i];
    int n = 0;
    while (s && s[n]) n++;
    *len = n;
    return s;
}

static int in_followup;         /* atokwin_followup() is asking ATOK */

/* an aux event of iiimd on C */
static void relay_aux(Ctx *c, IIIMCF_event_type type, IIIMCF_event ev) {
    const IIIMP_card16 *name = NULL, **sv = NULL;
    const IIIMP_card32 *iv = NULL;
    IIIMP_card32 index = 0;
    int ni = 0, ns = 0, op;

    switch (type) {
    case IIIMCF_EVENT_TYPE_AUX_START: op = RELAY_START; break;
    case IIIMCF_EVENT_TYPE_AUX_DRAW: op = RELAY_DRAW; break;
    case IIIMCF_EVENT_TYPE_AUX_DONE: op = RELAY_DONE; break;
    case IIIMCF_EVENT_TYPE_AUX_GETVALUES: op = RELAY_GETREPLY; break;
    default: return;
    }
    if (iiimcf_get_aux_event_value(ev, &name, &index, &ni, &iv, &ns, &sv) != IIIMF_STATUS_SUCCESS || !name)
        return;
    if (op == RELAY_GETREPLY && in_followup) return;   /* the answer to our own question */
    if (op == RELAY_DRAW && c->native) {
        /* ATOK shows its windows at the cursor itself (atokwin.h); read
         * them all the same, to know what is up */
        if (atokwin_kind(ni, (const uint32_t *)iv, ns) == ATOKWIN_CAND)
            atokwin_cand(&c->acand, ni, (const uint32_t *)iv, ns, sv, aux_str);
        if (atokwin_native_drop(c->native, ni, (const uint32_t *)iv, ns)) return;
    } else if (op == RELAY_DRAW) {
        /* ATOK's windows at the text cursor stay here (atokwin.h) */
        switch (atokwin_kind(ni, (const uint32_t *)iv, ns)) {
        case ATOKWIN_CAND:
            atokwin_cand(&c->acand, ni, (const uint32_t *)iv, ns, sv, aux_str);
            if ((iv[2] >> 24) == 0x81 && !in_followup) {
                unsigned fn = iv[2] & 0xfffu;
                int k;
                if (fn == 1) c->cand_ask = 1;
                if (fn == 1 || ((fn == 3 || fn == 4) && c->acand.shown)) c->cand_notes = 1;
                for (k = 0; k < 63 && name[k]; k++) c->cand_aux[k] = name[k];
                c->cand_aux[k] = 0;
                c->cand_aux_index = index;
            }
            return;
        case ATOKWIN_DROP:
            return;
        }
    }
    if (op == RELAY_START || op == RELAY_GETREPLY || op == RELAY_DRAW) {
        if (relay_open(1) && relay_intro(c)) {
            relay_begin(&relay_out, op, (uint32_t)c->id, 0);
            relay_record(name, index, op == RELAY_START ? 0 : ni, iv, op == RELAY_START ? 0 : ns, sv);
            relay_put();
        }
        if (op == RELAY_START) started_set(c, name, 1);
    } else {
        started_set(c, name, 0);
        if (relay_open(0) && relay_intro(c)) {
            relay_begin(&relay_out, op, (uint32_t)c->id, 0);
            relay_record(name, index, 0, NULL, 0, NULL);
            relay_put();
        }
    }
}

/* text committed on C outside a request of its application (an aux
 * setvalues from the host: the character palette) */
static void pend_add(Ctx *c, IIIMCF_text t) {
    const IIIMP_card16 *u = NULL;
    int len = 0;
    if (iiimcf_get_text_length(t, &len) != IIIMF_STATUS_SUCCESS || len <= 0
        || iiimcf_get_text_utf16string(t, &u) != IIIMF_STATUS_SUCCESS || !u)
        return;
    if (c->pendlen && time(NULL) - c->pend_at > SPOOL_SECONDS) c->pendlen = 0;
    if (len > (int)(sizeof(c->pend) / sizeof(c->pend[0])) - c->pendlen)
        len = (int)(sizeof(c->pend) / sizeof(c->pend[0])) - c->pendlen;
    if (len <= 0) return;
    memcpy(c->pend + c->pendlen, u, sizeof(*u) * (size_t)len);
    c->pendlen += len;
    c->pend_at = time(NULL);
    c->pend_told = 0;
}

static int current_mode(Ctx *c) {
    int mode = 0;
    if (iiimcf_get_current_conversion_mode(c->ctx, &mode) != IIIMF_STATUS_SUCCESS) return c->on;
    return mode != 0;
}

static unsigned status_hash(Ctx *c) {
    IIIMCF_text t;
    const IIIMP_card16 *u = NULL;
    unsigned h = 2166136261u;
    if (iiimcf_get_status_text(c->ctx, &t) != IIIMF_STATUS_SUCCESS
        || iiimcf_get_text_utf16string(t, &u) != IIIMF_STATUS_SUCCESS || !u)
        h = 0;
    for (; u && *u; u++) h = (h ^ *u) * 16777619u;
    /* ATOK's notes on a candidate (atokwin.h); here they come only with
     * what the helper sends, as libiiimcf reads iiimd only then */
    h = (h ^ c->acand.gen) * 16777619u;
    return h | 1;
}

/* After anything that may have changed a context behind its
 * application's back: tell the host (see the engine's relay_flush). */
static void relay_flush(void) {
    if (relay_fd < 0) return;
    for (int i = 0; i < MAX_CTX; i++) {
        Ctx *c = &ctxs[i];
        if (!c->id || c->relay_gen != relay_gen) continue;
        int mode = current_mode(c);
        unsigned h = status_hash(c);
        if (c->pendlen && !c->pend_told) {
            relay_begin(&relay_out, RELAY_COMMIT, (uint32_t)c->id, 0);
            if (!relay_put()) return;
            c->pend_told = 1;
        }
        if (c->relay_mode != mode) {
            relay_begin(&relay_out, RELAY_MODE, (uint32_t)c->id, (uint32_t)mode);
            if (!relay_put()) return;
            c->relay_mode = mode;
        }
        if (c->app_on != mode || c->app_status != h) {
            relay_begin(&relay_out, RELAY_STATE, (uint32_t)c->id, (uint32_t)mode);
            if (!relay_put()) return;
            c->app_on = mode;
            c->app_status = h;
        }
    }
}

typedef struct {
    int consumed;
    int ncommit;
    IIIMCF_text commit[MAX_COMMIT];
    int nspool;                         /* text taken from the spool (below) */
    IIIMP_card16 spool[SPOOL_MAX];
} Result;

static void result_init(Result *r) {
    memset(r, 0, sizeof(*r));
    r->consumed = 1;
}

static void spool_take(const Ctx *c, Result *r) {
    struct stat st;
    if (spool_fd < 0 || flock(spool_fd, LOCK_EX) != 0) return;
    if (owner_is(c->id) != 0 && fstat(spool_fd, &st) == 0 && st.st_size >= (off_t)sizeof(IIIMP_card16)) {
        if (time(NULL) - st.st_mtime <= SPOOL_SECONDS) {
            ssize_t got = pread(spool_fd, r->spool, sizeof(r->spool), 0);
            if (got > 0) r->nspool = (int)(got / (ssize_t)sizeof(IIIMP_card16));
        }
        if (ftruncate(spool_fd, 0) != 0) r->nspool = 0;     /* never commit it twice */
    }
    flock(spool_fd, LOCK_UN);
}

/* what was committed on C outside its application's requests */
static void pend_take(Ctx *c, Result *r) {
    int n = c->pendlen;
    if (n <= 0) return;
    if (time(NULL) - c->pend_at <= SPOOL_SECONDS) {
        if (n > SPOOL_MAX - r->nspool) n = SPOOL_MAX - r->nspool;
        memcpy(r->spool + r->nspool, c->pend, sizeof(c->pend[0]) * (size_t)n);
        r->nspool += n;
    }
    c->pendlen = 0;
}

static void result_discard(Result *r) {
    for (int i = 0; i < r->ncommit; i++) iiimcf_destroy_text(r->commit[i]);
    r->ncommit = 0;
}

static void pump(Ctx *c, Result *r) {
    IIIMCF_event ev;
    while (iiimcf_get_next_event(c->ctx, &ev) == IIIMF_STATUS_SUCCESS) {
        IIIMCF_event_type type;
        if (iiimcf_get_event_type(ev, &type) != IIIMF_STATUS_SUCCESS) {
            iiimcf_ignore_event(ev);
            continue;
        }
        if (type == IIIMCF_EVENT_TYPE_KEYEVENT) {
            /* the LE gave the key back: not consumed */
            r->consumed = 0;
            iiimcf_ignore_event(ev);
            continue;
        }
        iiimcf_dispatch_event(c->ctx, ev);
        if (type == IIIMCF_EVENT_TYPE_UI_COMMIT && r->ncommit < MAX_COMMIT) {
            IIIMCF_text t, dup;
            if (iiimcf_get_committed_text(c->ctx, &t) == IIIMF_STATUS_SUCCESS
                && iiimcf_duplicate_text(t, &dup) == IIIMF_STATUS_SUCCESS)
                r->commit[r->ncommit++] = dup;
        } else if (type == IIIMCF_EVENT_TYPE_UI_LOOKUP_CHOICE_START
                   || type == IIIMCF_EVENT_TYPE_UI_LOOKUP_CHOICE_CHANGE) {
            c->lookup_shown = 1;
        } else if (type == IIIMCF_EVENT_TYPE_UI_LOOKUP_CHOICE_DONE) {
            c->lookup_shown = 0;
        } else if (type > IIIMCF_EVENT_TYPE_AUX && type <= IIIMCF_EVENT_TYPE_AUX_END) {
            relay_aux(c, type, ev);
        }
        iiimcf_ignore_event(ev);
    }
}

static void put_text(IIIMCF_text t) {
    const IIIMP_card16 *s = NULL;
    if (iiimcf_get_text_utf16string(t, &s) == IIIMF_STATUS_SUCCESS) put_sstr16(s, -1);
    else fputs("\"\"", stdout);
}

static int preedit_length(Ctx *c) {
    IIIMCF_text t;
    int caret = 0, len = 0;
    if (iiimcf_get_preedit_text(c->ctx, &t, &caret) != IIIMF_STATUS_SUCCESS
        || iiimcf_get_text_length(t, &len) != IIIMF_STATUS_SUCCESS)
        return 0;
    return len;
}

static void put_state(Ctx *c, Result *r) {
    int mode = 0;
    printf("(consumed . %s)", r->consumed ? "#t" : "#f");
    /* ATOK also leaves the conversion mode on its own (hot key, its own
     * key bindings); uim follows this rather than what it last asked for */
    if (iiimcf_get_current_conversion_mode(c->ctx, &mode) == IIIMF_STATUS_SUCCESS) {
        printf(" (mode . %s)", mode ? "#t" : "#f");
        c->on = mode != 0;
    }
    /* ATOK's palette is up for this context: its own keys open its windows
     * through it (atok.scm) */
    if (relay_fd >= 0 && c->relay_gen == relay_gen) printf(" (palette . #t)");

    if (r->ncommit > 0 || r->nspool > 0) {
        printf(" (commit");
        if (r->nspool > 0) {
            putchar(' ');
            put_sstr16(r->spool, r->nspool);
            r->nspool = 0;
        }
        for (int i = 0; i < r->ncommit; i++) {
            putchar(' ');
            put_text(r->commit[i]);
            iiimcf_destroy_text(r->commit[i]);
        }
        putchar(')');
        r->ncommit = 0;
    }

    /* preedit, split into runs of equal feedback */
    IIIMCF_text t;
    int caret = 0;
    printf(" (preedit");
    if (iiimcf_get_preedit_text(c->ctx, &t, &caret) == IIIMF_STATUS_SUCCESS) {
        int len = 0;
        const IIIMP_card16 *s = NULL;
        if (iiimcf_get_text_length(t, &len) != IIIMF_STATUS_SUCCESS
            || iiimcf_get_text_utf16string(t, &s) != IIIMF_STATUS_SUCCESS || !s)
            len = 0;
        /* is ATOK converting (any reverse-video run)? then no bare cursor */
        int converting = 0;
        for (int i = 0; i < len; i++) {
            IIIMP_card16 ch; int nf = 0; const IIIMP_card32 *fid, *fbv;
            if (iiimcf_get_char_with_feedback(t, i, &ch, &nf, &fid, &fbv) == IIIMF_STATUS_SUCCESS
                && nf > 0 && (fbv[0] & 1)) { converting = 1; break; }
        }
        int start = 0, prev = -1;
        for (int i = 0; i <= len; i++) {
            int fb = 0;
            if (i < len) {
                IIIMP_card16 ch;
                int nf = 0;
                const IIIMP_card32 *fid, *fbv;
                if (iiimcf_get_char_with_feedback(t, i, &ch, &nf, &fid, &fbv) == IIIMF_STATUS_SUCCESS && nf > 0)
                    fb = (int)fbv[0];
            }
            /* the caret may sit before the first character, too */
            int at_caret = !converting && i == caret && len > 0;
            if (i == len || (prev >= 0 && fb != prev) || at_caret) {
                if (i > start) {
                    printf(" (%d . ", prev < 0 ? 0 : prev);
                    put_sstr16(s + start, i - start);
                    putchar(')');
                }
                if (at_caret) fputs(" (-1 . \"\")", stdout);   /* cursor marker */
                start = i;
            }
            prev = fb;
        }
    } else {
        caret = 0;
    }
    printf(") (caret . %d)", caret);

    /* candidates */
    IIIMCF_lookup_choice lc;
    if (c->lookup_shown && iiimcf_get_lookup_choice(c->ctx, &lc) == IIIMF_STATUS_SUCCESS) {
        int size, first, last, cur;
        if (iiimcf_get_lookup_choice_size(lc, &size, &first, &last, &cur) == IIIMF_STATUS_SUCCESS
            && last >= first) {
            printf(" (cand (cur . %d) (items", cur - first);
            for (int i = first; i <= last; i++) {
                IIIMCF_text cand, label;
                int flag;
                putchar(' ');
                if (iiimcf_get_lookup_choice_item(lc, i, &cand, &label, &flag) == IIIMF_STATUS_SUCCESS)
                    put_text(cand);
                else
                    fputs("\"\"", stdout);
            }
            printf(") (labels");
            for (int i = first; i <= last; i++) {
                IIIMCF_text cand, label;
                int flag;
                putchar(' ');
                if (iiimcf_get_lookup_choice_item(lc, i, &cand, &label, &flag) == IIIMF_STATUS_SUCCESS
                    && label)
                    put_text(label);
                else
                    fputs("\"\"", stdout);
            }
            printf("))");
        }
    } else if (c->native) {
        /* ATOK shows its own candidate window at the cursor */
        if (c->acand.shown) printf(" (atokwin . #t)");
    } else if (c->acand.shown && c->acand.n > 0) {     /* ATOK's own window, read (atokwin.h) */
        printf(" (cand (cur . %d) (items", c->acand.cur);
        for (int i = 0; i < c->acand.n; i++) {
            putchar(' ');
            put_sstr16(c->acand.s[i], c->acand.len[i]);
        }
        printf(") (labels");
        for (int i = 0; i < c->acand.n; i++) printf(" \"%s\"", c->acand.label[i]);
        putchar(')');
        if (atokwin_has_notes(&c->acand)) {     /* uim's annotations (0.4.5) */
            printf(" (notes");
            for (int i = 0; i < c->acand.n; i++) {
                AtokText nt;
                atokwin_note(&c->acand, i, &nt);
                putchar(' ');
                put_sstr16(nt.s, nt.len);
                atokwin_text_clear(&nt);
            }
            putchar(')');
        }
        putchar(')');
    }

    if (iiimcf_get_status_text(c->ctx, &t) == IIIMF_STATUS_SUCCESS) {
        const IIIMP_card16 *ss = NULL;
        printf(" (status . ");
        put_text(t);
        putchar(')');
        /* first character, for uim's one-letter indicator (uim strings are bytes) */
        if (iiimcf_get_text_utf16string(t, &ss) == IIIMF_STATUS_SUCCESS && ss && ss[0]) {
            printf(" (status-head . ");
            put_sstr16(ss, (ss[0] >= 0xD800 && ss[0] <= 0xDBFF
                            && ss[1] >= 0xDC00 && ss[1] <= 0xDFFF) ? 2 : 1);
            putchar(')');
        }
    }
}

static void forward_quiet(Ctx *c, IIIMCF_event ev, Result *r);

/* What ATOK's object does with ATOK's candidate window, which is not passed
 * on to the host: it asks ATOK about the window when it is shown, and asks
 * for the notes on the current candidate (as in the direct engine; see
 * engine.c).  Done before the answer to the request, so that the notes
 * come with it; here that is also the only time when what iiimd sends is
 * read. */
static void atokwin_followup(Ctx *c, Result *r) {
    static IIIMP_card32 question = 10000;
    IIIMCF_event ev;
    if (!c->id || !c->ctx || !c->cand_aux[0] || !(c->cand_ask || c->cand_notes)) return;
    in_followup = 1;
    if (c->cand_ask) {
        IIIMP_card32 iv[5] = { 5, 0, 0x81201002u, question++, (IIIMP_card32)-1 };
        if (iiimcf_create_aux_getvalues_event(c->cand_aux, c->cand_aux_index, 5, iv, 0, NULL, &ev)
            == IIIMF_STATUS_SUCCESS)
            forward_quiet(c, ev, r);
    }
    if (c->id && c->cand_notes && c->acand.shown) {
        IIIMP_card32 iv[6] = { 6, 0, 0x81001001u, question++, 17, 0 };
        if (iiimcf_create_aux_setvalues_event(c->cand_aux, c->cand_aux_index, 6, iv, 0, NULL, &ev)
            == IIIMF_STATUS_SUCCESS)
            forward_quiet(c, ev, r);
    }
    c->cand_ask = c->cand_notes = 0;
    in_followup = 0;
}

static void respond_state(Ctx *c, Result *r, int id_too) {
    atokwin_followup(c, r);
    putchar('(');
    if (id_too) printf("(id . %d) ", c->id);
    put_state(c, r);
    printf(")\n");
    fflush(stdout);
    c->app_on = current_mode(c);        /* what the application now knows (relay_flush) */
    c->app_status = status_hash(c);
}

/* Forwards EV (which the library then owns) and collects what it caused.
 * Returns 0 when the connection is gone; that has been reported then. */
static int send_event(Ctx *c, IIIMCF_event ev, Result *r, int is_key) {
    IIIMF_status st = iiimcf_forward_event(c->ctx, ev);
    if (lost(st)) {
        result_discard(r);
        report_lost(st);
        return 0;
    }
    /* IIIMF_STATUS_EVENT_NOT_FORWARDED or any other failure: the key is not ours */
    if (st != IIIMF_STATUS_SUCCESS) r->consumed = 0;
    if (!is_key) r->consumed = 1;
    pump(c, r);
    return 1;
}

/* ------------------------------------------------------------------ */
/* commands                                                             */

static Ctx *find_ctx(int id) {
    if (id <= 0 || !handle) return NULL;
    for (int i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id == id) return &ctxs[i];
    return NULL;
}

static void cmd_new(void) {
    Ctx *c = NULL;
    IIIMF_status st = IIIMF_STATUS_SUCCESS;

    /* twice: the first attempt may only find out that iiimd went away */
    for (int attempt = 0; attempt < 2 && !c; attempt++) {
        const char *why = "cannot connect to iiimd";
        st = connect_server(&why);
        if (st != IIIMF_STATUS_SUCCESS) { put_error_code(why, st, "no-server"); return; }
        if (!atok_im) { put_error("iiimd has no ATOK language engine", 0); return; }

        int slot;
        for (slot = 0; slot < MAX_CTX && ctxs[slot].id; slot++) ;
        if (slot == MAX_CTX) { put_error("too many contexts", 0); return; }

        IIIMCF_attr attr;
        st = iiimcf_create_attr(&attr);
        if (st != IIIMF_STATUS_SUCCESS) break;
        if (ja_lang) iiimcf_attr_put_ptr_value(attr, IIIMCF_ATTR_INPUT_LANGUAGE, ja_lang);
        iiimcf_attr_put_ptr_value(attr, IIIMCF_ATTR_INPUT_METHOD, atok_im);
        st = iiimcf_create_context(handle, attr, &ctxs[slot].ctx);
        iiimcf_destroy_attr(attr);
        if (st == IIIMF_STATUS_SUCCESS) {
            c = &ctxs[slot];
            c->id = next_id++;
            c->on = 0;
            c->lookup_shown = 0;
            atokwin_free_all(&c->acand);
            c->pendlen = 0;
            c->pend_told = 0;
            memset(c->started, 0, sizeof(c->started));
            c->relay_gen = 0;
            c->relay_mode = -1;
            c->focused = 1;             /* cmd_new() sets the focus below */
            c->refocus = 0;
            c->spot_known = 0;
            c->spot_gen = 0;
            c->native = 0;
        } else if (lost(st)) {
            drop_connection(0);
        } else {
            break;
        }
    }
    if (!c) {
        if (lost(st)) put_error_code("cannot connect to iiimd", st, "no-server");
        else put_error("cannot create input context", st);
        return;
    }

    Result r;
    IIIMCF_event ev;
    result_init(&r);
    if (iiimcf_create_seticfocus_event(&ev) == IIIMF_STATUS_SUCCESS
        && !send_event(c, ev, &r, 0))
        return;
    r.consumed = 1;
    respond_state(c, &r, 1);
}

static void cmd_free(Ctx *c) {
    IIIMF_status st = iiimcf_destroy_context(c->ctx);
    relay_gone((int)(c - ctxs));
    owner_set(0, c->id);
    c->id = 0;
    if (lost(st)) drop_connection(0);
    printf("((ok . #t))\n");
    fflush(stdout);
}

static void cmd_key(Ctx *c, int code, int ch, int mod) {
    IIIMCF_keyevent k = { code, ch, mod, 0 };
    IIIMCF_event ev;
    Result r;
    result_init(&r);
    pend_take(c, &r);
    if (iiimcf_create_keyevent(&k, &ev) != IIIMF_STATUS_SUCCESS) {
        put_error("cannot create a key event", 0);
        return;
    }
    if (send_event(c, ev, &r, 1)) respond_state(c, &r, 0);
}

/* Sends a trigger notify (conversion mode on/off).  Returns 0 when the
 * connection is gone (reported). */
static int trigger(Ctx *c, int on, Result *r) {
    IIIMCF_event ev;
    if (!on) c->acand.shown = 0;    /* nothing of ATOK stays on screen when off */
    if (iiimcf_create_trigger_notify_event(on, &ev) != IIIMF_STATUS_SUCCESS) return 1;
    return send_event(c, ev, r, 0);
}

static void cmd_onoff(Ctx *c, int on) {
    Result r;
    result_init(&r);
    if (!trigger(c, on, &r)) return;
    c->on = on;
    respond_state(c, &r, 0);
}

/* The aux host has left text for the application and said so (atok.scm
 * then asks for the context the window was opened from): nothing for iiimd. */
static void cmd_poll(Ctx *c) {
    Result r;
    result_init(&r);
    spool_take(c, &r);
    pend_take(c, &r);
    respond_state(c, &r, 0);
}

/* as it is: nothing taken (the palette changed a mode, say) */
static void cmd_state(Ctx *c) {
    Result r;
    result_init(&r);
    respond_state(c, &r, 0);
}

/* ATOK's windows are about to be opened from this context */
static void cmd_auxowner(Ctx *c) {
    Result r;
    result_init(&r);
    owner_set(c->id, 0);
    respond_state(c, &r, 0);
}

static void cmd_focus(Ctx *c, int in) {
    IIIMCF_event ev;
    Result r;
    IIIMF_status st;
    result_init(&r);
    if (in) {
        spool_take(c, &r);
        pend_take(c, &r);
    }
    st = in ? iiimcf_create_seticfocus_event(&ev) : iiimcf_create_unseticfocus_event(&ev);
    if (st != IIIMF_STATUS_SUCCESS) {
        put_error("cannot create a focus event", st);
        return;
    }
    /* the host first, as an IIIMF client tells its object first */
    if (in) relay_ctx(c, RELAY_FOCUS, current_mode(c), 1);
    else relay_ctx(c, RELAY_UNFOCUS, 0, 0);
    c->focused = in;
    if (!in) c->refocus = 0;
    if (send_event(c, ev, &r, 0)) respond_state(c, &r, 0);
}

/*
 * Applications reset the input context all the time (GTK does on every
 * click), mostly with nothing being composed.  As the IIIMF GTK client
 * does, only bother iiimd when there is something to throw away: besides
 * the preedit, iiimcf_reset_context() also clears the conversion mode on
 * the client side, after which keys are no longer forwarded.  The GTK
 * client's remedy is to turn the mode off and on again; do the same.
 */
static void cmd_reset(Ctx *c) {
    Result r;
    result_init(&r);
    if (preedit_length(c) > 0 || c->lookup_shown || c->acand.shown) {
        IIIMF_status st = iiimcf_reset_context(c->ctx);
        if (lost(st)) { report_lost(st); return; }
        pump(c, &r);
        c->lookup_shown = 0;
        c->acand.shown = 0;
        if (c->on && (!trigger(c, 0, &r) || !trigger(c, 1, &r))) return;
    }
    r.consumed = 1;
    respond_state(c, &r, 0);
}

/* ------------------------------------------------------------------ */
/* what the palette host asks for                                       */

/* Forwards EV on C for the host.  Nothing goes to uim from here: a lost
 * connection shows on the application's next request. */
static void forward_quiet(Ctx *c, IIIMCF_event ev, Result *r) {
    IIIMF_status st = iiimcf_forward_event(c->ctx, ev);
    if (lost(st)) { drop_connection(0); return; }
    pump(c, r);
}

static void relay_input(uint32_t op, uint32_t id, uint32_t arg, const unsigned char *body, size_t len) {
    Ctx *c = find_ctx((int)id);
    RelayRecord rec;
    IIIMCF_event ev;
    Result r;

    if (relay_trace) {
        uint32_t seq = 0;
        if (relay_parse_record(body, len, &rec)) {
            if (rec.nint > 3) seq = (uint32_t)rec.ints[3];
            relay_record_free(&rec);
        }
        fprintf(trace_out, "%ld from host: op %u ctx %u seq %u%s\n", (long)time(NULL), (unsigned)op, (unsigned)id, (unsigned)seq, c ? "" : " (unknown)");
    }
    if (!c) return;
    result_init(&r);
    if (op == RELAY_SETMODE) {
        /* the palette's ATOK button: what an IIIMF client did with a trigger notify */
        if ((arg != 0) != current_mode(c)
            && iiimcf_create_trigger_notify_event(arg != 0, &ev) == IIIMF_STATUS_SUCCESS) {
            forward_quiet(c, ev, &r);
            c->on = arg != 0;
        }
    } else if ((op == RELAY_SET || op == RELAY_GET) && relay_parse_record(body, len, &rec)) {
        IIIMP_card16 *name = calloc(rec.name_len + 1, sizeof(IIIMP_card16));
        IIIMP_card32 *iv = calloc(rec.nint + 1, sizeof(IIIMP_card32));
        IIIMP_card16 **sbuf = calloc(rec.nstr + 1, sizeof(*sbuf));
        const IIIMP_card16 **sv = calloc(rec.nstr + 1, sizeof(*sv));
        uint32_t i, ok = name && iv && sbuf && sv;
        if (ok) memcpy(name, rec.name, sizeof(IIIMP_card16) * rec.name_len);
        for (i = 0; ok && i < rec.nint; i++) iv[i] = (IIIMP_card32)rec.ints[i];
        for (i = 0; ok && i < rec.nstr; i++) {
            sbuf[i] = calloc(rec.str_len[i] + 1, sizeof(IIIMP_card16));
            if (!sbuf[i]) { ok = 0; break; }
            memcpy(sbuf[i], rec.str[i], sizeof(IIIMP_card16) * rec.str_len[i]);
            sv[i] = sbuf[i];
        }
        if (ok && (op == RELAY_SET
                   ? iiimcf_create_aux_setvalues_event(name, rec.index, (int)rec.nint, iv, (int)rec.nstr, sv, &ev)
                   : iiimcf_create_aux_getvalues_event(name, rec.index, (int)rec.nint, iv, (int)rec.nstr, sv, &ev))
               == IIIMF_STATUS_SUCCESS)
            forward_quiet(c, ev, &r);       /* a getvalues reply comes back through pump() */
        /* The first answer of the object to a context it has just been
         * introduced to makes ATOK draw the palette for that context, but
         * only part of it; all of it (on/off, the modes) comes when the
         * context gains the focus.  If it has the focus, it gains it again. */
        if (op == RELAY_SET && find_ctx((int)id) == c && c->refocus && c->focused) {
            c->refocus = 0;
            if (iiimcf_create_unseticfocus_event(&ev) == IIIMF_STATUS_SUCCESS) forward_quiet(c, ev, &r);
            if (find_ctx((int)id) == c && iiimcf_create_seticfocus_event(&ev) == IIIMF_STATUS_SUCCESS)
                forward_quiet(c, ev, &r);
        }
        for (i = 0; sbuf && i < rec.nstr; i++) free(sbuf[i]);
        free(sbuf);
        free(sv);
        free(name);
        free(iv);
        relay_record_free(&rec);
    }
    /* what the context committed meanwhile is for its application */
    if (find_ctx((int)id) == c)
        for (int i = 0; i < r.ncommit; i++) pend_add(c, r.commit[i]);
    result_discard(&r);
}

static void relay_serve(void) {
    for (;;) {
        uint32_t op, id, arg, size;
        int k = relay_read(relay_fd, &relay_in);
        if (k < 0) { relay_drop(); return; }
        if (k == 0) return;
        relay_head(&relay_in, &op, &id, &arg);
        memcpy(&size, relay_in.p, 4);
        relay_input(op, id, arg, relay_in.p + 16, (size_t)size - 12);
        if (relay_fd < 0) return;
        relay_consume(&relay_in);
    }
}

/* One request line from uim (without its newline).  0: leave. */
static int handle_request(const char *line) {
    char cmd[32] = "";
    int id = 0, code = 0, ch = 0, mod = 0;
    int n = sscanf(line, "%31s %d %d %d %d", cmd, &id, &code, &ch, &mod);
    if (n < 1) return 1;

    if (strcmp(cmd, "hello") == 0) {
        printf("((uim-atok-helper . #t) (version . \"" HELPER_VERSION "\") (sandbox . %s)"
               " (engine . iiimd) (aux-relay . #t) (spot . #t))\n", sandbox_name());
        fflush(stdout);
        return 1;
    }
    if (strcmp(cmd, "new") == 0) { cmd_new(); return 1; }
    if (strcmp(cmd, "quit") == 0) return 0;

    Ctx *c = find_ctx(id);
    /* where the text cursor is, first: ATOK may draw at it in this request.
     * A context changes to ATOK's own windows only while it shows none of
     * uim's candidates. */
    int32_t sp[4];
    int which;
    if (c && atokwin_parse_spot(line, sp, &which)) {
        if (!c->spot_known || memcmp(sp, c->spot, sizeof(sp)) != 0) {
            memcpy(c->spot, sp, sizeof(sp));
            c->spot_known = 1;
            c->spot_gen = 0;
        }
        if (!c->native && !c->acand.shown && !c->lookup_shown) c->native = which;
        relay_spot(c);
    }
    if (!c) {
        put_error_code("invalid context id", id, "invalid-context");
    } else if (strcmp(cmd, "free") == 0) {
        cmd_free(c);
    } else if (strcmp(cmd, "key") == 0 && n == 5) {
        cmd_key(c, code, ch, mod);
    } else if (strcmp(cmd, "on") == 0 || strcmp(cmd, "off") == 0) {
        cmd_onoff(c, cmd[1] == 'n');
    } else if (strcmp(cmd, "focus") == 0 || strcmp(cmd, "unfocus") == 0) {
        cmd_focus(c, cmd[0] == 'f');
    } else if (strcmp(cmd, "reset") == 0) {
        cmd_reset(c);
    } else if (strcmp(cmd, "poll") == 0) {
        cmd_poll(c);
    } else if (strcmp(cmd, "state") == 0 || strcmp(cmd, "spot") == 0) {
        cmd_state(c);
    } else if (strcmp(cmd, "auxowner") == 0) {
        cmd_auxowner(c);
    } else {
        put_error("unknown request", 0);
    }
    return 1;
}

int main(int argc, char **argv) {
    static char line[1024];
    size_t len = 0;
    int skipping = 0, running = 1;
    int use_sandbox = 1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--server") == 0 && i + 1 < argc) server_arg = argv[++i];
        else if (strcmp(argv[i], "--allow-tcp") == 0) allow_tcp = 1;
        else if (strcmp(argv[i], "--no-sandbox") == 0) use_sandbox = 0;
        else if (strcmp(argv[i], "--require-sandbox") == 0) sandbox_required = 1;
        else if (strcmp(argv[i], "--im") == 0 && i + 1 < argc) im_prefix = argv[++i];
    }
    if (!server_arg) server_arg = getenv("UIM_ATOK_IIIMD");

    close_inherited_fds();
    spool_open();                       /* before the sandbox: see the spool */
    relay_setup();
    sandbox_level = use_sandbox ? sandbox_apply() : SB_OFF;
    iiimcf_initialize(IIIMCF_ATTR_NULL);

    /* requests from uim on stdin, one per line; meanwhile, what the
     * palette host asks for */
    while (running) {
        struct pollfd p[2];
        int np = 1;
        p[0].fd = 0; p[0].events = POLLIN; p[0].revents = 0;
        if (relay_fd >= 0) { p[1].fd = relay_fd; p[1].events = POLLIN; p[1].revents = 0; np = 2; }
        if (poll(p, (nfds_t)np, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (np == 2 && p[1].revents) {
            relay_serve();
            relay_flush();
        }
        if (!p[0].revents) continue;
        ssize_t got = read(0, line + len, sizeof(line) - 1 - len);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (got <= 0) {                 /* uim is gone; a last line without newline still counts */
            if (len > 0 && !skipping) { line[len] = '\0'; handle_request(line); }
            break;
        }
        len += (size_t)got;
        char *nl;
        while (running && (nl = memchr(line, '\n', len)) != NULL) {
            size_t used = (size_t)(nl - line) + 1;
            *nl = '\0';
            if (skipping) {
                /* the end of an over-long line: requests and responses stay paired */
                skipping = 0;
                put_error("request too long", 0);
            } else {
                running = handle_request(line);
                relay_flush();
            }
            memmove(line, line + used, len - used);
            len -= used;
        }
        if (len == sizeof(line) - 1) {  /* no newline in a full buffer */
            skipping = 1;
            len = 0;
        }
    }
    owner_set(0, 0);
    drop_connection(1);
    iiimcf_finalize();
    return 0;
}
