/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * compat.c - what a 2007 binary expects from the C library but a current
 * glibc no longer gives.
 *
 * When a process that has loaded atokx3.so exits, dlclose(NULL) is called
 * from that library (seen here: the function below gets the NULL).  glibc
 * of 2007 returned an error for it; glibc 2.34+ dereferences the pointer
 * and the process dies with SIGSEGV on the way out.
 * The executable's definition is found before libc's, so the engine gets
 * this one.  (Needs the symbol exported: see -Wl,--export-dynamic-symbol.)
 */
#include <stddef.h>

/* <dlfcn.h> is left out on purpose: it declares dlclose() with
 * __nonnull((1)), and the compiler then deletes the NULL test below. */
extern void *dlsym(void *handle, const char *name);
#define RTLD_NEXT ((void *)-1l)

int dlclose(void *handle)
{
    static int (*real)(void *);
    if (!handle) return -1;
    if (!real) real = (int (*)(void *))dlsym(RTLD_NEXT, "dlclose");
    return real ? real(handle) : -1;
}
