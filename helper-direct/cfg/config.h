/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
#ifndef HOST_CONFIG_H
#define HOST_CONFIG_H
#define SIZEOF_UNSIGNED_CHAR 1
#define SIZEOF_UNSIGNED_SHORT 2
#define SIZEOF_UNSIGNED_INT 4
#define SIZEOF_UNSIGNED_LONG 4
#define HAVE_DLFCN_H 1
#define HAVE_UNISTD_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_PTHREAD 1
#define HAVE_STDINT_H 1
#endif
#ifndef HOST_CARD_T
#define HOST_CARD_T
typedef unsigned char CARD8BIT; typedef unsigned short CARD16BIT; typedef unsigned int CARD32BIT;
#endif
