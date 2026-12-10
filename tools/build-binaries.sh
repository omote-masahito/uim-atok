#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
#
# Build the i386 programs of uim-atok where ATOK X3 is not (a CI machine,
# a package build): the IIIMF client library and headers come from
# Debian's im-sdk 12.3.91 (tools/fetch-iiimf.sh), not from ATOK X3's media.
#
#   tools/build-binaries.sh [OUTDIR]     (default: build/out)
#
# Needs make and a compiler for i386: on amd64 Debian, gcc-multilib,
# libc6-dev-i386 and libx11-dev:i386 (on i386, build-essential and
# libx11-dev).  Puts into OUTDIR:
#   uim-atok-helper-direct, uim-atok-helper-iiimd, uim-atok-aux,
#   uim-atok-gtkfix.so
# and checks that each is for i386 and carries no RPATH/RUNPATH (they find
# ATOK X3's IIIMF client library where the system keeps it, /usr/lib).
set -eu

cd "$(dirname "$0")/.."
OUT=${1:-build/out}

fail() { echo "build-binaries.sh: $*" >&2; exit 1; }

vars=$(tools/fetch-iiimf.sh build/iiimf)
# shellcheck disable=SC2086  # $vars: two NAME=VALUE words (no spaces in the paths)
case $vars in *" "*" "*) fail "the path of this tree must not contain spaces" ;; esac

for d in helper-direct helper-iiimd aux; do make -C "$d" clean >/dev/null; done
make -C helper-direct
# shellcheck disable=SC2086
make -C helper-iiimd $vars
# shellcheck disable=SC2086
make -C aux $vars

mkdir -p "$OUT"
cp helper-direct/uim-atok-helper-direct helper-iiimd/uim-atok-helper-iiimd \
   aux/uim-atok-aux aux/uim-atok-gtkfix.so "$OUT/"

for f in "$OUT"/uim-atok-helper-direct "$OUT"/uim-atok-helper-iiimd "$OUT"/uim-atok-aux "$OUT"/uim-atok-gtkfix.so; do
    LC_ALL=C readelf -h "$f" | grep -q 'Machine:.*Intel 80386' || fail "$f is not for i386"
    if LC_ALL=C readelf -d "$f" | grep -q -E '\((RPATH|RUNPATH)\)'; then
        fail "$f has an RPATH/RUNPATH"
    fi
done
echo "built in $OUT:"
ls -l "$OUT"
