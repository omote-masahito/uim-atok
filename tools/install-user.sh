#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Register the "atok" IM for the current user's uim (~/.uim.d/plugin).
set -eu
SCM=/usr/local/share/uim-atok/atok.scm
[ -r "$SCM" ] || SCM=$(cd "$(dirname "$0")/.." && pwd)/scm/atok.scm
# uim 1.8 looks for plugins in ~/.uim.d/plugin
DIR="$HOME/.uim.d/plugin"
mkdir -p "$DIR"
install -m 644 "$SCM" "$DIR/atok.scm"
uim-module-manager --register atok --path "$DIR"
echo "registered.  Select \"ATOK\" in uim-pref-gtk3 (or uim-im-switcher), then re-login."

DIRECT=/usr/local/libexec/uim-atok-helper-direct
IIIMD=/usr/local/libexec/uim-atok-helper-iiimd
if [ -x "$DIRECT" ] && [ -x "$IIIMD" ]; then
    echo "both helpers are installed; the direct one is used unless ~/.uim has"
    echo "    (define atok-backend 'iiimd)"
fi
# iiimd's socket directory is only open to group iiim
if [ -x "$IIIMD" ] && getent group iiim >/dev/null 2>&1 \
   && ! id -nG | tr ' ' '\n' | grep -qx iiim; then
    echo "note: this session is not in group iiim, so the iiimd helper cannot reach iiimd."
    echo "      sudo usermod -aG iiim \"$(id -un)\"   and log in again."
fi
# the two helpers keep ATOK's learning data in different places
OLD=/var/lib/iiim/le/atokx3/users/$(id -un)
# (as the engine has it: a path that is not absolute does not count)
NEW=$HOME/.local/share/uim-atok
case ${XDG_DATA_HOME:-} in /*) NEW=$XDG_DATA_HOME/uim-atok ;; esac
case ${UIM_ATOK_DATA:-} in /*) NEW=$UIM_ATOK_DATA ;; esac
NEW=$NEW/$(id -un)
if [ -x "$DIRECT" ] && [ -d "$OLD" ] && [ ! -d "$NEW" ]; then
    echo "note: your ATOK learning data so far is iiimd's, in $OLD."
    echo "      To use it with the direct helper:  $(dirname "$0")/migrate-userdata.sh"
fi
