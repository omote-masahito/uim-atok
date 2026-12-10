/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
#ifndef UIM_ATOK_SANDBOX_H
#define UIM_ATOK_SANDBOX_H

enum { SB_OFF, SB_NONE, SB_FS, SB_FULL };

/* Confines the calling process; returns the level reached (SB_NONE, SB_FS
 * or SB_FULL).  WRITABLE: NULL terminated list of directories that stay
 * writable. */
int sandbox_apply(const char *const *writable);
const char *sandbox_name(int level);

#endif
