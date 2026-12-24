# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
#
# Finding ATOK X3's files on its media and in JustSystems' modules for it:
# sourced by install-system.sh and atokx3-install.  POSIX sh.
#
# Uses these variables of the script that sources it:
#   SRC          the directory searched for the tarballs (the media's
#                bin/tarball, or the media itself)
#   UPDATE_ARG   --update's PATH (may be empty)
#   GTK216_ARG   --gtk216's PATH (may be empty)
#   UPDATE_TMP   an empty directory, made in the main shell, for the ATOK
#                part taken out of atokx3up2.tar.gz
# and sets UPDATE_TAR (find_update_tar) and GTK216_TAR (find_gtk216_tar).
# On a problem it says what and exits.

# The directory to search when $1 is given: the media's bin/tarball when
# $1 is the media's top (or its ATOKX3 directory), else $1 itself.
media_tarball_dir() {
    for d in "$1/ATOKX3/bin/tarball" "$1/bin/tarball"; do
        if [ -d "$d" ]; then echo "$d"; return; fi
    done
    echo "$1"
}

# Paths on stdin, ordered by the version in their file names (lowest first;
# the directories they are in do not count).
by_version() {
    while IFS= read -r p; do printf '%s\t%s\n' "${p##*/}" "$p"; done | sort -V -k1,1 | cut -f2-
}

# Find one tarball by glob under $SRC (subdirectories such as IIIMF/ too).
# If several versions match, the highest one wins.
find_tar() {
    f=$(find "$SRC" -maxdepth 4 -type f -name "$1" 2>/dev/null | by_version | tail -1)
    if [ -z "$f" ]; then
        echo "missing: $1 under $SRC" >&2
        echo "tarballs found there:" >&2
        find "$SRC" -maxdepth 4 -type f -name '*.t*gz' 2>/dev/null | sed 's/^/  /' >&2
        exit 1
    fi
    echo "$f"
}

# Does this iiimd check who connects to it?  The media's iiimd compares the
# user name a client gives with the uid of the process at the other end of
# the socket (SO_PEERCRED, by getsockopt).  The one in JustSystems' update
# modules (iiimf-server ...-js3, in atokx3up2 and atokx3dpkg1158) does not:
# it takes the name as given, and anyone who can reach its socket can use
# any user's learning data (README).
iiimd_checks_peer() {
    grep -a -q getsockopt "$1"
}

# The iiimf-server tarball, highest version first, of those whose iiimd
# checks who connects.
find_server_tar() {
    found=
    list=$(find "$SRC" -maxdepth 4 -type f -name "$1" 2>/dev/null | by_version | tac)
    old_ifs=$IFS; IFS='
'
    for f in $list; do
        IFS=$old_ifs
        if tar xzOf "$f" --wildcards '*usr/bin/iiimd' 2>/dev/null | grep -a -q getsockopt; then
            found=$f; break
        fi
        echo "  skipping $f: its iiimd does not check who connects (README)" >&2
    done
    IFS=$old_ifs
    if [ -z "$found" ]; then
        echo "missing: an iiimf-server tarball whose iiimd checks who connects, under $SRC" >&2
        echo "(the one on the ATOK X3 media; not the one of JustSystems' update modules)" >&2
        exit 1
    fi
    echo "$found"
}

# JustSystems' update module for ATOK X3 (atokx3up2.tar.gz): its ATOK part,
# atokxup-20*.i386.tar.gz, if SRC has it, or else the one inside
# atokx3up2.tar.gz.  Nothing else of the module is used (README).  Sets
# UPDATE_TAR (empty: no update).  Run in this shell, not in $(...).
# the ATOK part out of the module's own tarball $1 (into UPDATE_TMP, made
# beforehand in the main shell: this runs in $(...))
update_from_module() {
    tar xzf "$1" -C "$UPDATE_TMP" --wildcards '*/bin/ATOK/atokxup-20*i386*tar*gz' 2>/dev/null || true
    find "$UPDATE_TMP" -type f -name 'atokxup-20*i386*tar*gz' | by_version | tail -1
}
# the ATOK part under directory $1, or out of a module's tarball there
update_in_dir() {
    f=$(find "$1" -maxdepth 4 -type f -name '*atokxup-20*i386*tar*gz' 2>/dev/null | by_version | tail -1)
    if [ -z "$f" ]; then
        outer=$(find "$1" -maxdepth 4 -type f -name '*atokx3up*.tar.gz' 2>/dev/null | by_version | tail -1)
        [ -z "$outer" ] || f=$(update_from_module "$outer")
    fi
    echo "$f"
}
find_update_tar() {
    UPDATE_TAR=
    if [ -n "$UPDATE_ARG" ]; then
        if [ -d "$UPDATE_ARG" ]; then
            UPDATE_TAR=$(update_in_dir "$UPDATE_ARG")
        elif [ -f "$UPDATE_ARG" ]; then
            # the module's own tarball has the ATOK part inside; else it is that part
            if tar tzf "$UPDATE_ARG" 2>/dev/null | grep -q '/bin/ATOK/atokxup-20[^/]*i386[^/]*tar[^/]*gz$'; then
                UPDATE_TAR=$(update_from_module "$UPDATE_ARG")
            else
                case ${UPDATE_ARG##*/} in
                    *atokxup-20*i386*tar*gz) UPDATE_TAR=$UPDATE_ARG ;;
                    *) echo "--update: $UPDATE_ARG is not ATOK X3's update module" \
                            "(atokx3up2.tar.gz or the atokxup-20*i386*tar*gz in it)" >&2; exit 1 ;;
                esac
            fi
        else
            echo "--update: no such file or directory: $UPDATE_ARG" >&2; exit 1
        fi
        if [ -z "$UPDATE_TAR" ]; then
            echo "--update: no ATOK part of the update module (atokxup-20*i386*tar*gz) in $UPDATE_ARG" >&2
            exit 1
        fi
    elif [ -n "$SRC" ]; then
        UPDATE_TAR=$(update_in_dir "$SRC")
    fi
}

# JustSystems' module for GTK+ 2.16 (--gtk216): sets GTK216_TAR.  It holds
# one file, /opt/atokx3/lib/client/jsgtkext.so, which (unlike the media's)
# sets the orientation of its boxes itself (gtk_orientable_set_orientation;
# README).  Anything else is refused before anything is written.
JSGTKEXT_MEMBER=opt/atokx3/lib/client/jsgtkext.so
find_gtk216_tar() {
    GTK216_TAR=
    [ -n "$GTK216_ARG" ] || return 0
    if [ -d "$GTK216_ARG" ]; then
        GTK216_TAR=$(find "$GTK216_ARG" -maxdepth 4 -type f -name '*atokx3gtk216*.tar*gz' 2>/dev/null | by_version | tail -1)
        if [ -z "$GTK216_TAR" ]; then
            echo "--gtk216: no atokx3gtk216*.tar.gz in $GTK216_ARG" >&2; exit 1
        fi
    elif [ -f "$GTK216_ARG" ]; then
        GTK216_TAR=$GTK216_ARG
    else
        echo "--gtk216: no such file or directory: $GTK216_ARG" >&2; exit 1
    fi
    files=$(tar tzf "$GTK216_TAR" 2>/dev/null | grep -v '/$' | sed -e 's|^\./||') || true
    if [ "$files" != "$JSGTKEXT_MEMBER" ]; then
        echo "--gtk216: $GTK216_TAR is not ATOK X3's module for GTK+ 2.16" \
             "(it should hold /$JSGTKEXT_MEMBER and nothing else)" >&2
        exit 1
    fi
    if ! tar xzOf "$GTK216_TAR" --wildcards "*$JSGTKEXT_MEMBER" | grep -a -q gtk_orientable_set_orientation; then
        echo "--gtk216: the jsgtkext.so in $GTK216_TAR is not the one for GTK+ 2.16" >&2
        exit 1
    fi
}

# The update must only hold files of ATOK (/opt/atokx3).
check_update_tarball() {
    check_tarball "$1"
    if tar tzf "$1" | sed -e 's|^\./||' | grep -v '^$' | grep -v -q '^opt/\(atokx3\(/.*\)\?\)\?$'; then
        echo "refusing $1: it has files outside /opt/atokx3" >&2
        exit 1
    fi
}

# What the tarballs of ATOK X3 and its IIIMF hold: whole member paths,
# without a leading ./ and a trailing /
MEDIA_MEMBERS='etc|etc/opt|etc/opt/atokx3(/.*)?|etc/iiim(/.*)?|opt|opt/atokx3(/.*)?'
MEDIA_MEMBERS="$MEDIA_MEMBERS|usr|usr/bin|usr/bin/(iiimd|iiimf-[^/]*)|usr/include|usr/include/iiim(/.*)?"
MEDIA_MEMBERS="$MEDIA_MEMBERS|usr/lib|usr/lib/iiim(/.*)?|usr/lib/libiiim[^/]*|usr/lib/pkgconfig|usr/lib/pkgconfig/iiimf-[^/]*"
MEDIA_MEMBERS="$MEDIA_MEMBERS|usr/libexec|usr/libexec/iiimf-[^/]*|usr/share|usr/share/iiim(/.*)?"
MEDIA_MEMBERS="$MEDIA_MEMBERS|var|var/(log|run)|var/(log|run)/iiim(/.*)?"

# Look at a tarball before anything is written: it is unpacked over /.
check_tarball() {
    echo "  $1"
    tar tzf "$1" >/dev/null || { echo "refusing $1: cannot read it" >&2; exit 1; }
    if tar tzf "$1" | grep -E -q '(^|/)\.\.(/|$)'; then
        echo "refusing $1: it has a member path containing '..'" >&2
        exit 1
    fi
    bad=$(tar tzf "$1" | sed -e 's|^\./||' -e 's|/$||' -e '/^$/d' | grep -v -x -E "$MEDIA_MEMBERS" | head -n 3) || true
    if [ -n "$bad" ]; then
        echo "refusing $1: it has files that are not ATOK X3's or its IIIMF's:" >&2
        echo "$bad" >&2
        exit 1
    fi
    # links lead to a name beside them (libiiimp.so): one that leads
    # elsewhere could take what is unpacked next out of the places above
    if LC_ALL=C tar tvzf "$1" | grep -E -q '^h|^l.* -> (.*/.*|\.\.?)$'; then
        echo "refusing $1: it has a link that leads out of its directory" >&2
        exit 1
    fi
    tops=$(tar tzf "$1" | sed -e 's|^\./||' -e 's|/.*||' | sort -u | tr '\n' ' ')
    echo "    top level: $tops"
    for d in $tops; do
        if [ -L "/$d" ]; then
            echo "    note: /$d is a symlink on this system; it stays one"
        fi
    done
}

# libpangox (source package pangox-compat) 0.0.2-5.1, the last one Debian
# had (Debian 11), which ATOK's windows are linked with: its i386 package.
# The checksums are the ones in Debian 11's signed package and source
# indices (install-system.sh has the source package's).  The files are
# looked for on a current mirror first; once Debian 11 has left the
# mirrors, snapshot.debian.org still has them.
PANGOX_MIRRORS="http://deb.debian.org/debian
https://snapshot.debian.org/archive/debian/20230101T000000Z"
PANGOX_POOL=pool/main/p/pangox-compat
PANGOX_DEB=libpangox-1.0-0_0.0.2-5.1_i386.deb
PANGOX_DEB_SHA256=0a7c9c4bbe54086ea1d2091673ddad06516a1cc61608f42e69abbc0d93914598

# fetch_pangox FILE SHA256 DIR: FILE of pangox-compat into DIR, checked
fetch_pangox() {
    for mirror in $PANGOX_MIRRORS; do
        echo "  fetching $mirror/$PANGOX_POOL/$1"
        if /usr/lib/apt/apt-helper download-file "$mirror/$PANGOX_POOL/$1" "$3/$1" "SHA256:$2"; then
            return 0
        fi
        rm -f "$3/$1"
    done
    echo "could not fetch $1 (SHA256 $2)." >&2
    echo "Get it from a Debian 11 mirror or snapshot.debian.org." >&2
    return 1
}
