/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * auxrelay.h - the relay between the input contexts of applications and
 * the ATOK palette host (uim-atok-aux palette).
 *
 * In IIIMF the client that owns an input context also hosts the language
 * engine's X auxiliary object for it: the engine draws ATOK's palette (and
 * opens its other windows) by sending "aux start/draw/done" on the
 * application's own context, and what the object says back goes to the
 * engine as "aux setvalues/getvalues" on that context.  With uim the
 * contexts of the applications are in the helpers (the direct engine, or
 * each application's iiimd helper), which have no X display.  So the
 * helpers relay those messages to one process per X display that hosts the
 * object for all of them: uim-atok-aux in palette mode.
 *
 *   source (engine / iiimd helper)  --unix socket-->  host (uim-atok-aux)
 *     $RUNTIME/uim-atok/aux-host-<display>
 *
 * The host listens; a source connects when it has something to tell and
 * keeps the connection.  All ends are i386 programs on one machine, so
 * numbers are in the machine's byte order.  A frame:
 *
 *   u32 size      bytes that follow this field
 *   u32 op        (below)
 *   u32 ctx       the source's context id (0: none)
 *   u32 arg       op dependent (a conversion mode, a version)
 *   [aux record]  START/DRAW/DONE/GETREPLY/SET/GET:
 *                   u32 index, name, u32 n, n * i32, u32 n, n * string
 *                 string = u32 units, units * u16 (UTF-16), padded to 4 bytes
 *
 * Nothing typed in an application passes here, only ATOK's own state
 * (modes, the palette's buttons) and what its windows send.
 */
#ifndef UIM_ATOK_AUXRELAY_H
#define UIM_ATOK_AUXRELAY_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define RELAY_VERSION 2             /* 2: RELAY_SPOT (0.5.0); a host ignores the ops it does not know */
#define RELAY_MAX_FRAME (1024 * 1024)
#define RELAY_MAX_STRINGS 4096      /* ATOK's property dialog asks with 107 and is answered with 213 */

/* source -> host */
enum {
    RELAY_HELLO = 1,        /* arg: version */
    RELAY_START = 2,        /* aux start on ctx (record) */
    RELAY_DRAW = 3,
    RELAY_DONE = 4,
    RELAY_GETREPLY = 5,     /* answer to RELAY_GET (record) */
    RELAY_FOCUS = 6,        /* ctx is about to get the focus; arg: conversion mode */
    RELAY_UNFOCUS = 7,      /* ctx is about to lose it */
    RELAY_GONE = 8,         /* ctx was destroyed */
    RELAY_MODE = 9,         /* arg: ctx's conversion mode now */
    RELAY_COMMIT = 10,      /* text is waiting for ctx's application */
    RELAY_STATE = 11,       /* ctx's mode or status changed outside a request of its application */
    RELAY_SPOT = 12         /* where ctx's text cursor is on the screen (version 2):
                             * body: i32 x, i32 y, i32 width, i32 height */
};
/* host -> source */
enum {
    RELAY_SET = 32,         /* aux setvalues on ctx (record) */
    RELAY_GET = 33,         /* aux getvalues on ctx (record); answered with RELAY_GETREPLY */
    RELAY_SETMODE = 34      /* arg: conversion mode the object wants for ctx */
};

/* ------------------------------------------------------------------ */
/* building frames                                                      */

typedef struct { unsigned char *p; size_t n, cap; int bad; } RelayBuf;

static inline void relay_add(RelayBuf *b, const void *s, size_t len)
{
    if (b->bad) return;
    if (b->n + len > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        unsigned char *p;
        while (cap < b->n + len) cap *= 2;
        p = realloc(b->p, cap);
        if (!p) { b->bad = 1; return; }
        b->p = p; b->cap = cap;
    }
    if (s) memcpy(b->p + b->n, s, len); else memset(b->p + b->n, 0, len);
    b->n += len;
}
static inline void relay_u32(RelayBuf *b, uint32_t v) { relay_add(b, &v, 4); }
static inline void relay_pad4(RelayBuf *b) { while (b->n % 4) relay_add(b, NULL, 1); }
/* LEN units of S (len < 0: up to the terminating 0) */
static inline void relay_str(RelayBuf *b, const uint16_t *s, int len)
{
    if (len < 0) for (len = 0; s && s[len]; len++) ;
    if (!s) len = 0;
    relay_u32(b, (uint32_t)len);
    relay_add(b, s, 2 * (size_t)len);
    relay_pad4(b);
}
/* the same from a string of 8-bit characters (aux names are ASCII) */
static inline void relay_str8(RelayBuf *b, const char *s)
{
    size_t i, len = s ? strlen(s) : 0;
    relay_u32(b, (uint32_t)len);
    for (i = 0; i < len; i++) { uint16_t u = (unsigned char)s[i]; relay_add(b, &u, 2); }
    relay_pad4(b);
}
static inline void relay_begin(RelayBuf *b, int op, uint32_t ctx, uint32_t arg)
{
    b->n = 0; b->bad = 0;
    relay_u32(b, 0);
    relay_u32(b, (uint32_t)op);
    relay_u32(b, ctx);
    relay_u32(b, arg);
}
/* fills in the size; 0 if the frame could not be built */
/* RELAY_SPOT: SP is x, y, width, height of the text cursor */
static inline void relay_spot_frame(RelayBuf *b, uint32_t ctx, const int32_t sp[4])
{
    int i;
    relay_begin(b, RELAY_SPOT, ctx, 0);
    for (i = 0; i < 4; i++) relay_u32(b, (uint32_t)sp[i]);
}

static inline int relay_end(RelayBuf *b)
{
    uint32_t size;
    if (b->bad || b->n < 16 || b->n > RELAY_MAX_FRAME) return 0;
    size = (uint32_t)(b->n - 4);
    memcpy(b->p, &size, 4);
    return 1;
}

/* ------------------------------------------------------------------ */
/* reading frames                                                       */

/* an aux record; the strings point into the frame and are not terminated
 * (see the lengths).  str and str_len are allocated: relay_record_free(). */
typedef struct {
    uint32_t index;
    const uint16_t *name; uint32_t name_len;
    uint32_t nint; const int32_t *ints;
    uint32_t nstr;
    const uint16_t **str; uint32_t *str_len;
} RelayRecord;

static inline void relay_record_free(RelayRecord *rec)
{
    free((void *)rec->str);
    free(rec->str_len);
    rec->str = NULL;
    rec->str_len = NULL;
    rec->nstr = 0;
}

typedef struct { const unsigned char *p; size_t left; int bad; } RelayRd;

static inline uint32_t relay_rd_u32(RelayRd *r)
{
    uint32_t v;
    if (r->left < 4) { r->bad = 1; r->left = 0; return 0; }
    memcpy(&v, r->p, 4);
    r->p += 4; r->left -= 4;
    return v;
}
static inline const uint16_t *relay_rd_str(RelayRd *r, uint32_t *len)
{
    uint32_t n = relay_rd_u32(r);
    size_t bytes = 2 * (size_t)n, total = (bytes + 3) / 4 * 4;
    const uint16_t *s = (const uint16_t *)r->p;
    *len = 0;
    if (r->bad || n > RELAY_MAX_FRAME || total > r->left) { r->bad = 1; return NULL; }
    r->p += total; r->left -= total;
    *len = n;
    return s;
}
/* P/LEN: what follows the 16-byte head.  0 if it is not a whole record
 * (nothing to free then). */
static inline int relay_parse_record(const unsigned char *p, size_t len, RelayRecord *rec)
{
    RelayRd r = { p, len, 0 };
    uint32_t i, n;
    memset(rec, 0, sizeof(*rec));
    rec->index = relay_rd_u32(&r);
    rec->name = relay_rd_str(&r, &rec->name_len);
    rec->nint = relay_rd_u32(&r);
    if (r.bad || rec->nint > r.left / 4) return 0;
    rec->ints = (const int32_t *)r.p;
    r.p += 4 * (size_t)rec->nint; r.left -= 4 * (size_t)rec->nint;
    n = relay_rd_u32(&r);
    if (r.bad || n > RELAY_MAX_STRINGS || n > r.left / 4 || !rec->name || rec->name_len == 0) return 0;
    rec->str = calloc((size_t)n + 1, sizeof(*rec->str));
    rec->str_len = calloc((size_t)n + 1, sizeof(*rec->str_len));
    if (!rec->str || !rec->str_len) { relay_record_free(rec); return 0; }
    rec->nstr = n;
    for (i = 0; i < n; i++) rec->str[i] = relay_rd_str(&r, &rec->str_len[i]);
    if (r.bad) { relay_record_free(rec); return 0; }
    return 1;
}

/* Collects bytes from FD into IN until a whole frame is there.  Returns 1
 * with the frame in IN->p[0 .. 4+size) (the caller then calls
 * relay_consume()), 0 when more is to come, -1 when the peer is gone or
 * talks nonsense. */
static inline int relay_read(int fd, RelayBuf *in)
{
    uint32_t size;
    if (in->n < 4 || (memcpy(&size, in->p, 4), in->n < 4 + (size_t)size)) {
        unsigned char tmp[8192];
        ssize_t got = recv(fd, tmp, sizeof(tmp), MSG_DONTWAIT);
        if (got == 0) return -1;
        if (got < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
        relay_add(in, tmp, (size_t)got);
        if (in->bad) return -1;
    }
    if (in->n < 4) return 0;
    memcpy(&size, in->p, 4);
    if (size < 12 || size > RELAY_MAX_FRAME) return -1;
    return in->n >= 4 + (size_t)size;
}
/* is a whole frame already buffered? (call after handling one) */
static inline int relay_have_frame(const RelayBuf *in)
{
    uint32_t size;
    if (in->n < 4) return 0;
    memcpy(&size, in->p, 4);
    return size >= 12 && size <= RELAY_MAX_FRAME && in->n >= 4 + (size_t)size;
}
static inline void relay_consume(RelayBuf *in)
{
    uint32_t size;
    memcpy(&size, in->p, 4);
    memmove(in->p, in->p + 4 + size, in->n - 4 - size);
    in->n -= 4 + size;
}
static inline void relay_head(const RelayBuf *in, uint32_t *op, uint32_t *ctx, uint32_t *arg)
{
    memcpy(op, in->p + 4, 4);
    memcpy(ctx, in->p + 8, 4);
    memcpy(arg, in->p + 12, 4);
}

/* Writes the whole of B to FD (a blocking socket with a send timeout).
 * 0: the peer is gone or stuck. */
static inline int relay_send(int fd, const RelayBuf *b)
{
    const unsigned char *p = b->p;
    size_t n = b->n;
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        p += w; n -= (size_t)w;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* where                                                                */

/* The X display, as part of a file name: "[host]_number", the screen left
 * out (":10.0" and ":10" are one display).  0 when there is none. */
static inline int relay_display_key(const char *display, char *out, size_t size)
{
    const char *colon, *p;
    size_t n = 0;
    if (!display || !*display || !(colon = strrchr(display, ':')) || size < 8) return 0;
    for (p = display; p < colon && n + 2 < size; p++)
        out[n++] = ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')
                    || *p == '.' || *p == '-') ? *p : '_';
    out[n++] = '_';
    for (p = colon + 1; *p >= '0' && *p <= '9' && n + 1 < size; p++) out[n++] = *p;
    out[n] = '\0';
    return p > colon + 1;
}

/* The runtime directory of uim-atok, as the engine has it:
 * $XDG_RUNTIME_DIR/uim-atok, or /tmp/uim-atok-<uid> without it. */
static inline int relay_runtime_dir(char *out, size_t size)
{
    const char *rt = getenv("XDG_RUNTIME_DIR");
    int n;
    if (rt && rt[0] == '/') n = snprintf(out, size, "%s/uim-atok", rt);
    else n = snprintf(out, size, "/tmp/uim-atok-%u", (unsigned)getuid());
    return n > 0 && (size_t)n < size;
}

/* The host's socket for the display KEY in the runtime directory RTDIR */
static inline int relay_socket_path(const char *rtdir, const char *key, struct sockaddr_un *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sun_family = AF_UNIX;
    return key && *key
        && (size_t)snprintf(sa->sun_path, sizeof(sa->sun_path), "%s/aux-host-%s", rtdir, key) < sizeof(sa->sun_path);
}

/* Connects to the host at SA; checks that it is a process of this user.
 * -1 when there is none. */
static inline int relay_connect(const struct sockaddr_un *sa)
{
    struct ucred cred;
    socklen_t clen = sizeof(cred);
    struct timeval tv = { 2, 0 };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (connect(fd, (const struct sockaddr *)sa, sizeof(*sa)) != 0
        || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) != 0 || cred.uid != getuid()) {
        close(fd);
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

#endif
