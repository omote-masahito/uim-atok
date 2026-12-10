/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
#ifndef UIM_ATOK_COMMON_H
#define UIM_ATOK_COMMON_H

#include <stddef.h>

#define HELPER_VERSION "0.9.0"
#define MAX_LINE 1024           /* longest request line, '\n' included */

/* Where the engine listens and keeps its log: a directory only the user
 * can enter.  $XDG_RUNTIME_DIR/uim-atok, or /tmp/uim-atok-<uid> when there
 * is no runtime directory.  OVERRIDE (--runtime-dir) wins.
 * Returns 0 and fills BUF, or -1 with *WHY set. */
int runtime_dir(const char *override, int create, char *buf, size_t size, const char **why);

/* Where ATOK keeps the user's dictionaries and learning data:
 * OVERRIDE (--data-dir), $UIM_ATOK_DATA, or
 * ${XDG_DATA_HOME:-~/.local/share}/uim-atok. */
int data_dir(const char *override, char *buf, size_t size, const char **why);

/* mkdir -p with mode 0700 for what it creates.  0 or -1 (errno). */
int make_dirs(const char *path);

/* Does the peer of unix socket FD run as this user? */
int peer_is_me(int fd);

int engine_main(int argc, char **argv);

/* The engine's log.  Not stderr: once the language engine is loaded, the
 * engine's stderr goes to /dev/null (see engine.c). */
#include <stdio.h>
extern FILE *engine_log;

#endif
