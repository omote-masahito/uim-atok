/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * iiimp.c - a small IIIMP server inside the engine, for ATOK X3's own
 * windows (properties, word registration, palette...).
 *
 * Those windows are separate X programs ("auxiliary objects").  Each of
 * them, and the daemon that starts them, connects to the IIIMF server the
 * ATOK language engine runs in, as an IIIMF client of its own, and talks to
 * the engine in "aux setvalues/getvalues" messages.  With iiimd that server
 * is iiimd.  The direct backend has no iiimd, so the engine listens on a
 * second socket ($XDG_RUNTIME_DIR/uim-atok/iiimp) and speaks as much of
 * IIIMP as these programs, and uim-atok-aux (../aux), use:
 *
 *   connect, input method list, create/destroy input context, focus,
 *   trigger notify, forwarded key events, aux start/draw/done from the
 *   engine and aux setvalues/getvalues to it.
 *
 * Nothing of a context's text (preedit, lookup, status, commit) is sent to
 * these clients: they are not for typing.  Applications type through uim
 * and the helper protocol, as before.
 *
 * The message layouts were written from the protocol as im-sdk's libiiimp
 * source documents it and checked against what the real iiimd sends the
 * same clients.  Only clients that declare little-endian data are served
 * (every i386 client does).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "SunIM.h"
#include "common.h"
#include "engine.h"

/* opcodes (IIIMP 3) */
enum {
    IM_CONNECT = 1, IM_CONNECT_REPLY = 2, IM_DISCONNECT = 3, IM_DISCONNECT_REPLY = 4,
    IM_TRIGGER_NOTIFY = 6, IM_TRIGGER_NOTIFY_REPLY = 7,
    IM_SETIMVALUES = 8, IM_SETIMVALUES_REPLY = 9, IM_GETIMVALUES = 10, IM_GETIMVALUES_REPLY = 11,
    IM_FORWARD_EVENT = 12, IM_FORWARD_EVENT_REPLY = 13,
    IM_FORWARD_EVENT_WITH_OPERATIONS = 15, IM_FORWARD_EVENT_WITH_OPERATIONS_REPLY = 16,
    IM_HOTKEY_NOTIFY = 18, IM_HOTKEY_NOTIFY_REPLY = 19,
    IM_CREATEIC = 20, IM_CREATEIC_REPLY = 21, IM_DESTROYIC = 22, IM_DESTROYIC_REPLY = 23,
    IM_SETICVALUES = 24, IM_SETICVALUES_REPLY = 25, IM_GETICVALUES = 26, IM_GETICVALUES_REPLY = 27,
    IM_SETICFOCUS = 28, IM_SETICFOCUS_REPLY = 29, IM_UNSETICFOCUS = 30, IM_UNSETICFOCUS_REPLY = 31,
    IM_RESETIC = 32, IM_RESETIC_REPLY = 33,
    IM_HOTKEY_STATE_NOTIFY = 34, IM_HOTKEY_STATE_NOTIFY_REPLY = 35,
    IM_COMMIT_STRING = 14,
    IM_AUX_START = 90, IM_AUX_DRAW = 92, IM_AUX_DONE = 94,
    IM_AUX_SETVALUES = 96, IM_AUX_SETVALUES_REPLY = 97, IM_AUX_GETVALUES = 98, IM_AUX_GETVALUES_REPLY = 99,
    IM_PROTOCOL_VERSION = 100
};
#define IMATTR_INPUT_METHOD_LIST 0x1001
#define CONTENTS_KEYEVENT 2

#define MAX_ICLIENTS 16
#define MAX_IC       8
#define MAX_MESSAGE  (4 * 1024 * 1024)      /* a request larger than this is not one of ours */
#define IM_ID        1                      /* per connection, as iiimd numbers them */

typedef struct { unsigned char *p; size_t n, cap; } Bytes;

typedef struct IClient {
    int fd;                     /* -1: free */
    int connected;              /* IM_CONNECT seen */
    Bytes in, out;
    EngCtx *ic[MAX_IC + 1];     /* by ic id, from 1 */
} IClient;

static IClient iclients[MAX_ICLIENTS];
static int ilisten = -1;
static int nicl;
static char isockpath[160];

/* ------------------------------------------------------------------ */
/* little-endian writer                                                 */

static void b_add(Bytes *b, const void *s, size_t len)
{
    if (b->n + len > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 512;
        unsigned char *p;
        while (cap < b->n + len) cap *= 2;
        p = realloc(b->p, cap);
        if (!p) return;         /* the message comes out short; the client gives up on us */
        b->p = p; b->cap = cap;
    }
    if (s) memcpy(b->p + b->n, s, len); else memset(b->p + b->n, 0, len);
    b->n += len;
}
static void b_u16(Bytes *b, unsigned v) { unsigned char c[2] = { v & 0xff, (v >> 8) & 0xff }; b_add(b, c, 2); }
static void b_u32(Bytes *b, unsigned v)
{
    unsigned char c[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };
    b_add(b, c, 4);
}
static void b_pad4(Bytes *b) { while (b->n % 4) b_add(b, NULL, 1); }

/* STRING: byte length (16 bit), UTF-16 units, padded to a multiple of 4 */
static void b_str16(Bytes *b, const UTFCHAR *s, int len)
{
    int i;
    if (len < 0 || !s) len = 0;
    if (len > 0x7fff) len = 0x7fff;
    b_u16(b, (unsigned)len * 2);
    for (i = 0; i < len; i++) b_u16(b, s[i]);
    b_pad4(b);
}
static void b_ascii(Bytes *b, const char *s)
{
    size_t i, len = s ? strlen(s) : 0;
    b_u16(b, (unsigned)len * 2);
    for (i = 0; i < len; i++) b_u16(b, (unsigned char)s[i]);
    b_pad4(b);
}

/* Starts a message; the length is filled in by msg_end(). */
static size_t msg_begin(Bytes *b, int opcode)
{
    size_t at = b->n;
    unsigned char h[4] = { (unsigned char)opcode, 0, 0, 0 };
    b_add(b, h, 4);
    return at;
}
static void msg_end(Bytes *b, size_t at)
{
    size_t words;
    b_pad4(b);
    if (b->n < at + 4) return;                  /* out of memory on the way */
    words = (b->n - at - 4) / 4;
    b->p[at + 1] = (words >> 16) & 0xff;        /* the header's length is big-endian */
    b->p[at + 2] = (words >> 8) & 0xff;
    b->p[at + 3] = words & 0xff;
}

static void put_simple(IClient *cl, int opcode, int ic)
{
    size_t at = msg_begin(&cl->out, opcode);
    b_u16(&cl->out, IM_ID);
    b_u16(&cl->out, (unsigned)ic);
    msg_end(&cl->out, at);
}

/* ------------------------------------------------------------------ */
/* little-endian reader                                                 */

typedef struct { const unsigned char *p; size_t left; int bad; } Rd;

static unsigned r_u16(Rd *r)
{
    unsigned v;
    if (r->left < 2) { r->bad = 1; r->left = 0; return 0; }
    v = r->p[0] | (r->p[1] << 8);
    r->p += 2; r->left -= 2;
    return v;
}
static unsigned r_u32(Rd *r)
{
    unsigned v;
    if (r->left < 4) { r->bad = 1; r->left = 0; return 0; }
    v = r->p[0] | (r->p[1] << 8) | (r->p[2] << 16) | ((unsigned)r->p[3] << 24);
    r->p += 4; r->left -= 4;
    return v;
}
/* STRING -> malloc'ed UTF-16 (machine order) with a terminating 0; *len in units */
static UTFCHAR *r_str16(Rd *r, int *len)
{
    unsigned bytes = r_u16(r), total, i;
    UTFCHAR *s;
    *len = 0;
    total = (2 + bytes + 3) / 4 * 4 - 2;        /* data and padding */
    if (r->bad || bytes % 2 || r->left < total) { r->bad = 1; return NULL; }
    s = malloc(sizeof(UTFCHAR) * (bytes / 2 + 1));
    if (!s) { r->bad = 1; return NULL; }
    for (i = 0; i < bytes / 2; i++) s[i] = (UTFCHAR)(r->p[2 * i] | (r->p[2 * i + 1] << 8));
    s[i] = 0;
    *len = (int)i;
    r->p += total; r->left -= total;
    return s;
}

/* ------------------------------------------------------------------ */
/* engine -> client                                                     */

static void put_aux_values(Bytes *b, const IMAuxDrawCallbackStruct *a)
{
    size_t at;
    int i;
    b_u32(b, 4u * (unsigned)(a->count_integer_values > 0 ? a->count_integer_values : 0));
    for (i = 0; i < a->count_integer_values; i++) b_u32(b, (unsigned)a->integer_values[i]);
    at = b->n;
    b_u32(b, 0);
    for (i = 0; i < a->count_string_values; i++) {
        const IMText *t = &a->string_values[i];
        int ok = t->encoding == UTF16_CODESET && t->text.utf_chars;
        b_str16(b, ok ? t->text.utf_chars : NULL, ok ? (int)t->char_length : 0);
    }
    if (b->n >= at + 4) {
        unsigned len = (unsigned)(b->n - at - 4);
        b->p[at] = len & 0xff; b->p[at + 1] = (len >> 8) & 0xff;
        b->p[at + 2] = (len >> 16) & 0xff; b->p[at + 3] = (len >> 24) & 0xff;
    }
}

/* im, ic, class index, class name [, integer values, string values] */
static void put_aux(Bytes *b, int opcode, int ic, int index, const char *name, const IMAuxDrawCallbackStruct *values)
{
    size_t at = msg_begin(b, opcode);
    b_u16(b, IM_ID);
    b_u16(b, (unsigned)ic);
    b_u32(b, (unsigned)index);
    b_ascii(b, name);
    if (values) put_aux_values(b, values);
    msg_end(b, at);
}

/* The engine starts, draws or ends an auxiliary object on a context of
 * ours (called from the IML instruction handler in engine.c). */
void iiimp_aux_out(void *owner, int ic, int what, const IMAuxDrawCallbackStruct *a)
{
    IClient *cl = owner;
    if (!cl || cl->fd < 0 || !a) return;
    put_aux(&cl->out, what == ENG_AUX_START ? IM_AUX_START : what == ENG_AUX_DONE ? IM_AUX_DONE : IM_AUX_DRAW,
            ic, a->aux_index, a->aux_name, what == ENG_AUX_DRAW ? a : NULL);
}

/* The engine committed text on a context of ours: im, ic, CONTENTS of
 * the type STRING (0).  The client has no reply to give. */
void iiimp_commit_out(void *owner, int ic, const UTFCHAR *s, int len)
{
    IClient *cl = owner;
    size_t at;
    if (!cl || cl->fd < 0 || !s || len <= 0) return;
    at = msg_begin(&cl->out, IM_COMMIT_STRING);
    b_u16(&cl->out, IM_ID);
    b_u16(&cl->out, (unsigned)ic);
    b_u32(&cl->out, 0);
    b_str16(&cl->out, s, len);
    msg_end(&cl->out, at);
}

/* ------------------------------------------------------------------ */
/* requests                                                             */

static EngCtx *ic_of(IClient *cl, unsigned ic)
{
    return ic >= 1 && ic <= MAX_IC ? cl->ic[ic] : NULL;
}

/* IM_CONNECT_REPLY, and the one input method there is */
static void do_connect(IClient *cl)
{
    static const UTFCHAR ja_name[] = { 0x65e5, 0x672c, 0x8a9e };    /* "Japanese", in Japanese */
    const char *le = eng_le_name();
    Bytes *b = &cl->out;
    size_t at, lenat, valat;

    at = msg_begin(b, IM_PROTOCOL_VERSION);
    b_u16(b, IM_ID); b_u16(b, 3);
    msg_end(b, at);

    at = msg_begin(b, IM_CONNECT_REPLY);
    b_u16(b, IM_ID);
    b_u16(b, 8);                            /* bytes of the language list */
    b_ascii(b, "ja");
    msg_end(b, at);

    /* IM_SETIMVALUES: attribute "input method list" with one descriptor
     * (id, name, human readable name, its languages, domain) */
    at = msg_begin(b, IM_SETIMVALUES);
    b_u16(b, IM_ID); b_u16(b, 0);
    lenat = b->n; b_u32(b, 0);
    b_u16(b, IMATTR_INPUT_METHOD_LIST); b_u16(b, 0);
    valat = b->n; b_u32(b, 0);
    b_u16(b, 0); b_u16(b, 0);               /* descriptor id */
    b_ascii(b, le);
    b_ascii(b, le);
    b_u32(b, 16);                           /* bytes of its language list */
    b_str16(b, ja_name, 3);
    b_ascii(b, "ja");
    b_u16(b, 0); b_u16(b, 0);               /* domain: none */
    b_u16(b, 0); b_u16(b, 0);
    if (b->n >= valat + 4) {
        unsigned v = (unsigned)(b->n - valat - 4), l = (unsigned)(b->n - lenat - 4);
        b->p[valat] = v & 0xff; b->p[valat + 1] = (v >> 8) & 0xff;
        b->p[lenat] = l & 0xff; b->p[lenat + 1] = (l >> 8) & 0xff;
    }
    msg_end(b, at);
}

static void do_createic(IClient *cl)
{
    const char *why = "";
    EngCtx *c;
    int ic;
    for (ic = 1; ic <= MAX_IC && cl->ic[ic]; ic++) ;
    if (ic > MAX_IC) { eng_log("iiimp: too many input contexts on one connection"); return; }
    /* What the engine says while the context is made (ATOK starts an
     * auxiliary object right away) is queued behind the reply. */
    put_simple(cl, IM_CREATEIC_REPLY, ic);
    c = eng_ctx_new(cl, ic, &why);
    if (!c) { eng_log("iiimp: cannot create a context: %s", why); return; }
    cl->ic[ic] = c;
}

/* aux setvalues / getvalues: im, ic, class index, class name, integers, strings */
static void do_aux(IClient *cl, Rd *r, unsigned icid, int get)
{
    IMAuxDrawCallbackStruct a, *reply = NULL;
    EngCtx *c = ic_of(cl, icid);
    UTFCHAR *name16, **strs = NULL;
    char name[256];
    int namelen, i, n = 0;
    unsigned ibytes, sbytes;
    Rd sr;

    memset(&a, 0, sizeof(a));
    a.aux_index = (int)r_u32(r);
    name16 = r_str16(r, &namelen);
    if (!name16) return;
    for (i = 0; i < namelen && i < (int)sizeof(name) - 1; i++) name[i] = name16[i] < 0x80 ? (char)name16[i] : '?';
    name[i] = '\0';
    free(name16);
    a.aux_name = name;

    ibytes = r_u32(r);
    if (r->bad || ibytes % 4 || ibytes > r->left) return;
    a.count_integer_values = (int)(ibytes / 4);
    a.integer_values = calloc(ibytes / 4 + 1, sizeof(int));
    if (!a.integer_values) return;
    for (i = 0; i < a.count_integer_values; i++) a.integer_values[i] = (int)r_u32(r);

    sbytes = r_u32(r);
    if (r->bad || sbytes > r->left) { free(a.integer_values); return; }
    sr.p = r->p; sr.left = sbytes; sr.bad = 0;
    for (sr.p = r->p; sr.left >= 4; n++) {      /* count */
        int l; UTFCHAR *s = r_str16(&sr, &l);
        if (!s) break;
        free(s);
    }
    a.string_values = calloc((size_t)n + 1, sizeof(IMText));
    strs = calloc((size_t)n + 1, sizeof(UTFCHAR *));
    sr.p = r->p; sr.left = sbytes; sr.bad = 0;
    for (i = 0; a.string_values && strs && i < n; i++) {
        int l;
        strs[i] = r_str16(&sr, &l);
        if (!strs[i]) break;
        a.string_values[i].encoding = UTF16_CODESET;
        a.string_values[i].char_length = (unsigned)l;
        a.string_values[i].text.utf_chars = strs[i];
        a.count_string_values = i + 1;
    }

    if (c && a.string_values && strs) {
        if (get) {
            reply = eng_ctx_aux_get(c, &a);
            /* what the engine drew meanwhile is already queued, as with iiimd */
            put_aux(&cl->out, IM_AUX_GETVALUES_REPLY, (int)icid, a.aux_index, name, reply ? reply : &a);
            eng_ctx_aux_get_done(c);
        } else {
            eng_ctx_aux_set(c, &a);
            put_aux(&cl->out, IM_AUX_SETVALUES_REPLY, (int)icid, a.aux_index, name, NULL);
        }
    } else if (get) {
        IMAuxDrawCallbackStruct none;
        memset(&none, 0, sizeof(none));
        put_aux(&cl->out, IM_AUX_GETVALUES_REPLY, (int)icid, a.aux_index, name, &none);
    } else {
        put_aux(&cl->out, IM_AUX_SETVALUES_REPLY, (int)icid, a.aux_index, name, NULL);
    }
    for (i = 0; strs && i < n; i++) free(strs[i]);
    free(strs);
    free(a.string_values);
    free(a.integer_values);
}

/* key events forwarded to the engine; anything else forwarded is dropped */
static void do_forward(IClient *cl, Rd *r, unsigned icid)
{
    EngCtx *c = ic_of(cl, icid);
    unsigned type = r_u32(r), bytes = r_u32(r), i;
    if (!r->bad && type == CONTENTS_KEYEVENT && bytes <= r->left) {
        for (i = 0; i + 16 <= bytes; i += 16) {
            int code = (int)r_u32(r), ch = (int)r_u32(r), mod = (int)r_u32(r);
            (void)r_u32(r);     /* time stamp */
            if (c) eng_ctx_key(c, code, ch, mod);
        }
    }
    put_simple(cl, IM_FORWARD_EVENT_REPLY, (int)icid);
}

/* One complete message.  0: drop the client. */
static int handle_message(IClient *cl, int opcode, const unsigned char *body, size_t len)
{
    Rd r = { body, len, 0 };
    unsigned im, ic;
    EngCtx *c;

    if (opcode == IM_CONNECT) {
        /* byte order, protocol version, user name, authentication: who
         * this is was settled when the connection was accepted (same
         * user), so only the byte order matters */
        if (len < 1 || body[0] != 'l') {
            eng_log("iiimp: client with big-endian data refused");
            return 0;
        }
        cl->connected = 1;
        do_connect(cl);
        return 1;
    }
    if (!cl->connected) return 0;

    im = r_u16(&r);
    ic = r_u16(&r);
    (void)im;
    c = ic_of(cl, ic);
    if (eng_trace() && opcode != IM_AUX_GETVALUES && opcode != IM_AUX_SETVALUES)
        eng_log("iiimp fd %d: opcode %d ic %u, %u bytes", cl->fd, opcode, ic, (unsigned)len);

    switch (opcode) {
    case IM_DISCONNECT: {
        size_t at = msg_begin(&cl->out, IM_DISCONNECT_REPLY);
        b_u16(&cl->out, IM_ID); b_u16(&cl->out, 0);
        msg_end(&cl->out, at);
        return 2;               /* answer, then close */
    }
    case IM_SETIMVALUES: {      /* the client describes itself */
        size_t at = msg_begin(&cl->out, IM_SETIMVALUES_REPLY);
        b_u16(&cl->out, IM_ID); b_u16(&cl->out, 0);
        msg_end(&cl->out, at);
        break; }
    case IM_GETIMVALUES: {      /* nothing to tell */
        size_t at = msg_begin(&cl->out, IM_GETIMVALUES_REPLY);
        b_u16(&cl->out, IM_ID); b_u16(&cl->out, 0); b_u32(&cl->out, 0);
        msg_end(&cl->out, at);
        break; }
    case IM_CREATEIC:           /* attributes (language, input method): there is one of each */
        do_createic(cl);
        break;
    case IM_DESTROYIC:
        if (c) { eng_ctx_free(c); cl->ic[ic] = NULL; }
        put_simple(cl, IM_DESTROYIC_REPLY, (int)ic);
        break;
    case IM_SETICFOCUS:
        if (c) eng_ctx_focus(c, 1);
        put_simple(cl, IM_SETICFOCUS_REPLY, (int)ic);
        break;
    case IM_UNSETICFOCUS:
        if (c) eng_ctx_focus(c, 0);
        put_simple(cl, IM_UNSETICFOCUS_REPLY, (int)ic);
        break;
    case IM_RESETIC:
        if (c) eng_ctx_reset(c);
        put_simple(cl, IM_RESETIC_REPLY, (int)ic);
        break;
    case IM_TRIGGER_NOTIFY:     /* flag 0: conversion mode on */
        if (c) eng_ctx_trigger(c, r_u16(&r) == 0);
        put_simple(cl, IM_TRIGGER_NOTIFY_REPLY, (int)ic);
        break;
    case IM_FORWARD_EVENT:
        do_forward(cl, &r, ic);
        break;
    case IM_AUX_SETVALUES:
        do_aux(cl, &r, ic, 0);
        break;
    case IM_AUX_GETVALUES:
        do_aux(cl, &r, ic, 1);
        break;
    /* requests we have nothing to do for, answered so that the client goes on */
    case IM_SETICVALUES:        put_simple(cl, IM_SETICVALUES_REPLY, (int)ic); break;
    case IM_HOTKEY_NOTIFY:      put_simple(cl, IM_HOTKEY_NOTIFY_REPLY, (int)ic); break;
    case IM_HOTKEY_STATE_NOTIFY: put_simple(cl, IM_HOTKEY_STATE_NOTIFY_REPLY, (int)ic); break;
    case IM_FORWARD_EVENT_WITH_OPERATIONS:
        put_simple(cl, IM_FORWARD_EVENT_WITH_OPERATIONS_REPLY, (int)ic);
        break;
    case IM_GETICVALUES: {
        size_t at = msg_begin(&cl->out, IM_GETICVALUES_REPLY);
        b_u16(&cl->out, IM_ID); b_u16(&cl->out, ic); b_u16(&cl->out, 0); b_u16(&cl->out, 0);
        msg_end(&cl->out, at);
        break; }
    default:
        /* the client's answers to what we sent (aux start/draw/done
         * replies, setimvalues reply) and anything unknown */
        break;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* connections                                                          */

static void iclient_drop(IClient *cl)
{
    int i;
    for (i = 1; i <= MAX_IC; i++)
        if (cl->ic[i]) { eng_ctx_free(cl->ic[i]); cl->ic[i] = NULL; }
    close(cl->fd);
    free(cl->in.p); free(cl->out.p);
    memset(cl, 0, sizeof(*cl));
    cl->fd = -1;
    nicl--;
}

static int flush_out(IClient *cl)
{
    size_t off = 0;
    while (off < cl->out.n) {
        ssize_t w = send(cl->fd, cl->out.p + off, cl->out.n - off, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;           /* including a client that stopped reading for 5 s */
        }
        off += (size_t)w;
    }
    cl->out.n = 0;
    return 1;
}

static int iclient_read(IClient *cl)
{
    unsigned char in[8192];
    ssize_t got = recv(cl->fd, in, sizeof(in), MSG_DONTWAIT);
    int closing = 0;

    if (got == 0) return 0;
    if (got < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    b_add(&cl->in, in, (size_t)got);

    while (!closing && cl->in.n >= 4) {
        const unsigned char *p = cl->in.p;
        size_t head = 4, len;
        int r;
        if (p[0] & 0x80) {                      /* 7-byte length: not from our clients */
            eng_log("iiimp: long-form message refused");
            return 0;
        }
        len = (((size_t)p[1] << 16) | ((size_t)p[2] << 8) | p[3]) * 4;
        if (len > MAX_MESSAGE) return 0;
        if (cl->in.n < head + len) break;
        r = handle_message(cl, p[0] & 0x7f, p + head, len);
        memmove(cl->in.p, cl->in.p + head + len, cl->in.n - head - len);
        cl->in.n -= head + len;
        if (r == 0) return 0;
        if (r == 2) closing = 1;
    }
    if (!flush_out(cl)) return 0;
    return !closing;
}

static void iclient_accept(void)
{
    struct timeval tv = { 5, 0 };
    int fd = accept4(ilisten, NULL, NULL, SOCK_CLOEXEC);
    int i;
    if (fd < 0) return;
    if (!peer_is_me(fd)) { close(fd); eng_log("iiimp: refused a connection from another user"); return; }
    for (i = 0; i < MAX_ICLIENTS; i++)
        if (iclients[i].fd < 0) break;
    if (i == MAX_ICLIENTS) { close(fd); eng_log("iiimp: too many clients"); return; }
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    memset(&iclients[i], 0, sizeof(iclients[i]));
    iclients[i].fd = fd;
    nicl++;
}

/* ------------------------------------------------------------------ */
/* for engine.c's main loop                                             */

int iiimp_listen(const char *rtdir)
{
    struct sockaddr_un sa;
    int i;
    for (i = 0; i < MAX_ICLIENTS; i++) iclients[i].fd = -1;
    snprintf(isockpath, sizeof(isockpath), "%s/iiimp", rtdir);
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(isockpath) >= sizeof(sa.sun_path)) return 0;
    strcpy(sa.sun_path, isockpath);
    unlink(isockpath);
    ilisten = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (ilisten < 0 || bind(ilisten, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(ilisten, 16) != 0) {
        if (ilisten >= 0) close(ilisten);
        ilisten = -1;
        return 0;
    }
    return 1;
}

int iiimp_nclients(void) { return nicl; }

/* Appends our descriptors to PFD (room for MAX at most); returns how many. */
int iiimp_poll_add(struct pollfd *pfd, int max)
{
    int i, n = 0;
    if (ilisten < 0 || max < 1) return 0;
    pfd[n].fd = ilisten; pfd[n].events = POLLIN; pfd[n].revents = 0; n++;
    for (i = 0; i < MAX_ICLIENTS && n < max; i++) {
        if (iclients[i].fd < 0) continue;
        pfd[n].fd = iclients[i].fd; pfd[n].events = POLLIN; pfd[n].revents = 0; n++;
    }
    return n;
}

/* Serves what poll() reported for the N descriptors iiimp_poll_add() gave. */
void iiimp_poll_done(const struct pollfd *pfd, int n)
{
    int i, k;
    for (k = 1; k < n; k++) {
        if (!pfd[k].revents) continue;
        for (i = 0; i < MAX_ICLIENTS; i++)
            if (iclients[i].fd == pfd[k].fd) {
                if (!iclient_read(&iclients[i])) iclient_drop(&iclients[i]);
                break;
            }
    }
    if (n > 0 && (pfd[0].revents & POLLIN)) iclient_accept();
}

void iiimp_close(void)
{
    int i;
    if (ilisten < 0) return;
    close(ilisten);
    ilisten = -1;
    unlink(isockpath);
    for (i = 0; i < MAX_ICLIENTS; i++)
        if (iclients[i].fd >= 0) iclient_drop(&iclients[i]);
}
