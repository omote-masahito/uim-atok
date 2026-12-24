#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Hook for test/difftest.py: gives both helpers empty ATOK learning data.
#
#   sudo test/reset-atok-data.sh            (as --before-each of difftest.py)
#   sudo test/reset-atok-data.sh --restore  (when you are done testing)
#
# Your own learning data is not deleted:
#  - iiimd keeps it in /var/lib/iiim/le/atokx3/users/<you>/ and that place
#    cannot be changed, so the first call moves the directory aside
#    (<you>.saved-by-difftest) and --restore moves it back;
#  - the direct helper is tested with its own data and runtime directory
#    under /tmp/uim-atok-difftest-<uid>/ (give it the options printed by
#    --options), so ~/.local/share/uim-atok is not touched.
# Do not type with ATOK through iiimd between the first call and --restore:
# what ATOK learns then is thrown away.
set -eu

[ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
WHO=${SUDO_USER:?run with sudo from the account that runs difftest.py}
WHO_UID=$(id -u "$WHO")
OLD=/var/lib/iiim/le/atokx3/users/$WHO
SAVED=$OLD.saved-by-difftest
TMP=/tmp/uim-atok-difftest-$WHO_UID

if [ "${1:-}" = "--options" ]; then
    echo "--idle 1 --data-dir $TMP/data --runtime-dir $TMP/rt"
    exit 0
fi

# what is in /tmp is done as the user: root would follow what others put there
as_user() { runuser -u "$WHO" -- "$@"; }

stop_iiimd() {
    if [ -d /run/systemd/system ]; then systemctl stop iiimd-atok; else pkill -x iiimd || true; fi
}
start_iiimd() {
    if [ -d /run/systemd/system ]; then
        systemctl start iiimd-atok
    else
        # no systemd (a container): start it the way the unit does
        install -d -m 750 -o iiim -g iiim /run/iiim
        (runuser -u iiim -- env LANG=ja_JP.UTF-8 /usr/bin/iiimd -nodaemon >/dev/null 2>&1 &)
    fi
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
        [ -S /run/iiim/.iiimp-unix/9010 ] && return 0
        sleep 0.2
    done
    echo "iiimd did not come up" >&2
    exit 1
}

# the engine of an earlier run of the test (never the user's own engine:
# that one has no --data-dir under /tmp)
pkill -u "$WHO_UID" -f "uim-atok-helper-direct --engine .*$TMP/" 2>/dev/null || true

stop_iiimd
if [ "${1:-}" = "--restore" ]; then
    as_user rm -rf "$TMP"
    if [ -d "$SAVED" ]; then
        rm -rf "$OLD"
        mv "$SAVED" "$OLD"
        echo "restored $OLD"
    fi
    start_iiimd
    exit 0
fi

if [ -d "$OLD" ] && [ ! -d "$SAVED" ]; then
    mv "$OLD" "$SAVED"
    echo "your iiimd-side learning data is now in $SAVED (--restore puts it back)" >&2
fi
rm -rf "$OLD"
as_user rm -rf "$TMP"
as_user mkdir -m 700 "$TMP" "$TMP/rt"
start_iiimd
sleep 0.3
