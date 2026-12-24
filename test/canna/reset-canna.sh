#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Hook for test/difftest.py when both helpers are tested with the Canna LE:
# puts cannaserver's dictionaries (where Canna keeps what it learns, system
# dictionary directory included) back to the state of the first call, and
# restarts cannaserver and iiimd.
#
#   sudo test/canna/reset-canna.sh             (as --before-each)
#   sudo test/canna/reset-canna.sh --restore   (when done: same, and drops the saved copy)
#   sudo test/canna/reset-canna.sh --options   (prints options for the direct helper)
set -eu
[ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
WHO=${SUDO_USER:?run with sudo from the account that runs difftest.py}
WHO_UID=$(id -u "$WHO")
DIC=/var/lib/canna/dic
SAVED=/var/lib/canna/dic.saved-by-difftest
TMP=/tmp/uim-atok-difftest-$WHO_UID
HAVE_SYSTEMD=0; [ -d /run/systemd/system ] && HAVE_SYSTEMD=1

if [ "${1:-}" = "--options" ]; then
    # no sandbox: Canna reads /var/lib/canna and ~/.canna, which the engine's
    # sandbox (made for ATOK) does not allow
    echo "--idle 1 --no-sandbox --data-dir $TMP/data --runtime-dir $TMP/rt"
    exit 0
fi

# what is in /tmp is done as the user: root would follow what others put there
as_user() { runuser -u "$WHO" -- "$@"; }

pkill -u "$WHO_UID" -f "uim-atok-helper-direct --engine .*$TMP/" 2>/dev/null || true
if [ $HAVE_SYSTEMD = 1 ]; then systemctl stop iiimd-atok canna 2>/dev/null || true
else pkill -x iiimd || true; pkill -x cannaserver || true; fi
sleep 0.3
[ -d "$SAVED" ] || cp -a "$DIC" "$SAVED"
rm -rf "$DIC"
as_user rm -rf "$TMP"
cp -a "$SAVED" "$DIC"
if [ "${1:-}" = "--restore" ]; then
    rm -rf "$SAVED"
else
    as_user mkdir -m 700 "$TMP" "$TMP/rt"
fi
if [ $HAVE_SYSTEMD = 1 ]; then
    systemctl start canna iiimd-atok
else
    /usr/sbin/cannaserver -u canna >/dev/null 2>&1
    install -d -m 750 -o iiim -g iiim /run/iiim
    (runuser -u iiim -- env LANG=ja_JP.UTF-8 /usr/bin/iiimd -nodaemon >/dev/null 2>&1 &)
fi
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
    [ -S /run/iiim/.iiimp-unix/9010 ] && [ -S /tmp/.iroha_unix/IROHA ] && break
    sleep 0.2
done
sleep 0.3
