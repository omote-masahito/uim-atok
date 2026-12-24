#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Install ATOK X3 (i386) and the uim-atok helpers on Debian 13 (amd64).
#
#   sudo ./tools/install-system.sh [--backend direct|iiimd|both]
#                                   [--build chroot|host]
#                                   [--aux] [--pangox binary|build]
#                                   [--update PATH] [--gtk216 PATH]
#                                   [TARBALL_DIR]
#
# Options that take a value take it as the next argument or after "="
# (--backend iiimd, --backend=iiimd).
#
# --backend says which way to ATOK is set up (default: direct):
#   direct  uim-atok-helper-direct, which loads ATOK into its own engine
#           process.  Needs only the ATOK X3 tarball.
#   iiimd   uim-atok-helper-iiimd, which talks to iiimd, the IIIMF server
#           of 2007, set up here as a system service running as user iiim.
#           Needs the IIIMF tarballs as well.
#   both    both; each user picks one in ~/.uim (see README).
#
# TARBALL_DIR is searched (with subdirectories) for the ATOK X3 i386
# tarball (atokx-20*i386*tar.gz) and, for iiimd or --aux, the IIIMF i386
# tarballs (iiimf-*-trunk*i386*tar.gz): the media's top directory (its
# ATOKX3/bin/tarball is taken), or any directory holding them.  If JustSystems' update module for ATOK X3 is there as well
# (atokx3up2.tar.gz, or atokxup-20*i386*tar.gz out of it), its ATOK part is
# installed over ATOK; its IIIMF part is not (README).  Of the iiimd
# builds, only one that checks who connects (the media's) is taken.
#
# --update PATH says where the update module is when it is not under
# TARBALL_DIR (which may be a mounted CD): atokx3up2.tar.gz, the
# atokxup-20*i386*tar*gz out of it, or a directory holding either.  It can
# go without TARBALL_DIR, to put the update over the ATOK X3 installed.
#
# --gtk216 PATH installs JustSystems' module for GTK+ 2.16
# (atokx3gtk216.tar.gz: a jsgtkext.so for ATOK's windows; README), only
# when given: the file, or a directory holding it.  It can go without
# TARBALL_DIR too.  uim-atok-gtkfix.so (atok-gtk-fix) does the same job
# without it.
# It can be left out when everything the backend needs is installed
# already (by an earlier run, or by uim-atok 0.1.x).
#
# --build says where the i386 programs (the helpers, uim-atok-aux, and
# libpangox with --pangox build) are compiled (default: chroot):
#   chroot  in a throwaway i386 system made with mmdebstrap from the same
#           release and mirrors as this one, deleted afterwards.  This
#           system gets mmdebstrap and no compiler; about 1 GB of temporary
#           space and a download of the i386 base system are needed.
#   host    on this system, with gcc-multilib and make (and, for libpangox,
#           the packaging tools and the i386 -dev packages), which stay
#           installed.
#
# --aux also sets up ATOK's own windows (properties, word registration,
# character palette), which are opened with uim-atok-tool (README):
#   - uim-atok-aux, the program that stands in for the IIIMF input client
#     those windows were started from, and the uim-atok-tool command;
#   - IIIMF's client libraries (from the IIIMF tarballs; not iiimd, unless
#     --backend asks for it), which ATOK's GUI programs are linked with;
#   - the other libraries they are linked with: GTK+ 2 and Pango for i386,
#     and libpangox, which Debian dropped after Debian 11.
#
# --pangox says where libpangox comes from (with --aux; default: binary):
#   binary  the i386 package of Debian 11 as it is
#   build   built for i386 from Debian 11's source package, where --build
#           says
# (The older ways of writing these still work: --aux=binary, --aux=build,
# and --aux-libs[=...], the option's name up to 0.3.6.)
#
# No file of ATOK X3 or IIIMF is modified.  Safe to run again (e.g. to add
# the other backend); with TARBALL_DIR, files that uim-atok 0.3.2 or earlier
# changed (it dropped library dependencies with patchelf) are put back as
# they were.
set -eu

BACKEND=direct
BUILD=chroot
AUX=0
PANGOX=
UPDATE_ARG=
GTK216_ARG=
SRC=
while [ $# -gt 0 ]; do
    case $1 in
        --backend) BACKEND=${2:?--backend needs direct, iiimd or both}; shift 2 ;;
        --backend=*) BACKEND=${1#--backend=}; shift ;;
        --build) BUILD=${2:?--build needs chroot or host}; shift 2 ;;
        --build=*) BUILD=${1#--build=}; shift ;;
        --aux|--aux-libs) AUX=1; shift ;;
        --pangox) PANGOX=${2:?--pangox needs binary or build}; shift 2 ;;
        --pangox=*) PANGOX=${1#--pangox=}; shift ;;
        --update) UPDATE_ARG=${2:?--update needs a file or a directory}; shift 2 ;;
        --update=*) UPDATE_ARG=${1#--update=}; shift ;;
        --gtk216) GTK216_ARG=${2:?--gtk216 needs a file or a directory}; shift 2 ;;
        --gtk216=*) GTK216_ARG=${1#--gtk216=}; shift ;;
        # the older ways of writing --aux --pangox X
        --aux=*) AUX=1; PANGOX=${1#--aux=}; shift ;;
        --aux-libs=*) AUX=1; PANGOX=${1#--aux-libs=}; shift ;;
        -*) echo "unknown option: $1" >&2; exit 1 ;;
        *) SRC=$1; shift ;;
    esac
done
case $BACKEND in
    direct) DIRECT=1; IIIMD=0 ;;
    iiimd)  DIRECT=0; IIIMD=1 ;;
    both)   DIRECT=1; IIIMD=1 ;;
    *) echo "--backend must be direct, iiimd or both" >&2; exit 1 ;;
esac
case $BUILD in
    chroot|host) ;;
    *) echo "--build must be chroot or host" >&2; exit 1 ;;
esac
case ${PANGOX:-binary} in
    binary|build) ;;
    *) echo "--pangox (or the older --aux=) must be binary or build" >&2; exit 1 ;;
esac
if [ -n "$PANGOX" ] && [ "$AUX" = 0 ]; then
    echo "--pangox goes with --aux (libpangox is for ATOK's own windows)" >&2; exit 1
fi
# AUXLIBS: 0 without --aux, else how libpangox is had
if [ "$AUX" = 1 ]; then AUXLIBS=${PANGOX:-binary}; else AUXLIBS=0; fi
# IIIMF's libraries and headers: the iiimd helper and uim-atok-aux are
# built against them, and ATOK's GUI programs load them
if [ "$IIIMD" = 1 ] || [ "$AUXLIBS" != 0 ]; then IIIMFLIBS=1; else IIIMFLIBS=0; fi

TOP=$(cd "$(dirname "$0")/.." && pwd)
MANIFEST=/var/lib/uim-atok/manifest
LE=/usr/lib/iiim/le/atokx3/atokx3.so
PKGS="libc6:i386 libstdc++6:i386 libgcc-s1:i386"
# what compiles the helpers: this system, or a throwaway i386 one
# (arch-test is what lets mmdebstrap accept another architecture)
if [ "$BUILD" = host ]; then PKGS="$PKGS gcc-multilib make"; else PKGS="$PKGS mmdebstrap arch-test"; fi
# uim-atok-aux is an X client
if [ "$AUXLIBS" != 0 ]; then
    PKGS="$PKGS libx11-6:i386"
    [ "$BUILD" != host ] || PKGS="$PKGS libx11-dev:i386"
fi
# iiimd and the IIIMF client library need more; ja_JP.UTF-8 is iiimd's locale
# (libnsl.so.1, which iiimd links too, is in libc6:i386)
[ "$IIIMD" = 0 ] || PKGS="$PKGS libpam0g:i386 libwrap0:i386 libcrypt1:i386 libxml2:i386 zlib1g:i386
      locales"
# libpangox (source package pangox-compat) 0.0.2-5.1: PANGOX_MIRRORS,
# PANGOX_POOL, PANGOX_DEB, PANGOX_DEB_SHA256 and fetch_pangox are in
# atokx3-media.sh; the source package's files and checksums:
PANGOX_SRC="pangox-compat_0.0.2-5.1.dsc:5c97c15e9960fb99207517d94f77add241a3ab59da8437741e6ea375a594f505
pangox-compat_0.0.2.orig.tar.xz:552092b3b6c23f47f4beee05495d0f9a153781f62a1c4b7ec53857a37dfce046
pangox-compat_0.0.2-5.1.debian.tar.xz:e9dfdcdd460bfa83f8df5ed6c4127b1c6e23d6cfc33459f0483b271c113e5cb5"
# the version the package built here gets, to tell it from Debian's
PANGOX_LOCAL_VERSION=0.0.2-5.1+uimatok1

[ "$(id -u)" = 0 ] || { echo "run as root" >&2; exit 1; }

iiimf_libs_installed() {
    [ -e /usr/lib/libiiimcf.so.3 ] && [ -e /usr/lib/libiiimp.so.1 ] && [ -e /usr/include/iiim/iiimcf.h ]
}
iiimf_installed() {
    [ -x /usr/bin/iiimd ] && iiimf_libs_installed
}
if [ -z "$SRC" ]; then
    if [ ! -e "$LE" ]; then
        echo "ATOK X3 is not installed ($LE is missing)." >&2
        echo "Give the directory holding atokx-20*i386*tar.gz as TARBALL_DIR." >&2
        exit 1
    fi
    if [ "$IIIMD" = 1 ] && ! iiimf_installed; then
        echo "IIIMF (iiimd, libiiimcf and its headers) is not installed." >&2
        echo "Give the directory holding the iiimf-*-trunk*i386*tar.gz files as TARBALL_DIR." >&2
        exit 1
    fi
    if [ "$IIIMFLIBS" = 1 ] && ! iiimf_libs_installed; then
        echo "IIIMF's client libraries (libiiimcf, libiiimp and their headers) are not installed." >&2
        echo "Give the directory holding the iiimf-*-trunk*i386*tar.gz files as TARBALL_DIR." >&2
        exit 1
    fi
fi

# by_version, find_tar, find_server_tar, find_update_tar, find_gtk216_tar,
# check_update_tarball and check_tarball
. "$TOP/tools/atokx3-media.sh"
[ -z "$SRC" ] || SRC=$(media_tarball_dir "$SRC")

# Loose globs: version separators may be "." or "_", names may carry a
# prefix (e.g. a hash added on download), and IIIMF may sit in IIIMF/.
for_each_tarball() {
    if [ -n "$SRC" ]; then set -- 'atokx-20*i386*tar*gz'; else set --; fi
    if [ -n "$UPDATE_TAR" ]; then
        set -- "$@" UPDATE
    fi
    if [ -n "$GTK216_TAR" ]; then
        set -- "$@" GTK216
    fi
    if [ -z "$SRC" ]; then
        # --update or --gtk216 alone: over the ATOK X3 installed
        for_each_given "$@"
        return
    fi
    if [ "$IIIMFLIBS" = 1 ]; then
        set -- "$@" '*iiimf-protocol-lib-trunk*i386*tar*gz' \
                    '*iiimf-client-lib-trunk*i386*tar*gz' \
                    '*iiimf-protocol-lib-devel-trunk*i386*tar*gz' \
                    '*iiimf-client-lib-devel-trunk*i386*tar*gz'
    fi
    if [ "$IIIMD" = 1 ]; then
        set -- "$@" SERVER
    fi
    for_each_given "$@"
}
for_each_given() {
    action=$TARBALL_ACTION
    for t in "$@"; do
        case $t in
            UPDATE)
                if [ "$action" = check_tarball ]; then check_update_tarball "$UPDATE_TAR"
                else "$action" "$UPDATE_TAR"; fi
                ;;
            GTK216)
                if [ "$action" = check_tarball ]; then check_update_tarball "$GTK216_TAR"
                else "$action" "$GTK216_TAR"; fi
                ;;
            SERVER) "$action" "$SERVER_TAR" ;;
            *) f=$(find_tar "$t"); "$action" "$f" ;;
        esac
    done
}


extract_tarball() {
    echo "  $1"
    # --keep-directory-symlink: without it tar REPLACES a symlink such as
    #   /lib -> usr/lib by a real directory when the archive has ./lib/,
    #   which leaves a merged-/usr system unbootable.
    # --no-same-owner: the archives carry the uid/gid of a 2007 build
    #   machine; everything belongs to root here.
    # var/run is a symlink to /run on current systems: leave it alone.
    tar xzf "$1" -C / --exclude='./var/run' --exclude='./var/run/*' \
        --no-overwrite-dir --keep-directory-symlink --no-same-owner
    tar tzf "$1" | grep -v '/$' | grep -v '^\./var/run' \
        | sed -e 's|^\./|/|' -e 's|^[^/]|/&|' >> "$MANIFEST.new"
}

# ATOK X3 installed as packages (atokx3-install): its files are dpkg's
if dpkg-query -W -f '${db:Status-Status}\n' atokx3:i386 2>/dev/null | grep -qx installed \
   && { [ -n "$SRC" ] || [ -n "$UPDATE_ARG$GTK216_ARG" ]; }; then
    echo "ATOK X3 is installed as packages (atokx3-install), whose files the tarballs" >&2
    echo "would overwrite.  Give atokx3-install the tarballs (--update, --gtk216), and" >&2
    echo "use uim-atok's packages for the rest (README)." >&2
    exit 1
fi

UPDATE_TAR=
GTK216_TAR=
SERVER_TAR=
UPDATE_TMP=$(mktemp -d)
trap 'rm -rf "$UPDATE_TMP"' EXIT
find_update_tar
find_gtk216_tar
ADDONS=$UPDATE_TAR$GTK216_TAR
if [ -n "$SRC" ] || [ -n "$ADDONS" ]; then
    if [ -n "$SRC" ] && [ "$IIIMD" = 1 ]; then SERVER_TAR=$(find_server_tar '*iiimf-server-trunk*i386*tar*gz'); fi
    echo "== checking the tarballs"
    TARBALL_ACTION=check_tarball
    for_each_tarball
    if [ -n "$UPDATE_TAR" ]; then
        echo "  ATOK X3's update module is installed over ATOK (only its ATOK part)"
    fi
    if [ -n "$GTK216_TAR" ]; then
        echo "  ATOK X3's module for GTK+ 2.16 is installed over ATOK (jsgtkext.so)"
    fi
fi

echo "== i386 runtime and build dependencies"
dpkg --print-foreign-architectures | grep -qx i386 || { dpkg --add-architecture i386; }
apt-get update
# apt-get install -y, after a look at what it would remove: gcc-multilib
# conflicts with the gcc-*-linux-gnu cross compilers, for one, and
# "apt-get -y" removes without asking.
apt_install() {
    # on its own first: a failure of apt-get is not to pass for "nothing"
    plan=$(LC_ALL=C apt-get -s install "$@") || { echo "apt-get cannot install the packages (above)" >&2; exit 1; }
    removals=$(echo "$plan" | awk '$1 == "Remv" { print "  " $2 }')
    if [ -n "$removals" ] && [ "${UIM_ATOK_ALLOW_REMOVE:-0}" != 1 ]; then
        echo "installing the dependencies would REMOVE these packages:" >&2
        echo "$removals" >&2
        echo "run again with UIM_ATOK_ALLOW_REMOVE=1 to accept that." >&2
        exit 1
    fi
    apt-get install -y "$@"
}
# shellcheck disable=SC2086
apt_install $PKGS

if [ -n "$SRC" ] || [ -n "$ADDONS" ]; then
    if [ -z "$SRC" ]; then echo "== extracting ATOK X3's modules over the ATOK X3 installed"
    elif [ "$IIIMFLIBS" = 1 ]; then echo "== extracting ATOK X3 and IIIMF"; else echo "== extracting ATOK X3"; fi
    mkdir -p "$(dirname "$MANIFEST")"
    : > "$MANIFEST.new"
    TARBALL_ACTION=extract_tarball
    for_each_tarball
    # keep what an earlier run recorded (it may have installed more than
    # this one), so that the uninstall line of the README finds everything
    [ ! -f "$MANIFEST" ] || cat "$MANIFEST" >> "$MANIFEST.new"
    sort -u "$MANIFEST.new" > "$MANIFEST" && rm -f "$MANIFEST.new"
    # Modes are taken from the archives as they are; show what came with
    # special privileges so that it is a decision and not an accident.
    special=$(while IFS= read -r f; do
                  if [ -f "$f" ] && [ ! -L "$f" ] && { [ -u "$f" ] || [ -g "$f" ]; }; then
                      echo "  $f"
                  fi
              done < "$MANIFEST")
    if [ -n "$special" ]; then
        echo "note: installed with the setuid/setgid bit (chmod ug-s if unwanted):"
        echo "$special"
    fi
else
    echo "== using what is installed already; nothing is extracted"
fi
[ -e "$LE" ] || { echo "$LE is still missing: is this the ATOK X3 tarball?" >&2; exit 1; }

added=
if [ "$IIIMD" = 1 ]; then
    echo "== ja_JP.UTF-8 locale"
    if ! locale -a | grep -qi '^ja_JP.utf8$'; then
        sed -i 's/^# *\(ja_JP.UTF-8 UTF-8\)/\1/' /etc/locale.gen
        grep -q '^ja_JP.UTF-8 UTF-8' /etc/locale.gen || echo 'ja_JP.UTF-8 UTF-8' >> /etc/locale.gen
        locale-gen
    fi

    # iiimd is used as it is.  (uim-atok 0.3.2 and earlier took libnsl.so.1
    # out of its dependencies where the library was missing; libc6:i386
    # has it.)
    ldconfig
    missing=$(ldd /usr/bin/iiimd | awk '/not found/ { print $1 }' | sort -u | tr '\n' ' ')
    if [ -n "$missing" ]; then
        echo "iiimd cannot find these libraries: $missing" >&2
        echo "Install the i386 packages that have them (libnsl.so.1 is in libc6:i386)." >&2
        exit 1
    fi

    echo "== iiimd service (runs as user iiim)"
    getent group iiim >/dev/null || groupadd --system iiim
    id iiim >/dev/null 2>&1 || useradd --system --gid iiim --home-dir /var/lib/iiim --no-create-home \
        --shell /usr/sbin/nologin iiim
    # the unit creates these (StateDirectory=); without systemd nothing
    # else would, and iiimd, started by hand, could not keep ATOK's data
    install -d -o iiim -g iiim -m 755 /var/lib/iiim /var/lib/iiim/le \
        /var/lib/iiim/le/atokx3 /var/lib/iiim/le/atokx3/users
    # iiimd's socket is world-writable and IIIMP takes the user name on
    # trust, so the directory above it (/run/iiim, mode 0750 in the unit) is
    # what decides who may talk to ATOK: members of group iiim.
    if [ -n "${SUDO_USER:-}" ] && [ "$SUDO_USER" != root ]; then
        usermod -aG iiim "$SUDO_USER"
        added=$SUDO_USER
    fi
    install -m 644 "$TOP/systemd/iiimd-atok.service" /etc/systemd/system/iiimd-atok.service
    if [ -d /run/systemd/system ]; then
        systemctl daemon-reload
        systemctl enable iiimd-atok.service
        systemctl restart iiimd-atok.service
        sleep 1
        if [ -S /run/iiim/.iiimp-unix/9010 ]; then
            echo "  iiimd is listening on /run/iiim/.iiimp-unix/9010"
        else
            echo "warning: iiimd's socket has not appeared." >&2
            echo "  See 'systemctl status iiimd-atok'; the hardening lines of the unit are" >&2
            echo "  the first suspects (README, troubleshooting)." >&2
        fi
    else
        echo "  systemd is not running here: the unit is installed but iiimd is not started."
    fi
fi

# fetch_pangox FILE SHA256 DIR: one file of pangox-compat, checksum verified

# pangox_recipe COMMAND: the script that turns Debian 11's source package,
# lying in the current directory, into packages of $PANGOX_LOCAL_VERSION;
# COMMAND is the dpkg-buildpackage call.  It leaves the shell in src/, the
# packages one directory up.
pangox_recipe() {
    cat <<END_OF_RECIPE
set -e
dpkg-source -x pangox-compat_0.0.2-5.1.dsc src
cd src
# Pango's headers no longer declare two functions this library calls
# (the functions are still in libpango), and one function pointer has
# another type than Pango's now.  GCC 14 makes these errors; they are
# turned back into warnings.  For i386 that is harmless: the undeclared
# functions return pointers, which are as wide as the int assumed.
echo 'CFLAGS += -Wno-error=deprecated-declarations -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types' >> debian/rules
{
    echo 'pangox-compat ($PANGOX_LOCAL_VERSION) UNRELEASED; urgency=medium'
    echo
    echo '  * Local build for i386 by install-system.sh of uim-atok: compiler'
    echo '    errors of GCC 14 turned into warnings (CFLAGS in debian/rules).'
    echo
    echo " -- uim-atok install-system.sh <root@localhost>  \$(date -R)"
    echo
    cat debian/changelog
} > debian/changelog.new
mv debian/changelog.new debian/changelog
$1
END_OF_RECIPE
}

# --build host: builds libpangox-1.0-0 for i386 on this system and
# installs it.
build_pangox_host() {
    # The i386 cross compiler (crossbuild-essential-i386) and gcc-multilib,
    # which the helpers are built with, exclude each other.  So the package
    # is built with "gcc -m32" and without dpkg's check of the build
    # dependencies (-d); these are the ones it needs.  binutils-i686-linux-gnu
    # is for dh_strip.
    if ! apt_install --no-install-recommends build-essential dpkg-dev fakeroot debhelper cdbs \
            gnome-pkg-tools dh-autoreconf pkgconf binutils-i686-linux-gnu \
            libx11-dev:i386 libglib2.0-dev:i386 libpango1.0-dev:i386; then
        echo "the build dependencies of libpangox cannot be installed here." >&2
        echo "(--build chroot builds it in a throwaway i386 system instead;" >&2
        echo " --pangox binary installs Debian 11's package)" >&2
        exit 1
    fi
    tmp=$(mktemp -d)
    for spec in $PANGOX_SRC; do
        fetch_pangox "${spec%%:*}" "${spec#*:}" "$tmp" || { rm -rf "$tmp"; exit 1; }
    done
    # not built as root: as whoever ran sudo, or as nobody
    builder=${SUDO_USER:-nobody}
    [ "$builder" != root ] || builder=nobody
    {
        echo "cd \"$tmp\""
        pangox_recipe "CC='gcc -m32' dpkg-buildpackage -a i386 -d -us -uc -b -rfakeroot"
    } > "$tmp/build.sh"
    chown -R "$builder" "$tmp"
    chmod 755 "$tmp"
    echo "  building libpangox-1.0-0 $PANGOX_LOCAL_VERSION for i386 (as $builder)"
    if ! runuser -u "$builder" -- env HOME="$tmp" LC_ALL=C.UTF-8 PATH=/usr/sbin:/usr/bin:/sbin:/bin \
            sh "$tmp/build.sh" > "$tmp/build.log" 2>&1; then
        tail -n 30 "$tmp/build.log" >&2
        echo "the build of libpangox failed; the whole log is $tmp/build.log" >&2
        echo "(--build chroot builds it in a throwaway i386 system instead;" >&2
        echo " --pangox binary installs Debian 11's package)" >&2
        exit 1
    fi
    apt_install "$tmp/libpangox-1.0-0_${PANGOX_LOCAL_VERSION}_i386.deb"
    rm -rf "$tmp"
}

# --build chroot: compiles the helpers of the chosen backends, and libpangox
# if $1 is "pangox", in a throwaway i386 system.  The results are left in
# $CHROOT_OUT.
build_in_chroot() {
    work=$(mktemp -d)
    mkdir "$work/in" "$work/in/out" "$work/out"
    CHROOT_OUT=$work/out

    # The i386 system is made from what this one is made from: the same
    # release from the same mirrors, with its updates and security updates,
    # as apt itself reports them.  Backports and other origins are left
    # out: what is built against the release's libraries runs with newer
    # ones, not the other way round.
    codename=$(. /etc/os-release && echo "${VERSION_CODENAME:-}")
    distro=$(. /etc/os-release && echo "${ID:-}")
    apt-get indextargets --format '$(ORIGIN)|$(CODENAME)|$(RELEASE)|$(REPO_URI)|$(SIGNED_BY)' \
            'Created-By: Packages' 'Component: main' 'Architecture: i386' |
        awk -F'|' -v id="$distro" -v cn="$codename" '
            cn != "" && tolower($1) == id && ($2 == cn || index($2, cn "-") == 1) && !seen[$4 " " $3]++ {
                by = ($5 ~ /^\//) ? " [signed-by=" $5 "]" : ""
                print ($2 == cn ? 0 : 1) " deb" by " " $4 " " $3 " main"
            }' | sort -s -k1,1n | cut -d' ' -f2- > "$work/sources.list"
    if [ ! -s "$work/sources.list" ]; then
        echo "apt's sources do not show where the i386 packages of $distro $codename come from." >&2
        echo "(--build host compiles on this system instead)" >&2
        rm -rf "$work"
        exit 1
    fi
    echo "  the i386 build system is made from:"
    sed 's/^/    /' "$work/sources.list"
    others=$(apt-get indextargets --format '$(CODENAME)' 'Created-By: Packages' | sort -u |
                 grep -e '-backports$' | tr '\n' ' ' || true)
    [ -z "$others" ] || echo "  (${others% } is configured here too; the build does not use it)"

    include=
    cp -a "$TOP/relay" "$work/in/"                  # the palette's relay, used by all three
    if [ "$DIRECT" = 1 ]; then cp -a "$TOP/helper-direct" "$work/in/"; fi
    if [ "$IIIMD" = 1 ] || [ "$AUXLIBS" != 0 ]; then
        cp -a "$TOP/helper-iiimd" "$work/in/"       # the aux program uses its compat/ too
        # they link IIIMF's client library, which came with ATOK X3
        mkdir -p "$work/in/iiimf/include" "$work/in/iiimf/lib"
        cp -a /usr/include/iiim "$work/in/iiimf/include/"
        cp -a /usr/lib/libiiimcf.so* /usr/lib/libiiimp.so* "$work/in/iiimf/lib/"
    fi
    if [ "$AUXLIBS" != 0 ]; then
        cp -a "$TOP/aux" "$work/in/"
        include=libx11-dev
    fi
    if [ "${1:-}" = pangox ]; then
        mkdir "$work/in/pangox"
        for spec in $PANGOX_SRC; do
            fetch_pangox "${spec%%:*}" "${spec#*:}" "$work/in/pangox" || { rm -rf "$work"; exit 1; }
        done
        include=fakeroot,debhelper,cdbs,gnome-pkg-tools,dh-autoreconf,pkgconf,libx11-dev,libglib2.0-dev,libpango1.0-dev
    fi

    # root.sh runs as root in the new system, user.sh as nobody
    cat > "$work/in/root.sh" <<'END_OF_ROOT_SH'
set -e
if [ -d /build/iiimf ]; then
    cp -a /build/iiimf/include/iiim /usr/include/
    cp -a /build/iiimf/lib/. /usr/lib/
fi
chown -R nobody /build
runuser -u nobody -- env HOME=/build LC_ALL=C.UTF-8 PATH=/usr/sbin:/usr/bin:/sbin:/bin sh /build/user.sh
END_OF_ROOT_SH
    {
        echo 'set -e'
        echo 'cd /build'
        echo 'if [ -d helper-direct ]; then make -C helper-direct clean all; cp helper-direct/uim-atok-helper-direct out/; fi'
        if [ "$IIIMD" = 1 ]; then
            echo 'make -C helper-iiimd clean all; cp helper-iiimd/uim-atok-helper-iiimd out/'
        fi
        echo 'if [ -d aux ]; then make -C aux clean all; cp aux/uim-atok-aux aux/uim-atok-gtkfix.so out/; fi'
        if [ "${1:-}" = pangox ]; then
            echo 'cd /build/pangox'
            pangox_recipe 'dpkg-buildpackage -us -uc -b -rfakeroot'
            echo "cp ../libpangox-1.0-0_${PANGOX_LOCAL_VERSION}_i386.deb /build/out/"
        fi
    } > "$work/in/user.sh"

    # the proxy settings of this system's apt, if it has any
    apt-config dump | grep -E '^Acquire::https?::Proxy' > "$work/proxy.conf" || true

    set -- --variant=buildd --arch=i386
    [ -z "$include" ] || set -- "$@" "--include=$include"
    [ ! -s "$work/proxy.conf" ] || set -- "$@" "--aptopt=$work/proxy.conf"
    echo "  making the i386 build system and compiling in it (this takes a few minutes)"
    # /dev/null as the target: nothing of the system is kept
    if ! mmdebstrap "$@" \
            --customize-hook='mkdir "$1/build"' \
            --customize-hook="sync-in $work/in /build" \
            --customize-hook='chroot "$1" sh /build/root.sh' \
            --customize-hook="sync-out /build/out $work/out" \
            "$codename" /dev/null "$work/sources.list" > "$work/build.log" 2>&1; then
        tail -n 40 "$work/build.log" >&2
        echo "the build in the i386 system failed; the whole log is $work/build.log" >&2
        echo "(--build host compiles on this system instead)" >&2
        exit 1
    fi
}

PANGOX_TODO=
if [ "$AUXLIBS" != 0 ]; then
    echo "== libraries of ATOK's own GUI programs (--aux, libpangox: $AUXLIBS)"
    candidate() { LC_ALL=C apt-cache policy "$1" 2>/dev/null | grep -q 'Candidate: [^(]'; }
    # GTK+ 2 is libgtk2.0-0t64 from Debian 13 on
    if candidate libgtk2.0-0t64:i386; then gtk=libgtk2.0-0t64:i386; else gtk=libgtk2.0-0:i386; fi
    apt_install "$gtk" libpango-1.0-0:i386 libpangoxft-1.0-0:i386
    have=$(dpkg-query -W -f='${Status} ${Version}\n' libpangox-1.0-0:i386 2>/dev/null |
               sed -n 's/^install ok installed //p')
    if [ "$AUXLIBS" = build ]; then
        if [ "$have" = "$PANGOX_LOCAL_VERSION" ]; then
            echo "  libpangox-1.0-0:i386 $have (built here earlier) is installed"
        elif [ "$BUILD" = host ]; then
            build_pangox_host
        else
            PANGOX_TODO=pangox      # built below, along with the helpers
        fi
    elif [ -n "$have" ]; then
        echo "  libpangox-1.0-0:i386 $have is installed"
    elif candidate libpangox-1.0-0:i386; then
        apt_install libpangox-1.0-0:i386
    else
        # Debian has had no libpangox since Debian 12.  The last package
        # still installs: it depends on libc6, libglib2.0-0, libpango-1.0-0
        # and libx11-6 only.
        tmp=$(mktemp -d)
        chmod 755 "$tmp"
        fetch_pangox "$PANGOX_DEB" "$PANGOX_DEB_SHA256" "$tmp" || { rm -rf "$tmp"; exit 1; }
        apt_install "$tmp/$PANGOX_DEB"
        rm -rf "$tmp"
    fi
fi

if [ "$BUILD" = host ]; then
    echo "== helpers (i386), compiled on this system"
    if [ "$DIRECT" = 1 ]; then
        make -C "$TOP/helper-direct" clean all
        make -C "$TOP/helper-direct" install PREFIX=/usr/local
    fi
    if [ "$IIIMD" = 1 ]; then
        make -C "$TOP/helper-iiimd" clean all
        make -C "$TOP/helper-iiimd" install PREFIX=/usr/local
    fi
    if [ "$AUXLIBS" != 0 ]; then
        make -C "$TOP/aux" clean all
        make -C "$TOP/aux" install PREFIX=/usr/local
    fi
else
    echo "== helpers (i386), compiled in a throwaway i386 system"
    build_in_chroot $PANGOX_TODO
    if [ "$DIRECT" = 1 ]; then
        install -D -m 755 "$CHROOT_OUT/uim-atok-helper-direct" /usr/local/libexec/uim-atok-helper-direct
    fi
    if [ "$IIIMD" = 1 ]; then
        install -D -m 755 "$CHROOT_OUT/uim-atok-helper-iiimd" /usr/local/libexec/uim-atok-helper-iiimd
    fi
    if [ "$AUXLIBS" != 0 ]; then
        install -D -m 755 "$CHROOT_OUT/uim-atok-aux" /usr/local/libexec/uim-atok-aux
        install -D -m 644 "$CHROOT_OUT/uim-atok-gtkfix.so" /usr/local/lib/uim-atok/uim-atok-gtkfix.so
    fi
    if [ -n "$PANGOX_TODO" ]; then
        chmod 755 "$work" "$CHROOT_OUT"
        apt_install "$CHROOT_OUT/libpangox-1.0-0_${PANGOX_LOCAL_VERSION}_i386.deb"
    fi
    rm -rf "$work"
fi

if [ "$AUXLIBS" != 0 ]; then
    ldconfig
    missing=$(for f in /opt/atokx3/lib/client/jsgtkext.so /opt/atokx3/lib/client/xaux/*; do
                  [ -e "$f" ] && ldd "$f"
              done | awk '/not found/ { print $1 }' | sort -u | tr '\n' ' ')
    if [ -z "$missing" ]; then
        echo "  /opt/atokx3/lib/client: every library is found"
    else
        echo "  /opt/atokx3/lib/client still misses: $missing"
    fi
    install -D -m 755 "$TOP/tools/uim-atok-tool" /usr/local/bin/uim-atok-tool
fi
# 0.1.x and 0.2.0 had one helper, under this name.  atok.scm no longer
# looks for it, but a ~/.uim that names it keeps working.
if [ -x /usr/local/libexec/uim-atok-helper-direct ]; then
    ln -sf uim-atok-helper-direct /usr/local/libexec/uim-atok-helper
else
    ln -sf uim-atok-helper-iiimd /usr/local/libexec/uim-atok-helper
fi
install -D -m 644 "$TOP/scm/atok.scm" /usr/local/share/uim-atok/atok.scm
# tells atok.scm where a Wayland window is (docs/windows.md); each user enables it
for f in extension.js metadata.json; do
    install -D -m 644 "$TOP/gnome-shell/uim-atok@omote-masahito.github.io/$f" \
        "/usr/local/share/gnome-shell/extensions/uim-atok@omote-masahito.github.io/$f"
done
install -D -m 755 "$TOP/tools/migrate-userdata.sh" /usr/local/share/uim-atok/migrate-userdata.sh
install -D -m 644 "$TOP/README.md" /usr/local/share/doc/uim-atok/README.md
install -m 644 "$TOP/CHANGELOG.md" "$TOP/CHANGELOG-pre-release.md" /usr/local/share/doc/uim-atok/
install -d -m 755 /usr/local/share/doc/uim-atok/docs
install -m 644 "$TOP"/docs/*.md /usr/local/share/doc/uim-atok/docs/
install -D -m 644 "$TOP/LICENSE" /usr/local/share/doc/uim-atok/LICENSE

# iiimd: the media's checks who connects; the update modules' does not
if [ -x /usr/bin/iiimd ] && ! iiimd_checks_peer /usr/bin/iiimd; then
    echo
    echo "WARNING: /usr/bin/iiimd is the iiimd of JustSystems' update modules (iiimf-server"
    echo "  ...-js3), which does not check who connects: with it, anyone in group iiim can"
    echo "  read and write other users' learning data.  Put back the media's one: run this"
    echo "  again with the media's tarballs as TARBALL_DIR (README)."
    [ "$IIIMD" = 0 ] || echo "  The iiimd backend should not be used until then."
fi

echo
echo "done."
ls /usr/local/libexec/uim-atok-helper-direct /usr/local/libexec/uim-atok-helper-iiimd \
   /usr/local/libexec/uim-atok-aux /usr/local/lib/uim-atok/uim-atok-gtkfix.so \
   /usr/local/bin/uim-atok-tool 2>/dev/null | sed 's/^/  installed: /'
if [ -n "$added" ]; then
    echo "  $added was added to group iiim: log out and in again for that to take effect."
elif [ "$IIIMD" = 1 ]; then
    echo "  Add each user of the iiimd backend to group iiim:  usermod -aG iiim USER  (then log in again)"
fi
echo "  Each user then runs:  $TOP/tools/install-user.sh"
if [ ! -x /usr/local/libexec/uim-atok-helper-iiimd ] && [ -e /etc/systemd/system/iiimd-atok.service ]; then
    echo
    echo "  iiimd-atok.service is installed (uim-atok 0.1.x), but the helper for it is not."
    echo "  To keep iiimd as a second way to ATOK, run again with --backend both."
    echo "  To drop it, see \"アンインストール\" in the README."
fi
