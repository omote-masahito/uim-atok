/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* GTK3 test client: types a key script into a GtkTextView through the uim
 * immodule and takes compositor screenshots, to see where uim-gtk3 places
 * its candidate window on Wayland.
 *   wltest "SCRIPT"   Z=Zenkaku_Hankaku  _=space  .=Return  B=BackSpace
 *                     E=Escape  S=screenshot  others=literal key
 *   environment: USE_VTE=1 (a VTE terminal instead of a GtkTextView),
 *   SHOT_CMD (screenshot command, %02d = number), STEP_MS (ms between keys) */
#include <gtk/gtk.h>
#include <vte/vte.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static GtkWidget *view;
static const char *script;
static int pos = 0, shot = 0;

static void send_key(guint keyval, gboolean press) {
    GdkWindow *win = GTK_IS_TEXT_VIEW(view)
        ? gtk_text_view_get_window(GTK_TEXT_VIEW(view), GTK_TEXT_WINDOW_TEXT)
        : gtk_widget_get_window(view);
    GdkEvent *ev = gdk_event_new(press ? GDK_KEY_PRESS : GDK_KEY_RELEASE);
    GdkSeat *seat = gdk_display_get_default_seat(gdk_display_get_default());
    ev->key.window = g_object_ref(win);
    ev->key.send_event = TRUE;
    ev->key.time = GDK_CURRENT_TIME;
    ev->key.keyval = keyval;
    ev->key.state = 0;
    ev->key.hardware_keycode = 0;
    if (gdk_seat_get_keyboard(seat)) gdk_event_set_device(ev, gdk_seat_get_keyboard(seat));
    gtk_main_do_event(ev);
    gdk_event_free(ev);
}

static gboolean step(gpointer data) {
    char c = script[pos++];
    if (!c) { gtk_main_quit(); return FALSE; }
    guint kv;
    switch (c) {
    case 'Z': kv = GDK_KEY_Zenkaku_Hankaku; break;
    case '_': kv = GDK_KEY_space; break;
    case '.': kv = GDK_KEY_Return; break;
    case 'B': kv = GDK_KEY_BackSpace; break;
    case 'E': kv = GDK_KEY_Escape; break;
    case 'S': {
        char cmd[512];
        if (getenv("SHOT_CMD"))   /* e.g. "/tmp/shoot /tmp/shots/shot%02d.png" */
            snprintf(cmd, sizeof cmd, getenv("SHOT_CMD"), shot++);
        else
            snprintf(cmd, sizeof cmd, "sh -c 'cd /tmp/shots && weston-screenshooter >>/tmp/shots/ss.log 2>&1; "
                     "f=$(ls -t wayland-screenshot-*.png | head -1); mv \"$f\" shot%02d.png'", shot++);
        g_spawn_command_line_sync(cmd, NULL, NULL, NULL, NULL);
        printf("screenshot %d\n", shot - 1); fflush(stdout);
        return TRUE; }
    default: kv = gdk_unicode_to_keyval(c);
    }
    send_key(kv, TRUE);
    send_key(kv, FALSE);
    return TRUE;
}

static gboolean start(gpointer data) {
    GtkWidget *top = gtk_widget_get_toplevel(view);
    GdkEvent *fev = gdk_event_new(GDK_FOCUS_CHANGE);
    fev->focus_change.window = g_object_ref(gtk_widget_get_window(top));
    fev->focus_change.in = TRUE;
    gtk_widget_send_focus_change(top, fev);
    gdk_event_free(fev);
    gtk_widget_grab_focus(view);
    /* STEP_MS: time between keys (default 400); small values are like a
     * held-down key */
    g_timeout_add(getenv("STEP_MS") ? atoi(getenv("STEP_MS")) : 400, step, NULL);
    return FALSE;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    script = argc > 1 ? argv[1] : "Zkanji__S.";
    GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(w), "wltest");
    gtk_window_set_default_size(GTK_WINDOW(w), 640, 360);
    PangoFontDescription *fd = pango_font_description_from_string("Noto Sans CJK JP 16");
    if (getenv("USE_VTE")) {
        view = vte_terminal_new();
        vte_terminal_set_font(VTE_TERMINAL(view), fd);
        char *av[] = { "/bin/sh", NULL };
        char *env[] = { "PS1=omote@debian:~$ ", NULL };
        vte_terminal_spawn_async(VTE_TERMINAL(view), VTE_PTY_DEFAULT, NULL, av, env, 0,
                                 NULL, NULL, NULL, -1, NULL, NULL, NULL);
    } else {
        view = gtk_text_view_new();
        gtk_text_view_set_left_margin(GTK_TEXT_VIEW(view), 160);
        gtk_text_view_set_top_margin(GTK_TEXT_VIEW(view), 120);
        gtk_widget_override_font(view, fd);
    }
    gtk_container_add(GTK_CONTAINER(w), view);
    g_signal_connect(w, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_show_all(w);
    g_timeout_add(1500, start, NULL);
    gtk_main();
    return 0;
}
