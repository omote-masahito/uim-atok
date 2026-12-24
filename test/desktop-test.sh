#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
# Try uim-atok on the desktop of the linux-use plugin of Claude Code (a
# headless labwc with Xwayland), apart from the engine, the settings and
# the learning data of the user.
#
#   test/desktop-test.sh [--helper PATH] [--keep] [-- COMMAND [ARG...]]
#
# Without a COMMAND it builds test/gtkview.c and opens it twice: as a
# Wayland client ("atok-wayland") and as an X11 client ("atok-x11").  A
# COMMAND is run instead, with the same environment.  Shift+Space turns ATOK
# on.  The script ends when the programs do, or on Ctrl+C or SIGTERM, and
# then stops everything that was started in its environment.
#
#   --helper PATH  the direct helper to test, e.g. a freshly built one
#                  (default: the installed one)
#   --keep         don't delete the temporary directory (logs, ATOK's data)
#
# atok.scm is this tree's.  uim-atok-tool, uim-atok-aux and
# uim-atok-gtkfix.so are the installed ones.  ~/.uim is not read, but
# ~/.uim.d/customs is (the keys, for example).
set -eu

fail() { echo "desktop-test: $*" >&2; exit 1; }

TREE=$(cd "$(dirname "$0")/.." && pwd)
HELPER=/usr/local/libexec/uim-atok-helper-direct
KEEP=
while [ $# -gt 0 ]; do
    case $1 in
    --helper) [ $# -ge 2 ] || fail "--helper needs a path"; HELPER=$2; shift 2 ;;
    --keep) KEEP=1; shift ;;
    --) shift; break ;;
    -h|--help) sed -n '5,23s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) fail "unknown argument: $1 (a command goes after --)" ;;
    esac
done
[ -x "$HELPER" ] || fail "no helper at $HELPER"
HELPER=$(realpath "$HELPER")

REAL_RT=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}
STATE=$REAL_RT/linux-use/desktop.json
[ -r "$STATE" ] || fail "the linux-use desktop is not running (/linux-use:desktop up)"
state() { sed -n "s/^ *\"$1\": *\"\\([^\"]*\\)\".*/\\1/p" "$STATE"; }
WL=$(state wayland_display)
X=$(state display)
[ -n "$WL" ] && [ -S "$REAL_RT/$WL" ] || fail "no Wayland socket of the linux-use desktop; restart it"
[ -n "$X" ] || fail "the linux-use desktop has no X display"

# a short path: the engine's socket must fit sockaddr_un
TMP=$(mktemp -d /tmp/uim-atok-desktop.XXXXXX)
mkdir -m 700 "$TMP/rt" "$TMP/data"

# Everything started below, daemons too, has this XDG_RUNTIME_DIR.
ours() {
    for p in $(pgrep -u "$(id -u)"); do
        if { tr '\0' '\n' <"/proc/$p/environ"; } 2>/dev/null | grep -qxF "XDG_RUNTIME_DIR=$TMP/rt"; then
            echo "$p"
        fi
    done
}
cleanup() {
    trap - EXIT
    trap '' INT TERM HUP
    for sig in TERM KILL; do
        pids=$(ours)
        [ -n "$pids" ] || break
        kill -s "$sig" $pids 2>/dev/null || true
        for i in 1 2 3 4 5 6 7 8 9 10; do
            [ -n "$(ours)" ] || break
            sleep 0.2
        done
    done
    if [ -n "$KEEP" ]; then echo "kept: $TMP"; else rm -rf "$TMP"; fi
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP

# UIM_IM_ENGINE does not choose the input method unless uim is built for
# debugging, and another one (Anthy) may well be the first of the user's.
cat >"$TMP/uim.scm" <<END
(define default-im-name 'atok)
(define atok-backend 'direct)
(define atok-helper-command "$HELPER")
(set! uim-plugin-scm-load-path (cons "$TREE/scm" uim-plugin-scm-load-path))
(require-module "atok")
END

if [ $# -eq 0 ]; then
    gcc -o "$TMP/gtkview" "$TREE/test/gtkview.c" $(pkg-config --cflags --libs gtk+-3.0) ||
        fail "cannot build test/gtkview.c (libgtk-3-dev?)"
fi

# clients and daemons only: this shell's own environment must not match ours()
run() {
    env -u XAUTHORITY -u UIM_ATOK_DATA -u LIBUIM_VANILLA \
        XDG_RUNTIME_DIR="$TMP/rt" XDG_DATA_HOME="$TMP/data" \
        WAYLAND_DISPLAY="$REAL_RT/$WL" DISPLAY="$X" \
        GTK_IM_MODULE=uim QT_IM_MODULE=uim XMODIFIERS=@im=none \
        LIBUIM_USER_SCM_FILE="$TMP/uim.scm" "$@"
}
if [ $# -gt 0 ]; then
    run "$@" &
else
    run GDK_BACKEND=wayland GTKVIEW_TITLE=atok-wayland GTKVIEW_LOG="$TMP/wayland.log" "$TMP/gtkview" &
    sleep 1     # else each may start a uim-helper-server, and one is out of reach
    run GDK_BACKEND=x11 GTKVIEW_TITLE=atok-x11 GTKVIEW_POS=100,480 GTKVIEW_LOG="$TMP/x11.log" "$TMP/gtkview" &
fi
echo "directory: $TMP (*.log: the text of the windows, rt/uim-atok/engine.log)"

# With the palette, the engine starts when a text field gains the focus.
i=0
while [ $i -lt 50 ] && [ ! -S "$TMP/rt/uim-atok/engine" ]; do sleep 0.2; i=$((i + 1)); done
if [ -S "$TMP/rt/uim-atok/engine" ]; then
    echo "ready: ATOK's engine is running"
else
    echo "warning: ATOK's engine has not started; until it does, what converts is not ATOK" >&2
fi
wait
