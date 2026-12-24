/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * engine.c - the ATOK X3 engine process (uim-atok-helper-direct --engine).
 *
 * Loads the ATOK X3 language engine (/usr/lib/iiim/le/atokx3/atokx3.so)
 * into this process and drives it through the IIIMF LE interface, the way
 * iiimd does, but without iiimd, libiiimcf or IIIMP.  One engine runs per
 * user (per data directory); every uim-atok-helper-direct of that user connects
 * to its unix socket and speaks the helper protocol described in
 * uim-atok-helper.c.
 *
 * Why one process: ATOK keeps the user dictionary and learning data in
 * files, and several processes working on them at the same time lose
 * learned words (measured; see README).  The lock on the data directory
 * makes sure there is only one.
 *
 * ATOK's own windows (properties, word registration...) are X programs
 * that talk to the engine in IIIMP, the protocol of iiimd; iiimp.c serves
 * them on a second socket.
 *
 * What iiimd gave the LE and this file gives instead:
 *   iml_execute_iml_wrapper()   receives the LE's output (preedit, lookup,
 *                               commit...), kept per context in Ctx
 *   fop_get_function()          the LE's file operations (fop_local.c)
 *   update_supported_langlist_for_le(), switch_le_profile()   no-ops
 * The IML library itself (iml/, include/) is the one from im-sdk.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "SunIM.h"
#include "common.h"
#include "engine.h"
#include "sandbox.h"
#include "auxrelay.h"
#include "atokwin.h"

extern if_methods_t sunim_default_methods;
extern int fop_trace;
extern const char *fop_map_from, *fop_map_to;

#define LE_FILE     "/usr/lib/iiim/le/atokx3/atokx3.so"
#define LE_USERS    "/var/lib/iiim/le/atokx3/users"   /* where the LE thinks its data is */
#define MAX_CLIENTS 128
#define MAX_CTX     1024
#define MAX_COMMIT  16

/* IIIMF's trigger keys.  iiimd registers them with its clients, and the
 * client library switches the conversion mode off on them by itself; the
 * language engine never sees them.  ATOK X3's iiimd has Zenkaku_Hankaku,
 * Alt+Zenkaku_Hankaku and Ctrl+Space (Shift+Space is switched off in
 * /etc/iiim/js_triggerkeys.conf). */
#define VK_SPACE    32
#define VK_KANJI    25
#define MOD_CTRL    2
#define MOD_ALT     8
static int is_trigger_key(int code, int mod)
{
    return (code == VK_KANJI && (mod == 0 || mod == MOD_ALT))
        || (code == VK_SPACE && mod == MOD_CTRL);
}

/* ------------------------------------------------------------------ */
/* log (life cycle only; never what is typed)                           */

/* The helper that starts the engine makes engine.log its stderr.  We log
 * through a copy of that descriptor and, once the language engine is
 * loaded, point stderr itself at /dev/null: an LE is free to print there,
 * and im-sdk's Canna LE, for one, prints every key code it is sent.  (ATOK
 * X3 printed nothing in our tests.)  --le-stderr keeps the LE's output. */
FILE *engine_log;
static int keep_le_stderr;

static void log_init(void)
{
    int fd = dup(2);
    engine_log = fd >= 0 ? fdopen(fd, "a") : NULL;
    if (!engine_log) engine_log = stderr;
}

static void silence_le_stderr(void)
{
    int fd;
    if (keep_le_stderr || engine_log == stderr) return;
    fflush(stderr);
    fd = open("/dev/null", O_WRONLY);
    if (fd >= 0) { dup2(fd, 2); close(fd); }
}

static void logmsg(const char *fmt, ...)
{
    va_list ap;
    struct timeval tv;
    struct tm tm;
    char ts[32];

    gettimeofday(&tv, NULL);
    localtime_r(&tv.tv_sec, &tm);
    strftime(ts, sizeof(ts), "%H:%M:%S", &tm);
    fprintf(engine_log, "%s.%03d ", ts, (int)(tv.tv_usec / 1000));
    va_start(ap, fmt);
    vfprintf(engine_log, fmt, ap);
    va_end(ap);
    fputc('\n', engine_log);
    fflush(engine_log);
}

/* The helper that started this engine waits on a pipe (--status-fd) to
 * learn how that went: "ok" once clients are served, or "E message". */
static int status_fd = -1;

static void report_start(const char *msg)
{
    if (status_fd < 0) return;
    if (write(status_fd, msg, strlen(msg)) < 0 || write(status_fd, "\n", 1) < 0) { /* it has left */ }
    close(status_fd);
    status_fd = -1;
}

/* Startup failed: log it and tell the helper. */
static int start_failed(const char *fmt, ...)
{
    char msg[300] = "E ";
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg + 2, sizeof(msg) - 2, fmt, ap);
    va_end(ap);
    logmsg("%s", msg + 2);
    report_start(msg);
    return 1;
}

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ------------------------------------------------------------------ */
/* growing output buffer                                                */

typedef struct { char *p; size_t n, cap; } Buf;

static void buf_add(Buf *b, const char *s, size_t len)
{
    if (b->n + len + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 1024;
        char *p;
        while (cap < b->n + len + 1) cap *= 2;
        p = realloc(b->p, cap);
        if (!p) return;         /* the response gets truncated; uim reports a dead helper */
        b->p = p; b->cap = cap;
    }
    memcpy(b->p + b->n, s, len);
    b->n += len;
    b->p[b->n] = '\0';
}
static void buf_puts(Buf *b, const char *s) { buf_add(b, s, strlen(s)); }
static void buf_putc(Buf *b, int c) { char ch = (char)c; buf_add(b, &ch, 1); }
static void buf_printf(Buf *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    buf_puts(b, tmp);
}

static void put_utf8(Buf *b, unsigned cp)
{
    if (cp < 0x80) buf_putc(b, cp);
    else if (cp < 0x800) { buf_putc(b, 0xC0 | (cp >> 6)); buf_putc(b, 0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { buf_putc(b, 0xE0 | (cp >> 12)); buf_putc(b, 0x80 | ((cp >> 6) & 0x3F)); buf_putc(b, 0x80 | (cp & 0x3F)); }
    else { buf_putc(b, 0xF0 | (cp >> 18)); buf_putc(b, 0x80 | ((cp >> 12) & 0x3F)); buf_putc(b, 0x80 | ((cp >> 6) & 0x3F)); buf_putc(b, 0x80 | (cp & 0x3F)); }
}

/* Writes UTF-16 [s, s+len) as a Scheme string literal. */
static void put_sstr16(Buf *b, const UTFCHAR *s, int len)
{
    int i;
    buf_putc(b, '"');
    for (i = 0; s && i < len; i++) {
        unsigned c = s[i];
        if (c >= 0xD800 && c <= 0xDFFF) {
            if (c <= 0xDBFF && i + 1 < len && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
                i++;
            } else {
                c = 0xFFFD;         /* unpaired surrogate */
            }
        }
        if (c == '"' || c == '\\') { buf_putc(b, '\\'); buf_putc(b, c); }
        else if (c == '\n') buf_puts(b, "\\n");
        else if (c < 0x20) buf_putc(b, ' ');
        else put_utf8(b, c);
    }
    buf_putc(b, '"');
}

/* CODE lets uim tell recoverable errors apart (see uim-atok-helper.c).
 * MSG must not contain '"' or '\'. */
static void put_error(Buf *b, const char *msg, int st, const char *code)
{
    buf_printf(b, "((error . \"%s (status %d)\") (code . %s))\n", msg, st, code);
}

/* ------------------------------------------------------------------ */
/* state                                                                */

typedef struct { UTFCHAR *s; int len; } U16;

typedef struct Client {
    int fd;                 /* -1: free slot */
    char buf[MAX_LINE];
    int len;
    int skipping;           /* inside an over-long line */
    char dkey[48];          /* the application's X display ("display"), for the palette host */
} Client;

/*
 * What a context shows is kept the way the IIIMF client library kept it,
 * because that is what language engines are written against:
 *  - preedit, status and lookup are each "open" between their start and
 *    done instructions (a draw opens preedit and status as well, since
 *    some engines never send the start: ATOK for the status);
 *  - done only closes: the text stays, and is shown again when the region
 *    is reopened.  The IML library relies on that: it sends a preedit draw
 *    as the difference to the text it sent before, done or not, and sends
 *    nothing when the text is the same.
 */
typedef struct Ctx {
    int id;                 /* 0: free slot */
    Client *owner;          /* a helper's context, or */
    void *iowner;           /* an IIIMP client's (iiimp.c), with its number there */
    int icid;
    iml_session_t *s;
    int on;                 /* ATOK's conversion mode */
    /* preedit: text and one decoration value per UTF-16 unit */
    int pe_open;
    UTFCHAR *pe;
    int *pefb;
    int pelen, caret;
    /* the page of candidates ATOK shows.  ATOK also uses the lookup for
     * messages, and draws some of those without opening the lookup first;
     * the IIIMF client library showed a lookup only between start and
     * done, and so do we (lookup_open). */
    int lookup_open;
    int lookup_shown;
    U16 *cand;
    U16 *label;         /* ATOK's own label of each candidate: the key that picks it */
    int ncand, cand_cur;
    AtokCands acand;    /* ATOK's own candidate window, read on a helper's context (atokwin.h) */
    int cand_ask;       /* ask ATOK of its candidate window, as its object would (atokwin_followup) */
    int cand_notes;     /* and ask for the notes on the current candidate */
    char *cand_aux;     /* the object's class, and index */
    int cand_aux_index;
    int status_open;
    U16 status;
    /* a helper's context and the palette host (relay below) */
    UTFCHAR *pend;          /* text committed outside a request of the application */
    int pendlen;
    long pend_at;
    int pend_told;          /* the host has been told of it */
    char started[8][48];    /* aux classes the LE has started on it */
    unsigned relay_gen;     /* the host connection it was introduced to */
    int relay_mode;         /* conversion mode the host knows (-1: none) */
    int app_on;             /* mode and status as the application last heard them */
    unsigned app_status;
    int focused;            /* the application says it has the focus */
    int refocus;            /* tell the LE of the focus again once the host's object has answered */
    /* where the application's text cursor is on the screen (atokwin_parse_spot) */
    int spot_known;
    int32_t spot[4];
    unsigned spot_gen;      /* the host connection that was told it */
    int native;             /* ATOK's windows go to the host and show at the cursor (atokwin.h) */
} Ctx;

typedef struct {
    int consumed;
    int ncommit;
    U16 commit[MAX_COMMIT];
} Result;

static iml_if_t *If;
static Client clients[MAX_CLIENTS];
static Ctx ctxs[MAX_CTX];
static int next_id;
static int nclients;
static int sandbox_level = SB_NONE;
static int sandbox_required;
static volatile sig_atomic_t stop_requested;

/* the request being served: where the LE's output goes */
static Ctx *cur_ctx;        /* also set while a context is being created */
static Result *cur_result;

static void u16_free(U16 *u) { free(u->s); u->s = NULL; u->len = 0; }

static int u16_set(U16 *u, const UTFCHAR *s, int len)
{
    UTFCHAR *p = NULL;
    if (len < 0) len = 0;
    if (len > 0) {
        p = malloc(sizeof(UTFCHAR) * len);
        if (!p) return 0;
        memcpy(p, s, sizeof(UTFCHAR) * len);
    }
    free(u->s);
    u->s = p; u->len = len;
    return 1;
}

/* length of T in UTF-16 units; 0 for anything that is not UTF-16 */
static int text_len(const IMText *t)
{
    if (!t || t->encoding != UTF16_CODESET || !t->text.utf_chars) return 0;
    return (int)t->char_length;
}

static void result_init(Result *r) { memset(r, 0, sizeof(*r)); r->consumed = 1; }
static void result_free(Result *r)
{
    int i;
    for (i = 0; i < r->ncommit; i++) u16_free(&r->commit[i]);
    r->ncommit = 0;
}

static void cands_free(Ctx *c)
{
    int i;
    for (i = 0; i < c->ncand; i++) { u16_free(&c->cand[i]); u16_free(&c->label[i]); }
    free(c->cand);
    free(c->label);
    c->cand = NULL; c->label = NULL; c->ncand = 0; c->cand_cur = 0;
}

/* nothing of the candidates stays on screen */
static void cands_close(Ctx *c)
{
    c->lookup_open = 0;
    c->lookup_shown = 0;
    cands_free(c);
    atokwin_free_all(&c->acand);
}

static void ctx_clear(Ctx *c)
{
    free(c->pe); free(c->pefb);
    cands_free(c);
    atokwin_free_all(&c->acand);
    free(c->cand_aux);
    u16_free(&c->status);
    memset(c, 0, sizeof(*c));
}

/* ------------------------------------------------------------------ */
/* what the LE tells us                                                 */

/* decoration of character I of T: 0 none, 1 reverse, 2 underline */
static int text_fb(const IMText *t, int i)
{
    const IMFeedbackList *fl;
    unsigned j;
    if (!t->feedback) return 0;
    fl = &t->feedback[i];
    if (!fl->feedbacks) return 0;
    for (j = 0; j < fl->count_feedbacks; j++)
        if (fl->feedbacks[j].type == IM_DECORATION_FEEDBACK) return (int)fl->feedbacks[j].value;
    return 0;
}

/* Replaces [chg_first, chg_first + chg_length) of the preedit by d->text,
 * as the IIIMF client library does with IM_PREEDIT_DRAW. */
static void preedit_draw(Ctx *c, const IMPreeditDrawCallbackStruct *d)
{
    int st = d->chg_first, del = d->chg_length, tl = text_len(d->text);
    int newlen, i;
    UTFCHAR *pe;
    int *fb;

    if (st < 0) st = 0;
    if (st > c->pelen) st = c->pelen;
    if (del < 0) del = 0;
    if (del > c->pelen - st) del = c->pelen - st;
    newlen = c->pelen - del + tl;

    pe = malloc(sizeof(UTFCHAR) * (newlen + 1));
    fb = malloc(sizeof(int) * (newlen + 1));
    if (!pe || !fb) { free(pe); free(fb); return; }
    for (i = 0; i < st; i++) { pe[i] = c->pe[i]; fb[i] = c->pefb[i]; }
    for (i = 0; i < tl; i++) { pe[st + i] = d->text->text.utf_chars[i]; fb[st + i] = text_fb(d->text, i); }
    for (i = st + del; i < c->pelen; i++) { pe[i - del + tl] = c->pe[i]; fb[i - del + tl] = c->pefb[i]; }
    free(c->pe); free(c->pefb);
    c->pe = pe; c->pefb = fb; c->pelen = newlen;
    c->caret = d->caret < 0 ? 0 : d->caret > newlen ? newlen : d->caret;
}

static void preedit_clear(Ctx *c)
{
    c->pe_open = 0;
    c->pelen = 0;
    c->caret = 0;
}

/* length of the preedit as far as it is on screen */
static int preedit_shown(const Ctx *c) { return c->pe_open ? c->pelen : 0; }

static void lookup_draw(Ctx *c, const IMLookupDrawCallbackStruct *l)
{
    int i, n = l->n_choices;
    cands_free(c);
    if (n <= 0 || !l->choices) return;
    if (n > 256) n = 256;
    c->cand = calloc(n, sizeof(U16));
    c->label = calloc(n, sizeof(U16));
    if (!c->cand || !c->label) { free(c->cand); free(c->label); c->cand = c->label = NULL; return; }
    for (i = 0; i < n; i++) {
        const IMText *v = l->choices[i].value, *lb = l->choices[i].label;
        u16_set(&c->cand[i], v ? v->text.utf_chars : NULL, text_len(v));
        u16_set(&c->label[i], lb ? lb->text.utf_chars : NULL, text_len(lb));
    }
    c->ncand = n;
    /* the LE numbers the candidates of the page from index_of_first_candidate */
    c->cand_cur = l->index_of_current_candidate - l->index_of_first_candidate;
    c->lookup_shown = 1;
}

static int aux_trace;
static void logmsg(const char *fmt, ...);

/*
 * Text committed on a context of an IIIMP client.  Those clients are
 * ATOK's own windows and uim-atok-aux, which have no text field: it is the
 * character palette's "confirm" (the palette hands the character to the
 * engine, and the engine commits it on the context the palette's object
 * belongs to).  The text is kept here for the application, and the client
 * is sent the commit as IIIMP has it; uim-atok-aux then tells the
 * application, which asks for the text ("poll").  It also goes out with
 * the next "focus" or "key" request, for an application that was not told
 * or does not ask.  Left alone for a minute, it is dropped.
 */
#define AUX_PENDING_MAX 256
#define AUX_PENDING_MS  60000L
static UTFCHAR aux_pending[AUX_PENDING_MAX];
static int aux_pending_len;
static long aux_pending_at;
/* ATOK's windows belong to the context they were opened from, and so does
 * what they commit: atok.scm names that context ("auxowner") before it
 * opens one.  Text for the owner of the moment is kept on its context
 * (pend_add), where no other gets it and with which it goes; with no owner
 * (the window was opened from a shell, or the owner has gone) it is kept
 * here, for whoever asks first. */
static Ctx *aux_owner;
static void pend_add(Ctx *c, const UTFCHAR *s, int len);

static void aux_pending_add(const UTFCHAR *s, int len)
{
    if (!s || len <= 0) return;
    if (aux_owner) { pend_add(aux_owner, s, len); return; }
    if (aux_pending_len && now_ms() - aux_pending_at > AUX_PENDING_MS) aux_pending_len = 0;
    if (len > AUX_PENDING_MAX - aux_pending_len) len = AUX_PENDING_MAX - aux_pending_len;
    memcpy(aux_pending + aux_pending_len, s, sizeof(UTFCHAR) * (size_t)len);
    aux_pending_len += len;
    aux_pending_at = now_ms();
}
static void aux_trace_draw(const char *what, int id, const IMAuxDrawCallbackStruct *a)
{
    Buf b = { NULL, 0, 0 };
    int i;
    buf_printf(&b, "aux %s ctx=%d name=%s index=%d ints(%d)=[", what, id,
               a->aux_name ? a->aux_name : "(null)", a->aux_index, a->count_integer_values);
    for (i = 0; i < a->count_integer_values; i++) buf_printf(&b, "%s%d", i ? "," : "", a->integer_values[i]);
    buf_printf(&b, "] strs(%d)=[", a->count_string_values);
    for (i = 0; i < a->count_string_values; i++) {
        const IMText *t = &a->string_values[i];
        if (i) buf_putc(&b, ',');
        buf_printf(&b, "<%d>", (int)t->char_length);
        put_sstr16(&b, t->text.utf_chars, t->char_length > 60 ? 60 : (int)t->char_length);
    }
    buf_puts(&b, "]");
    logmsg("%s", b.p ? b.p : "");
    free(b.p);
}


/* ------------------------------------------------------------------ */
/* the palette host (../relay/auxrelay.h)                               */

/*
 * ATOK draws its palette with aux instructions on the application's own
 * context, once the client hosting its X object for that context has
 * answered the start of GenericAux there.  A helper's context has no such
 * client of its own; uim-atok-aux in palette mode, one per X display, is
 * that client for all of them.  The engine passes it what ATOK says on the
 * contexts of the helpers whose application is on that display ("display"
 * request), and passes back what the object answers.
 *
 * A host that comes up later has not seen the starts of the contexts
 * that exist already: they are repeated to it ("introduction") before
 * anything else about a context is sent on a new connection.
 */
#define MAX_RELAY 8
#define PEND_MAX 256
#define PEND_MS 60000L
typedef struct {
    char key[48];           /* "" : free slot */
    int fd;                 /* -1: not connected */
    unsigned gen;           /* counts the connections made */
    RelayBuf in;
} Relay;
static Relay relays[MAX_RELAY];
static char relay_dir[128];
static RelayBuf relay_out;

static void relay_drop(Relay *r)
{
    if (r->fd >= 0) {
        close(r->fd);
        logmsg("palette host for display %s gone", r->key);
    }
    r->fd = -1;
    r->in.n = 0;
}

/* the connection for the display of C's application; with CONNECT, made
 * if there is none.  NULL: no host for it. */
static Relay *relay_of(const Ctx *c, int connect)
{
    struct sockaddr_un sa;
    Relay *r = NULL;
    int i;
    if (!c->owner || !c->owner->dkey[0] || !relay_dir[0]) return NULL;
    for (i = 0; i < MAX_RELAY; i++)
        if (strcmp(relays[i].key, c->owner->dkey) == 0) { r = &relays[i]; break; }
    if (!r) {
        if (!connect) return NULL;
        for (i = 0; i < MAX_RELAY && relays[i].key[0]; i++) ;
        if (i == MAX_RELAY) return NULL;
        r = &relays[i];
        memset(r, 0, sizeof(*r));
        r->fd = -1;
        snprintf(r->key, sizeof(r->key), "%s", c->owner->dkey);
    }
    if (r->fd < 0 && connect && relay_socket_path(relay_dir, r->key, &sa)) {
        r->fd = relay_connect(&sa);
        if (r->fd >= 0) {
            r->gen++;
            relay_begin(&relay_out, RELAY_HELLO, 0, RELAY_VERSION);
            if (!relay_end(&relay_out) || !relay_send(r->fd, &relay_out)) relay_drop(r);
            else logmsg("palette host for display %s connected", r->key);
        }
    }
    return r->fd >= 0 ? r : NULL;
}

static int relay_put(Relay *r)
{
    if (!relay_end(&relay_out) || !relay_send(r->fd, &relay_out)) { relay_drop(r); return 0; }
    return 1;
}

/* the aux record of an instruction (START/DONE: name and index only) */
static void relay_record(const char *name, int index, const IMAuxDrawCallbackStruct *a)
{
    int i;
    relay_u32(&relay_out, (uint32_t)index);
    relay_str8(&relay_out, name);
    relay_u32(&relay_out, a ? (uint32_t)(a->count_integer_values > 0 ? a->count_integer_values : 0) : 0);
    for (i = 0; a && i < a->count_integer_values; i++) relay_u32(&relay_out, (uint32_t)a->integer_values[i]);
    relay_u32(&relay_out, a ? (uint32_t)(a->count_string_values > 0 ? a->count_string_values : 0) : 0);
    for (i = 0; a && i < a->count_string_values; i++) {
        const IMText *t = &a->string_values[i];
        int ok = t->encoding == UTF16_CODESET && t->text.utf_chars;
        relay_str(&relay_out, ok ? t->text.utf_chars : NULL, ok ? (int)t->char_length : 0);
    }
}

/* Makes sure the host of R knows C: repeats the starts it missed. */
static int relay_intro(Relay *r, Ctx *c)
{
    int i;
    if (c->relay_gen == r->gen) return 1;
    for (i = 0; i < 8; i++) {
        if (!c->started[i][0]) continue;
        relay_begin(&relay_out, RELAY_START, (uint32_t)c->id, 0);
        relay_record(c->started[i], 0, NULL);
        if (!relay_put(r)) return 0;
    }
    c->relay_gen = r->gen;
    c->relay_mode = -1;
    c->refocus = 1;
    c->spot_gen = 0;
    return 1;
}

/* Tells the host where C's text cursor is, if it does not know: before
 * the request that may make ATOK draw at it. */
static void relay_spot(Ctx *c)
{
    Relay *r;
    if (!c->spot_known || !(r = relay_of(c, 1)) || !relay_intro(r, c)) return;
    if (c->spot_gen == r->gen) return;
    relay_spot_frame(&relay_out, (uint32_t)c->id, c->spot);
    if (relay_put(r)) c->spot_gen = r->gen;
}

/* OP about C (with an aux record when NAME is given) */
static void relay_ctx(Ctx *c, int op, int arg, const char *name, int index, const IMAuxDrawCallbackStruct *a)
{
    Relay *r = relay_of(c, 1);
    if (!r || !relay_intro(r, c)) return;
    relay_begin(&relay_out, op, (uint32_t)c->id, (uint32_t)arg);
    if (name) relay_record(name, index, a);
    if (op == RELAY_FOCUS) c->relay_mode = arg;
    relay_put(r);
}

static void started_set(Ctx *c, const char *name, int on)
{
    int i, slot = -1;
    if (!name) return;
    for (i = 0; i < 8; i++) {
        if (strncmp(c->started[i], name, sizeof(c->started[i])) == 0) { slot = i; break; }
        if (slot < 0 && !c->started[i][0]) slot = i;
    }
    if (slot < 0) return;
    if (on) snprintf(c->started[slot], sizeof(c->started[slot]), "%s", name);
    else if (strncmp(c->started[slot], name, sizeof(c->started[slot])) == 0) c->started[slot][0] = '\0';
}

/* text for a helper's context from outside a request of its application:
 * committed on it (an aux setvalues from the host: the character palette),
 * or on uim-atok-aux's while this one owns ATOK's windows (aux_owner) */
static void pend_add(Ctx *c, const UTFCHAR *s, int len)
{
    UTFCHAR *p;
    if (!s || len <= 0) return;
    if (c->pendlen && now_ms() - c->pend_at > PEND_MS) c->pendlen = 0;
    if (len > PEND_MAX - c->pendlen) len = PEND_MAX - c->pendlen;
    if (len <= 0) return;
    p = realloc(c->pend, sizeof(UTFCHAR) * (size_t)(c->pendlen + len));
    if (!p) return;
    memcpy(p + c->pendlen, s, sizeof(UTFCHAR) * (size_t)len);
    c->pend = p;
    c->pendlen += len;
    c->pend_at = now_ms();
    c->pend_told = 0;
}

static unsigned status_hash(const Ctx *c)
{
    unsigned h = 2166136261u;
    int i;
    if (c->status_open)
        for (i = 0; i < c->status.len; i++) h = (h ^ c->status.s[i]) * 16777619u;
    else
        h = 0;
    /* ATOK's notes on a candidate come on its timer (atokwin.h): the
     * application is told, as of a status that changed */
    h = (h ^ c->acand.gen) * 16777619u;
    return h | 1;
}

/* After anything that may have changed a context behind its application's
 * back: tell the host what it should know, so that it can tell the
 * application (through uim) and keep the object's idea of the mode. */
static void relay_flush(void)
{
    int i;
    for (i = 0; i < MAX_CTX; i++) {
        Ctx *c = &ctxs[i];
        Relay *r;
        unsigned h;
        if (!c->id || !c->owner || !(r = relay_of(c, 0)) || c->relay_gen != r->gen) continue;
        if (c->pendlen && !c->pend_told) {
            relay_begin(&relay_out, RELAY_COMMIT, (uint32_t)c->id, 0);
            if (!relay_put(r)) continue;
            c->pend_told = 1;
        }
        if (c->relay_mode != c->on) {
            relay_begin(&relay_out, RELAY_MODE, (uint32_t)c->id, (uint32_t)c->on);
            if (!relay_put(r)) continue;
            c->relay_mode = c->on;
        }
        h = status_hash(c);
        if (c->app_on != c->on || c->app_status != h) {
            relay_begin(&relay_out, RELAY_STATE, (uint32_t)c->id, (uint32_t)c->on);
            if (!relay_put(r)) continue;
            c->app_on = c->on;
            c->app_status = h;
        }
    }
}

static int in_followup;           /* atokwin_followup() is asking ATOK */
static void atokwin_followup(Ctx *c);

/* string I of an aux draw (atokwin.h) */
static const uint16_t *imtext_str(const void *strs, int i, int *len)
{
    const IMText *t = (const IMText *)strs + i;
    *len = text_len(t);
    return *len > 0 ? (const uint16_t *)t->text.utf_chars : NULL;
}

/* Called by the IML library with the list of instructions the LE issued.
 * iml_inst.operand is not a pointer: the operand starts at that member. */
iml_inst *iml_execute_iml_wrapper(iml_session_t *s, iml_inst **rrv)
{
    Ctx *c = s ? (Ctx *)s->SessionContext : NULL;
    iml_inst *p;

    if (!c) c = cur_ctx;        /* the session is still being created */
    if (!c || !rrv) return NULL;

    for (p = *rrv; p; p = p->next) {
        switch (p->opcode & ~IMM_CB_RESULT_REQUIRED) {
        case IMM_COMMIT:
        case IMM_RESET_RETURN: {
            const IMText *t = (const IMText *)&p->operand;
            if (aux_trace) logmsg("commit ctx=%d (%s) %d chars", c->id, c->iowner ? "iiimp" : "helper", text_len(t));
            if (c->iowner) {            /* nobody types there: see aux_pending */
                aux_pending_add(t->text.utf_chars, text_len(t));
                /* its owner learns of it this way, and tells the application */
                iiimp_commit_out(c->iowner, c->icid, t->text.utf_chars, text_len(t));
                break;
            }
            if (cur_result && c == cur_ctx && cur_result->ncommit < MAX_COMMIT && text_len(t) > 0
                && u16_set(&cur_result->commit[cur_result->ncommit], t->text.utf_chars, text_len(t)))
                cur_result->ncommit++;
            else if (!(cur_result && c == cur_ctx))
                pend_add(c, t->text.utf_chars, text_len(t));
            break; }
        case IMM_SET_STATUS:
            c->on = (*(iml_status_t *)&p->operand & IMLSTATUS_Henkan_Mode) != 0;
            break;
        case IMM_KEYPRESS:      /* the LE gave the key back: not consumed */
            if (cur_result && c == cur_ctx) cur_result->consumed = 0;
            break;
        case IMM_PREEDIT_START:
            c->pe_open = 1;
            break;
        case IMM_PREEDIT_DRAW:  /* also how the IML library sends a caret move */
            preedit_draw(c, (const IMPreeditDrawCallbackStruct *)&p->operand);
            c->pe_open = 1;
            break;
        case IMM_PREEDIT_CARET: {
            int pos = ((const IMPreeditCaretCallbackStruct *)&p->operand)->position;
            c->caret = pos < 0 ? 0 : pos > c->pelen ? c->pelen : pos;
            break; }
        case IMM_PREEDIT_DONE:
            c->pe_open = 0;
            break;
        case IMM_LOOKUP_START:
            c->lookup_open = 1;
            c->lookup_shown = 1;
            break;
        case IMM_LOOKUP_DRAW:
            lookup_draw(c, (const IMLookupDrawCallbackStruct *)&p->operand);
            break;
        case IMM_LOOKUP_DONE:
            c->lookup_open = 0;
            c->lookup_shown = 0;
            cands_free(c);
            break;
        case IMM_STATUS_START:
            c->status_open = 1;
            break;
        case IMM_STATUS_DRAW: {
            const IMText *t = ((const IMStatusDrawCallbackStruct *)&p->operand)->text;
            u16_set(&c->status, t ? t->text.utf_chars : NULL, text_len(t));
            c->status_open = 1;
            break; }
        case IMM_STATUS_DONE:
            c->status_open = 0;
            break;
        /* ATOK's own windows: on an IIIMP context to its client (iiimp.c),
         * on a helper's to the palette host of its display (relay above) */
        case IMM_AUX_START_2:
        case IMM_AUX_DONE_2: {
            const IMAuxBasicCallbackStruct *a = (const IMAuxBasicCallbackStruct *)&p->operand;
            int start = (p->opcode & ~IMM_CB_RESULT_REQUIRED) == IMM_AUX_START_2;
            IMAuxDrawCallbackStruct d;
            memset(&d, 0, sizeof(d));
            d.aux_name = a->aux_name;
            d.aux_index = a->aux_index;
            if (aux_trace) logmsg("aux %s ctx=%d name=%s index=%d", start ? "start" : "done",
                                  c->id, a->aux_name ? a->aux_name : "(null)", a->aux_index);
            if (c->iowner && a->aux_name) iiimp_aux_out(c->iowner, c->icid, start ? ENG_AUX_START : ENG_AUX_DONE, &d);
            if (c->owner && a->aux_name) {
                if (start) relay_ctx(c, RELAY_START, 0, a->aux_name, a->aux_index, NULL);
                started_set(c, a->aux_name, start);
                if (!start) relay_ctx(c, RELAY_DONE, 0, a->aux_name, a->aux_index, NULL);
            }
            break; }
        case IMM_AUX_DRAW_2: {
            const IMAuxDrawCallbackStruct *a = (const IMAuxDrawCallbackStruct *)&p->operand;
            if (aux_trace) aux_trace_draw("draw", c->id, a);
            if (c->iowner && a->aux_name) iiimp_aux_out(c->iowner, c->icid, ENG_AUX_DRAW, a);
            if (c->owner && a->aux_name && c->native) {
                /* ATOK shows its windows at the cursor itself (atokwin.h);
                 * read them all the same, to know what is up */
                const uint32_t *iv = (const uint32_t *)a->integer_values;
                if (atokwin_kind(a->count_integer_values, iv, a->count_string_values) == ATOKWIN_CAND)
                    atokwin_cand(&c->acand, a->count_integer_values, iv, a->count_string_values,
                                 a->string_values, imtext_str);
                if (!atokwin_native_drop(c->native, a->count_integer_values, iv, a->count_string_values))
                    relay_ctx(c, RELAY_DRAW, 0, a->aux_name, a->aux_index, a);
            } else if (c->owner && a->aux_name) {
                /* ATOK's windows at the text cursor stay here (atokwin.h) */
                const uint32_t *iv = (const uint32_t *)a->integer_values;
                switch (atokwin_kind(a->count_integer_values, iv, a->count_string_values)) {
                case ATOKWIN_CAND:
                    atokwin_cand(&c->acand, a->count_integer_values, iv, a->count_string_values,
                                 a->string_values, imtext_str);
                    if ((iv[2] >> 24) == 0x81 && !in_followup) {
                        unsigned fn = iv[2] & 0xfffu;
                        if (fn == 1) c->cand_ask = 1;
                        if (fn == 1 || ((fn == 3 || fn == 4) && c->acand.shown)) c->cand_notes = 1;
                        if (!c->cand_aux) c->cand_aux = strdup(a->aux_name);
                        c->cand_aux_index = a->aux_index;
                    }
                    break;
                case ATOKWIN_DROP:
                    break;
                default:
                    relay_ctx(c, RELAY_DRAW, 0, a->aux_name, a->aux_index, a);
                }
            }
            break; }
        default:
            /* LOOKUP_PROCESS: nothing to keep. */
            break;
        }
    }
    return NULL;
}

int update_supported_langlist_for_le(iml_desktop_t *d, IMLEName *n, IMLocale *l, int nl) { return 0; }
int switch_le_profile(iml_session_t *s, int id, IMLEName *n) { return 0; }

/* ------------------------------------------------------------------ */
/* talking to the LE                                                    */

static char user_name[256], host_name[256];
static const char *le_file = LE_FILE;
static int le_given;                        /* --le: another LE, for testing */

/* Loads the language engine.  On failure *WHY is a message for uim. */
static int le_open(const char **why)
{
    long t0 = now_ms();

    if (If) return 1;
    if (sandbox_required && sandbox_level != SB_FULL) {
        *why = "the sandbox is required but not available on this kernel";
        return 0;
    }
    if (access(le_file, R_OK) != 0) {
        *why = le_given ? "the language engine given with --le cannot be read"
                        : "ATOK X3 is not installed: no " LE_FILE;
        return 0;
    }
    {
        /* the IML library wants the directory and the name without ".so" */
        static char dir[PATH_MAX], name[NAME_MAX + 1];
        const char *slash = strrchr(le_file, '/');
        size_t dlen = slash ? (size_t)(slash - le_file) : 0, nlen;
        const char *base = slash ? slash + 1 : le_file;
        nlen = strlen(base);
        if (nlen > 3 && strcmp(base + nlen - 3, ".so") == 0) nlen -= 3;
        if (!slash || dlen >= sizeof(dir) || nlen >= sizeof(name)) {
            *why = "bad language engine path";
            return 0;
        }
        memcpy(dir, le_file, dlen); dir[dlen] = '\0';
        memcpy(name, base, nlen); name[nlen] = '\0';
        If = if_OpenIF(dir, name, "ja", True);
    }
    if (If && If->ifm == &sunim_default_methods) If = NULL;   /* dlopen failed; the handle is leaked */
    if (!If) {
        *why = "cannot load the language engine - see engine.log";
        logmsg("cannot load %s", le_file);
        return 0;
    }
    logmsg("language engine loaded in %ld ms (if_version %s)", now_ms() - t0,
           If->if_version ? If->if_version : "?");
    silence_le_stderr();        /* the loader's own errors are in the log by now */
    return 1;
}

static iml_session_t *le_create_session(Ctx *c)
{
    IMArg a[16];
    int n = 0;
    iml_session_t *s;

    IMSetArg(a[n], UI_USER_NAME, user_name); n++;
    /* ATOK appends " (host)" to its status text when this is not the
     * machine's own name (a remote client) */
    IMSetArg(a[n], UI_HOST_NAME, host_name); n++;
    IMSetArg(a[n], UI_DISPLAY_ID, ":0"); n++;
    IMSetArg(a[n], UI_PROTOCOL_TYPE, UI_PROTOCOL_TYPE_IIIMP); n++;
    IMSetArg(a[n], UI_CLIENT_TYPE, UI_CLIENT_TYPE_X); n++;
    IMSetArg(a[n], UI_XSERVER_VENDOR, "unknown"); n++;
    IMSetArg(a[n], UI_OS_NAME, "Linux"); n++;
    IMSetArg(a[n], UI_OS_ARCH, "i386"); n++;
    IMSetArg(a[n], UI_OS_VERSION, "unknown"); n++;
    IMSetArg(a[n], UI_AUTH_PASSWD, NULL); n++;
    /* as iiimd asks; ATOK shows 9 candidates a page whatever is asked */
    IMSetArg(a[n], SC_LOOKUP_LABELTYPE, "numeric"); n++;
    IMSetArg(a[n], SC_LOOKUP_NCOLS, 4); n++;
    IMSetArg(a[n], SC_LOOKUP_NROWS, 4); n++;

    cur_ctx = c;
    s = if_CreateSC(If, a, n);
    if (s) s->SessionContext = c;
    return s;
}

/* A session of our own that is there as long as the engine.  When the last
 * session goes, ATOK closes its desktop with the dictionaries; after it is
 * opened again, looking up the electronic dictionary (for the notes on a
 * candidate) now and then calls into an object that is gone (SIGSEGV in
 * atokx3rt.so, observed with 20.0.1.0).  All sessions go when ATOK's
 * windows and the applications are restarted together. */
static Ctx keeper;
static void le_keep(void)
{
    Result r;
    if (keeper.s) return;
    memset(&keeper, 0, sizeof(keeper));
    result_init(&r);
    cur_result = &r;
    keeper.s = le_create_session(&keeper);
    cur_ctx = NULL; cur_result = NULL;
    result_free(&r);
    if (!keeper.s) logmsg("cannot create the engine's own ATOK input context");
}

static int le_set(Ctx *c, int id)
{
    IMArg a;
    IMSetArg(a, id, 0);
    return if_SetSCValues(c->s, &a, 1) ? 1 : 0;
}

static void le_key(Ctx *c, int code, int ch, int mod)
{
    IMKeyListEvent ev;
    IMKeyEventStruct k;
    memset(&ev, 0, sizeof(ev));
    memset(&k, 0, sizeof(k));
    k.keyCode = code; k.keyChar = ch; k.modifier = mod;
    ev.type = IM_EventKeyList;
    ev.n_key = 1;
    ev.keylist = (IMKeyList)&k;
    if_SendEvent(c->s, (IMInputEvent *)&ev);
}

static void le_trigger(Ctx *c, int on)
{
    le_set(c, on ? SC_TRIGGER_ON_NOTIFY : SC_TRIGGER_OFF_NOTIFY);
    c->on = on;
    if (!on) {
        /* ATOK throws the composition away with the mode, but may leave a
         * message in the lookup; nothing of ATOK stays on screen when off */
        cands_close(c);
    }
}

static void ctx_destroy(Ctx *c)
{
    Relay *r = c->owner ? relay_of(c, 0) : NULL;
    Ctx *saved_ctx = cur_ctx;
    Result *saved_result = cur_result;
    cur_ctx = c; cur_result = NULL;
    /* closes the LE's desktop (and with it the user's dictionaries) when
     * this was the last session: that is `keeper', on the way out */
    if (c->s) if_DestroySC(c->s);
    cur_ctx = saved_ctx; cur_result = saved_result;
    if (aux_owner == c) aux_owner = NULL;
    if (r && c->relay_gen == r->gen) {
        relay_begin(&relay_out, RELAY_GONE, (uint32_t)c->id, 0);
        relay_put(r);
    }
    free(c->pend);
    ctx_clear(c);
}

/* ------------------------------------------------------------------ */
/* responses                                                            */

static void put_state(Buf *b, Ctx *c, Result *r)
{
    int i, converting = 0, start = 0, prev = -1;
    int shown = preedit_shown(c);

    buf_printf(b, "(consumed . %s)", r->consumed ? "#t" : "#f");
    buf_printf(b, " (mode . %s)", c->on ? "#t" : "#f");
    {
        /* ATOK's palette is up for this context: its own keys open its
         * windows through it (atok.scm) */
        Relay *rl = c->owner ? relay_of(c, 0) : NULL;
        if (rl && c->relay_gen == rl->gen) buf_puts(b, " (palette . #t)");
    }

    if (r->ncommit > 0) {
        buf_puts(b, " (commit");
        for (i = 0; i < r->ncommit; i++) {
            buf_putc(b, ' ');
            put_sstr16(b, r->commit[i].s, r->commit[i].len);
        }
        buf_putc(b, ')');
    }

    /* preedit, split into runs of equal decoration.  The cursor is its own
     * element because uim's string procedures count bytes, not characters;
     * while ATOK converts (any reverse-video run) there is no bare cursor. */
    buf_puts(b, " (preedit");
    for (i = 0; i < shown; i++)
        if (c->pefb[i] & 1) { converting = 1; break; }
    for (i = 0; i <= shown; i++) {
        int fb = i < shown ? c->pefb[i] : 0;
        int at_caret = !converting && i == c->caret && shown > 0;
        if (i == shown || (prev >= 0 && fb != prev) || at_caret) {
            if (i > start) {
                buf_printf(b, " (%d . ", prev < 0 ? 0 : prev);
                put_sstr16(b, c->pe + start, i - start);
                buf_putc(b, ')');
            }
            if (at_caret) buf_puts(b, " (-1 . \"\")");
            start = i;
        }
        prev = fb;
    }
    buf_printf(b, ") (caret . %d)", shown > 0 ? c->caret : 0);

    if (c->lookup_open && c->ncand > 0) {
        buf_printf(b, " (cand (cur . %d) (items", c->cand_cur);
        for (i = 0; i < c->ncand; i++) {
            buf_putc(b, ' ');
            put_sstr16(b, c->cand[i].s, c->cand[i].len);
        }
        buf_puts(b, ") (labels");
        for (i = 0; i < c->ncand; i++) {
            buf_putc(b, ' ');
            put_sstr16(b, c->label[i].s, c->label[i].len);
        }
        buf_puts(b, "))");
    } else if (c->native) {
        /* ATOK shows its own candidate window at the cursor */
        if (c->acand.shown) buf_puts(b, " (atokwin . #t)");
    } else if (c->acand.shown && c->acand.n > 0) {     /* ATOK's own window, read (atokwin.h) */
        buf_printf(b, " (cand (cur . %d) (items", c->acand.cur);
        for (i = 0; i < c->acand.n; i++) {
            buf_putc(b, ' ');
            put_sstr16(b, c->acand.s[i], c->acand.len[i]);
        }
        buf_puts(b, ") (labels");
        for (i = 0; i < c->acand.n; i++) {
            buf_puts(b, " \"");
            buf_puts(b, c->acand.label[i]);
            buf_putc(b, '"');
        }
        buf_putc(b, ')');
        if (atokwin_has_notes(&c->acand)) {     /* uim's annotations (0.4.5) */
            buf_puts(b, " (notes");
            for (i = 0; i < c->acand.n; i++) {
                AtokText t;
                atokwin_note(&c->acand, i, &t);
                buf_putc(b, ' ');
                put_sstr16(b, t.s, t.len);
                atokwin_text_clear(&t);
            }
            buf_putc(b, ')');
        }
        buf_puts(b, ")");
    }

    if (c->status_open && c->status.len > 0) {     /* an empty status text is none */
        const UTFCHAR *ss = c->status.s;
        buf_puts(b, " (status . ");
        put_sstr16(b, ss, c->status.len);
        buf_putc(b, ')');
        /* first character, for uim's one-letter indicator */
        if (c->status.len > 0) {
            int n = (c->status.len > 1 && ss[0] >= 0xD800 && ss[0] <= 0xDBFF
                     && ss[1] >= 0xDC00 && ss[1] <= 0xDFFF) ? 2 : 1;
            buf_puts(b, " (status-head . ");
            put_sstr16(b, ss, n);
            buf_putc(b, ')');
        }
    }
}

static void respond_state(Buf *b, Ctx *c, Result *r, int id_too)
{
    buf_putc(b, '(');
    if (id_too) buf_printf(b, "(id . %d) ", c->id);
    put_state(b, c, r);
    buf_puts(b, ")\n");
    /* what the application now knows (relay_flush) */
    c->app_on = c->on;
    c->app_status = status_hash(c);
}

/* ------------------------------------------------------------------ */
/* commands                                                             */

static Ctx *find_ctx(Client *cl, int id)
{
    int i;
    if (id <= 0) return NULL;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id == id && ctxs[i].owner == cl) return &ctxs[i];
    return NULL;
}

static void cmd_new(Client *cl, Buf *b)
{
    const char *why = "failure";
    Result r;
    Ctx *c = NULL;
    long t0 = now_ms();
    int i;

    if (!le_open(&why)) { put_error(b, why, 0, "failure"); return; }
    for (i = 0; i < MAX_CTX; i++)
        if (!ctxs[i].id) { c = &ctxs[i]; break; }
    if (!c) { put_error(b, "too many contexts", 0, "failure"); return; }

    memset(c, 0, sizeof(*c));
    result_init(&r);
    cur_result = &r;
    c->s = le_create_session(c);
    if (!c->s) {
        cur_ctx = NULL; cur_result = NULL;
        result_free(&r);
        ctx_clear(c);
        put_error(b, "cannot create an ATOK input context", 0, "failure");
        logmsg("if_CreateSC failed");
        return;
    }
    c->id = next_id++;
    c->owner = cl;
    c->relay_mode = -1;
    c->focused = 1;
    le_set(c, SC_REALIZE);
    if_SetSCFocus(c->s);
    cur_ctx = NULL; cur_result = NULL;
    if (c->s->desktop->session_count == 1)
        logmsg("desktop opened for %s (%ld ms)", user_name, now_ms() - t0);
    le_keep();

    r.consumed = 1;
    respond_state(b, c, &r, 1);
    result_free(&r);
}

/* Applications reset the input context all the time (GTK does on every
 * click), mostly with nothing being composed; leave the engine alone then.
 * Otherwise do what the IIIMF clients did: reset the LE, forget what the
 * context showed (status included, until the LE draws it again), and
 * switch the conversion mode off and on.  ATOK's ResetSC does not drop
 * the composition; switching the mode off does.  (Canna's ResetSC does,
 * and returns the text; like iiimd's clients we do not commit it.) */
static void do_reset(Ctx *c)
{
    if (preedit_shown(c) > 0 || c->lookup_shown || c->acand.shown) {
        int was_on = c->on;
        if_ResetSC(c->s);
        preedit_clear(c);
        c->status_open = 0;
        u16_free(&c->status);
        cands_close(c);
        c->on = 0;
        if (was_on) {
            le_trigger(c, 0);
            le_trigger(c, 1);
        }
    }
}

static void handle_line(Client *cl, char *line, Buf *b)
{
    char cmd[32] = "";
    int id = 0, code = 0, ch = 0, mod = 0;
    int n = sscanf(line, "%31s %d %d %d %d", cmd, &id, &code, &ch, &mod);
    Result r;
    Ctx *c;

    if (n < 1) return;          /* empty line: no response, as before */

    if (strcmp(cmd, "hello") == 0) {
        buf_printf(b, "((uim-atok-helper . #t) (version . \"" HELPER_VERSION "\") (sandbox . %s)"
                      " (engine . direct) (aux-relay . #t) (spot . #t))\n", sandbox_name(sandbox_level));
        return;
    }
    if (strcmp(cmd, "new") == 0) { cmd_new(cl, b); return; }
    if (strcmp(cmd, "display") == 0) {
        /* the helper's application is on this X display (a key made by
         * relay_display_key(): letters, digits, '.', '-', '_') */
        char key[48] = "";
        size_t k;
        if (sscanf(line, "%*s %47s", key) == 1) {
            for (k = 0; key[k]; k++)
                if (!((key[k] >= 'a' && key[k] <= 'z') || (key[k] >= 'A' && key[k] <= 'Z')
                      || (key[k] >= '0' && key[k] <= '9') || key[k] == '.' || key[k] == '-' || key[k] == '_'))
                    break;
            if (!key[k]) snprintf(cl->dkey, sizeof(cl->dkey), "%s", key);
        }
        buf_puts(b, "((ok . #t))\n");
        return;
    }

    c = find_ctx(cl, id);
    if (!c) { put_error(b, "invalid context id", id, "invalid-context"); return; }

    if (strcmp(cmd, "free") == 0) {
        ctx_destroy(c);
        buf_puts(b, "((ok . #t))\n");
        return;
    }

    /* where the text cursor is, first: ATOK may draw at it in this request.
     * A context changes to ATOK's own windows only while it shows none of
     * uim's candidates. */
    {
        int32_t sp[4];
        int which;
        if (atokwin_parse_spot(line, sp, &which)) {
            if (!c->spot_known || memcmp(sp, c->spot, sizeof(sp)) != 0) {
                memcpy(c->spot, sp, sizeof(sp));
                c->spot_known = 1;
                c->spot_gen = 0;
            }
            if (!c->native && !c->acand.shown && !(c->lookup_open && c->ncand > 0)) {
                c->native = which;
                if (aux_trace) logmsg("ctx=%d: ATOK's own windows", c->id);
            }
            relay_spot(c);
        }
    }

    result_init(&r);
    cur_ctx = c; cur_result = &r;
    /* what the character palette left: for nobody in particular
     * (aux_pending), or for this context (pend) */
    if (aux_pending_len
        && (strcmp(cmd, "key") == 0 || strcmp(cmd, "focus") == 0 || strcmp(cmd, "poll") == 0)) {
        if (now_ms() - aux_pending_at <= AUX_PENDING_MS && u16_set(&r.commit[r.ncommit], aux_pending, aux_pending_len))
            r.ncommit++;
        aux_pending_len = 0;
    }
    if (c->pendlen && (strcmp(cmd, "key") == 0 || strcmp(cmd, "focus") == 0 || strcmp(cmd, "poll") == 0)) {
        if (now_ms() - c->pend_at <= PEND_MS && r.ncommit < MAX_COMMIT && u16_set(&r.commit[r.ncommit], c->pend, c->pendlen))
            r.ncommit++;
        c->pendlen = 0;
    }
    if (strcmp(cmd, "key") == 0 && n == 5) {
        if (is_trigger_key(code, mod)) {
            le_trigger(c, !c->on);              /* what the IIIMF client did by itself */
        } else if (!c->on) {
            r.consumed = 0;                     /* as the IIIMF client: not forwarded */
        } else {
            le_key(c, code, ch, mod);
        }
    } else if (strcmp(cmd, "on") == 0 || strcmp(cmd, "off") == 0) {
        le_trigger(c, cmd[1] == 'n');
    } else if (strcmp(cmd, "focus") == 0) {
        /* the host first, as an IIIMF client tells its object first */
        relay_ctx(c, RELAY_FOCUS, c->on, NULL, 0, NULL);
        c->focused = 1;
        if_SetSCFocus(c->s);
    } else if (strcmp(cmd, "unfocus") == 0) {
        if (relay_of(c, 0)) relay_ctx(c, RELAY_UNFOCUS, 0, NULL, 0, NULL);
        c->focused = 0;
        c->refocus = 0;
        if_UnsetSCFocus(c->s);
    } else if (strcmp(cmd, "state") == 0 || strcmp(cmd, "spot") == 0) {
        ;                                       /* as it is, taking nothing (spot: above) */
    } else if (strcmp(cmd, "reset") == 0) {
        do_reset(c);
    } else if (strcmp(cmd, "poll") == 0) {
        ;                                       /* only what is pending */
    } else if (strcmp(cmd, "auxowner") == 0) {
        aux_owner = c;
    } else {
        cur_ctx = NULL; cur_result = NULL;
        put_error(b, "unknown request", 0, "failure");
        return;
    }
    atokwin_followup(c);
    cur_ctx = NULL; cur_result = NULL;
    respond_state(b, c, &r, 0);
    result_free(&r);
}


/* ------------------------------------------------------------------ */
/* what the palette host asks for                                       */

static Ctx *relay_target(const Relay *r, uint32_t id)
{
    int i;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && (uint32_t)ctxs[i].id == id && ctxs[i].owner
            && strcmp(ctxs[i].owner->dkey, r->key) == 0)
            return &ctxs[i];
    return NULL;
}

/* Runs STMT on C as a request of its application would be run; what C
 * commits meanwhile waits for the application (pend). */
#define RELAY_CALL(c, stmt) do { \
        Result r_; \
        int i_; \
        result_init(&r_); \
        cur_ctx = (c); cur_result = &r_; \
        stmt; \
        cur_ctx = NULL; cur_result = NULL; \
        for (i_ = 0; i_ < r_.ncommit; i_++) pend_add((c), r_.commit[i_].s, r_.commit[i_].len); \
        result_free(&r_); \
    } while (0)

static void relay_input(Relay *r, uint32_t op, uint32_t id, uint32_t arg, const unsigned char *body, size_t len)
{
    Ctx *c = relay_target(r, id);
    RelayRecord rec;
    IMAuxDrawCallbackStruct a;
    UTFCHAR **strs;
    char name[128];
    uint32_t i;

    if (!c || !c->s) return;
    if (op == RELAY_SETMODE) {
        /* the palette's ATOK button: what an IIIMF client did with a trigger notify */
        if ((arg != 0) != (c->on != 0)) RELAY_CALL(c, le_trigger(c, arg != 0));
        return;
    }
    if (op != RELAY_SET && op != RELAY_GET) return;
    if (!relay_parse_record(body, len, &rec)) {
        logmsg("palette host %s: a record that does not parse - dropped", r->key);
        return;
    }

    memset(&a, 0, sizeof(a));
    for (i = 0; i < rec.name_len && i < sizeof(name) - 1; i++) name[i] = rec.name[i] < 0x80 ? (char)rec.name[i] : '?';
    name[i] = '\0';
    a.aux_name = name;
    a.aux_index = (int)rec.index;
    a.count_integer_values = (int)rec.nint;
    a.integer_values = calloc(rec.nint + 1, sizeof(int));
    a.string_values = calloc(rec.nstr + 1, sizeof(IMText));
    strs = calloc(rec.nstr + 1, sizeof(*strs));
    if (!a.integer_values || !a.string_values || !strs) {
        free(a.integer_values); free(a.string_values); free(strs);
        relay_record_free(&rec);
        return;
    }
    for (i = 0; i < rec.nint; i++) a.integer_values[i] = (int)rec.ints[i];
    for (i = 0; a.string_values && i < rec.nstr; i++) {
        strs[i] = malloc(sizeof(UTFCHAR) * (rec.str_len[i] + 1));
        if (!strs[i]) break;
        memcpy(strs[i], rec.str[i], sizeof(UTFCHAR) * rec.str_len[i]);
        strs[i][rec.str_len[i]] = 0;
        a.string_values[i].encoding = UTF16_CODESET;
        a.string_values[i].char_length = rec.str_len[i];
        a.string_values[i].text.utf_chars = strs[i];
        a.count_string_values = (int)i + 1;
    }

    if (op == RELAY_SET) {
        IMAuxEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = IM_EventAuxSet;
        ev.aux = &a;
        if (aux_trace) aux_trace_draw("host setvalues", c->id, &a);
        RELAY_CALL(c, if_SendEvent(c->s, (IMInputEvent *)&ev));
        /* The first answer of the object to a context it has just been
         * introduced to makes ATOK draw the palette for that context, but
         * only part of it; all of it (on/off, the modes) comes when the
         * context gains the focus.  If it has the focus, it gains it again. */
        if (c->refocus && c->focused && c->s) {
            c->refocus = 0;
            if (aux_trace) logmsg("refocus ctx=%d for the palette", c->id);
            RELAY_CALL(c, if_UnsetSCFocus(c->s));
            RELAY_CALL(c, if_SetSCFocus(c->s));
        }
    } else {
        IMAuxGetEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = IM_EventAuxGet;
        ev.fromaux = &a;
        if (aux_trace) aux_trace_draw("host getvalues", c->id, &a);
        RELAY_CALL(c, if_SendEvent_AuxGet(c->s, (IMInputEvent *)&ev));
        if (r->fd >= 0) {
            relay_begin(&relay_out, RELAY_GETREPLY, (uint32_t)c->id, 0);
            relay_record(name, a.aux_index, ev.toaux ? ev.toaux : &a);
            relay_put(r);
        }
        c->s->If->m->iml_delete(c->s);
    }
    for (i = 0; i < rec.nstr; i++) free(strs[i]);
    free(strs);
    free(a.string_values);
    free(a.integer_values);
    relay_record_free(&rec);
}

/* What ATOK's object does with ATOK's candidate window, which is not
 * passed on to the host (observed; atokwin.h): when the window is shown,
 * it asks ATOK about it (0x81201002: the number of the question, -1), and
 * a moment (1.5 s) after a candidate becomes current it asks for the notes
 * on it (0x81001001: the number, 17, 0), which ATOK then draws (0x8C).  We
 * do both at once, inside the request that showed the candidate, so that
 * the notes come with its answer.  The answers are forgotten.  Runs within
 * ENG_CALL or RELAY_CALL. */
static void atokwin_send(Ctx *c, int get, const int *iv, int ni)
{
    static int question = 10000;
    IMAuxDrawCallbackStruct a;
    int ints[8];
    memset(&a, 0, sizeof(a));
    a.aux_name = c->cand_aux;
    a.aux_index = c->cand_aux_index;
    memcpy(ints, iv, sizeof(int) * (size_t)ni);
    ints[3] = question++;
    a.count_integer_values = ni;
    a.integer_values = ints;
    if (aux_trace) aux_trace_draw(get ? "ask" : "tell", c->id, &a);
    if (get) {
        IMAuxGetEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = IM_EventAuxGet;
        ev.fromaux = &a;
        if_SendEvent_AuxGet(c->s, (IMInputEvent *)&ev);
        c->s->If->m->iml_delete(c->s);
    } else {
        IMAuxEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = IM_EventAuxSet;
        ev.aux = &a;
        if_SendEvent(c->s, (IMInputEvent *)&ev);
    }
}

static void atokwin_followup(Ctx *c)
{
    static const int ask[5] = { 5, 0, (int)0x81201002u, 0, -1 };
    static const int notes[6] = { 6, 0, (int)0x81001001u, 0, 17, 0 };
    if (!c->id || !c->s || !c->cand_aux || !(c->cand_ask || c->cand_notes)) return;
    in_followup = 1;
    if (c->cand_ask) atokwin_send(c, 1, ask, 5);
    if (c->cand_notes && c->acand.shown) atokwin_send(c, 0, notes, 6);
    c->cand_ask = c->cand_notes = 0;
    in_followup = 0;
}

/* the same for what happened outside a request of the context */
static void atokwin_followup_all(void)
{
    int i;
    for (i = 0; i < MAX_CTX; i++) {
        Ctx *c = &ctxs[i];
        if (c->id && (c->cand_ask || c->cand_notes)) RELAY_CALL(c, atokwin_followup(c));
    }
}

/* Reads what the host of R sent and does it.  The connection may be
 * dropped on the way. */
static void relay_serve(Relay *r)
{
    for (;;) {
        uint32_t op, id, arg, size;
        int k = relay_read(r->fd, &r->in);
        if (k < 0) { relay_drop(r); return; }
        if (k == 0) return;
        relay_head(&r->in, &op, &id, &arg);
        memcpy(&size, r->in.p, 4);
        relay_input(r, op, id, arg, r->in.p + 16, (size_t)size - 12);
        if (r->fd < 0) return;
        relay_consume(&r->in);
    }
}

/* ------------------------------------------------------------------ */
/* contexts of IIIMP clients (iiimp.c)                                  */

void eng_log(const char *fmt, ...)
{
    char msg[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    logmsg("%s", msg);
}

int eng_trace(void) { return aux_trace; }

const char *eng_le_name(void)
{
    static char name[NAME_MAX + 1];
    const char *slash = strrchr(le_file, '/'), *base = slash ? slash + 1 : le_file;
    size_t n = strlen(base);
    if (n > 3 && strcmp(base + n - 3, ".so") == 0) n -= 3;
    if (n > NAME_MAX) n = NAME_MAX;
    memcpy(name, base, n);
    name[n] = '\0';
    return name;
}

EngCtx *eng_ctx_new(void *owner, int ic, const char **why)
{
    Result r;
    Ctx *c = NULL;
    int i;

    if (!le_open(why)) return NULL;
    for (i = 0; i < MAX_CTX; i++)
        if (!ctxs[i].id) { c = &ctxs[i]; break; }
    if (!c) { *why = "too many contexts"; return NULL; }
    memset(c, 0, sizeof(*c));
    c->iowner = owner;
    c->icid = ic;
    result_init(&r);
    cur_result = &r;
    c->s = le_create_session(c);
    if (c->s) {
        c->id = next_id++;
        le_set(c, SC_REALIZE);
    } else {
        *why = "cannot create an ATOK input context";
        ctx_clear(c);
        c = NULL;
    }
    cur_ctx = NULL; cur_result = NULL;
    result_free(&r);
    if (c) le_keep();
    return c;
}

void eng_ctx_free(EngCtx *c) { if (c && c->id) ctx_destroy(c); }

/* Runs FN for context C the way a helper's request is run; what the
 * engine would have a client show or commit is dropped. */
#define ENG_CALL(c, stmt) do { \
        Result r_; \
        result_init(&r_); \
        cur_ctx = (c); cur_result = &r_; \
        stmt; \
        cur_ctx = NULL; cur_result = NULL; \
        result_free(&r_); \
    } while (0)

void eng_ctx_key(EngCtx *c, int code, int ch, int mod)
{
    if (is_trigger_key(code, mod)) ENG_CALL(c, le_trigger(c, !c->on));
    else if (c->on) ENG_CALL(c, le_key(c, code, ch, mod));
}
void eng_ctx_trigger(EngCtx *c, int on) { ENG_CALL(c, le_trigger(c, on)); }
void eng_ctx_focus(EngCtx *c, int on) { ENG_CALL(c, if (on) if_SetSCFocus(c->s); else if_UnsetSCFocus(c->s)); }
void eng_ctx_reset(EngCtx *c) { ENG_CALL(c, do_reset(c)); }

void eng_ctx_aux_set(EngCtx *c, IMAuxDrawCallbackStruct *values)
{
    IMAuxEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = IM_EventAuxSet;
    ev.aux = values;
    if (aux_trace) aux_trace_draw("setvalues", c->id, values);
    ENG_CALL(c, if_SendEvent(c->s, (IMInputEvent *)&ev));
}

/* The engine answers in memory of the session; it is released by
 * eng_ctx_aux_get_done(), as iiimd does once the answer is sent. */
IMAuxDrawCallbackStruct *eng_ctx_aux_get(EngCtx *c, IMAuxDrawCallbackStruct *values)
{
    IMAuxGetEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = IM_EventAuxGet;
    ev.fromaux = values;
    if (aux_trace) aux_trace_draw("getvalues", c->id, values);
    ENG_CALL(c, if_SendEvent_AuxGet(c->s, (IMInputEvent *)&ev));
    if (aux_trace && ev.toaux) aux_trace_draw("getvalues-reply", c->id, ev.toaux);
    return ev.toaux;
}
void eng_ctx_aux_get_done(EngCtx *c) { c->s->If->m->iml_delete(c->s); }

/* ------------------------------------------------------------------ */
/* clients                                                              */

static void client_drop(Client *cl)
{
    int i;
    for (i = 0; i < MAX_CTX; i++)
        if (ctxs[i].id && ctxs[i].owner == cl) ctx_destroy(&ctxs[i]);
    close(cl->fd);
    cl->fd = -1;
    nclients--;
}

static int send_all(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;           /* including a full pipe for 5 s: a stuck client */
        }
        p += w; n -= (size_t)w;
    }
    return 1;
}

/* Reads what CL sent and answers every complete line.  0: drop the client. */
static int client_read(Client *cl)
{
    char in[MAX_LINE];
    ssize_t got = recv(cl->fd, in, sizeof(in), MSG_DONTWAIT);
    ssize_t i;

    if (got == 0) return 0;
    if (got < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;

    for (i = 0; i < got; i++) {
        char ch = in[i];
        Buf b = { NULL, 0, 0 };
        int ok = 1;

        if (ch != '\n') {
            if (cl->skipping) continue;
            if (cl->len < MAX_LINE - 1) cl->buf[cl->len++] = ch;
            else { cl->skipping = 1; cl->len = 0; }     /* over-long line: swallow it */
            continue;
        }
        if (cl->skipping) {
            cl->skipping = 0;
            put_error(&b, "request too long", 0, "failure");
        } else {
            cl->buf[cl->len] = '\0';
            cl->len = 0;
            if (strcmp(cl->buf, "quit") == 0) return 0;
            handle_line(cl, cl->buf, &b);
        }
        if (b.n > 0) ok = send_all(cl->fd, b.p, b.n);
        free(b.p);
        if (!ok) return 0;
    }
    return 1;
}

static void client_accept(int lfd)
{
    struct timeval tv = { 5, 0 };
    int fd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
    int i;

    if (fd < 0) return;
    if (!peer_is_me(fd)) { close(fd); logmsg("refused a connection from another user"); return; }
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd < 0) break;
    if (i == MAX_CLIENTS) { close(fd); logmsg("too many clients"); return; }
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    memset(&clients[i], 0, sizeof(clients[i]));
    clients[i].fd = fd;
    nclients++;
}

/* ------------------------------------------------------------------ */
/* main                                                                 */

static void on_signal(int sig) { (void)sig; stop_requested = 1; }

/* Does somebody answer on the socket SA? */
static int socket_served(const struct sockaddr_un *sa)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int ok;
    if (fd < 0) return 0;
    ok = connect(fd, (const struct sockaddr *)sa, sizeof(*sa)) == 0;
    close(fd);
    return ok;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: uim-atok-helper-direct --engine [options]\n"
        "  --data-dir DIR      ATOK's user data (default ~/.local/share/uim-atok)\n"
        "  --runtime-dir DIR   socket and log (default $XDG_RUNTIME_DIR/uim-atok)\n"
        "  --idle SECONDS      leave this long after the last client (default 30)\n"
        "  --no-sandbox        don't confine the engine with Landlock\n"
        "  --require-sandbox   don't load ATOK unless the sandbox is fully active\n"
        "  --trace-fop         log ATOK's file operations (paths only)\n"
        "  --trace-aux         log what ATOK and its own windows tell each other\n"
        "  --le FILE           load this language engine instead of ATOK's (testing)\n"
        "  --le-stderr         keep what the language engine prints to stderr in the log\n");
}

int engine_main(int argc, char **argv)
{
    const char *opt_data = NULL, *opt_rt = NULL, *why = "";     /* --status-fd: see report_start() */
    char datadir[PATH_MAX], rtdir[128], lockpath[PATH_MAX + 16], sockpath[160];
    struct sockaddr_un sa;
    struct sigaction act;
    struct passwd *pw;
    int use_sandbox = 1, idle_sec = 30;
    int lockfd, lfd, i, tries;
    long idle_since;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--engine") == 0) continue;
        else if (strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) opt_data = argv[++i];
        else if (strcmp(argv[i], "--runtime-dir") == 0 && i + 1 < argc) opt_rt = argv[++i];
        else if (strcmp(argv[i], "--idle") == 0 && i + 1 < argc) idle_sec = atoi(argv[++i]);
        else if (strcmp(argv[i], "--no-sandbox") == 0) use_sandbox = 0;
        else if (strcmp(argv[i], "--require-sandbox") == 0) sandbox_required = 1;
        else if (strcmp(argv[i], "--trace-fop") == 0) fop_trace = 1;
        else if (strcmp(argv[i], "--le-stderr") == 0) keep_le_stderr = 1;
        else if (strcmp(argv[i], "--trace-aux") == 0) aux_trace = 1;
        else if (strcmp(argv[i], "--status-fd") == 0 && i + 1 < argc) status_fd = atoi(argv[++i]);
        else if (strcmp(argv[i], "--le") == 0 && i + 1 < argc) { le_file = argv[++i]; le_given = 1; }
        else { usage(); return 2; }
    }
    if (idle_sec < 1) idle_sec = 1;

    log_init();
    umask(077);
    signal(SIGPIPE, SIG_IGN);
    memset(&act, 0, sizeof(act));
    act.sa_handler = on_signal;         /* no SA_RESTART: poll() must return */
    sigaction(SIGTERM, &act, NULL);
    sigaction(SIGINT, &act, NULL);
    sigaction(SIGHUP, &act, NULL);

    if (data_dir(opt_data, datadir, sizeof(datadir), &why) != 0
        || runtime_dir(opt_rt, 1, rtdir, sizeof(rtdir), &why) != 0)
        return start_failed("%s", why);
    if (make_dirs(datadir) != 0)
        return start_failed("cannot create %s: %s", datadir, strerror(errno));

    snprintf(sockpath, sizeof(sockpath), "%s/engine", rtdir);
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(sockpath) >= sizeof(sa.sun_path)) return start_failed("socket path too long: %s", sockpath);
    strcpy(sa.sun_path, sockpath);

    /* One engine per data directory.  Who holds the lock?
     *  - an engine serving our socket (several helpers started one at the
     *    same moment): fine, leave it to that one;
     *  - an engine that is just leaving: it keeps the lock while ATOK
     *    closes its files and is gone in a moment, so wait;
     *  - an engine of another login session with another runtime
     *    directory: nothing we can do. */
    snprintf(lockpath, sizeof(lockpath), "%s/engine.lock", datadir);
    lockfd = open(lockpath, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lockfd < 0) return start_failed("cannot open %s: %s", lockpath, strerror(errno));
    for (tries = 0; flock(lockfd, LOCK_EX | LOCK_NB) != 0; tries++) {
        if (socket_served(&sa)) {
            report_start("ok");
            return 0;
        }
        if (tries >= 30 || stop_requested)
            return start_failed("the ATOK user data in %s is in use by another engine"
                                " - another login session?", datadir);
        usleep(100 * 1000);
    }

    /* An engine with other user data may serve this runtime directory: its
     * clients would be cut off from it, and it would take our socket away
     * when it leaves. */
    if (socket_served(&sa))
        return start_failed("another engine, with other ATOK user data than %s, serves %s", datadir, sockpath);
    unlink(sockpath);                   /* we hold the lock: whatever is there is stale */
    lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (lfd < 0 || bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(lfd, 32) != 0)
        return start_failed("cannot listen on %s: %s", sockpath, strerror(errno));

    pw = getpwuid(getuid());
    snprintf(user_name, sizeof(user_name), "%s", pw && pw->pw_name ? pw->pw_name : "nobody");
    if (gethostname(host_name, sizeof(host_name) - 1) != 0) strcpy(host_name, "localhost");

    if (use_sandbox) {
        const char *writable[] = { datadir, rtdir, NULL };
        sandbox_level = sandbox_apply(writable);
    } else {
        sandbox_level = SB_OFF;
    }

    /* The LE composes its paths below LE_USERS/<user>/ and reaches them
     * only through the file operations we hand it: put them in DATADIR. */
    fop_map_from = LE_USERS;
    fop_map_to = datadir;
    snprintf(relay_dir, sizeof(relay_dir), "%s", rtdir);

    for (i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    for (i = 0; i < MAX_RELAY; i++) relays[i].fd = -1;
    /* Ids start at a different place in every engine, so that an id from
     * an engine that is gone cannot name a context of this one. */
    next_id = (int)((unsigned long)time(NULL) % 2000000UL) * 1000 + 1;

    logmsg("uim-atok engine " HELPER_VERSION " pid %d: socket %s, data %s, sandbox %s",
           (int)getpid(), sockpath, datadir, sandbox_name(sandbox_level));
    /* ATOK's own windows reach the engine here (iiimp.c); typing works without */
    if (!iiimp_listen(rtdir)) logmsg("cannot listen on %s/iiimp: %s", rtdir, strerror(errno));
    report_start("ok");

    idle_since = now_ms();
    while (!stop_requested) {
        struct pollfd pfd[MAX_CLIENTS + 1 + 32 + MAX_RELAY];
        Client *who[MAX_CLIENTS + 1];
        Relay *rwho[MAX_RELAY];
        int n = 0, ni, nr = 0, timeout = -1, r;

        pfd[n].fd = lfd; pfd[n].events = POLLIN; pfd[n].revents = 0; who[n] = NULL; n++;
        for (i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd < 0) continue;
            pfd[n].fd = clients[i].fd; pfd[n].events = POLLIN; pfd[n].revents = 0;
            who[n] = &clients[i]; n++;
        }
        ni = iiimp_poll_add(pfd + n, 32);
        for (i = 0; i < MAX_RELAY; i++) {
            if (relays[i].fd < 0 || !relays[i].key[0]) continue;
            pfd[n + ni + nr].fd = relays[i].fd; pfd[n + ni + nr].events = POLLIN; pfd[n + ni + nr].revents = 0;
            rwho[nr++] = &relays[i];
        }
        if (nclients == 0 && iiimp_nclients() == 0) {
            long left = idle_since + idle_sec * 1000L - now_ms();
            if (left <= 0) { logmsg("idle for %d s; leaving", idle_sec); break; }
            timeout = (int)left;
        }
        r = poll(pfd, n + ni + nr, timeout);
        if (r < 0) {
            if (errno == EINTR) continue;
            logmsg("poll: %s", strerror(errno));
            break;
        }
        for (i = 1; i < n; i++) {
            if (!pfd[i].revents) continue;
            if (!client_read(who[i])) {
                client_drop(who[i]);
                if (nclients == 0) idle_since = now_ms();
            }
        }
        if (pfd[0].revents & POLLIN) client_accept(lfd);
        if (ni > 0) {
            int before = iiimp_nclients();
            iiimp_poll_done(pfd + n, ni);
            if (before > 0 && iiimp_nclients() == 0 && nclients == 0) idle_since = now_ms();
        }
        for (i = 0; i < nr; i++)
            if (pfd[n + ni + i].revents && rwho[i]->fd == pfd[n + ni + i].fd) relay_serve(rwho[i]);
        atokwin_followup_all();
        relay_flush();
    }
    if (stop_requested) logmsg("signal; leaving");

    /* Stop taking clients first, then let ATOK close its files. */
    close(lfd);
    unlink(sockpath);
    iiimp_close();
    for (i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0) client_drop(&clients[i]);
    if (keeper.s) ctx_destroy(&keeper);
    if (If) if_CloseIF(If, True);
    logmsg("closed");
    return 0;           /* the lock goes with the process */
}
