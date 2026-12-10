#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Builds im-sdk's Canna language engine (leif/canna/CannaLE.c) as an i386
# module, for testing the helpers with an LE whose source can be read.
#
#   test/canna/build.sh IMSDK_SRC [CANNA_PREFIX]
#
# IMSDK_SRC     the unpacked iiimf-12.3.91-svn2814 tree of im-sdk 12.3.91
# CANNA_PREFIX  where the i386 libcanna and its headers are (default /usr):
#               $CANNA_PREFIX/include/canna/jrkanji.h and libcanna.so
#
# Result: test/canna/out/CannaLE/{CannaLE.so,csconv-iconv.so}.  The module
# has the path of csconv-iconv.so compiled in, so build it where it stays:
# pass INSTALL_DIR=/usr/lib/iiim/le/CannaLE to build for iiimd as well and
# copy the directory there (iiimd r3104 looks for le/<name>/<name>.so).
set -eu
SRC=${1:?usage: $0 IMSDK_SRC [CANNA_PREFIX]}
PREFIX=${2:-/usr}
HERE=$(cd "$(dirname "$0")" && pwd)
H=$HERE/../../helper-direct
OUT=$HERE/out/CannaLE
DEST=${INSTALL_DIR:-$OUT}
[ -f "$SRC/leif/canna/CannaLE.c" ] || { echo "no leif/canna/CannaLE.c under $SRC" >&2; exit 1; }
[ -f "$PREFIX/include/canna/jrkanji.h" ] || { echo "no canna/jrkanji.h under $PREFIX/include" >&2; exit 1; }
mkdir -p "$OUT"
${CC:-gcc} -m32 -shared -fPIC -O1 -o "$OUT/csconv-iconv.so" -I"$HERE" "$HERE/csconv-iconv.c"
# our headers first: csconv.h here, and the IML headers the helper is built with
${CC:-gcc} -m32 -shared -fPIC -std=gnu99 -O1 -g -w -fcommon -DCSC_PATH="\"$DEST/csconv-iconv.so\"" \
    -include "$H/cfg/config.h" -I"$HERE" -I"$H/include" -I"$H/include/iml" \
    -I"$PREFIX/include" -I"$SRC/leif/canna" \
    -o "$OUT/CannaLE.so" "$SRC/leif/canna/CannaLE.c" -L"$PREFIX/lib" -L"$PREFIX/lib/i386-linux-gnu" -lcanna
echo "built $OUT/CannaLE.so (expects csconv-iconv.so in $DEST)"
