#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Copy the ATOK user data (user dictionary, learning, style files) from one
# helper's place to the other's.  The two helpers do not share it:
#
#   iiimd   /var/lib/iiim/le/atokx3/users/<user>/   (owned by iiim, mode 0700)
#   direct  ~/.local/share/uim-atok/<user>/          (yours)
#
#   ./tools/migrate-userdata.sh [to-direct|to-iiimd] [--replace]
#
#   to-direct (default)  iiimd's data -> the direct helper's
#   to-iiimd             the direct helper's data -> iiimd's
#   --replace            the destination has data already: move that aside
#                        and copy
#
# Run it as the user, not as root; it calls sudo where iiimd's directory is
# involved, because that cannot be read otherwise.  The source stays where
# it is.  Nothing may be using either copy meanwhile: iiimd has to be
# stopped, and the engine of the direct helper must have left.
set -eu

DIR=to-direct
REPLACE=0
for a in "$@"; do
    case $a in
        to-direct|to-iiimd) DIR=$a ;;
        --replace) REPLACE=1 ;;
        *) echo "usage: $0 [to-direct|to-iiimd] [--replace]" >&2; exit 1 ;;
    esac
done

if [ "$(id -u)" = 0 ]; then
    echo "run this as the user whose data is to be copied, not as root" >&2
    exit 1
fi
ME=$(id -un)
IIIMD_DATA=/var/lib/iiim/le/atokx3/users/$ME
# as the engine has it: a path that is not absolute does not count
BASE=$HOME/.local/share/uim-atok
case ${XDG_DATA_HOME:-} in /*) BASE=$XDG_DATA_HOME/uim-atok ;; esac
case ${UIM_ATOK_DATA:-} in /*) BASE=$UIM_ATOK_DATA ;; esac
DIRECT_DATA=$BASE/$ME

# iiimd writes its files while somebody types (and reads them when the
# next application connects); copy them at rest.
if pgrep -x iiimd >/dev/null 2>&1; then
    echo "iiimd is running.  Stop it first:  sudo systemctl stop iiimd-atok" >&2
    [ "$DIR" = to-iiimd ] && echo "(and start it again afterwards)" >&2
    exit 1
fi

mkdir -p "$BASE"
chmod 700 "$BASE"
# The engine holds this lock while it has the data open.  Hold it for the
# copy; if an engine runs, it leaves 30 s after the last application using
# ATOK is closed.
exec 9> "$BASE/engine.lock"
if ! flock -n 9; then
    echo "the ATOK engine of the direct helper is running.  Close the applications" >&2
    echo "that use ATOK, wait half a minute and run this again." >&2
    exit 1
fi

stamp=$(date +%Y%m%d-%H%M%S)
if [ "$DIR" = to-direct ]; then
    if ! sudo test -d "$IIIMD_DATA"; then
        echo "nothing to copy: $IIIMD_DATA does not exist" >&2
        exit 1
    fi
    if [ -e "$DIRECT_DATA" ]; then
        if [ "$REPLACE" != 1 ]; then
            echo "$DIRECT_DATA exists already (ATOK has been used with the direct helper)." >&2
            echo "Run again with --replace to move it aside and copy iiimd's data." >&2
            exit 1
        fi
        mv "$DIRECT_DATA" "$DIRECT_DATA.before-migration.$stamp"
        echo "moved the present data to $DIRECT_DATA.before-migration.$stamp"
    fi
    echo "copying $IIIMD_DATA -> $DIRECT_DATA (sudo)"
    sudo cp -a "$IIIMD_DATA" "$DIRECT_DATA"
    sudo chown -R "$(id -u):$(id -g)" "$DIRECT_DATA"
    chmod 700 "$DIRECT_DATA"
    echo "done: $(find "$DIRECT_DATA" -type f | wc -l) files."
else
    if [ ! -d "$DIRECT_DATA" ]; then
        echo "nothing to copy: $DIRECT_DATA does not exist" >&2
        exit 1
    fi
    if ! id iiim >/dev/null 2>&1; then
        echo "there is no user iiim: the iiimd backend is not installed" >&2
        exit 1
    fi
    # iiimd (user iiim) would follow them to other places than you do
    links=$(find "$DIRECT_DATA" -type l)
    if [ -n "$links" ]; then
        echo "not copied: the data has symbolic links, which iiimd cannot use as you do:" >&2
        echo "$links" >&2
        exit 1
    fi
    if sudo test -e "$IIIMD_DATA"; then
        if [ "$REPLACE" != 1 ]; then
            echo "$IIIMD_DATA exists already (ATOK has been used through iiimd)." >&2
            echo "Run again with --replace to move it aside and copy the direct helper's data." >&2
            exit 1
        fi
        sudo mv "$IIIMD_DATA" "$IIIMD_DATA.before-migration.$stamp"
        echo "moved the present data to $IIIMD_DATA.before-migration.$stamp"
    fi
    echo "copying $DIRECT_DATA -> $IIIMD_DATA (sudo)"
    sudo install -d -m 755 -o iiim -g iiim /var/lib/iiim /var/lib/iiim/le /var/lib/iiim/le/atokx3 \
        /var/lib/iiim/le/atokx3/users
    sudo cp -a "$DIRECT_DATA" "$IIIMD_DATA"
    sudo chown -R iiim:iiim "$IIIMD_DATA"
    sudo chmod 700 "$IIIMD_DATA"
    echo "done: $(sudo find "$IIIMD_DATA" -type f | wc -l) files.  Start iiimd again:  sudo systemctl start iiimd-atok"
fi
echo "The source was left as it is."
