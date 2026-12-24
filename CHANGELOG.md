# uim-atok changelog

Changes before the first public release, 0.1.3 to 0.6.0, are in
CHANGELOG-pre-release.md (in Japanese).

## Unreleased

* ATOK's own windows at the text cursor of Wayland applications (GTK 3)
  on GNOME Shell 48, with the extension in `gnome-shell/`.
* `uim-patch/`: `uim_set_cursor_location()` takes the origin of the
  location (the screen or the window). uim must be rebuilt. The uim
  patched with 0.9.0's still works for X11 applications.
* `uim-patch/`: uim 1.9.6 is also built with upstream's fix 12318a8 for
  the GTK 3 candidate window on Wayland.
* `uim-patch/`: fix a crash of uim 1.9.6 built this way while it read its
  Scheme files, in programs that run with `LD_LIBRARY_PATH` set: the GC
  collected the argument of `require` in use. uim must be rebuilt.
* ATOK's notes and homonym usage windows grow with the resolution of the
  fonts (`uim-atok-gtkfix.so`), so the notes aren't cut off on a scaled
  display.
* No more "Failed to load module" messages of GTK+ 2 from ATOK's windows
  for the modules that GNOME asks for and that aren't there for i386
  (`uim-atok-gtkfix.so`).
* Fix a crash of ATOK's windows after "next page" ([End]) of the notes
  window with GTK+ 2.24 (`uim-atok-gtkfix.so`).
* ATOK's palette and the buttons of its windows also grow with the
  resolution of the fonts, and the notes and homonym usage windows are as
  high as their text needs.
* The window of the homonym usage no longer comes back, and stays, after the
  candidate window was closed.
* direct: the engine no longer crashes now and then, losing the
  composition, after ATOK's windows (`uim-atok-aux`) and the applications
  were restarted together.
* ATOK's own windows are opened with the helper's `atok-helper-args`
  (`uim-atok-tool ... -- HELPER-OPTION...`). With another `--data-dir`,
  `--runtime-dir` or `--server` they belonged to another ATOK.
* What ATOK's character palette commits for one application no longer goes
  to another one that opens a window of ATOK, or is used, before the first
  has taken it.
* `uim-atok-aux` refuses an IIIMF server that the client library reached
  over TCP instead of the unix socket (`--allow-tcp` permits it).
* direct: ATOK's palette and its windows at the text cursor also come when
  the engine could not be started at first and could later.
* direct: an engine no longer takes the socket away from another one that
  runs with other user data.
* direct: fix memory errors in the IML library with a preedit of more than
  512 characters or more than 5 attributes on one of them (not known to
  happen with ATOK).
* Fix a use after free in ATOK's windows when a notes window is destroyed
  (`uim-atok-gtkfix.so`).
* `install-system.sh`, `atokx3-install`: refuse tarballs with files or links
  outside the places of ATOK X3 and its IIIMF, and stop when apt cannot tell
  what it would remove.
* `migrate-userdata.sh` ignores a `UIM_ATOK_DATA` that is not an absolute
  path, as the engine does, and doesn't copy symbolic links to iiimd.
* No more warnings when ATOK's palette is dragged and when the character
  palette is opened.

## 0.9.0

* Initial release on GitHub (functionally the same as pre-release 0.6.0).
