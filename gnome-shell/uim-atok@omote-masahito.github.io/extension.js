// Copyright (c) 2026 Masahito Omote
// SPDX-License-Identifier: BSD-3-Clause
// See the file LICENSE.
//
// Tells uim-atok where the focused window is.
//
// ATOK's own windows are X11 programs that put themselves at a position on
// the screen, and a Wayland client knows its text cursor only in its own
// window.  The compositor is the only one that knows where that window is,
// so this extension writes it into $XDG_RUNTIME_DIR/uim-atok/focus-window
// while a Wayland window has the focus:
//
//   (PID X Y SCALE)
//
// PID: the client.  X, Y: the top left of its surface in the coordinates of
// X11 (Xwayland).  SCALE: pixels of X11 per 1000 logical pixels of the
// surface.  atok.scm reads it (atok-window-spot).  There is no file while no
// Wayland window has the focus.  Titles, contents and input are not looked at.

import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';
import Mtk from 'gi://Mtk';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

const MOVE_DELAY_MS = 30;

export default class UimAtokExtension extends Extension {
    enable() {
        this._dir = GLib.build_filenamev([GLib.get_user_runtime_dir(), 'uim-atok']);
        this._path = GLib.build_filenamev([this._dir, 'focus-window']);
        this._last = null;
        this._window = null;
        this._timeout = 0;

        global.display.connectObject(
            'notify::focus-window', () => this._focusChanged(),
            // the first X11 window tells the scale of Xwayland
            'window-created', () => this._updateLater(), this);
        global.backend.get_monitor_manager().connectObject(
            'monitors-changed', () => this._updateLater(), this);
        this._focusChanged();
    }

    disable() {
        global.display.disconnectObject(this);
        global.backend.get_monitor_manager().disconnectObject(this);
        this._window?.disconnectObject(this);
        this._window = null;
        if (this._timeout) {
            GLib.source_remove(this._timeout);
            this._timeout = 0;
        }
        this._write(null);
    }

    _focusChanged() {
        this._window?.disconnectObject(this);
        this._window = global.display.focus_window;
        this._window?.connectObject(
            'position-changed', () => this._updateLater(),
            'size-changed', () => this._updateLater(),
            'unmanaging', () => {
                this._window?.disconnectObject(this);
                this._window = null;
                this._update();
            }, this);
        this._update();
    }

    // A window being dragged moves with every frame.
    _updateLater() {
        if (this._timeout)
            return;
        this._timeout = GLib.timeout_add(GLib.PRIORITY_DEFAULT, MOVE_DELAY_MS, () => {
            this._timeout = 0;
            this._update();
            return GLib.SOURCE_REMOVE;
        });
    }

    _update() {
        const window = this._window;
        if (!window || window.get_client_type() !== Meta.WindowClientType.WAYLAND) {
            this._write(null);
            return;
        }
        // with the shadow that the client draws, as the client's coordinates
        const rect = window.get_buffer_rect();
        const x11 = this._x11Scale();
        const scale = this._surfaceScale(window) * x11;
        this._write(`(${window.get_pid()} ${Math.round(rect.x * x11)} ` +
            `${Math.round(rect.y * x11)} ${Math.round(scale * 1000)})\n`);
    }

    // Stage pixels per logical pixel of a surface: 1 when the stage is in
    // logical pixels (scale-monitor-framebuffer), else the monitor's scale.
    _surfaceScale(window) {
        if (St.ThemeContext.get_for_stage(global.stage).scale_factor === 1)
            return 1;
        const monitor = window.get_monitor();
        return monitor < 0 ? 1 : global.display.get_monitor_scale(monitor);
    }

    // X11 pixels per stage pixel (xwayland-native-scaling)
    _x11Scale() {
        const window = global.get_window_actors()
            .map(actor => actor.meta_window)
            .find(w => w?.get_client_type() === Meta.WindowClientType.X11);
        if (!window)
            return 1;
        const size = 1000;
        const rect = new Mtk.Rectangle({x: 0, y: 0, width: size, height: size});
        return window.stage_to_protocol_rect(rect).width / size;
    }

    _write(text) {
        if (text === this._last)
            return;
        this._last = text;
        try {
            if (text === null) {
                GLib.unlink(this._path);
            } else {
                GLib.mkdir_with_parents(this._dir, 0o700);
                // replaces the file at once: a reader never sees half of it
                Gio.File.new_for_path(this._path).replace_contents(
                    new TextEncoder().encode(text), null, false,
                    Gio.FileCreateFlags.PRIVATE | Gio.FileCreateFlags.REPLACE_DESTINATION,
                    null);
            }
        } catch (e) {
            console.warn(`uim-atok: ${this._path}: ${e.message}`);
        }
    }
}
