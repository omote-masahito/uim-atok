/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * uim-atok-aux - opens ATOK X3's own windows (properties, word
 * registration, ...) without an IIIMF input client.
 *
 * In IIIMF a language engine does not draw windows.  It tells the client
 * "start/draw/done auxiliary object <name>", and the client loads a shared
 * object the engine ships (the X auxiliary object, for ATOK X3
 * /usr/lib/iiim/le/atokx3/atokx3aux.so) and hands it those calls; what the
 * object says back goes to the engine as "aux setvalues".  The IIIMF
 * clients that did this were the GTK+ 2 input module and the XIM server of
 * 2007.  uim has no such thing, so this program is a minimal one:
 *
 *   - it connects to the IIIMF server the ATOK engine runs in, as one more
 *     client with one input context;
 *   - it loads the auxiliary object and gives it the services of the
 *     interface in auxif.h, an X display among them;
 *   - it sends that context the ATOK key that opens the window asked for
 *     (ATOK's own key assignment: Ctrl+F12 properties, Ctrl+F7 word
 *     registration, ...) and passes on whatever engine and object have to
 *     tell each other, until the object's programs are done.
 *
 * Nothing typed in an application goes through this program.
 *
 * Palette mode ("palette"): ATOK's palette (its toolbar) shows and sets
 * the modes of the input context that has the focus, and ATOK draws it
 * with aux messages on that context, the application's.  So in this mode
 * the program also hosts the object for the contexts of the applications
 * on its X display: their helpers relay what ATOK says on them, and what
 * the object answers goes back the same way (../relay/auxrelay.h).  The
 * program then stays until no application has had a context for a while.
 *
 *   uim-atok-aux [options] property|regword|charpalette|menu|palette
 *     --server NODE[,SERVICE]  the IIIMF server (default: $IIIM_SERVER, else
 *                              the library's default, iiimd's unix socket)
 *     --allow-tcp              talk to an IIIMF server over TCP, too
 *     --runtime-dir DIR        palette: where the direct helper's engine looks
 *                              for us (default: $XDG_RUNTIME_DIR/uim-atok)
 *     --aux-object FILE        the auxiliary object (default: ATOK X3's)
 *     --im PREFIX              input method name prefix (default: atokx)
 *     --key CODE,MODIFIER      send this key instead (IIIMF key code)
 *     --wait SECONDS           give up when no window has appeared by then
 *     --linger SECONDS         how long to stay after the last window closed
 *     --delay MILLISECONDS     when to send the key at the latest, from connecting
 *     --idle SECONDS           palette: leave this long after the last context went
 *     --verbose                say what passes between engine and object
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <langinfo.h>
#include <locale.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <pwd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <iiimcf.h>

#include "auxif.h"
#include "auxrelay.h"
#include "atokwin.h"

#ifndef AUX_VERSION
#define AUX_VERSION "0.9.0"
#endif
#define ATOK_AUX_OBJECT "/usr/lib/iiim/le/atokx3/atokx3aux.so"

typedef unsigned short u16;

static int verbose;
static int no_replay;               /* UIM_ATOK_AUX_NO_REPLAY: for comparison (spot_moved) */
static void note(const char *fmt, ...)
{
    va_list ap;
    struct timeval tv;
    if (!verbose) return;
    gettimeofday(&tv, NULL);
    fprintf(stderr, "[%ld.%03ld] ", (long)(tv.tv_sec % 1000), (long)(tv.tv_usec / 1000));
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static void die(const char *fmt, ...)
{
    va_list ap;
    fputs("uim-atok-aux: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int u16len(const u16 *s)
{
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

/* for messages: the ASCII part of a UTF-16 string */
static const char *u16ascii(const u16 *s, int bytes)
{
    static char buf[4][160];
    static int turn;
    char *b = buf[turn++ & 3];
    int i, n = bytes / 2;
    for (i = 0; i < n && i < 159 && s && s[i]; i++) b[i] = s[i] >= 0x20 && s[i] < 0x7f ? (char)s[i] : '?';
    b[i] = '\0';
    return b;
}

/* ------------------------------------------------------------------ */
/* state                                                                */

static Display *dpy;
static Window client_win;           /* stands in for the application's window */
static IIIMCF_handle handle;
static IIIMCF_context context;
static int im_id, ic_id;

static aux_service_t service;
static aux_entry_t *entries;        /* the classes of the loaded object */
static int nentries;

/*
 * The input contexts the object serves: ours (on the IIIMF connection
 * above) and, in palette mode, those of the applications, which their
 * helpers relay (Source).  The object knows a context by the pair of
 * numbers im/ic, and by the aux_t it is handed; aux_t.ic is the Vic.
 */
typedef struct Source {
    int fd;                         /* -1: free slot */
    RelayBuf in;
    int im;                         /* the "im" the object knows its contexts by */
} Source;
#define MAX_SOURCES 64
static Source sources[MAX_SOURCES];

typedef struct Vic {
    Source *src;                    /* NULL: our own context */
    uint32_t ctx;                   /* the source's id of it */
    int im, ic;
    aux_t aux;
    int mode;                       /* conversion mode, as last heard */
    int focused;
    int spot_known;                 /* the text cursor of its application (RELAY_SPOT) */
    int32_t spot[4];                /* x, y, width, height on the screen */
    /* the latest "show" of each of ATOK's windows at the cursor (0x81, 0x88,
     * 0x8C) while it is up: given to the object again when the cursor
     * moves (spot_moved) */
    unsigned char *shown[3];
    size_t shown_len[3];
    struct Vic *next;
} Vic;
static Vic own;
static Vic *vics;                   /* the relayed ones */
static int nvics, next_vic_ic = 2;
static Vic *focus_vic;              /* the relayed context that has the focus, if any */

static int aux_drawn;               /* draws received so far on our own context */

static void pump(void);

/* ------------------------------------------------------------------ */
/* aux data: one malloc block that holds an aux_data_t and all it points to */

/*
 * What start(), draw(), done() and getvalues_reply() get as their "data",
 * what compose() makes and what aux_setvalue() takes is opaque to the
 * object: it turns it into an aux_data_t with decompose(), and frees what
 * compose() returned with free().  Ours is this header, followed (for
 * compose) by the copy it points to.
 */
typedef struct {
    unsigned magic;
    aux_data_t *pad;
} Composed;
#define COMPOSED_MAGIC 0x75614178u

#define ALIGN8(n) (((n) + 7u) & ~7u)

/* Copies PAD and everything it points to into one block, after HEAD bytes
 * the caller wants in front.  The copy's string_ptr is the block. */
static unsigned char *pad_block(const aux_data_t *src, size_t head, aux_data_t **out)
{
    size_t n, name_at, int_at, sl_at, str_at;
    unsigned char *p;
    aux_data_t *d;
    int i;

    n = ALIGN8(head);
    n += sizeof(aux_data_t);
    name_at = n = ALIGN8(n);
    n += (size_t)src->aux_name_length + 2;
    int_at = n = ALIGN8(n);
    n += sizeof(int) * (size_t)(src->integer_count > 0 ? src->integer_count : 0);
    sl_at = n = ALIGN8(n);
    n += sizeof(aux_string_t) * (size_t)(src->string_count > 0 ? src->string_count : 0);
    str_at = n = ALIGN8(n);
    for (i = 0; i < src->string_count; i++) n += ALIGN8((size_t)src->string_list[i].length + 2);

    p = calloc(1, n ? n : 1);
    if (!p) return NULL;
    d = (aux_data_t *)(p + ALIGN8(head));
    *d = *src;
    d->aux_name = p + name_at;
    if (src->aux_name && src->aux_name_length > 0) memcpy(d->aux_name, src->aux_name, (size_t)src->aux_name_length);
    if (src->integer_count > 0) {
        d->integer_list = (int *)(p + int_at);
        memcpy(d->integer_list, src->integer_list, sizeof(int) * (size_t)src->integer_count);
    } else {
        d->integer_count = 0;
        d->integer_list = NULL;
    }
    if (src->string_count > 0) {
        unsigned char *q = p + str_at;
        d->string_list = (aux_string_t *)(p + sl_at);
        for (i = 0; i < src->string_count; i++) {
            int len = src->string_list[i].length;
            d->string_list[i].length = len;
            d->string_list[i].ptr = q;
            if (len > 0 && src->string_list[i].ptr) memcpy(q, src->string_list[i].ptr, (size_t)len);
            q += ALIGN8((size_t)len + 2);
        }
    } else {
        d->string_count = 0;
        d->string_list = NULL;
    }
    d->string_ptr = p;
    *out = d;
    return p;
}

static unsigned char *svc_compose(const aux_data_t *pad, int *size)
{
    aux_data_t *d;
    unsigned char *p = pad ? pad_block(pad, sizeof(Composed), &d) : NULL;
    if (!p) return NULL;
    ((Composed *)p)->magic = COMPOSED_MAGIC;
    ((Composed *)p)->pad = d;
    if (size) *size = 0;            /* as the IIIMF clients: the size is never used */
    return p;
}

static int svc_compose_size(aux_data_type_t type, const unsigned char *p)
{
    (void)type; (void)p;
    return 0;
}

static aux_data_t *svc_decompose(aux_data_type_t type, const unsigned char *p)
{
    const Composed *c = (const Composed *)p;
    aux_data_t *d;
    if (!c || c->magic != COMPOSED_MAGIC || !c->pad) return NULL;
    if (!pad_block(c->pad, 0, &d)) return NULL;
    d->type = type;
    return d;
}

static void svc_decompose_free(aux_data_t *pad)
{
    if (pad && pad->string_ptr) free(pad->string_ptr);
}

/* ------------------------------------------------------------------ */
/* the object's classes                                                 */

/* name of entry E == NAME (NUL-terminated UTF-16)? */
static int entry_is(const aux_entry_t *e, const u16 *name)
{
    int n = e->dir.name.len / 2, i;
    for (i = 0; i < n; i++) {
        if (e->dir.name.ptr[i] != name[i]) return 0;
        if (!name[i]) return 1;
    }
    return name[n] == 0;
}

static void load_object(const char *file)
{
    void *h = dlopen(file, RTLD_LAZY);
    aux_info_t *info;
    aux_dir_t *dir = NULL;
    unsigned ver = 0;
    int i;

    if (!h) die("cannot load %s: %s", file, dlerror());
    info = dlsym(h, "aux_info");
    if (info && info->if_version >= AUX_IF_VERSION_2 && info->register_service) {
        info->register_service(AUX_IF_VERSION_2, &service);
        ver = info->if_version;
        dir = info->dir;
    }
    if (!dir) dir = dlsym(h, "aux_dir");
    if (!dir) die("%s is not an IIIMF X auxiliary object (no aux_info, no aux_dir)", file);
    for (nentries = 0; dir[nentries].name.len > 0; nentries++) ;
    entries = calloc((size_t)nentries + 1, sizeof(aux_entry_t));
    if (!entries) die("out of memory");
    for (i = 0; i < nentries; i++) {
        entries[i].dir = dir[i];
        entries[i].if_version = ver;
        note("object class %d: %s", i, u16ascii(dir[i].name.ptr, dir[i].name.len));
    }
    note("loaded %s: interface 0x%x, %d class(es)", file, ver, nentries);
}

/* Makes V's aux.im the class NAME, creating it on first use (as the
 * IIIMF clients do when the engine first mentions the class). */
static int select_class(Vic *v, const u16 *name)
{
    aux_im_data_t *im;
    int i;

    for (im = v->aux.im_list; im; im = im->next)
        if (entry_is(im->ae, name)) { v->aux.im = im; return 1; }
    for (i = 0; i < nentries; i++)
        if (entry_is(&entries[i], name)) break;
    if (i == nentries) {
        note("the object has no class %s", u16ascii(name, 2 * u16len(name)));
        return 0;
    }
    im = calloc(1, sizeof(*im));
    if (!im) return 0;
    im->im_id = v->im;
    im->ic_id = v->ic;
    im->ae = &entries[i];
    im->next = v->aux.im_list;
    v->aux.im_list = im;
    v->aux.im = im;
    if (!im->ae->created) {
        note("create %s", u16ascii(name, 2 * u16len(name)));
        if (!im->ae->dir.method->create(&v->aux)) {
            note("  create failed");
            return 0;
        }
        im->ae->created = 1;
    }
    /* the IIIMF clients tell every class of a context when it gains the
     * focus; our own context has it always */
    if ((!v->src || v->focused) && im->ae->if_version >= AUX_IF_VERSION_2 && im->ae->dir.method->set_icfocus) {
        note("set_icfocus %s (ic %d)", u16ascii(name, 2 * u16len(name)), v->ic);
        im->ae->dir.method->set_icfocus(&v->aux);
    }
    return 1;
}

/* Calls the focus method (set_icfocus/unset_icfocus) of every class of V */
static void vic_focus(Vic *v, int in)
{
    aux_im_data_t *im;
    for (im = v->aux.im_list; im; im = im->next) {
        Bool (*fn)(aux_t *) = in ? im->ae->dir.method->set_icfocus : im->ae->dir.method->unset_icfocus;
        if (im->ae->if_version < AUX_IF_VERSION_2 || !fn) continue;
        v->aux.im = im;
        fn(&v->aux);
    }
}

static void vic_init(Vic *v, Source *src, uint32_t ctx, int im, int ic)
{
    memset(v, 0, sizeof(*v));
    v->src = src;
    v->ctx = ctx;
    v->im = im;
    v->ic = ic;
    v->aux.ic = v;
    v->aux.service = &service;
}

/* the relayed context CTX of SRC; with CREATE, made when new */
static Vic *vic_get(Source *src, uint32_t ctx, int create)
{
    Vic *v;
    for (v = vics; v; v = v->next)
        if (v->src == src && v->ctx == ctx) return v;
    if (!create || !(v = malloc(sizeof(*v)))) return NULL;
    vic_init(v, src, ctx, src->im, next_vic_ic++);
    if (next_vic_ic > 0x7ff0) next_vic_ic = 2;
    v->next = vics;
    vics = v;
    nvics++;
    note("context %u of source %d: ic %d", (unsigned)ctx, src->im, v->ic);
    return v;
}

static void vic_free(Vic *v)
{
    Vic **pp;
    aux_im_data_t *im, *next;
    int i;
    for (im = v->aux.im_list; im; im = im->next)
        if (im->ae->if_version >= AUX_IF_VERSION_2 && im->ae->dir.method->destroy_ic) {
            v->aux.im = im;
            im->ae->dir.method->destroy_ic(&v->aux);
        }
    for (im = v->aux.im_list; im; im = next) { next = im->next; free(im); }
    for (i = 0; i < 3; i++) free(v->shown[i]);
    for (pp = &vics; *pp; pp = &(*pp)->next)
        if (*pp == v) { *pp = v->next; break; }
    if (focus_vic == v) focus_vic = NULL;
    nvics--;
    free(v);
}

/* the context an object's call is about.  The aux_t handed back is ours
 * as a rule; im-sdk's objects also make their own, a copy of ours, so the
 * class it points to (im) is the next thing to go by. */
static Vic *vic_of(aux_t *aux)
{
    Vic *v;
    if (aux) {
        if (aux->ic == &own) return &own;
        for (v = vics; v; v = v->next)
            if (aux->ic == v) return v;
        if (aux->im) {
            if (aux->im->im_id == own.im && aux->im->ic_id == own.ic) return &own;
            for (v = vics; v; v = v->next)
                if (aux->im->im_id == v->im && aux->im->ic_id == v->ic) return v;
        }
    }
    return focus_vic ? focus_vic : &own;
}

static Vic *vic_by_id(int im, int ic)
{
    Vic *v;
    if (im == own.im && ic == own.ic) return &own;
    for (v = vics; v; v = v->next)
        if (v->im == im && v->ic == ic) return v;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* engine -> object                                                     */

static void show_pad(const char *what, const aux_data_t *d)
{
    int i;
    struct timeval tv;
    if (!verbose) return;
    gettimeofday(&tv, NULL);
    fprintf(stderr, "[%ld.%03ld]   %s %s index=%d ints(%d)=[", (long)(tv.tv_sec % 1000), (long)(tv.tv_usec / 1000), what,
            u16ascii((const u16 *)d->aux_name, d->aux_name_length), d->aux_index, d->integer_count);
    for (i = 0; i < d->integer_count && i < 24; i++)
        fprintf(stderr, i == 2 ? "%s0x%08x" : "%s%d", i ? "," : "", d->integer_list[i]);
    fprintf(stderr, "%s] strs(%d)=[", d->integer_count > 24 ? ",..." : "", d->string_count);
    for (i = 0; i < d->string_count && i < 8; i++)
        fprintf(stderr, "%s<%d>", i ? "," : "", d->string_list[i].length);
    fputs("]\n", stderr);
}

enum { TO_START, TO_DRAW, TO_DONE, TO_GETREPLY };

/* What the engine says on context V: handed to the class it names.  NAME
 * and the strings are UTF-16 with a terminating 0. */
static void to_object(Vic *v, int what, const u16 *name, uint32_t index, int ni, const int *ints, int ns, const u16 **sv)
{
    static const char *const whats[] = { "start", "draw", "done", "getvalues-reply" };
    aux_data_t pad;
    aux_string_t *sl = NULL;
    Composed c;
    aux_method_t *m;
    int i;

    if (!name || !select_class(v, name)) return;

    memset(&pad, 0, sizeof(pad));
    pad.im = v->im;
    pad.ic = v->ic;
    pad.aux_index = (int)index;
    pad.aux_name = (unsigned char *)name;
    pad.aux_name_length = 2 * u16len(name);
    if (ni > 0) {
        pad.integer_count = ni;
        pad.integer_list = (int *)ints;
    }
    if (ns > 0) {
        sl = malloc(sizeof(aux_string_t) * (size_t)ns);
        if (!sl) return;
        for (i = 0; i < ns; i++) {
            sl[i].ptr = (unsigned char *)sv[i];
            sl[i].length = 2 * u16len(sv[i]);
        }
        pad.string_count = ns;
        pad.string_list = sl;
    }
    c.magic = COMPOSED_MAGIC;
    c.pad = &pad;
    m = v->aux.im->ae->dir.method;
    if (verbose && v->src) note("context ic %d:", v->ic);
    show_pad(whats[what], &pad);

    switch (what) {
    case TO_START: m->start(&v->aux, (const unsigned char *)&c, 0); break;
    case TO_DRAW:
        if (v == &own) aux_drawn++;
        m->draw(&v->aux, (const unsigned char *)&c, 0);
        break;
    case TO_DONE: m->done(&v->aux, (const unsigned char *)&c, 0); break;
    case TO_GETREPLY:
        if (v->aux.im->ae->if_version >= AUX_IF_VERSION_2 && m->getvalues_reply)
            m->getvalues_reply(&v->aux, (const unsigned char *)&c, 0);
        break;
    }
    free(sl);
}

/* an aux event of our own context */
static void own_event(IIIMCF_event_type type, IIIMCF_event ev)
{
    const u16 *name = NULL;
    IIIMP_card32 index = 0;
    const IIIMP_card32 *iv = NULL;
    const u16 **sv = NULL;
    int ni = 0, ns = 0, i, *il = NULL, what;

    switch (type) {
    case IIIMCF_EVENT_TYPE_AUX_START: what = TO_START; break;
    case IIIMCF_EVENT_TYPE_AUX_DRAW: what = TO_DRAW; break;
    case IIIMCF_EVENT_TYPE_AUX_DONE: what = TO_DONE; break;
    case IIIMCF_EVENT_TYPE_AUX_GETVALUES: what = TO_GETREPLY; break;
    default: return;
    }
    if (iiimcf_get_aux_event_value(ev, &name, &index, &ni, &iv, &ns, (const IIIMP_card16 ***)&sv) != IIIMF_STATUS_SUCCESS
        || !name)
        return;
    if (ni > 0) {
        il = malloc(sizeof(int) * (size_t)ni);
        if (!il) return;
        for (i = 0; i < ni; i++) il[i] = (int)iv[i];
    }
    to_object(&own, what, name, index, ni, il, ns, sv);
    free(il);
}

/*
 * Text committed on our context: the character palette's "confirm" (the
 * object hands the character to the engine, and the engine commits it on
 * the context the object belongs to, which is ours, not an
 * application's).  We have no text field; the text is left in
 * $XDG_RUNTIME_DIR/uim-atok/aux-commit (UTF-16, machine byte order), and
 * the iiimd helper of the application that next gains the focus commits it
 * there.  With the direct backend the engine keeps such text itself; it
 * tells us all the same, and --no-spool is for that case.
 * Either way the application is then told to ask its helper now
 * (notify_application()).
 */
#define SPOOL_SECONDS 60                /* as the helper's */
static int no_spool;
static void notify_uim(const char *variable);
#define notify_application() notify_uim("atok-aux-commit-signal")

static void spool_commit(void)
{
    IIIMCF_text t;
    const IIIMP_card16 *u = NULL;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char path[512];
    int len = 0, fd;

    if (iiimcf_get_committed_text(context, &t) != IIIMF_STATUS_SUCCESS
        || iiimcf_get_text_length(t, &len) != IIIMF_STATUS_SUCCESS || len <= 0
        || iiimcf_get_text_utf16string(t, &u) != IIIMF_STATUS_SUCCESS || !u)
        return;
    note("committed %d character(s)", len);
    if (no_spool) { notify_application(); return; }
    if (!rt || rt[0] != '/' || snprintf(path, sizeof(path), "%s/uim-atok/aux-commit", rt) >= (int)sizeof(path)) return;
    fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {               /* no helper has made the directory: nobody to take it */
        note("cannot open %s: %s", path, strerror(errno));
        return;
    }
    if (flock(fd, LOCK_EX) == 0) {
        struct stat st;
        /* what nobody took within a minute is not to come back with this */
        if (fstat(fd, &st) == 0 && st.st_size > 0 && time(NULL) - st.st_mtime > SPOOL_SECONDS && ftruncate(fd, 0) != 0)
            note("cannot empty %s: %s", path, strerror(errno));
        if (write(fd, u, (size_t)len * sizeof(*u)) < 0) note("cannot write %s: %s", path, strerror(errno));
        flock(fd, LOCK_UN);
    }
    close(fd);
    notify_application();
}

/*
 * Without this the text would wait for the application's next request to
 * its helper: the next key, or the focus coming back.  uim has a way to
 * reach its clients from another program, the one its toolbar and
 * preference tools use: a message to uim-helper-server, which hands it to
 * every uim client.  Most messages are acted on by the client that has the
 * focus only, and the application has not: ATOK's window has.
 * "prop_update_custom" (a variable has a new value) is acted on by all of
 * them; we set a variable of atok.scm with it, and atok.scm answers, in
 * the process the window was opened from, by asking its helper for what
 * is pending.  The text itself does not travel this way: if nobody acts on
 * the message, it is still there for the next request, and nothing is
 * entered twice.
 *
 * The message is written by hand (this is a 32-bit program, and libuim is
 * not installed for it): lines, ended by an empty one, on the socket
 * $XDG_RUNTIME_DIR/uim/socket/uim-helper (uim 1.9) or
 * ~/.uim.d/socket/uim-helper (uim 1.8, and 1.9 without XDG_RUNTIME_DIR).
 */
#define UIM_NOTIFY "prop_update_custom\n%s\n%u\n\n"

static int uim_helper_connect(const char *dir, const char *rest)
{
    struct sockaddr_un sa;
    struct ucred cred;
    socklen_t clen = sizeof(cred);
    int fd;

    if (!dir || dir[0] != '/') return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (snprintf(sa.sun_path, sizeof(sa.sun_path), "%s%s", dir, rest) >= (int)sizeof(sa.sun_path)) return -1;
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0
        || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) != 0 || cred.uid != getuid()) {
        close(fd);
        return -1;
    }
    note("uim helper server at %s", sa.sun_path);
    return fd;
}

/*
 * The variables of atok.scm set this way, each with a hook there:
 *   atok-aux-commit-signal  text is waiting for an application: the owner
 *                           of ATOK's window, or (palette) the context the
 *                           character palette's text was committed on
 *   atok-state-signal       the palette changed a mode of a context: its
 *                           application asks its helper how things are
 *   atok-palette-signal     this host is up: applications tell their helper
 *                           again that their context has the focus, which
 *                           brings the palette to it
 */
static void notify_uim(const char *variable)
{
    const struct passwd *pw;
    const char *home = getenv("HOME");
    int fd = uim_helper_connect(getenv("XDG_RUNTIME_DIR"), "/uim/socket/uim-helper");

    if (fd < 0) {
        if ((pw = getpwuid(getuid())) != NULL && pw->pw_dir) home = pw->pw_dir;
        fd = uim_helper_connect(home, "/.uim.d/socket/uim-helper");
    }
    if (fd < 0) {
        note("no uim helper server: %s not set", variable);
        return;
    }
    note("%s", variable);
    {
        static unsigned serial;
        char msg[160];
        int n = snprintf(msg, sizeof(msg), UIM_NOTIFY, variable, ++serial);
        if (send(fd, msg, (size_t)n, MSG_NOSIGNAL) < 0) note("uim helper server: %s", strerror(errno));
    }
    close(fd);
}

/* Takes what the server sent our context.  The IIIMF client library reads
 * from the server only while it forwards something, so this is called
 * after every forward. */
static int pumping;
static void pump(void)
{
    IIIMCF_event ev;

    if (!context || pumping) return;    /* the object called us back from inside to_object() */
    pumping = 1;
    while (iiimcf_get_next_event(context, &ev) == IIIMF_STATUS_SUCCESS) {
        IIIMCF_event_type type;
        if (iiimcf_get_event_type(ev, &type) != IIIMF_STATUS_SUCCESS) {
            iiimcf_ignore_event(ev);
            continue;
        }
        if (type == IIIMCF_EVENT_TYPE_KEYEVENT) {   /* the engine gave a key back */
            iiimcf_ignore_event(ev);
            continue;
        }
        iiimcf_dispatch_event(context, ev);
        if (type == IIIMCF_EVENT_TYPE_TRIGGER_NOTIFY) {
            int flag = 0;
            if (iiimcf_get_trigger_notify_flag(ev, &flag) == IIIMF_STATUS_SUCCESS) own.mode = flag;
        } else if (type == IIIMCF_EVENT_TYPE_UI_COMMIT) {
            spool_commit();
        } else if (type > IIIMCF_EVENT_TYPE_AUX && type <= IIIMCF_EVENT_TYPE_AUX_END) {
            own_event(type, ev);
        }
        iiimcf_ignore_event(ev);
    }
    pumping = 0;
}

static int forward(IIIMCF_event ev, const char *what)
{
    IIIMF_status st = iiimcf_forward_event(context, ev);
    if (st != IIIMF_STATUS_SUCCESS && st != IIIMF_STATUS_EVENT_NOT_FORWARDED) {
        note("forwarding %s failed (status %d)", what, (int)st);
        return 0;
    }
    pump();
    return 1;
}

/* ------------------------------------------------------------------ */
/* object -> engine, and the other services                             */

static RelayBuf relay_out;
static void source_drop(Source *src);

/* What the object tells the engine about one of the contexts: on our own
 * IIIMF connection, or to the helper of an application's. */
static void send_values(aux_t *aux, const unsigned char *p, int get)
{
    const Composed *c = (const Composed *)p;
    const aux_data_t *d;
    IIIMP_card32 *iv = NULL;
    const u16 **sv = NULL;
    u16 *name;
    IIIMCF_event ev;
    IIIMF_status st;
    Vic *v, *by_id;
    int i;

    if (!c || c->magic != COMPOSED_MAGIC || !c->pad) return;
    d = c->pad;                     /* a pad_block() copy: every string is followed by a NUL */
    v = vic_of(aux);
    by_id = vic_by_id(d->im, d->ic);
    if (by_id && by_id != v) {      /* has not been seen; the numbers in the data win */
        note("  the data says ic %d, the aux_t ic %d", d->ic, v->ic);
        v = by_id;
    }
    if (verbose && v->src) note("context ic %d:", v->ic);
    show_pad(get ? "getvalues" : "setvalues", d);
    name = (u16 *)d->aux_name;

    if (v->src) {
        if (v->src->fd < 0) return;
        relay_begin(&relay_out, get ? RELAY_GET : RELAY_SET, v->ctx, 0);
        relay_u32(&relay_out, (uint32_t)d->aux_index);
        relay_str(&relay_out, name, d->aux_name_length / 2);
        relay_u32(&relay_out, (uint32_t)(d->integer_count > 0 ? d->integer_count : 0));
        for (i = 0; i < d->integer_count; i++) relay_u32(&relay_out, (uint32_t)d->integer_list[i]);
        relay_u32(&relay_out, (uint32_t)(d->string_count > 0 ? d->string_count : 0));
        for (i = 0; i < d->string_count; i++)
            relay_str(&relay_out, (const uint16_t *)d->string_list[i].ptr, d->string_list[i].length / 2);
        if (!relay_end(&relay_out) || !relay_send(v->src->fd, &relay_out)) source_drop(v->src);
        return;
    }
    if (!context) return;
    if (d->integer_count > 0) {
        iv = malloc(sizeof(*iv) * (size_t)d->integer_count);
        if (!iv) return;
        for (i = 0; i < d->integer_count; i++) iv[i] = (IIIMP_card32)d->integer_list[i];
    }
    if (d->string_count > 0) {
        sv = malloc(sizeof(*sv) * (size_t)d->string_count);
        if (!sv) { free(iv); return; }
        for (i = 0; i < d->string_count; i++) sv[i] = (const u16 *)d->string_list[i].ptr;
    }
    if (get)
        st = iiimcf_create_aux_getvalues_event(name, (IIIMP_card32)d->aux_index, d->integer_count, iv,
                                               d->string_count, sv, &ev);
    else
        st = iiimcf_create_aux_setvalues_event(name, (IIIMP_card32)d->aux_index, d->integer_count, iv,
                                               d->string_count, sv, &ev);
    if (st == IIIMF_STATUS_SUCCESS) forward(ev, get ? "aux getvalues" : "aux setvalues");
    free(iv);
    free(sv);
}

/* Objects may call these with an aux_t of their own making (im-sdk's do,
 * as a workaround of theirs): see vic_of(). */
static void svc_aux_setvalue(aux_t *aux, const unsigned char *p, int len) { (void)len; send_values(aux, p, 0); }
static void svc_aux_getvalue(aux_t *aux, const unsigned char *p, int len) { (void)len; send_values(aux, p, 1); }
static int svc_im_id(aux_t *aux) { return aux && aux->im ? aux->im->im_id : vic_of(aux)->im; }
static int svc_ic_id(aux_t *aux) { return aux && aux->im ? aux->im->ic_id : vic_of(aux)->ic; }

static void svc_data_set(aux_t *aux, int id, void *data)
{
    aux_im_data_t *im;
    for (im = aux ? aux->im : NULL; im; im = im->next)
        if (im->im_id == id) im->data = data;
}

static void *svc_data_get(aux_t *aux, int id)
{
    aux_im_data_t *im;
    for (im = aux ? aux->im : NULL; im; im = im->next)
        if (im->im_id == id) return im->data;
    return NULL;
}

static Display *svc_display(aux_t *aux) { (void)aux; return dpy; }
static Window svc_window(aux_t *aux) { (void)aux; return client_win; }

/* The text cursor of the context, when its source told it (RELAY_SPOT):
 * the bottom left of the cursor, which IIIMF's GTK+ module reports and
 * ATOK puts its candidate window at (observed).  Our window is at 0,0, so
 * that point is also the one in the window.  Otherwise "unknown", as a
 * client without a preedit position answers. */
static XPoint *svc_point(aux_t *aux, XPoint *pt)
{
    Vic *v = vic_of(aux);
    if (v && v->spot_known) {
        long y = (long)v->spot[1] + v->spot[3];
        pt->x = (short)v->spot[0];
        pt->y = (short)(y > 32767 ? 32767 : y);
    } else {
        pt->x = -1;
        pt->y = -1;
    }
    return pt;
}
static int svc_screen_number(aux_t *aux) { (void)aux; return DefaultScreen(dpy); }
static int svc_point_screen(aux_t *aux, XPoint *pt) { svc_point(aux, pt); return DefaultScreen(dpy); }

/* UTF-16 (machine byte order) <-> the locale's encoding.  *to_left is
 * updated; the buffers' pointers are left as they were. */
static size_t convert(const char *to, const char *from, const char **in, size_t *inleft, char **out, size_t *outleft)
{
    iconv_t cd = iconv_open(to, from);
    char *ip = (char *)*in, *op = *out;
    size_t il = *inleft, r;
    if (cd == (iconv_t)-1) return (size_t)-1;
    r = iconv(cd, &ip, &il, &op, outleft);
    iconv_close(cd);
    return r;
}
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define UTF16_NATIVE "UTF-16LE"
#else
#define UTF16_NATIVE "UTF-16BE"
#endif
static size_t svc_utf16_mb(const char **in, size_t *inleft, char **out, size_t *outleft)
{
    return convert(nl_langinfo(CODESET), UTF16_NATIVE, in, inleft, out, outleft);
}
static size_t svc_mb_utf16(const char **in, size_t *inleft, char **out, size_t *outleft)
{
    return convert(UTF16_NATIVE, nl_langinfo(CODESET), in, inleft, out, outleft);
}

/* X event filters the object registers for its windows */
typedef struct Filter {
    Window win;
    int first, last;
    aux_filter_t fn;
    XPointer data;
    struct Filter *next;
} Filter;
static Filter *filters;

static void svc_register_X_filter(Display *d, Window w, int first, int last, aux_filter_t fn, XPointer data)
{
    Filter *f = calloc(1, sizeof(*f));
    (void)d;
    if (!f) return;
    f->win = w; f->first = first; f->last = last; f->fn = fn; f->data = data;
    f->next = filters;
    filters = f;
    note("filter on window 0x%lx, events %d..%d", (unsigned long)w, first, last);
}

static void svc_unregister_X_filter(Display *d, Window w, aux_filter_t fn, XPointer data)
{
    Filter **pp = &filters, *f;
    (void)d;
    while ((f = *pp)) {
        if (f->win == w && f->fn == fn && f->data == data) { *pp = f->next; free(f); }
        else pp = &f->next;
    }
}

static void dispatch_x(XEvent *ev)
{
    Filter *f, *next;
    for (f = filters; f; f = next) {
        next = f->next;             /* the filter may unregister itself */
        if (f->win == ev->xany.window && ev->type >= f->first && ev->type <= f->last) {
            if (f->fn(ev->xany.display, f->win, ev, f->data)) break;
            /* the list may have changed under us: start over would repeat
             * calls, so just stop if F is gone */
            { Filter *g; for (g = filters; g && g != next; g = g->next) ; if (next && !g) break; }
        }
    }
}

/*
 * "Is this client the XIM server of IIIMF (iiimx)?"  With iiimx every X
 * application reached its input method through that one process, and an
 * object could treat it as the one place that lives as long as the
 * desktop session.  With ATOK X3's object, create() failed when we said no
 * and worked when we said yes (observed; there was no iiimx).  We are the
 * only IIIMF client around, so we answer yes.
 */
static int as_server = 1;
static Bool svc_server(aux_t *aux) { (void)aux; return as_server ? True : False; }

static Bool svc_get_conversion_mode(aux_t *aux) { return vic_of(aux)->mode ? True : False; }

static void set_mode(int on)
{
    IIIMCF_event ev;
    if (!context || own.mode == !!on) return;
    if (iiimcf_create_trigger_notify_event(on ? 1 : 0, &ev) != IIIMF_STATUS_SUCCESS) return;
    own.mode = !!on;
    forward(ev, "trigger notify");
}

/* the palette's ATOK button: an IIIMF client switched the mode of the
 * context itself (a trigger notify); an application's helper does it */
static void svc_set_conversion_mode(aux_t *aux, int mode)
{
    Vic *v = vic_of(aux);
    note("object sets conversion mode %d (ic %d)", mode, v->ic);
    if (!v->src) { set_mode(mode == 1); return; }
    if (v->src->fd < 0) return;
    relay_begin(&relay_out, RELAY_SETMODE, v->ctx, mode == 1);
    if (!relay_end(&relay_out) || !relay_send(v->src->fd, &relay_out)) source_drop(v->src);
}

static aux_t *svc_aux_get_from_id(int im, int ic, unsigned short *name, int len)
{
    Vic *v = vic_by_id(im, ic);
    (void)len;
    if (!v || !name) return NULL;
    return select_class(v, name) ? &v->aux : NULL;
}

static void init_service(void)
{
    service.aux_setvalue = svc_aux_setvalue;
    service.im_id = svc_im_id;
    service.ic_id = svc_ic_id;
    service.data_set = svc_data_set;
    service.data_get = svc_data_get;
    service.display = svc_display;
    service.window = svc_window;
    service.point = svc_point;
    service.point_caret = svc_point;
    service.utf16_mb = svc_utf16_mb;
    service.mb_utf16 = svc_mb_utf16;
    service.compose = svc_compose;
    service.compose_size = svc_compose_size;
    service.decompose = svc_decompose;
    service.decompose_free = svc_decompose_free;
    service.register_X_filter = svc_register_X_filter;
    service.unregister_X_filter = svc_unregister_X_filter;
    service.server = svc_server;
    service.client_window = svc_window;
    service.focus_window = svc_window;
    service.screen_number = svc_screen_number;
    service.point_screen = svc_point_screen;
    service.point_caret_screen = svc_point_screen;
    service.get_conversion_mode = svc_get_conversion_mode;
    service.set_conversion_mode = svc_set_conversion_mode;
    service.aux_getvalue = svc_aux_getvalue;
    service.aux_get_from_id = svc_aux_get_from_id;
}

/* ------------------------------------------------------------------ */
/* the IIIMF server                                                     */

/*
 * The client library, when it cannot reach the unix socket it was given,
 * turns to localhost:9010 over TCP, where anybody may listen
 * (docs/security.md).  The helper is confined against that.  We cannot be:
 * ATOK's programs, which inherit it, start the web browser for their help.
 * So the connection is looked at, before anything but the handshake has
 * passed and before any of those programs runs.
 */
static int allow_tcp;
static int over_tcp(void)
{
    int fd;
    for (fd = 3; fd < 1024; fd++) {
        int domain = 0;
        socklen_t len = sizeof(domain);
        if (fd != ConnectionNumber(dpy)         /* ssh -X */
            && getsockopt(fd, SOL_SOCKET, SO_DOMAIN, &domain, &len) == 0
            && (domain == AF_INET || domain == AF_INET6))
            return 1;
    }
    return 0;
}

static void connect_server(const char *server, const char *im_prefix)
{
    IIIMCF_attr attr;
    IIIMCF_input_method *ims = NULL, im = NULL;
    IIIMCF_language *langs = NULL, ja = NULL;
    IIIMCF_event ev;
    int n = 0, i;

    if (server) {
        /* NODE[,SERVICE]; the programs the object starts read $IIIM_SERVER */
        char buf[512];
        snprintf(buf, sizeof(buf), "%s%s", server, strchr(server, ',') ? "" : ",");
        setenv("IIIM_SERVER", buf, 1);
    }
    iiimcf_initialize(IIIMCF_ATTR_NULL);
    if (iiimcf_create_attr(&attr) != IIIMF_STATUS_SUCCESS) die("out of memory");
    iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_CLIENT_TYPE, "uim-atok-aux");
    iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_CLIENT_X_DISPLAY_NAME, DisplayString(dpy));
    iiimcf_attr_put_string_value(attr, IIIMCF_ATTR_CLIENT_X_SERVER_VENDOR, ServerVendor(dpy));
    iiimcf_attr_put_integer_value(attr, IIIMCF_ATTR_DISABLE_AUTOMATIC_RESTORATION, 1);
    if (iiimcf_create_handle(attr, &handle) != IIIMF_STATUS_SUCCESS)
        die("cannot connect to the IIIMF server%s%s", server ? " " : "", server ? server : "");
    iiimcf_destroy_attr(attr);
    if (!allow_tcp && over_tcp())
        die("refused to talk to the IIIMF server over TCP - is iiimd (or the engine) running?");

    if (iiimcf_get_supported_input_methods(handle, &n, &ims) == IIIMF_STATUS_SUCCESS && ims) {
        for (i = 0; i < n; i++) {
            const u16 *id = NULL, *hrn = NULL, *dom = NULL;
            if (iiimcf_get_input_method_desc(ims[i], &id, &hrn, &dom) == IIIMF_STATUS_SUCCESS && id) {
                size_t k = 0;
                while (im_prefix[k] && id[k] == (u16)(unsigned char)im_prefix[k]) k++;
                if (!im_prefix[k]) im = ims[i];
            }
        }
    }
    if (!im) die("the IIIMF server has no input method named %s...", im_prefix);
    n = 0;
    if (iiimcf_get_supported_languages(handle, &n, &langs) == IIIMF_STATUS_SUCCESS && langs) {
        for (i = 0; i < n; i++) {
            const char *id = NULL;
            if (iiimcf_get_language_id(langs[i], &id) == IIIMF_STATUS_SUCCESS && id && strcmp(id, "ja") == 0)
                ja = langs[i];
        }
    }

    if (iiimcf_create_attr(&attr) != IIIMF_STATUS_SUCCESS) die("out of memory");
    if (ja) iiimcf_attr_put_ptr_value(attr, IIIMCF_ATTR_INPUT_LANGUAGE, ja);
    iiimcf_attr_put_ptr_value(attr, IIIMCF_ATTR_INPUT_METHOD, im);
    if (iiimcf_create_context(handle, attr, &context) != IIIMF_STATUS_SUCCESS)
        die("cannot create an input context");
    iiimcf_destroy_attr(attr);
    iiimcf_get_im_id(handle, &im_id);
    iiimcf_get_ic_id(context, &ic_id);
    vic_init(&own, NULL, 0, im_id, ic_id);
    note("connected: im %d, ic %d", im_id, ic_id);
    pump();
    if (iiimcf_create_seticfocus_event(&ev) == IIIMF_STATUS_SUCCESS) forward(ev, "set focus");
}

static void send_key(int code, int mod)
{
    IIIMCF_keyevent k;
    IIIMCF_event ev;
    memset(&k, 0, sizeof(k));
    k.keycode = code;
    k.modifier = mod;
    if (iiimcf_create_keyevent(&k, &ev) != IIIMF_STATUS_SUCCESS) return;
    note("key %d modifier %d", code, mod);
    forward(ev, "key");
}

/* ------------------------------------------------------------------ */
/* palette mode: the contexts of the applications                       */

static int palette;                 /* in palette mode */
static int listen_fd = -1;
static char listen_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
static int commit_pending, state_pending;   /* to tell uim, once a round */

/* Listens for the helpers of this display ($RUNTIME/uim-atok/aux-host-<display>). */
static const char *runtime_opt;         /* --runtime-dir */
static int relay_listen(void)
{
    char dir[128], key[48];
    struct sockaddr_un sa;
    struct stat st;
    int fd;

    if (listen_fd >= 0) return 1;
    if (!relay_display_key(DisplayString(dpy), key, sizeof(key)) || !relay_runtime_dir(dir, sizeof(dir))) return 0;
    if (runtime_opt && (size_t)snprintf(dir, sizeof(dir), "%s", runtime_opt) >= sizeof(dir)) return 0;
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) return 0;
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || (st.st_mode & 077)) {
        note("%s is not a private directory of ours", dir);
        return 0;
    }
    if (!relay_socket_path(dir, key, &sa)) return 0;
    unlink(sa.sun_path);            /* we own the display's selection: what is there is stale */
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 16) != 0) {
        note("cannot listen on %s: %s", sa.sun_path, strerror(errno));
        close(fd);
        return 0;
    }
    listen_fd = fd;
    snprintf(listen_path, sizeof(listen_path), "%s", sa.sun_path);
    note("palette: listening on %s", listen_path);
    return 1;
}

static void source_accept(void)
{
    struct ucred cred;
    socklen_t clen = sizeof(cred);
    struct timeval tv = { 2, 0 };
    int fd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC), i;
    if (fd < 0) return;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) != 0 || cred.uid != getuid()) { close(fd); return; }
    for (i = 0; i < MAX_SOURCES && sources[i].fd >= 0; i++) ;
    if (i == MAX_SOURCES) { close(fd); return; }
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    sources[i].fd = fd;
    sources[i].in.n = 0;
    note("source %d connected (pid %d)", sources[i].im, (int)cred.pid);
}

/* The helper has gone: so have its contexts.  Their classes are told in
 * source_reap(), not here: this may be called from inside the object. */
static void source_drop(Source *src)
{
    if (src->fd >= 0) {
        close(src->fd);
        note("source %d gone", src->im);
    }
    src->fd = -1;
    src->in.n = 0;
}

static void source_reap(void)
{
    Vic *v, *next;
    for (v = vics; v; v = next) {
        next = v->next;
        if (v->src->fd < 0) vic_free(v);
    }
}

static int replaying;            /* spot_moved() is giving the object a show again */

/* which slot of Vic.shown a draw is for, and whether it shows (1) or hides
 * (0) the window; -1: none of those */
static int shown_slot(const RelayRecord *rec, int *show)
{
    uint32_t op;
    unsigned fn;
    if (atokwin_kind((int)rec->nint, (const uint32_t *)rec->ints, (int)rec->nstr) != ATOKWIN_CAND) return -1;
    op = (uint32_t)rec->ints[2];
    fn = op & 0xfffu;
    if (fn != 1 && fn != 2) return -1;
    *show = fn == 1;
    switch (op >> 24) {
    case 0x81: return 0;
    case 0x88: return 1;
    case 0x8c: return 2;
    }
    return -1;
}

static void source_frame(Source *src, uint32_t op, uint32_t ctx, uint32_t arg, const unsigned char *body, size_t len);

/* V's text cursor moved while ATOK shows its windows at it: ATOK asks
 * where the cursor is whenever it draws (observed), so it is given the
 * shows again.  (ATOK drew them at the cursor that the application had
 * reported before the key; the application reports where the cursor went
 * only after it has seen the result.) */
static void spot_moved(Vic *v)
{
    int i;
    for (i = 0; i < 3; i++) {
        unsigned char *b = v->shown[i];
        if (!b) continue;
        v->shown[i] = NULL;             /* source_frame may free the Vic's slot */
        replaying = 1;
        source_frame(v->src, RELAY_DRAW, v->ctx, 0, b, v->shown_len[i]);
        replaying = 0;
        if (!v->shown[i]) v->shown[i] = b; else free(b);
    }
}

/* one frame from SRC */
static void source_frame(Source *src, uint32_t op, uint32_t ctx, uint32_t arg, const unsigned char *body, size_t len)
{
    RelayRecord rec;
    Vic *v;
    u16 *name = NULL, **sbuf = NULL;
    const u16 **sv = NULL;
    int *ints = NULL, what = -1;
    uint32_t i;

    switch (op) {
    case RELAY_START: what = TO_START; break;
    case RELAY_DRAW: what = TO_DRAW; break;
    case RELAY_DONE: what = TO_DONE; break;
    case RELAY_GETREPLY: what = TO_GETREPLY; break;
    case RELAY_FOCUS:
        if (!(v = vic_get(src, ctx, 1))) return;
        v->mode = (int)arg;
        v->focused = 1;
        focus_vic = v;
        vic_focus(v, 1);
        return;
    case RELAY_UNFOCUS:
        if (!(v = vic_get(src, ctx, 0))) return;
        v->focused = 0;
        if (focus_vic == v) focus_vic = NULL;
        vic_focus(v, 0);
        return;
    case RELAY_GONE:
        if ((v = vic_get(src, ctx, 0)) != NULL) vic_free(v);
        return;
    case RELAY_MODE:
        if ((v = vic_get(src, ctx, 0)) != NULL) v->mode = (int)arg;
        return;
    case RELAY_COMMIT: commit_pending = 1; return;
    case RELAY_STATE: state_pending = 1; return;
    case RELAY_SPOT: {
        int moved;
        if (len < 16 || !(v = vic_get(src, ctx, 1))) return;
        moved = v->spot_known && memcmp(v->spot, body, 16) != 0;
        memcpy(v->spot, body, 16);
        v->spot_known = 1;
        if (verbose)
            note("context %u of source %d: cursor %d,%d %dx%d", (unsigned)ctx, src->im,
                 (int)v->spot[0], (int)v->spot[1], (int)v->spot[2], (int)v->spot[3]);
        if (moved && v->focused && !no_replay) spot_moved(v);
        return; }
    default: return;                /* RELAY_HELLO, and what a later version may send */
    }
    if (!relay_parse_record(body, len, &rec)) {
        note("source %d: a record that does not parse (op %u) - dropped", src->im, (unsigned)op);
        return;
    }
    if (!(v = vic_get(src, ctx, 1))) { relay_record_free(&rec); return; }
    if (op == RELAY_DRAW && !replaying) {
        int show, k = shown_slot(&rec, &show);
        if (k >= 0) {
            free(v->shown[k]);
            v->shown[k] = NULL;
            if (k == 0 && !show) {
                /* the homonym usage goes with the candidate window, and
                 * ATOK does not say so (observed) */
                free(v->shown[1]);
                v->shown[1] = NULL;
            }
            if (show && (v->shown[k] = malloc(len)) != NULL) {
                memcpy(v->shown[k], body, len);
                v->shown_len[k] = len;
            }
        }
    }
    name = calloc(rec.name_len + 1, sizeof(u16));
    ints = calloc(rec.nint + 1, sizeof(int));
    sbuf = calloc(rec.nstr + 1, sizeof(*sbuf));
    sv = calloc(rec.nstr + 1, sizeof(*sv));
    if (name && ints && sbuf && sv) {
        memcpy(name, rec.name, sizeof(u16) * rec.name_len);
        memcpy(ints, rec.ints, sizeof(int) * rec.nint);
        for (i = 0; i < rec.nstr; i++) {
            if (!(sbuf[i] = calloc(rec.str_len[i] + 1, sizeof(u16)))) break;
            memcpy(sbuf[i], rec.str[i], sizeof(u16) * rec.str_len[i]);
            sv[i] = sbuf[i];
        }
        if (i == rec.nstr) to_object(v, what, name, rec.index, (int)rec.nint, ints, (int)rec.nstr, sv);
    }
    for (i = 0; sbuf && i < rec.nstr; i++) free(sbuf[i]);
    free(sbuf);
    free(sv);
    free(name);
    free(ints);
    relay_record_free(&rec);
}

static void source_serve(Source *src)
{
    for (;;) {
        uint32_t op, ctx, arg, size;
        int k = relay_read(src->fd, &src->in);
        if (k < 0) { source_drop(src); return; }
        if (k == 0) return;
        relay_head(&src->in, &op, &ctx, &arg);
        memcpy(&size, src->in.p, 4);
        source_frame(src, op, ctx, arg, src->in.p + 16, (size_t)size - 12);
        if (src->fd < 0) return;
        relay_consume(&src->in);
    }
}

/* Is the program that draws ATOK's palette up?  (it names its windows
 * after its class, BasicAux; the palette itself is mapped only once ATOK
 * draws a context's modes on it) */
static int palette_program_up(Window w, int depth)
{
    static const char want[] = "jp.co.justsystem.atokx3.BasicAux";
    Window root, parent, *kids = NULL;
    unsigned n = 0, i;
    int up = 0;
    if (!XQueryTree(dpy, w, &root, &parent, &kids, &n)) return 0;
    for (i = 0; i < n && !up; i++) {
        XClassHint ch;
        if (XGetClassHint(dpy, kids[i], &ch)) {
            up = ch.res_name && strcmp(ch.res_name, want) == 0;
            if (ch.res_name) XFree(ch.res_name);
            if (ch.res_class) XFree(ch.res_class);
        }
        if (!up && depth > 1) up = palette_program_up(kids[i], depth - 1);
    }
    if (kids) XFree(kids);
    return up;
}

/* ------------------------------------------------------------------ */
/* the windows of the object's programs                                 */

/*
 * The engine does not tell us when a window it asked for has been closed
 * (ATOK's programs keep running, with their windows unmapped).  So we look
 * ourselves: the programs name themselves after their class
 * (WM_CLASS = "jp.co.justsystem.atokx3.PropertyAux"), and a dialog is an
 * ordinary window, while the palette is an override-redirect one.
 */
static int class_window(Window w)
{
    XClassHint ch;
    int i, hit = 0;
    if (!XGetClassHint(dpy, w, &ch)) return 0;
    for (i = 0; i < nentries && !hit && ch.res_name; i++) {
        const aux_name_t *n = &entries[i].dir.name;
        int len = n->len / 2, k;
        for (k = 0; k < len && ch.res_name[k] && (u16)(unsigned char)ch.res_name[k] == n->ptr[k]; k++) ;
        hit = k == len && !ch.res_name[k];
    }
    if (ch.res_name) XFree(ch.res_name);
    if (ch.res_class) XFree(ch.res_class);
    return hit;
}

/* Is a dialog of the object's programs on screen?  Looks DEPTH levels
 * below W: window managers put client windows into frames. */
static int dialog_shown(Window w, int depth)
{
    Window root, parent, *kids = NULL;
    unsigned n = 0, i;
    int shown = 0;
    if (!XQueryTree(dpy, w, &root, &parent, &kids, &n)) return 0;
    for (i = 0; i < n && !shown; i++) {
        XWindowAttributes a;
        if (!XGetWindowAttributes(dpy, kids[i], &a) || a.map_state != IsViewable) continue;
        if (!a.override_redirect && class_window(kids[i])) shown = 1;
        else if (depth > 1) shown = dialog_shown(kids[i], depth - 1);
    }
    if (kids) XFree(kids);
    return shown;
}

/* ------------------------------------------------------------------ */
/* one of us per display                                                */

/*
 * The object's daemon serves the whole X display and is found by the next
 * object that looks for it; when we leave we stop it (below).  A second
 * uim-atok-aux would lose its windows when the first one left, so there is
 * one per display: it owns the selection _UIM_ATOK_AUX, and a later one
 * hands it its key in a client message and leaves.  A later one in palette
 * mode turns the first one into the palette host.
 */
static Atom instance_atom;
#define HAND_PALETTE 1

static int hand_over(int code, int mod, int flags)
{
    Window owner = XGetSelectionOwner(dpy, instance_atom);
    XEvent ev;
    if (owner == None) return 0;
    memset(&ev, 0, sizeof(ev));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = owner;
    ev.xclient.message_type = instance_atom;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = code;
    ev.xclient.data.l[1] = mod;
    ev.xclient.data.l[2] = flags;
    XSendEvent(dpy, owner, False, NoEventMask, &ev);
    XSync(dpy, False);
    return 1;
}

static volatile sig_atomic_t stop;
static void on_signal(int sig) { (void)sig; stop = 1; }

static int on_x_error(Display *d, XErrorEvent *e)
{
    /* windows of programs that have left; nothing to do about it */
    (void)d;
    note("X error %d on request %d (ignored)", e->error_code, e->request_code);
    return 0;
}

static const struct { const char *name; int code, mod; const char *what; } commands[] = {
    /* ATOK's default keys (ATOK style); IIIMF key codes, 2 = Ctrl */
    { "property",    123, 2, "ATOK properties (Ctrl+F12)" },
    { "regword",     118, 2, "word registration (Ctrl+F7)" },
    { "charpalette", 122, 2, "character palette (Ctrl+F11)" },
    { "menu",        121, 2, "ATOK menu (Ctrl+F10)" },
    { "palette",       0, 0, "ATOK's palette for the applications on this display (stays)" },
};

static void usage(void)
{
    size_t i;
    fprintf(stderr,
        "usage: uim-atok-aux [options] COMMAND\n"
        "  --server NODE[,SERVICE]  the IIIMF server (default: $IIIM_SERVER, else iiimd's socket)\n"
        "  --allow-tcp              talk to an IIIMF server over TCP, too\n"
        "  --runtime-dir DIR        palette: the direct helper's --runtime-dir\n"
        "  --aux-object FILE        the X auxiliary object (default: " ATOK_AUX_OBJECT ")\n"
        "  --im PREFIX              input method name prefix (default: atokx)\n"
        "  --key CODE,MODIFIER      the key to send instead of the command's\n"
        "  --wait SECONDS           give up when no window has appeared by then (default 30)\n"
        "  --linger SECONDS         leave this long after the last window was closed (default 2)\n"
        "  --delay MILLISECONDS     send the key this long after connecting at the latest (default 3000)\n"
        "  --no-spool               the server keeps committed text for the application itself\n"
        "  --idle SECONDS           palette: leave this long after the last context went (default 60)\n"
        "  --verbose                say what passes between engine and object\n"
        "commands:\n");
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
        fprintf(stderr, "  %-12s %s\n", commands[i].name, commands[i].what);
}

/* We are started from an application (atok.scm, through uim-atok-tool)
 * and stay as long as ATOK's window does, as do auxd and the Aux programs
 * started from here: none of them is to hold the application's
 * descriptors.  One of those is the pipe to the application's helper,
 * which would not see the application go while we held the other end. */
static void close_inherited_fds(void)
{
    long max, fd;
#ifdef SYS_close_range
    if (syscall(SYS_close_range, 3U, ~0U, 0U) == 0) return;
#endif
    max = sysconf(_SC_OPEN_MAX);
    if (max < 0 || max > 65536) max = 65536;
    for (fd = 3; fd < max; fd++) close((int)fd);
}

int main(int argc, char **argv)
{
    const char *server = NULL, *object = ATOK_AUX_OBJECT, *im_prefix = "atokx", *cmd = NULL;
    int code = -1, mod = 0, linger = 2, delay_ms = 3000, wait_sec = 30, idle_sec = 60, i;
    int seen = 0;                   /* a dialog has been on screen */
    int status = 0;
    int ready_told = 0;             /* palette: applications have been told we are up */
    long key_at, poll_at, gone_since = 0, sent_at = 0, palette_since = 0, empty_since = 0, up_since = 0;
    struct sigaction act;
    size_t k;

    no_replay = getenv("UIM_ATOK_AUX_NO_REPLAY") != NULL;

    close_inherited_fds();
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--server") && i + 1 < argc) server = argv[++i];
        else if (!strcmp(argv[i], "--allow-tcp")) allow_tcp = 1;
        else if (!strcmp(argv[i], "--runtime-dir") && i + 1 < argc) runtime_opt = argv[++i];
        else if (!strcmp(argv[i], "--aux-object") && i + 1 < argc) object = argv[++i];
        else if (!strcmp(argv[i], "--im") && i + 1 < argc) im_prefix = argv[++i];
        else if (!strcmp(argv[i], "--key") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d,%d", &code, &mod) < 1) { usage(); return 2; }
        }
        else if (!strcmp(argv[i], "--linger") && i + 1 < argc) linger = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--wait") && i + 1 < argc) wait_sec = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--delay") && i + 1 < argc) delay_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--idle") && i + 1 < argc) idle_sec = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--verbose")) verbose = 1;
        else if (!strcmp(argv[i], "--no-spool")) no_spool = 1;
        else if (!strcmp(argv[i], "--as-client")) as_server = 0;   /* testing */
        else if (!strcmp(argv[i], "--version")) { puts("uim-atok-aux " AUX_VERSION); return 0; }
        else if (argv[i][0] == '-') { usage(); return 2; }
        else cmd = argv[i];
    }
    if (!cmd) { usage(); return 2; }
    for (k = 0; k < sizeof(commands) / sizeof(commands[0]); k++)
        if (!strcmp(cmd, commands[k].name)) break;
    if (k == sizeof(commands) / sizeof(commands[0])) { usage(); return 2; }
    if (code < 0) { code = commands[k].code; mod = commands[k].mod; }
    if (code == 0) {                /* "palette": nothing is asked for; stay */
        wait_sec = 0;
        palette = 1;
    }
    if (idle_sec < 1) idle_sec = 1;
    for (i = 0; i < MAX_SOURCES; i++) {
        sources[i].fd = -1;
        sources[i].im = 0x100 + i;
    }

    setlocale(LC_ALL, "");
    memset(&act, 0, sizeof(act));
    act.sa_handler = on_signal;
    sigaction(SIGTERM, &act, NULL);
    sigaction(SIGINT, &act, NULL);
    sigaction(SIGHUP, &act, NULL);
    signal(SIGPIPE, SIG_IGN);

    dpy = XOpenDisplay(NULL);
    if (!dpy)
        die("cannot open the X display%s", getenv("DISPLAY") ? "" :
            " ($DISPLAY is not set; ATOK's windows are X11 programs and need an X server, Xwayland included)");
    XSetErrorHandler(on_x_error);
    {
        /* The window that stands in for the application's.  It has to be
         * mapped: with an unmapped one, the character palette's "confirm"
         * went no further than ATOK's daemon, which had just asked the X
         * server for this window's attributes and geometry (observed).
         * An input-only window is mapped without anything to see. */
        XSetWindowAttributes wa;
        wa.override_redirect = True;
        client_win = XCreateWindow(dpy, DefaultRootWindow(dpy), 0, 0, 1, 1, 0, 0, InputOnly, CopyFromParent,
                                   CWOverrideRedirect, &wa);
        XMapWindow(dpy, client_win);
    }
    instance_atom = XInternAtom(dpy, "_UIM_ATOK_AUX", False);
    if (hand_over(code, mod, palette ? HAND_PALETTE : 0)) {
        note("another uim-atok-aux serves this display; %s handed over", palette ? "the palette" : "key");
        XCloseDisplay(dpy);
        return 0;
    }
    XSetSelectionOwner(dpy, instance_atom, client_win, CurrentTime);
    XSync(dpy, False);
    if (XGetSelectionOwner(dpy, instance_atom) != client_win) {     /* lost a race */
        hand_over(code, mod, palette ? HAND_PALETTE : 0);
        XCloseDisplay(dpy);
        return 0;
    }
    /* What the object starts stays in our process group (ATOK's daemon and
     * its programs do); that is how we find them when we leave. */
    setpgid(0, 0);

    init_service();
    load_object(object);            /* first: the engine starts a class as soon as the context exists */
    connect_server(server, im_prefix);
    if (palette) {
        if (!relay_listen()) die("cannot listen for the applications' helpers");
        palette_since = empty_since = now_ms();
    }

    /* ATOK takes its keys only while the conversion mode is on.  The
     * palette shows our context until an application's has the focus:
     * as an IIIMF client's own, it stays off then. */
    if (code > 0) set_mode(1);
    key_at = now_ms() + delay_ms;
    poll_at = now_ms() + 300;
    aux_drawn = 0;

    while (!stop) {
        int shown;
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage && ev.xclient.window == client_win
                && ev.xclient.message_type == instance_atom) {      /* from a later uim-atok-aux */
                if ((ev.xclient.data.l[2] & HAND_PALETTE) && !palette && relay_listen()) {
                    note("now the palette host");
                    palette = 1;
                    palette_since = empty_since = now_ms();
                }
                if (ev.xclient.data.l[0] > 0) {
                    set_mode(1);
                    send_key((int)ev.xclient.data.l[0], (int)ev.xclient.data.l[1]);
                    sent_at = now_ms();
                    gone_since = 0;
                }
                continue;
            }
            if (ev.type == SelectionClear && ev.xselectionclear.selection == instance_atom) {
                stop = 1;
                continue;
            }
            dispatch_x(&ev);
        }
        /* When to send the key: the object's programs are started in the
         * background when the context is made, and a key sent before they
         * are up opens nothing.  The engine draws on an auxiliary object
         * once they have reported to it; the client library reads from the
         * server only while it forwards something, so ask by setting the
         * focus again.  DELAY_MS is how long to wait for that at most. */
        if (code > 0 && !aux_drawn && now_ms() < key_at && now_ms() >= poll_at) {
            IIIMCF_event fev;
            if (iiimcf_create_seticfocus_event(&fev) == IIIMF_STATUS_SUCCESS) forward(fev, "set focus");
            poll_at = now_ms() + 300;
        }
        if (code > 0 && (aux_drawn || now_ms() >= key_at)) {
            send_key(code, mod);
            code = 0;
            sent_at = now_ms();
        }
        pump();
        XFlush(dpy);
        while (waitpid(-1, NULL, WNOHANG) > 0) ;       /* what the object forked */
        source_reap();

        if (palette) {
            /* Applications whose context had the focus before we were up
             * are to tell their helper again, once the palette's program
             * is up (or after 10 s at the latest): ATOK then draws the
             * palette for that context. */
            if (!ready_told && !up_since && palette_program_up(DefaultRootWindow(dpy), 2)) up_since = now_ms();
            if (!ready_told && ((up_since && now_ms() - up_since > 500) || now_ms() - palette_since > 10000)) {
                notify_uim("atok-palette-signal");
                ready_told = 1;
            }
            if (commit_pending) notify_uim("atok-aux-commit-signal");
            if (state_pending) notify_uim("atok-state-signal");
            commit_pending = state_pending = 0;
            /* Leave when no application has had a context here for a while. */
            if (nvics > 0) empty_since = 0;
            else if (!empty_since) empty_since = now_ms();
            else if (now_ms() - empty_since > idle_sec * 1000L) {
                note("no context for %d s; leaving", idle_sec);
                break;
            }
        } else {
            /* Leave when the windows asked for have come and gone; or when
             * none came (the engine did not take the key, or the object's
             * programs could not start). */
            shown = dialog_shown(DefaultRootWindow(dpy), 3);
            if (shown) { seen = 1; gone_since = 0; }
            else if (seen && !gone_since) gone_since = now_ms();
            if (seen && gone_since && now_ms() - gone_since > linger * 1000L) {
                note("the windows are closed; leaving");
                break;
            }
            if (!seen && sent_at && wait_sec > 0 && now_ms() - sent_at > wait_sec * 1000L) {
                fprintf(stderr, "uim-atok-aux: no window appeared within %d s\n", wait_sec);
                status = 3;
                break;
            }
        }
        {
            struct pollfd pfds[2 + MAX_SOURCES];
            Source *who[2 + MAX_SOURCES];
            int np = 0, j;
            pfds[np].fd = ConnectionNumber(dpy); pfds[np].events = POLLIN; pfds[np].revents = 0; who[np++] = NULL;
            if (listen_fd >= 0) { pfds[np].fd = listen_fd; pfds[np].events = POLLIN; pfds[np].revents = 0; who[np++] = NULL; }
            for (j = 0; j < MAX_SOURCES; j++) {
                if (sources[j].fd < 0) continue;
                pfds[np].fd = sources[j].fd; pfds[np].events = POLLIN; pfds[np].revents = 0; who[np++] = &sources[j];
            }
            if (poll(pfds, (nfds_t)np, 250) < 0) {
                if (errno != EINTR) break;
                continue;
            }
            for (j = 1; j < np; j++) {
                if (!pfds[j].revents) continue;
                if (!who[j]) source_accept();
                else if (who[j]->fd == pfds[j].fd) source_serve(who[j]);
            }
        }
    }

    {
        aux_im_data_t *im;
        for (im = own.aux.im_list; im; im = im->next)
            if (im->ae->if_version >= AUX_IF_VERSION_2 && im->ae->dir.method->destroy_ic) {
                own.aux.im = im;
                im->ae->dir.method->destroy_ic(&own.aux);
            }
    }
    while (vics) vic_free(vics);
    for (i = 0; i < MAX_SOURCES; i++) source_drop(&sources[i]);
    if (listen_fd >= 0) {
        close(listen_fd);
        unlink(listen_path);
    }
    XSync(dpy, False);
    if (context) iiimcf_destroy_context(context);
    context = NULL;
    if (handle) iiimcf_destroy_handle(handle);
    iiimcf_finalize();
    XCloseDisplay(dpy);

    /* Stop the programs the object started: left alone they stay for the
     * rest of the X session, the palette on screen with nobody behind it. */
    signal(SIGTERM, SIG_IGN);
    kill(0, SIGTERM);
    return status;
}
