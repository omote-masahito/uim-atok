/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * uim-atok-gtkfix.so - preloaded (LD_PRELOAD) into ATOK X3's own windows
 * on GTK+ 2.15 and later; uim-atok-tool puts it there (atok-gtk-fix).
 *
 * As observed: ATOK's GTK+ extension (/opt/atokx3/lib/client/jsgtkext.so)
 * has a box, GtkJHVBox (a child of GtkBox), that stacks its children either
 * vertically or horizontally (ATOK's palette can be either).  It takes the
 * classes of GtkVBox and GtkHBox with gtk_type_class() when it is set up,
 * and lays itself out with theirs, it seems.  Up to GTK+ 2.14 those were the
 * vertical and the horizontal layout.  Since 2.15 ("Add orientation API to
 * GtkBox", GNOME bug 553573) both are GtkBox's, which goes by the
 * orientation of the instance; GtkVBox's and GtkHBox's inits set it, and
 * GtkJHVBox's instances keep the default, horizontal.  So ATOK's notes and
 * homonym usage windows put their rows side by side, a few pixels wide
 * each, and its palette does not turn vertical.  JustSystems' update for
 * GTK+ 2.16 (atokx3gtk216.tar.gz, 2009) replaces jsgtkext.so with one that
 * sets the orientation itself (observed: it calls
 * gtk_orientable_set_orientation, with either value).
 *
 * This gives jsgtkext.so, when it asks gtk_type_class() for GtkVBox or
 * GtkHBox, a copy of that class whose size_request and size_allocate first
 * set the instance's orientation to that of the class (vertical for
 * GtkVBox, horizontal for GtkHBox), and then do what the class does: what
 * those functions meant up to GTK+ 2.14.  ATOK's files are not changed.
 * Nothing changes with GTK+ before 2.15 (no gtk_orientable_set_orientation),
 * for other callers of gtk_type_class(), or when a check below fails.
 * UIM_ATOK_GTKFIX_ORIENTATION=0 turns this part off (JustSystems' update is
 * there and does it).
 *
 * The other part is for screens with a high resolution.  As observed: the
 * program of the notes and homonym usage windows, BasicAux, makes them 400
 * pixels wide and as high as the text but at most 440 pixels, whatever the
 * size of the text is.  The text grows with the resolution of the fonts
 * (Xft.dpi; 192 with xwayland-native-scaling on a scaled GNOME), the window
 * does not.  So the two numbers are multiplied by the resolution / 96 here,
 * and the window is kept on the screen.  Nothing changes up to 96 dpi.
 * The pictures that the palette and the buttons are made of are enlarged too.
 *
 * "Next page" of the notes window overwrote memory with GTK+ 2.24: see
 * gtk_signal_emit_by_name().
 *
 * The rest is about messages only.  GNOME (the XSETTINGS property
 * Gtk/Modules, or GTK_MODULES) names modules for every GTK+ program to load:
 * canberra-gtk-module, and gail and atk-bridge for accessibility.  GTK+ 2 for
 * i386 may not have them (Debian 13 has no canberra-gtk-module for GTK+ 2),
 * and then writes "Failed to load module" to the application's terminal.
 * The names of modules that are not installed are taken out here.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* GLib's and GTK+ 2's types and the ABI as far as they are needed (i386) */
typedef unsigned long GType;
typedef void (*SizeFunc)(void *widget, void *arg);
typedef struct { GType type; const char *type_name; unsigned class_size, instance_size; } GTypeQuery;
#define OFF_SIZE_REQUEST 124        /* offsetof (GtkWidgetClass, size_request) on i386 */
#define OFF_SIZE_ALLOCATE 128       /* offsetof (GtkWidgetClass, size_allocate) */
#define GTK_ORIENTATION_HORIZONTAL 0
#define GTK_ORIENTATION_VERTICAL 1

static void (*set_orientation)(void *, int);
static int (*get_orientation)(void *);
static GType (*orientable_type)(void);
static void *(*instance_cast)(void *, GType);

/* only when it differs: setting it queues a resize, even to the same value */
static void orient(void *widget, int o)
{
    void *orientable = instance_cast(widget, orientable_type());
    if (get_orientation(orientable) != o) set_orientation(orientable, o);
}

/* the real functions, of GtkVBox's class [0] and GtkHBox's [1] */
static SizeFunc real_req[2], real_alloc[2];
static void *copies[2];

static void v_req(void *w, void *r) { orient(w, GTK_ORIENTATION_VERTICAL); real_req[0](w, r); }
static void v_alloc(void *w, void *a) { orient(w, GTK_ORIENTATION_VERTICAL); real_alloc[0](w, a); }
static void h_req(void *w, void *r) { orient(w, GTK_ORIENTATION_HORIZONTAL); real_req[1](w, r); }
static void h_alloc(void *w, void *a) { orient(w, GTK_ORIENTATION_HORIZONTAL); real_alloc[1](w, a); }

/* does ADDR belong to the file NAME? */
static int from_file(void *addr, const char *name)
{
    Dl_info di;
    const char *slash;
    if (!dladdr(addr, &di) || !di.dli_fname) return 0;
    slash = strrchr(di.dli_fname, '/');
    return strcmp(slash ? slash + 1 : di.dli_fname, name) == 0;
}

/* KLASS of TYPE, or its copy with the orientation set first; I: 0 GtkVBox, 1 GtkHBox */
static void *copy_of(void *klass, GType type, int i)
{
    static void (*query)(GType, GTypeQuery *);
    GTypeQuery q;
    void **fns;
    if (copies[i]) return copies[i];
    if (!query) query = (void (*)(GType, GTypeQuery *))dlsym(RTLD_DEFAULT, "g_type_query");
    if (!query) return klass;
    memset(&q, 0, sizeof(q));
    query(type, &q);
    if (q.class_size < OFF_SIZE_ALLOCATE + sizeof(void *)) return klass;
    copies[i] = malloc(q.class_size);
    if (!copies[i]) return klass;
    memcpy(copies[i], klass, q.class_size);
    fns = (void **)((char *)copies[i] + OFF_SIZE_REQUEST);
    real_req[i] = (SizeFunc)fns[0];
    real_alloc[i] = (SizeFunc)fns[1];
    if (!real_req[i] || !real_alloc[i]) { free(copies[i]); copies[i] = NULL; return klass; }
    fns[0] = (void *)(i == 0 ? v_req : h_req);
    fns[1] = (void *)(i == 0 ? v_alloc : h_alloc);
    return copies[i];
}

void *gtk_type_class(GType type)
{
    static void *(*real)(GType);
    static GType (*vbox_type)(void), (*hbox_type)(void);
    static int looked;
    void *klass;

    if (!real) real = (void *(*)(GType))dlsym(RTLD_NEXT, "gtk_type_class");
    klass = real ? real(type) : NULL;
    if (!looked) {
        const char *e = getenv("UIM_ATOK_GTKFIX_ORIENTATION");
        looked = 1;
        if (e && strcmp(e, "0") == 0) return klass;  /* set_orientation stays NULL */
        set_orientation = (void (*)(void *, int))dlsym(RTLD_DEFAULT, "gtk_orientable_set_orientation");
        get_orientation = (int (*)(void *))dlsym(RTLD_DEFAULT, "gtk_orientable_get_orientation");
        orientable_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_orientable_get_type");
        instance_cast = (void *(*)(void *, GType))dlsym(RTLD_DEFAULT, "g_type_check_instance_cast");
        vbox_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_vbox_get_type");
        hbox_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_hbox_get_type");
    }
    if (!klass || !set_orientation || !get_orientation || !orientable_type || !instance_cast || !vbox_type || !hbox_type
        || !from_file(__builtin_return_address(0), "jsgtkext.so"))
        return klass;
    if (type == vbox_type()) return copy_of(klass, type, 0);
    if (type == hbox_type()) return copy_of(klass, type, 1);
    return klass;
}

/* ---- the size of the notes and homonym usage windows ---- */

#define NOTE_WIDTH 400              /* what BasicAux asks for */
#define NOTE_MAX_HEIGHT 440
#ifndef NOTE_ROOM
#define NOTE_ROOM 1.4               /* the fonts of today have taller lines */
#endif
#define BASICAUX "jp.co.justsystem.atokx3.BasicAux"  /* its argv[0], as dladdr() tells it */

static void (*real_resize)(void *, int, int);
static void (*real_move)(void *, int, int);

/* a notes window: where ATOK wants it, and its size here */
static struct note {
    void *win;                      /* NULL once it is destroyed, or for a free slot */
    int x, y, moved, w, h;
    int *text;                      /* the GtkDrawingArea of the text, NULL once it is destroyed */
    int text_h;                     /* and the height ATOK gives it */
    int chars, chars_h;             /* homonym usage: its length, and the window's height for it */
    unsigned timer;
} notes[4];

/* fields of GtkWidget, in ints (i386) */
#define FLAGS 3
#define VISIBLE (1 << 8)
#define ALLOC_H 12
#define PARENT 14
static struct { void *win; int x; } cand;   /* the last other window moved: the candidates */

static struct note *note_of(void *win, int add)
{
    void (*weak)(void *, void **) = (void (*)(void *, void **))dlsym(RTLD_DEFAULT, "g_object_add_weak_pointer");
    void (*unweak)(void *, void **) = (void (*)(void *, void **))dlsym(RTLD_DEFAULT, "g_object_remove_weak_pointer");
    int (*source_remove)(unsigned) = (int (*)(unsigned))dlsym(RTLD_DEFAULT, "g_source_remove");
    struct note *n = NULL;
    unsigned i;
    for (i = 0; i < sizeof(notes) / sizeof(notes[0]); i++) {
        if (notes[i].win == win) return &notes[i];
        if (!n && !notes[i].win) n = &notes[i];
    }
    if (!add || !n || !weak || !unweak || !source_remove) return NULL;
    /* what the window before in this slot has left */
    if (n->timer) source_remove(n->timer);
    if (n->text) unweak(n->text, (void **)&n->text);
    memset(n, 0, sizeof(*n));
    n->win = win;
    weak(win, &n->win);
    return n;
}

/* the screen and its fonts' resolution / 96, at least 1; 0 if unknown */
static double screen_scale(void *win, int *width, int *height)
{
    void *(*get_screen)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "gtk_window_get_screen");
    double (*resolution)(void *) = (double (*)(void *))dlsym(RTLD_DEFAULT, "gdk_screen_get_resolution");
    int (*get_width)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "gdk_screen_get_width");
    int (*get_height)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "gdk_screen_get_height");
    void *screen;
    double s;
    if (!get_screen || !resolution || !get_width || !get_height || !(screen = get_screen(win))) return 0;
    *width = get_width(screen);
    *height = get_height(screen);
    s = resolution(screen) / 96;
    return s < 1 ? 1 : s > 4 ? 4 : s;
}

/* ATOK puts the window beside the candidates, on the left if NOTE_WIDTH does
 * not fit on the right, and as low as it fits.  The same with the real size. */
static void place(struct note *n)
{
    int sw, sh, x = n->x, y = n->y;
    if (!n->moved || !screen_scale(n->win, &sw, &sh)) return;
    if (cand.win && x + NOTE_WIDTH <= cand.x)
        x = x + NOTE_WIDTH - n->w;
    else if (x + n->w > sw && cand.win && cand.x - n->w >= 0)
        x = cand.x - n->w;
    if (x + n->w > sw) x = sw - n->w;
    if (y + n->h > sh) y = sh - n->h;
    real_move(n->win, x < 0 ? 0 : x, y < 0 ? 0 : y);
}

/* Is WIDGET shown in WIN?  The window has a page for the notes and one for
 * the homonym usage, and shows one of them. */
static int shown_in(int *widget, void *win)
{
    for (; widget; widget = (int *)widget[PARENT]) {
        if (widget == win) return 1;
        if (!(widget[FLAGS] & VISIBLE)) return 0;
    }
    return 0;
}

/* the GtkTextView of the homonym usage, if that is what WIN shows */
struct search { void *win, *found; };
static void look_for_usage(void *widget, void *data)
{
    static GType (*view_type)(void), (*container_type)(void);
    static int (*is_a)(void *, GType);
    static void (*forall)(void *, void (*)(void *, void *), void *);
    struct search *s = data;
    if (!view_type) {
        view_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_text_view_get_type");
        container_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_container_get_type");
        is_a = (int (*)(void *, GType))dlsym(RTLD_DEFAULT, "g_type_check_instance_is_a");
        forall = (void (*)(void *, void (*)(void *, void *), void *))dlsym(RTLD_DEFAULT, "gtk_container_forall");
    }
    if (s->found || !view_type || !container_type || !is_a || !forall) return;
    if (widget != s->win && !(((int *)widget)[FLAGS] & VISIBLE)) return;
    if (is_a(widget, view_type())) s->found = widget;
    else if (is_a(widget, container_type())) forall(widget, look_for_usage, s);
}

/* the length of the text of VIEW, and the height that it takes */
static int usage_text(void *view, int *height)
{
    void *(*get_buffer)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "gtk_text_view_get_buffer");
    int (*char_count)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "gtk_text_buffer_get_char_count");
    void (*end_iter)(void *, void *) = (void (*)(void *, void *))dlsym(RTLD_DEFAULT, "gtk_text_buffer_get_end_iter");
    void (*yrange)(void *, void *, int *, int *) =
        (void (*)(void *, void *, int *, int *))dlsym(RTLD_DEFAULT, "gtk_text_view_get_line_yrange");
    void *iter[32];                 /* GtkTextIter is 14 of them */
    void *buffer;
    int y = 0, h = 0;
    if (!get_buffer || !char_count || !end_iter || !yrange || !(buffer = get_buffer(view))) return 0;
    end_iter(buffer, iter);
    yrange(view, iter, &y, &h);
    *height = y + h;
    return char_count(buffer);
}

/* ATOK asks for the most height when the text did not fit the window as it
 * was, and does not always look again.  What is too much is cut off here. */
static int shrink(void *data)
{
    struct note *n = data;
    struct search s = { n->win, NULL };
    int h = n->h, chars, text, sw, sh;
    double scale;

    n->timer = 0;
    if (!n->win) return 0;
    if (((int *)n->win)[ALLOC_H] != n->h || (scale = screen_scale(n->win, &sw, &sh)) <= 1) return 0;
    if (n->text && shown_in(n->text, n->win)) {
        int *port = (int *)n->text[PARENT];     /* GtkJViewport, with a frame of 2 pixels */
        if (n->text_h > 0 && port[ALLOC_H] - 4 > n->text_h) h -= port[ALLOC_H] - 4 - n->text_h;
    } else {
        look_for_usage(n->win, &s);
        if (s.found && (chars = usage_text(s.found, &text)) > 0 && text > 0) {
            if (((int *)s.found)[ALLOC_H] > text) h -= ((int *)s.found)[ALLOC_H] - text;
            if (h > (int)(NOTE_MAX_HEIGHT * scale)) h = (int)(NOTE_MAX_HEIGHT * scale);
            n->chars = chars;
            n->chars_h = h;
        }
    }
    if (h > 0 && h < n->h) {
        n->h = h;
        real_resize(n->win, n->w, n->h);
        place(n);
    }
    return 0;
}

void gtk_window_resize(void *win, int width, int height)
{
    struct note *n;
    double s;
    int sw, sh, max;

    if (!real_resize) real_resize = (void (*)(void *, int, int))dlsym(RTLD_NEXT, "gtk_window_resize");
    if (!real_move) real_move = (void (*)(void *, int, int))dlsym(RTLD_NEXT, "gtk_window_move");
    if (!real_resize) return;
    if (width != NOTE_WIDTH || !real_move
        || !from_file(__builtin_return_address(0), BASICAUX)
        || (s = screen_scale(win, &sw, &sh)) <= 1 || !(n = note_of(win, 1))) {
        real_resize(win, width, height);
        return;
    }
    n->w = (int)(width * s);
    /* NOTE_MAX_HEIGHT when the text does not fit the window as it is, else
     * the height of the text, which has grown already (it is more than
     * NOTE_MAX_HEIGHT once the window is) */
    max = (int)(NOTE_MAX_HEIGHT * s * NOTE_ROOM);
    n->h = height == NOTE_MAX_HEIGHT || height > max ? max : height;
    if (height == NOTE_MAX_HEIGHT && !(n->text && shown_in(n->text, win))) {
        /* homonym usage: the height found for the same text, if there is one */
        struct search f = { win, NULL };
        int text;
        look_for_usage(win, &f);
        if (f.found) {
            n->h = (int)(NOTE_MAX_HEIGHT * s);
            if (n->chars > 0 && usage_text(f.found, &text) == n->chars && n->chars_h < n->h) n->h = n->chars_h;
        }
    }
    if (n->w > sw) n->w = sw;
    if (n->h > sh) n->h = sh;
    real_resize(win, n->w, n->h);
    place(n);
    if (!n->timer) {
        unsigned (*add)(unsigned, int (*)(void *), void *) =
            (unsigned (*)(unsigned, int (*)(void *), void *))dlsym(RTLD_DEFAULT, "g_timeout_add");
        if (add) n->timer = add(100, shrink, n);
    }
}

/* the height of the text of a notes window, as BasicAux sets it */
static void note_text(void *widget, int height)
{
    void *(*get_toplevel)(void *) = (void *(*)(void *))dlsym(RTLD_DEFAULT, "gtk_widget_get_toplevel");
    void (*weak)(void *, void **) = (void (*)(void *, void **))dlsym(RTLD_DEFAULT, "g_object_add_weak_pointer");
    void (*unweak)(void *, void **) = (void (*)(void *, void **))dlsym(RTLD_DEFAULT, "g_object_remove_weak_pointer");
    struct note *n = get_toplevel && weak && unweak ? note_of(get_toplevel(widget), 0) : NULL;
    if (!n) return;
    if (n->text != widget) {
        if (n->text) unweak(n->text, (void **)&n->text);
        n->text = widget;
        weak(widget, (void **)&n->text);
    }
    n->text_h = height;
}

void gtk_window_move(void *win, int x, int y)
{
    struct note *n;

    if (!real_move) real_move = (void (*)(void *, int, int))dlsym(RTLD_NEXT, "gtk_window_move");
    if (!real_move) return;
    if (from_file(__builtin_return_address(0), BASICAUX)) {
        n = note_of(win, 0);
        if (n) {
            n->x = x;
            n->y = y;
            n->moved = 1;
            place(n);
            return;
        }
        cand.win = win;
        cand.x = x;
    }
    real_move(win, x, y);
}

/* ---- the modules that are not there ---- */

/* does GTK+ 2 have the module NAME (LEN bytes)?  Looked up where GTK+ does
 * by default, beside the library; a path is left to GTK+. */
static int has_module(const char *name, int len)
{
    static const char *const sub[] = { "gtk-2.0/2.10.0/modules", "gtk-2.0/modules" };
    static char dir[512];
    char path[1024];
    unsigned i;

    if (memchr(name, '/', len)) return 1;
    if (!dir[0]) {
        Dl_info di;
        void *fn = dlsym(RTLD_DEFAULT, "gtk_window_new");
        const char *slash;
        if (!fn || !dladdr(fn, &di) || !di.dli_fname || !(slash = strrchr(di.dli_fname, '/'))
            || (size_t)(slash - di.dli_fname) >= sizeof(dir))
            return 1;
        memcpy(dir, di.dli_fname, slash - di.dli_fname);
    }
    for (i = 0; i < 2; i++) {
        int n = snprintf(path, sizeof(path), "%s/%s/lib%.*s.so", dir, sub[i], len, name);
        if (n > 0 && n < (int)sizeof(path) && access(path, F_OK) == 0) return 1;
    }
    return 0;
}

/* the "a:b:c" LIST without the modules that are not there (malloc()ed) */
static char *present_modules(const char *list)
{
    char *out = malloc(strlen(list) + 1), *o = out;
    if (!out) return NULL;
    while (*list) {
        int len = strcspn(list, ":");
        if (len && has_module(list, len)) {
            if (o != out) *o++ = ':';
            memcpy(o, list, len);
            o += len;
        }
        list += len;
        if (*list) list++;
    }
    *o = 0;
    return out;
}

/* GTK+ asks this for the XSETTINGS: VALUE is a GValue */
int gdk_screen_get_setting(void *screen, const char *name, void *value)
{
    static int (*real)(void *, const char *, void *);
    static const char *(*get_string)(const void *);
    static void (*set_string)(void *, const char *);
    const char *list;
    char *present;
    int found;

    if (!real) {
        real = (int (*)(void *, const char *, void *))dlsym(RTLD_NEXT, "gdk_screen_get_setting");
        get_string = (const char *(*)(const void *))dlsym(RTLD_DEFAULT, "g_value_get_string");
        set_string = (void (*)(void *, const char *))dlsym(RTLD_DEFAULT, "g_value_set_string");
    }
    found = real ? real(screen, name, value) : 0;
    if (found && name && strcmp(name, "gtk-modules") == 0 && get_string && set_string
        && (list = get_string(value)) && (present = present_modules(list))) {
        set_string(value, present);
        free(present);
    }
    return found;
}

__attribute__((constructor)) static void modules_in_environment(void)
{
    const char *list = getenv("GTK_MODULES");
    char *present = list && dlsym(RTLD_DEFAULT, "gtk_window_new") ? present_modules(list) : NULL;
    if (present) {
        setenv("GTK_MODULES", present, 1);
        free(present);
    }
}

/* ---- the pictures ---- */

/* ATOK's windows, its palette most of all, are made of small pictures (XPM)
 * and take their sizes from them.  With fonts of a high resolution they are
 * enlarged here as they are loaded. */
#define GDK_INTERP_NEAREST 0
#define GDK_INTERP_BILINEAR 2

static double fonts_scale(void)
{
    static double scale;
    double (*resolution)(void *) = (double (*)(void *))dlsym(RTLD_DEFAULT, "gdk_screen_get_resolution");
    void *(*get_default)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "gdk_screen_get_default");
    void *(*settings)(void) = (void *(*)(void))dlsym(RTLD_DEFAULT, "gtk_settings_get_default");
    void *screen;

    if (scale) return scale;
    if (!resolution || !get_default || !settings || !(screen = get_default())) return 1;
    settings();                     /* reads the resolution of the XSETTINGS */
    scale = resolution(screen) / 96;
    if (scale < 1.2) scale = 1;
    if (scale > 4) scale = 4;
    return scale;
}

static void *enlarged(void *pixbuf)
{
    int (*get_width)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "gdk_pixbuf_get_width");
    int (*get_height)(void *) = (int (*)(void *))dlsym(RTLD_DEFAULT, "gdk_pixbuf_get_height");
    void *(*resize)(void *, int, int, int) =
        (void *(*)(void *, int, int, int))dlsym(RTLD_DEFAULT, "gdk_pixbuf_scale_simple");
    void (*unref)(void *) = (void (*)(void *))dlsym(RTLD_DEFAULT, "g_object_unref");
    double s = fonts_scale();
    void *large;

    if (!pixbuf || s <= 1 || !get_width || !get_height || !resize || !unref) return pixbuf;
    large = resize(pixbuf, (int)(get_width(pixbuf) * s + 0.5), (int)(get_height(pixbuf) * s + 0.5),
                   s == (int)s ? GDK_INTERP_NEAREST : GDK_INTERP_BILINEAR);
    if (!large) return pixbuf;
    unref(pixbuf);
    return large;
}

/* is ADDR in one of ATOK's windows' programs or jsgtkext.so? */
static int from_atok(void *addr)
{
    Dl_info di;
    const char *slash, *name;
    if (!dladdr(addr, &di) || !di.dli_fname) return 0;
    slash = strrchr(di.dli_fname, '/');
    name = slash ? slash + 1 : di.dli_fname;
    return strcmp(name, "jsgtkext.so") == 0 || strncmp(name, "jp.co.justsystem.atokx3.", 24) == 0;
}

void *gdk_pixbuf_new_from_xpm_data(const char **data)
{
    static void *(*real)(const char **);
    void *pixbuf;
    if (!real) real = (void *(*)(const char **))dlsym(RTLD_NEXT, "gdk_pixbuf_new_from_xpm_data");
    pixbuf = real ? real(data) : NULL;
    return from_atok(__builtin_return_address(0)) ? enlarged(pixbuf) : pixbuf;
}

/* A function of jsgtkext.so, which ATOK's windows load with dlopen(). */
static void *jsgtkext_function(const char *name)
{
    void *h = dlopen("/opt/atokx3/lib/client/jsgtkext.so", RTLD_LAZY | RTLD_NOLOAD);
    void *fn = h ? dlsym(h, name) : NULL;
    if (h) dlclose(h);
    return fn;
}

/* As observed: GtkJPixmap, jsgtkext.so's widget for a picture, takes its size
 * from the XPM's text, into its requisition and again into two ints of its
 * own, and loads the picture when it is drawn.  Both are to be the size of
 * the enlarged picture.  All the functions that set a picture end up here. */
#define REQUISITION 7               /* GtkWidget's requisition, in ints (i386) */
#define JPIXMAP_SIZE 24             /* GtkJPixmap's own */

/* FLAG has always been 1; X, Y: -1, not given */
void gtk_jpixmap_set_xpmdata_with_offset(int *pixmap, void *data, int flag, int x, int y)
{
    static void (*real)(int *, void *, int, int, int);
    double s = fonts_scale();
    int i;

    if (!real) real = (void (*)(int *, void *, int, int, int))jsgtkext_function("gtk_jpixmap_set_xpmdata_with_offset");
    if (!real) return;
    if (s <= 1) {
        real(pixmap, data, flag, x, y);
        return;
    }
    real(pixmap, data, flag, x > 0 ? (int)(x * s) : x, y > 0 ? (int)(y * s) : y);
    if (pixmap[JPIXMAP_SIZE] != pixmap[REQUISITION] || pixmap[JPIXMAP_SIZE + 1] != pixmap[REQUISITION + 1]) return;
    for (i = 0; i < 2; i++) {
        if (pixmap[REQUISITION + i] <= 0) continue;
        pixmap[REQUISITION + i] = (int)(pixmap[REQUISITION + i] * s + 0.5);
        pixmap[JPIXMAP_SIZE + i] = pixmap[REQUISITION + i];
    }
}

/* BasicAux's space between things: empty labels of a size */
void gtk_widget_set_usize(void *widget, int width, int height)
{
    static void (*real)(void *, int, int);
    static const char *(*type_name)(void *);
    double s;

    if (!real) {
        real = (void (*)(void *, int, int))dlsym(RTLD_NEXT, "gtk_widget_set_usize");
        type_name = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "g_type_name_from_instance");
    }
    if (!real) return;
    if (type_name && from_file(__builtin_return_address(0), BASICAUX) && (s = fonts_scale()) > 1) {
        const char *type = type_name(widget);
        if (strcmp(type, "GtkLabel") == 0) {
            if (width > 0) width = (int)(width * s + 0.5);
            if (height > 0) height = (int)(height * s + 0.5);
        } else if (width == -2 && strcmp(type, "GtkDrawingArea") == 0) {
            note_text(widget, height);
        }
    }
    real(widget, width, height);
}

/* ---- a signal that got a return value ---- */

/* As observed: "next page" ([End]) of the notes window emits "scroll_child"
 * of GtkScrolledWindow with its two arguments.  Since then that signal has
 * got a return value (gboolean), so GTK+ takes one more argument, the place
 * for it, from the stack and writes a 1 to wherever that points: over the
 * object of the candidate window, as it happens, and BasicAux crashes (or
 * shows wrong things) a little later.  The place is given here. */
void gtk_signal_emit_by_name(void *object, const char *name, ...)
{
    static void (*emit_valist)(void *, unsigned, unsigned, va_list);
    static unsigned (*lookup)(const char *, GType);
    static void (*emit_by_name)(void *, const char *, ...);
    va_list args;

    if (!emit_valist) {
        emit_valist = (void (*)(void *, unsigned, unsigned, va_list))dlsym(RTLD_DEFAULT, "g_signal_emit_valist");
        lookup = (unsigned (*)(const char *, GType))dlsym(RTLD_DEFAULT, "g_signal_lookup");
        emit_by_name = (void (*)(void *, const char *, ...))dlsym(RTLD_DEFAULT, "g_signal_emit_by_name");
    }
    if (!emit_valist || !lookup || !emit_by_name || !object) return;
    va_start(args, name);
    if (strcmp(name, "scroll_child") == 0 && from_file(__builtin_return_address(0), BASICAUX)) {
        int scroll = va_arg(args, int), horizontal = va_arg(args, int), ret[2] = { 0, 0 };
        emit_by_name(object, name, scroll, horizontal, ret);
    } else {
        /* what the real one does */
        unsigned id = lookup(name, **(GType **)object);
        if (id) emit_valist(object, id, 0, args);
    }
    va_end(args);
}

/* ---- warnings ---- */

/* As observed: dragging the palette grabs the pointer and confines it to a
 * window that GDK refuses (since GTK+ 2.18 it asks gdk_window_ensure_native()
 * first; the whole screen's, it seems).  GDK warns and does not confine it.
 * The same without the warning. */
int gdk_pointer_grab(void *window, int owner_events, int mask, void *confine_to, void *cursor, unsigned time)
{
    static int (*real)(void *, int, int, void *, void *, unsigned);
    static int (*ensure_native)(void *);
    if (!real) {
        real = (int (*)(void *, int, int, void *, void *, unsigned))dlsym(RTLD_NEXT, "gdk_pointer_grab");
        ensure_native = (int (*)(void *))dlsym(RTLD_DEFAULT, "gdk_window_ensure_native");
    }
    if (!real) return 1;            /* GDK_GRAB_ALREADY_GRABBED */
    if (confine_to && ensure_native && !ensure_native(confine_to)) confine_to = NULL;
    return real(window, owner_events, mask, confine_to, cursor, time);
}

/* As observed: the character palette is laid out so narrow at first that
 * GTK+ itself gives the inside of a widget the width -5, warns of it and
 * takes 1 instead.  Nothing can be done about it from here, and it does not
 * matter, so only that warning is left out. */
void g_log(const char *domain, int level, const char *format, ...)
{
    static void (*logv)(const char *, int, const char *, va_list);
    va_list args;
    if (format && strncmp(format, "gtk_widget_size_allocate(): attempt to allocate widget with width", 65) == 0) return;
    if (!logv) logv = (void (*)(const char *, int, const char *, va_list))dlsym(RTLD_NEXT, "g_logv");
    if (!logv) return;
    va_start(args, format);
    logv(domain, level, format, args);
    va_end(args);
}
