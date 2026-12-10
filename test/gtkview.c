/*
 * Copyright (c) 2026 Masahito Omote
 * SPDX-License-Identifier: BSD-3-Clause
 * See the file LICENSE.
 */
/* GTK3 test client: a window with one GtkTextView, typed into by hand or
 * with xdotool through the uim input module (GTK_IM_MODULE=uim).  Every
 * change of the text, and every time the window becomes the active one or
 * stops being it, is written with the time to the file $GTKVIEW_LOG:
 *   1795527147.840 text(inactive) [...]
 * which shows when text arrived and whether the window was in front then
 * (the character palette's "confirm").
 *   environment: GTKVIEW_LOG (the file), GTKVIEW_TITLE (window title,
 *   default "gtkview"), GTKVIEW_POS ("X,Y" of the window) */
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>

static FILE *out;

static void say(const char *what, const char *text)
{
    gint64 t = g_get_real_time();
    if (!out) return;
    fprintf(out, "%lld.%03d %s [%s]\n", (long long)(t / 1000000), (int)(t / 1000 % 1000), what, text ? text : "");
    fflush(out);
}

static void changed(GtkTextBuffer *b, gpointer win)
{
    GtkTextIter s, e;
    gchar *t;
    gtk_text_buffer_get_bounds(b, &s, &e);
    t = gtk_text_buffer_get_text(b, &s, &e, FALSE);
    say(gtk_window_is_active(GTK_WINDOW(win)) ? "text(active)" : "text(inactive)", t);
    g_free(t);
}

static void active(GObject *win, GParamSpec *p, gpointer d)
{
    say(gtk_window_is_active(GTK_WINDOW(win)) ? "window active" : "window inactive", NULL);
}

int main(int argc, char **argv)
{
    GtkWidget *w, *t;
    const char *path = getenv("GTKVIEW_LOG");
    gtk_init(&argc, &argv);
    if (path) out = fopen(path, "w");
    w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(w), getenv("GTKVIEW_TITLE") ? getenv("GTKVIEW_TITLE") : "gtkview");
    gtk_window_set_default_size(GTK_WINDOW(w), 500, 120);
    {
        int x = 20, y = 20;
        if (getenv("GTKVIEW_POS")) sscanf(getenv("GTKVIEW_POS"), "%d,%d", &x, &y);
        gtk_window_move(GTK_WINDOW(w), x, y);
    }
    t = gtk_text_view_new();
    gtk_container_add(GTK_CONTAINER(w), t);
    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(t)), "changed", G_CALLBACK(changed), w);
    g_signal_connect(w, "notify::is-active", G_CALLBACK(active), NULL);
    g_signal_connect(w, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_show_all(w);
    gtk_widget_grab_focus(t);
    gtk_main();
    return 0;
}
