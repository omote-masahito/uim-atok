/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/*
 * The old "name space" I/O entry points (client side file access over
 * IIIMP).  The IML library references them for IIIMD_NSFIO_OLD mode only;
 * ATOK X3 asks for the newer fop set, so these are never reached.
 */
#include <stdio.h>
#include <errno.h>
#include "common.h"
#define LOGF (engine_log ? engine_log : stderr)
#define STUB(name) int name() { fprintf(LOGF, "host: unexpected call to " #name "\n"); errno = ENOSYS; return -1; }
STUB(open_ns) STUB(stat_ns) STUB(lstat_ns) STUB(mkdir_ns) STUB(rmdir_ns) STUB(symlink_ns)
STUB(creat_ns) STUB(unlink_ns) STUB(rename_ns) STUB(truncate_ns) STUB(read_ns) STUB(write_ns)
STUB(fstat_ns) STUB(lseek_ns) STUB(fcntl_ns) STUB(ftruncate_ns) STUB(close_ns) STUB(closedir_ns)
char **opendir_ns() { fprintf(LOGF, "host: unexpected call to opendir_ns\n"); errno = ENOSYS; return 0; }
