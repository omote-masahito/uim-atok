#!/bin/sh
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
#
# build-uim-1.9.6.sh: builds Debian 13's uim 1.9.6 with the patch that lets
# a bridge tell an input method where the text cursor is
# (uim_set_cursor_location; uim-1.9.6-cursor-location.patch) and with
# upstream's fix of the GTK+ 3 candidate window on Wayland (commit 12318a8;
# uim-1.9.6-candwin-wayland-12318a8.patch) and a fix of a crash while the
# Scheme files are read (uim-1.9.6-require-gc.patch), and installs it beside
# the uim of the system, in PREFIX (/opt/uim-196).  The packages
# of the system are not changed.  Only libuim, its Scheme files and
# plugins, the GTK+ 3 module and uim-xim are of use from PREFIX.
#
#   ./build-uim-1.9.6.sh [SOURCE-DIR]
#
# SOURCE-DIR: an unpacked uim 1.9.6 source (apt-get source uim).  Without
# it, the script runs `apt-get source uim' in a new directory, which needs
# a deb-src line for trixie.  Environment: PREFIX, SUDO (default sudo; set
# SUDO= when running as root), NO_DEPS=1 to skip installing the packages
# needed for the build.
#
# Afterwards (see README, "ATOK 自身の窓"):
#   PREFIX/bin/uim-cursor-run gedit     a GTK+ 3 application with PREFIX's module
#   pkill -x uim-xim; PREFIX/bin/uim-xim &     uim-xim of PREFIX
# The programs find PREFIX's libraries by their RUNPATH; LD_LIBRARY_PATH is
# not needed.
set -eu

PREFIX=${PREFIX:-/opt/uim-196}
SUDO=${SUDO-sudo}
here=$(cd "$(dirname "$0")" && pwd)
patch=$here/uim-1.9.6-cursor-location.patch
fix=$here/uim-1.9.6-candwin-wayland-12318a8.patch
gcfix=$here/uim-1.9.6-require-gc.patch
multiarch=$(dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || echo x86_64-linux-gnu)

say() { printf '== %s\n' "$*"; }

if [ "${NO_DEPS:-}" != 1 ]; then
    say "packages for the build"
    $SUDO apt-get install -y --no-install-recommends \
        build-essential pkg-config dpkg-dev intltool gettext \
        libgcroots-dev libgtk-3-dev libx11-dev libxext-dev libxft-dev \
        libexpat1-dev libanthy-dev libm17n-dev
fi

if [ $# -ge 1 ]; then
    src=$(cd "$1" && pwd)
else
    work=$(mktemp -d "${TMPDIR:-/tmp}/uim-196.XXXXXX")
    say "source (apt-get source uim) in $work"
    (cd "$work" && apt-get source uim)
    src=$(ls -d "$work"/uim-1.9.6 2>/dev/null || true)
    [ -n "$src" ] || { echo "no uim-1.9.6 in $work" >&2; exit 1; }
fi
[ -f "$src/uim/uim.c" ] || { echo "$src is not a uim source" >&2; exit 1; }

say "patch"
if grep -q uim_set_cursor_location "$src/uim/uim.h"; then
    echo "  already applied"
else
    (cd "$src" && patch -p1 --forward < "$patch")
fi
if grep -q set_transient_for_if_changed "$src/gtk3/immodule/gtk-im-uim.c"; then
    echo "  12318a8 already applied"
else
    (cd "$src" && patch -p1 --forward < "$fix")
fi
if grep -q filename_root "$src/sigscheme/src/module-sscm-ext.c"; then
    echo "  require-gc already applied"
else
    (cd "$src" && patch -p1 --forward < "$gcfix")
fi

say "configure (prefix $PREFIX)"
cd "$src"
./configure --prefix="$PREFIX" --libdir="$PREFIX/lib/$multiarch" \
    --libexecdir="$PREFIX/lib/uim" --sysconfdir="$PREFIX/etc" \
    --with-libgcroots=installed --with-anthy-utf8 --with-m17nlib --with-x \
    --without-gtk2 --with-gtk3 \
    --without-qt4 --without-qt4-immodule --without-qt5 --without-qt5-immodule \
    --without-qt6 --without-qt6-immodule --with-expat \
    --disable-dict --disable-gnome-applet --disable-gnome3-applet \
    --disable-kde4-applet --disable-fep --disable-emacs >configure.out 2>&1 \
    || { tail -30 configure.out >&2; exit 1; }

say "make"
make -j"$(nproc)" >make.out 2>&1 || { tail -30 make.out >&2; exit 1; }

say "install into $PREFIX"
$SUDO make install >install.out 2>&1 || { tail -30 install.out >&2; exit 1; }

say "GTK+ 3 module list for $PREFIX"
query=
for q in /usr/lib/$multiarch/libgtk-3-0t64/gtk-query-immodules-3.0 \
         /usr/lib/$multiarch/libgtk-3-0/gtk-query-immodules-3.0 \
         "$(command -v gtk-query-immodules-3.0 2>/dev/null || true)"; do
    [ -n "$q" ] && [ -x "$q" ] && { query=$q; break; }
done
[ -n "$query" ] || { echo "gtk-query-immodules-3.0 not found" >&2; exit 1; }
module=$PREFIX/lib/$multiarch/gtk-3.0/3.0.0/immodules/im-uim.so
$SUDO mkdir -p "$PREFIX/etc/gtk-3.0"
"$query" "$module" | $SUDO tee "$PREFIX/etc/gtk-3.0/immodules.cache" >/dev/null

# a GTK+ 3 application with this uim
$SUDO tee "$PREFIX/bin/uim-cursor-run" >/dev/null <<EOF
#!/bin/sh
# runs a command with the GTK+ 3 input module of the uim in $PREFIX
GTK_IM_MODULE_FILE=$PREFIX/etc/gtk-3.0/immodules.cache
GTK_IM_MODULE=uim
export GTK_IM_MODULE_FILE GTK_IM_MODULE
exec "\$@"
EOF
$SUDO chmod 755 "$PREFIX/bin/uim-cursor-run"

say "done"
echo "  libuim:     $(ls "$PREFIX/lib/$multiarch"/libuim.so.8.* | head -1)"
echo "  GTK+ 3:     $PREFIX/bin/uim-cursor-run gedit"
echo "  uim-xim:    pkill -x uim-xim; $PREFIX/bin/uim-xim &"
