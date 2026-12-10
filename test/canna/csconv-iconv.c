/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
#include <iconv.h>
#include <string.h>
#include "csconv.h"
csconv_t csconv_open(const char *to, const char *from)
{
    iconv_t cd = iconv_open(strcmp(to, "UTF-16") == 0 ? "UTF-16LE" : to, from);
    return cd == (iconv_t)-1 ? (csconv_t)0 : (csconv_t)cd;
}
/* CannaLE asks for ("ja_JP.eucJP", "UTF-16", "MultiByte") */
csconv_t csconv_open_locale(const char *locale, const char *to, const char *from)
{
    return csconv_open(to, strcmp(from, "MultiByte") == 0 ? "EUC-JP" : from);
}
size_t csconv(csconv_t cd, const char **in, size_t *inleft, char **out, size_t *outleft)
{
    return iconv((iconv_t)cd, (char **)in, inleft, out, outleft);
}
int csconv_close(csconv_t cd) { return iconv_close((iconv_t)cd); }
