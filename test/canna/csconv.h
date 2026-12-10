/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* Stand-in for im-sdk's lib/CSConv/csconv.h: the three entry points the
 * Canna LE loads with dlopen(), implemented with iconv (csconv-iconv.c). */
#ifndef _CSCONV_H
#define _CSCONV_H
#include <sys/types.h>
#ifndef CSC_PATH
#define CSC_PATH "/usr/lib/iiim/le/CannaLE/csconv-iconv.so"
#endif
typedef struct _csconv_info *csconv_t;
extern csconv_t csconv_open_locale(const char *, const char *, const char *);
extern csconv_t csconv_open(const char *, const char *);
extern size_t csconv(csconv_t, const char **, size_t *, char **, size_t *);
extern int csconv_close(csconv_t);
#endif
