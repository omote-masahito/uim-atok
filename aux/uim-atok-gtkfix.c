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
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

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

/* does ADDR belong to jsgtkext.so? */
static int from_jsgtkext(void *addr)
{
    Dl_info di;
    const char *slash;
    if (!dladdr(addr, &di) || !di.dli_fname) return 0;
    slash = strrchr(di.dli_fname, '/');
    return strcmp(slash ? slash + 1 : di.dli_fname, "jsgtkext.so") == 0;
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
        looked = 1;
        set_orientation = (void (*)(void *, int))dlsym(RTLD_DEFAULT, "gtk_orientable_set_orientation");
        get_orientation = (int (*)(void *))dlsym(RTLD_DEFAULT, "gtk_orientable_get_orientation");
        orientable_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_orientable_get_type");
        instance_cast = (void *(*)(void *, GType))dlsym(RTLD_DEFAULT, "g_type_check_instance_cast");
        vbox_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_vbox_get_type");
        hbox_type = (GType (*)(void))dlsym(RTLD_DEFAULT, "gtk_hbox_get_type");
    }
    if (!klass || !set_orientation || !get_orientation || !orientable_type || !instance_cast || !vbox_type || !hbox_type
        || !from_jsgtkext(__builtin_return_address(0)))
        return klass;
    if (type == vbox_type()) return copy_of(klass, type, 0);
    if (type == hbox_type()) return copy_of(klass, type, 1);
    return klass;
}
