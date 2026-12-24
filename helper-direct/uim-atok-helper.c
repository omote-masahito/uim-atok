/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * uim-atok-helper-direct: bridge between uim (64-bit) and ATOK X3 (32-bit).
 *
 *   uim (each application) --pipe--> uim-atok-helper-direct
 *                                       --unix socket--> engine
 *
 * The engine is this same program started with --engine (engine.c): one
 * process per user that has the ATOK X3 language engine loaded.  Without
 * --engine the program is the helper uim starts: it passes request lines
 * to the engine and the engine's answers back, and starts the engine when
 * there is none.  No iiimd, no IIIMF client library.
 * (The other helper, uim-atok-helper-iiimd, reaches ATOK through iiimd;
 * both speak the same protocol to uim.)
 *
 * Protocol (line oriented, modelled after uim-mozc-helper):
 *   The helper stays silent until it receives a request.  Each request
 *   is one line of whitespace separated tokens; each response is one
 *   line holding a Scheme alist that uim reads with `read'.
 *
 *   hello                      -> ((uim-atok-helper . #t) (version . "...")
 *                                  (sandbox . full|fs|none|off|unknown)
 *                                  (engine . direct) (aux-relay . #t)
 *                                  (spot . #t))
 *                                  version, aux-relay and spot are the
 *                                  engine's; aux-relay: it passes ATOK's
 *                                  palette to the palette host (0.4.3);
 *                                  spot: it takes " @ ..." below (0.5.0)
 *   new                        -> ((id . N) <state>...)
 *   free N                     -> ((ok . #t))
 *   key N CODE CHAR MODIFIER   -> state       (IIIMF keycode/keychar/modifier)
 *   on N | off N               -> state       (conversion mode)
 *   reset N                    -> state
 *   focus N | unfocus N        -> state
 *   auxowner N                 -> state       (ATOK's windows are about to be
 *                                              opened from N: what they commit
 *                                              is N's)
 *   poll N                     -> state       (nothing but what is waiting for N)
 *   state N                    -> state       (as it is; takes nothing that waits)
 *   spot N @ X Y W H [WHICH]   -> state       (as state, after the " @ " part)
 *
 *   A request naming a context may end with " @ X Y W H [WHICH]" (0.5.0):
 *   the text cursor of the application on the screen, from uim's
 *   uim_set_cursor_location(), which is passed to the palette host before
 *   the request is done.  From then on ATOK's own windows (its candidate
 *   window; with WHICH 1 or no WHICH also the homonym usage and the notes,
 *   2 not those) are passed on to the host for the context and shown at
 *   the cursor by ATOK, instead of being read into `cand' (relay/atokwin.h).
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
 *           (atokwin . #t)                ; ATOK shows its own candidate window
 *                                         ; for N at the cursor (0.5.0)
 *   errors: ((error . "message") (code . no-server|lost-connection|invalid-context|failure))
 *     no-server        the engine cannot be started or reached
 *     lost-connection  the engine went away; contexts are gone
 *     invalid-context  unknown id (e.g. it belonged to an engine that is gone)
 *     failure          anything else
 *
 *   A context belongs to the helper that created it, and its id is never
 *   used again: not by this engine, and not by a later one (ids start at a
 *   value taken from the clock).
 *
 * Options (the helper hands them to the engine it starts; an engine that
 * is already running keeps its own):
 *   --data-dir DIR      ATOK's user data (default ~/.local/share/uim-atok,
 *                       or $UIM_ATOK_DATA)
 *   --runtime-dir DIR   socket and log (default $XDG_RUNTIME_DIR/uim-atok)
 *   --idle SECONDS      engine leaves this long after its last client (30)
 *   --no-sandbox        don't confine the engine with Landlock
 *   --require-sandbox   don't load ATOK unless the sandbox is fully active
 *   --trace-fop         log ATOK's file operations (paths only)
 *   --le FILE           load this language engine instead of ATOK's
 *                       (for testing, e.g. .../canna/CannaLE.so)
 *   --start-engine      (not handed on) start an engine if none runs, print
 *                       the socket ATOK's own windows reach it on, and leave
 *   --trace-aux         log what ATOK and its own windows tell each other
 *   --le-stderr         keep what the language engine prints to stderr in
 *                       the log (it is discarded otherwise)
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "common.h"
#include "auxrelay.h"

#define RESPONSE_TIMEOUT 10     /* seconds: the application waits meanwhile */

static int sock = -1;
static char rtdir[128];
static char **engine_argv;      /* self, --engine, our options, NULL */
static const char *opt_rtdir;   /* --runtime-dir */

/* uim's process-io forks without closing anything: drop what we inherited
 * from the application (display connections, its own sockets...). */
static void close_inherited_fds(void)
{
    long max;
    int fd;
#ifdef SYS_close_range
    if (syscall(SYS_close_range, 3U, ~0U, 0U) == 0) return;
#endif
    max = sysconf(_SC_OPEN_MAX);
    if (max < 0 || max > 65536) max = 65536;
    for (fd = 3; fd < max; fd++) close(fd);
}

/* MSG must not contain '"' or '\'. */
static void put_error(const char *msg, const char *code)
{
    printf("((error . \"%s (status 0)\") (code . %s))\n", msg, code);
    fflush(stdout);
}

static void disconnect(void)
{
    if (sock >= 0) close(sock);
    sock = -1;
}

/* Tells the engine which X display the application is on, so that ATOK's
 * palette for it goes to the palette host of that display (engine.c,
 * ../relay/auxrelay.h).  An engine of 0.4.2 answers "unknown request":
 * the answer is not looked at. */
static void tell_display(int fd)
{
    char key[48], line[80], in[256];
    int n;
    if (!relay_display_key(getenv("DISPLAY"), key, sizeof(key))) return;
    n = snprintf(line, sizeof(line), "display %s\n", key);
    if (n <= 0 || send(fd, line, (size_t)n, MSG_NOSIGNAL) != n) return;
    for (;;) {                              /* one line back */
        ssize_t r = recv(fd, in, sizeof(in), 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0 || memchr(in, '\n', (size_t)r)) return;
    }
}

static int try_connect(void)
{
    struct sockaddr_un sa;
    struct timeval tv = { RESPONSE_TIMEOUT, 0 };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    if (fd < 0) return 0;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if ((size_t)snprintf(sa.sun_path, sizeof(sa.sun_path), "%s/engine", rtdir) >= sizeof(sa.sun_path)
        || connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || !peer_is_me(fd)) {
        close(fd);
        return 0;
    }
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    tell_display(fd);
    sock = fd;
    return 1;
}

/* Starts the engine as a process of its own session, so that it outlives
 * this helper and the application.  Its stderr is the log.  Waits until
 * the engine says how it went: 1 when one is serving now, else 0 with the
 * engine's reason in MSG. */
static int spawn_engine(char *msg, size_t size)
{
    int pfd[2];
    struct pollfd p;
    size_t n = 0;
    pid_t pid;

    snprintf(msg, size, "cannot start the ATOK engine");
    if (pipe2(pfd, O_CLOEXEC) != 0) return 0;
    pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return 0; }
    if (pid == 0) {
        char logpath[160], oldpath[160], fdarg[16];
        int fd, i;

        setsid();
        if (fork() != 0) _exit(0);
        fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        /* keep the log of the engine before this one: it says why that left */
        snprintf(logpath, sizeof(logpath), "%s/engine.log", rtdir);
        snprintf(oldpath, sizeof(oldpath), "%s/engine.log.old", rtdir);
        rename(logpath, oldpath);
        fd = open(logpath, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
        if (fd >= 0) { dup2(fd, 2); if (fd > 2) close(fd); }
        fcntl(pfd[1], F_SETFD, 0);      /* the engine inherits the write end */
        snprintf(fdarg, sizeof(fdarg), "%d", pfd[1]);
        for (i = 0; engine_argv[i]; i++) ;
        engine_argv[i++] = "--status-fd";       /* main() left room for these */
        engine_argv[i++] = fdarg;
        engine_argv[i] = NULL;
        if (chdir("/") != 0) _exit(127);
        execv("/proc/self/exe", engine_argv);
        _exit(127);
    }
    close(pfd[1]);
    waitpid(pid, NULL, 0);

    /* "ok", "E reason", or end of file when the engine died before either */
    p.fd = pfd[0]; p.events = POLLIN;
    while (n + 1 < size && poll(&p, 1, 8000) > 0) {
        ssize_t r = read(pfd[0], msg + n, size - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
        if (memchr(msg, '\n', n)) break;
    }
    close(pfd[0]);
    msg[n] = '\0';
    if (strncmp(msg, "ok", 2) == 0) return 1;
    if (strncmp(msg, "E ", 2) == 0) {
        size_t i;
        memmove(msg, msg + 2, n - 1);
        for (i = 0; msg[i]; i++)        /* it goes into a Scheme string */
            if (msg[i] == '"' || msg[i] == '\\' || (unsigned char)msg[i] < 0x20) msg[i] = ' ';
        while (i > 0 && msg[i - 1] == ' ') msg[--i] = '\0';
    } else {
        snprintf(msg, size, "cannot start the ATOK engine - see %s/engine.log", rtdir);
    }
    return 0;
}

static long now_sec(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec;
}

/* Connects to the engine, starting one if needed.  On failure *WHY is a
 * message for uim. */
static int ensure_connected(const char **why)
{
    static char reason[320];
    static long retry_at;
    int i;

    if (sock >= 0) return 1;
    if (runtime_dir(opt_rtdir, 1, rtdir, sizeof(rtdir), why) != 0) return 0;
    if (try_connect()) return 1;
    /* uim asks again on every key; an engine that could not be started a
     * moment ago is not worth stalling the application for each time */
    if (retry_at && now_sec() < retry_at) { *why = reason; return 0; }
    if (spawn_engine(reason, sizeof(reason))) {
        for (i = 0; i < 30; i++) {
            if (try_connect()) { retry_at = 0; return 1; }
            usleep(100 * 1000);
        }
        snprintf(reason, sizeof(reason), "cannot reach the ATOK engine - see %s/engine.log", rtdir);
    }
    retry_at = now_sec() + 15;
    *why = reason;
    return 0;
}

static int send_line(const char *line)
{
    size_t n = strlen(line);
    while (n > 0) {
        ssize_t w = send(sock, line, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        line += w; n -= (size_t)w;
    }
    return 1;
}

/* Copies one response line from the engine to stdout.  0: the engine is
 * gone (or silent for RESPONSE_TIMEOUT); nothing has been written then. */
static int relay_response(void)
{
    static char *buf;
    static size_t cap;
    size_t n = 0;

    for (;;) {
        ssize_t r;
        char *nl;
        if (n + 4096 > cap) {
            char *p = realloc(buf, cap ? cap * 2 : 8192);
            if (!p) return 0;
            buf = p; cap = cap ? cap * 2 : 8192;
        }
        r = recv(sock, buf + n, cap - n, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return 0;
        nl = memchr(buf + n, '\n', (size_t)r);
        n += (size_t)r;
        if (nl) {
            /* one request, one response line: nothing follows the newline */
            fwrite(buf, 1, (size_t)(nl - buf) + 1, stdout);
            fflush(stdout);
            return 1;
        }
    }
}

/* Sends LINE (with its newline) and relays the answer.  0: engine gone. */
static int exchange(const char *line)
{
    if (send_line(line) && relay_response()) return 1;
    disconnect();
    return 0;
}

static int relay_main(void)
{
    char line[MAX_LINE];

    close_inherited_fds();
    while (fgets(line, sizeof(line), stdin)) {
        char cmd[32] = "";
        const char *why = "cannot reach the ATOK engine";
        int stateless;

        if (!strchr(line, '\n')) {
            size_t len = strlen(line);
            if (!feof(stdin) || len + 1 >= sizeof(line)) {
                /* over-long line: swallow the rest so that requests and
                 * responses stay paired */
                int x;
                while ((x = getchar()) != EOF && x != '\n') ;
                put_error("request too long", "failure");
                continue;
            }
            line[len] = '\n';           /* last line, sent without a newline */
            line[len + 1] = '\0';
        }
        if (sscanf(line, "%31s", cmd) < 1) continue;
        if (strcmp(cmd, "quit") == 0) break;
        /* requests that do not name a context can simply be sent again */
        stateless = strcmp(cmd, "hello") == 0 || strcmp(cmd, "new") == 0;

        if (!ensure_connected(&why)) {
            if (strcmp(cmd, "hello") == 0) {
                /* uim asks this once, to see that the helper runs; the
                 * engine's trouble is reported on `new'.  The features are
                 * those of the engine that a later request starts. */
                printf("((uim-atok-helper . #t) (version . \"" HELPER_VERSION "\")"
                       " (sandbox . unknown) (engine . direct) (aux-relay . #t) (spot . #t))\n");
                fflush(stdout);
            } else {
                put_error(why, "no-server");
            }
            continue;
        }
        if (exchange(line)) continue;
        /* The engine went away.  It may just have been leaving (idle) when
         * we connected: for a stateless request, try a new one. */
        if (stateless && ensure_connected(&why) && exchange(line)) continue;
        if (stateless) put_error(why, "no-server");
        else put_error("the ATOK engine went away", "lost-connection");
    }
    disconnect();       /* the engine frees this helper's contexts */
    return 0;
}

int main(int argc, char **argv)
{
    int i, n = 0, start_only = 0;

    for (i = 1; i < argc; i++)
        if (strcmp(argv[i], "--engine") == 0) return engine_main(argc, argv);

    /* What the engine understands is handed on to it.  Anything else is
     * dropped, so that options meant for the iiimd helper (--server DIR,
     * --allow-tcp, --im PREFIX) do not keep the engine from starting. */
    engine_argv = calloc((size_t)argc + 4, sizeof(char *));     /* + --status-fd N */
    if (!engine_argv) return 1;
    engine_argv[n++] = "uim-atok-helper-direct";   /* whatever name we were started under */
    engine_argv[n++] = "--engine";
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--data-dir") || !strcmp(a, "--runtime-dir") || !strcmp(a, "--idle")
            || !strcmp(a, "--le")) {
            if (i + 1 >= argc) break;
            if (!strcmp(a, "--runtime-dir")) opt_rtdir = argv[i + 1];
            engine_argv[n++] = argv[i];
            engine_argv[n++] = argv[++i];
        } else if (!strcmp(a, "--no-sandbox") || !strcmp(a, "--require-sandbox") || !strcmp(a, "--trace-fop")
                   || !strcmp(a, "--le-stderr") || !strcmp(a, "--trace-aux")) {
            engine_argv[n++] = argv[i];
        } else if (!strcmp(a, "--server") || !strcmp(a, "--im")) {
            i++;
        } else if (!strcmp(a, "--start-engine")) {
            start_only = 1;
        }
    }
    engine_argv[n] = NULL;
    if (start_only) {
        /* for uim-atok-tool: have an engine running and say where ATOK's
         * own windows reach it (iiimp.c) */
        const char *why = "cannot reach the ATOK engine";
        char rtdir[128];
        if (!ensure_connected(&why) || runtime_dir(opt_rtdir, 0, rtdir, sizeof(rtdir), &why) != 0) {
            fprintf(stderr, "uim-atok-helper-direct: %s\n", why);
            return 1;
        }
        printf("%s/iiimp\n", rtdir);
        return 0;
    }
    return relay_main();
}
