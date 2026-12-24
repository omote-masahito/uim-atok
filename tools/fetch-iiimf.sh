#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
#
# Fetch the IIIMF client library and its headers from Debian's im-sdk
# 12.3.91-6.5 (i386, in Debian until 2010; from snapshot.debian.org) and
# unpack them under DIR, so that uim-atok-helper-iiimd and uim-atok-aux can
# be built where ATOK X3's IIIMF is not (a CI machine, a package build).
# Nothing is installed on the system.
#
#   tools/fetch-iiimf.sh [DIR]          (default: build/iiimf)
#
# It prints the make variables to build with, e.g.
#   make -C helper-iiimd $(tools/fetch-iiimf.sh)
#
# What is built so runs with ATOK X3's IIIMF client library (trunk r3104,
# newer than Debian's svn2814): same sonames, no symbol versions, and every
# function uim-atok uses is in both (README).  The packages are checked
# against the SHA-256 sums below, and refused if they differ.  im-sdk's
# license: LICENSE, and DIR/root/usr/share/doc/libiiimcf3/copyright.
#
# UIM_ATOK_SNAPSHOT: another base URL for snapshot.debian.org (a mirror).
set -eu

DIR=${1:-build/iiimf}
SNAPSHOT=${UIM_ATOK_SNAPSHOT:-https://snapshot.debian.org}

# file name, snapshot.debian.org's id for it (SHA-1), SHA-256
PACKAGES='
libiiimp1_12.3.91-6.5_i386.deb c2a305d82f4032a239b669f4e83b9522247849e4 3e0bf74f16fa207d9e52a1adc155ded8e5f67f3d5bb8f59be14220ced55b7a92
libiiimcf3_12.3.91-6.5_i386.deb 95e628bc29db5bff22a0eb940676ce255f5eddb9 75cf5fa14a255e5cfc4a98b2e4c09bdab1daa2d00a5093456d416e7b6e02a175
libiiimp-dev_12.3.91-6.5_i386.deb 2b75b92f682db723a9f4a43cc335217d68d13c3c bee158deee6163cf6f3b1262bf809ab1033e34e8dfa3255f2e8507f93f6709f3
libiiimcf-dev_12.3.91-6.5_i386.deb 2f5541d91f3f44f06724ebc5d89da208fcfd5dbf a272d17336edf5231db7676c5526acd69802c1e96ae75d9ee4451124cbf269ce
'

fail() { echo "fetch-iiimf.sh: $*" >&2; exit 1; }

if command -v curl >/dev/null 2>&1; then
    fetch() { curl -fsSL --retry 3 -o "$2" "$1"; }
elif command -v wget >/dev/null 2>&1; then
    fetch() { wget -q -O "$2" "$1"; }
else
    fail "needs curl or wget"
fi
command -v sha256sum >/dev/null 2>&1 || fail "needs sha256sum"

# the data of a .deb into $2 (dpkg-deb if there is one, else ar and tar)
unpack() {
    if command -v dpkg-deb >/dev/null 2>&1; then
        dpkg-deb -x "$1" "$2"
    else
        command -v ar >/dev/null 2>&1 || fail "needs dpkg-deb, or ar and tar"
        member=$(ar t "$1" | grep '^data\.tar')
        case $member in
            *.gz) ar p "$1" "$member" | tar xzf - -C "$2" ;;
            *.xz) ar p "$1" "$member" | tar xJf - -C "$2" ;;
            *) ar p "$1" "$member" | tar xf - -C "$2" ;;
        esac
    fi
}

# DIR/root is deleted below: only one that this script made (not /root)
[ ! -e "$DIR/root" ] || [ -d "$DIR/debs" ] || fail "$DIR/root exists and is not of this script; give another DIR"
mkdir -p "$DIR/debs"
rm -rf "$DIR/root"
mkdir -p "$DIR/root"
echo "$PACKAGES" | while read -r name id sum; do
    [ -n "$name" ] || continue
    deb=$DIR/debs/$name
    if [ ! -f "$deb" ] || ! echo "$sum  $deb" | sha256sum -c --status; then
        echo "fetching $name" >&2
        fetch "$SNAPSHOT/file/$id" "$deb.part" || fail "could not fetch $name ($SNAPSHOT/file/$id)"
        echo "$sum  $deb.part" | sha256sum -c --status || { rm -f "$deb.part"; fail "$name: SHA-256 differs; refused"; }
        mv "$deb.part" "$deb"
    fi
    unpack "$deb" "$DIR/root"
done

for f in usr/include/iiim/iiimcf.h usr/lib/libiiimcf.so.3 usr/lib/libiiimp.so.1; do
    [ -e "$DIR/root/$f" ] || fail "missing after unpacking: $f"
done
root=$(cd "$DIR/root" && pwd)
echo "IIIMF_INC=$root/usr/include/iiim IIIMF_LIB=$root/usr/lib"
