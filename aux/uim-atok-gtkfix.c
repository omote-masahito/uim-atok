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
 *
 * The last part is about messages only.  GNOME (the XSETTINGS property
 * Gtk/Modules, or GTK_MODULES) names modules for every GTK+ program to load:
 * canberra-gtk-module, and gail and atk-bridge for accessibility.  GTK+ 2 for
 * i386 may not have them (Debian 13 has no canberra-gtk-module for GTK+ 2),
 * and then writes "Failed to load module" to the application's terminal.
 * The names of modules that are not installed are taken out here.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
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
#define BASICAUX "jp.co.justsystem.atokx3.BasicAux"  /* its argv[0], as dladdr() tells it */

static void (*real_resize)(void *, int, int);
static void (*real_move)(void *, int, int);

/* a notes window: where ATOK wants it, and its size here */
static struct note { void *win; int x, y, moved, w, h; } notes[4];
static struct { void *win; int x; } cand;   /* the last other window moved: the candidates */

static struct note *note_of(void *win, int add)
{
    unsigned i;
    for (i = 0; i < sizeof(notes) / sizeof(notes[0]); i++) {
        if (notes[i].win == win) return &notes[i];
        if (!notes[i].win) {
            if (!add) return NULL;
            notes[i].win = win;
            return &notes[i];
        }
    }
    return NULL;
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
    max = (int)(NOTE_MAX_HEIGHT * s);
    n->h = height == NOTE_MAX_HEIGHT || height > max ? max : height;
    if (n->w > sw) n->w = sw;
    if (n->h > sh) n->h = sh;
    real_resize(win, n->w, n->h);
    place(n);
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
