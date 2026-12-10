/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * auxif.h - the binary interface between an IIIMF client and an "X
 * auxiliary object" (the shared object a language engine ships for its own
 * windows: /usr/lib/iiim/le/<LE>/<something>.so).
 *
 * The interface is the one of im-sdk's IIIMF X clients (iiimpAux.h in
 * iiimxcf and iiimgcf); the declarations below are written out again for
 * this program.  The layout must not change: the objects are built against
 * the original.
 */
#ifndef UIM_ATOK_AUXIF_H
#define UIM_ATOK_AUXIF_H

#include <stddef.h>
#include <X11/Xlib.h>

typedef struct aux aux_t;
typedef struct aux_im_data aux_im_data_t;

typedef enum {
    AUX_DATA_NONE = 0,
    AUX_DATA_START = 1,
    AUX_DATA_DRAW = 2,
    AUX_DATA_DONE = 3,
    AUX_DATA_SETVALUE = 4,
    AUX_DATA_GETVALUE = 5,
    AUX_DATA_GETVALUE_REPLY = 6
} aux_data_type_t;

/* a UTF-16 string; length is in bytes */
typedef struct {
    int length;
    unsigned char *ptr;
} aux_string_t;

typedef struct {
    aux_data_type_t type;
    int im;
    int ic;
    int aux_index;
    int aux_name_length;            /* bytes */
    unsigned char *aux_name;        /* UTF-16 */
    int integer_count;
    int *integer_list;
    int string_count;
    aux_string_t *string_list;
    unsigned char *string_ptr;      /* the block all of this lives in */
} aux_data_t;

typedef Bool (*aux_filter_t)(Display *, Window, XEvent *, XPointer);

/* what the client offers the object */
typedef struct {
    void (*aux_setvalue)(aux_t *, const unsigned char *, int);
    int (*im_id)(aux_t *);
    int (*ic_id)(aux_t *);
    void (*data_set)(aux_t *, int, void *);
    void *(*data_get)(aux_t *, int);
    Display *(*display)(aux_t *);
    Window (*window)(aux_t *);
    XPoint *(*point)(aux_t *, XPoint *);
    XPoint *(*point_caret)(aux_t *, XPoint *);
    size_t (*utf16_mb)(const char **, size_t *, char **, size_t *);
    size_t (*mb_utf16)(const char **, size_t *, char **, size_t *);
    unsigned char *(*compose)(const aux_data_t *, int *);
    int (*compose_size)(aux_data_type_t, const unsigned char *);
    aux_data_t *(*decompose)(aux_data_type_t, const unsigned char *);
    void (*decompose_free)(aux_data_t *);
    void (*register_X_filter)(Display *, Window, int, int, aux_filter_t, XPointer);
    void (*unregister_X_filter)(Display *, Window, aux_filter_t, XPointer);
    Bool (*server)(aux_t *);
    Window (*client_window)(aux_t *);
    Window (*focus_window)(aux_t *);
    int (*screen_number)(aux_t *);
    int (*point_screen)(aux_t *, XPoint *);
    int (*point_caret_screen)(aux_t *, XPoint *);
    Bool (*get_conversion_mode)(aux_t *);
    void (*set_conversion_mode)(aux_t *, int);
    /* interface version 2 */
    void (*aux_getvalue)(aux_t *, const unsigned char *, int);
    aux_t *(*aux_get_from_id)(int im_id, int ic_id, unsigned short *aux_name, int aux_name_length);
} aux_service_t;

/* what the object offers the client */
typedef struct {
    Bool (*create)(aux_t *);
    Bool (*start)(aux_t *, const unsigned char *, int);
    Bool (*draw)(aux_t *, const unsigned char *, int);
    Bool (*done)(aux_t *, const unsigned char *, int);
    Bool (*switched)(aux_t *, int, int);
    Bool (*destroy)(aux_t *);
    /* interface version 2 */
    Bool (*getvalues_reply)(aux_t *, const unsigned char *, int);
    Bool (*destroy_ic)(aux_t *);
    Bool (*set_icfocus)(aux_t *);
    Bool (*unset_icfocus)(aux_t *);
} aux_method_t;

typedef struct {
    int len;                        /* bytes */
    unsigned short *ptr;            /* UTF-16 */
} aux_name_t;

/* one class of the object; the table ends with name.len == 0 */
typedef struct {
    aux_name_t name;
    aux_method_t *method;
} aux_dir_t;

/* symbol "aux_info" (version 2); older objects only have "aux_dir" */
typedef struct {
    unsigned int if_version;
    Bool (*register_service)(unsigned int if_version, aux_service_t *service);
    aux_dir_t *dir;
} aux_info_t;
#define AUX_IF_VERSION_2    0x00020000

typedef struct {
    int created;
    aux_dir_t dir;
    unsigned int if_version;
} aux_entry_t;

/* one class in use on the input context */
struct aux_im_data {
    int im_id;
    int ic_id;
    aux_entry_t *ae;
    void *data;
    aux_im_data_t *next;
};

struct aux {
    void *ic;                       /* the client's own; not for the object */
    aux_service_t *service;
    aux_im_data_t *im;              /* the class the call is about */
    aux_im_data_t *im_list;
};

#endif
