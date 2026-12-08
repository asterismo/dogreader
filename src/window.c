/* window.c - una ventana por documento: menú, barra de herramientas,
 * la vista y la barra de estado
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib/gstdio.h>
#include "dogreader.h"
#include "icons.h"
#include "tbstyle.h"

static GList *windows;

int
dog_window_count(void)
{
    return g_list_length(windows);
}

static GtkAction *
act(DogWindow *w, const char *name)
{
    return gtk_action_group_get_action(w->ag, name);
}

static gboolean syncing;   /* mientras se ponen los toggles desde el código */

/* ---- estado de los controles ----------------------------------------- */

/* El título (con * si hay cambios sin guardar) y el estado de Guardar */
void
dog_window_update_title(DogWindow *w)
{
    gboolean dirty = w->doc && (w->doc->modified || w->marks_dirty);
    char    *t;

    if (w->doc)
        t = g_strdup_printf("%s%s — %s", dirty ? "*" : "", w->doc->title, DOG_NAME);
    else
        t = g_strdup(DOG_NAME);
    gtk_window_set_title(GTK_WINDOW(w->win), t);
    g_free(t);
    gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "Save"), dirty);
}

static void
set_title(DogWindow *w)
{
    dog_window_update_title(w);
}

static void
update_actions(DogWindow *w)
{
    static const char *need_doc[] = {
        "Reload", "Close", "ZoomIn", "ZoomOut", "ZoomReal", "FitWidth", "FitPage", "Dual",
        "PrevPage", "NextPage", "FirstPage", "LastPage", "GoTo", "Print", "SelectAll", "Find",
        "FindNext", "FindPrev", "SaveCopy", NULL
    };
    gboolean has = w->doc != NULL;
    int      i, page = has ? view_page(w->view) : 0;

    for (i = 0; need_doc[i]; i++)
        gtk_action_set_sensitive(act(w, need_doc[i]), has);
    if (has) {
        gtk_action_set_sensitive(act(w, "PrevPage"), page > 0);
        gtk_action_set_sensitive(act(w, "FirstPage"), page > 0);
        gtk_action_set_sensitive(act(w, "NextPage"), page < w->doc->n_pages - 1);
        gtk_action_set_sensitive(act(w, "LastPage"), page < w->doc->n_pages - 1);
        gtk_action_set_sensitive(act(w, "ZoomIn"), view_zoom(w->view) < 7.99);
        gtk_action_set_sensitive(act(w, "ZoomOut"), view_zoom(w->view) > .101);
    }
    {   /* corregir y formularios, solo en PDF; buscar, donde hay texto */
        static const char *pdf_only[] = { "AnnotBar", "ToolNote", "ToolHighlight", "ToolUnderline",
                                          "ToolStrike", "ToolRect", "ToolCircle", NULL };
        gboolean pdf = doc_is_pdf(w->doc), text = doc_has_text(w->doc);
        for (i = 0; pdf_only[i]; i++)
            gtk_action_set_sensitive(act(w, pdf_only[i]), pdf);
        if (!pdf && w->annotbar && gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(act(w, "AnnotBar"))))
            gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "AnnotBar")), FALSE);
        for (i = 0; i < 4; i++)
            gtk_action_set_sensitive(act(w, ((const char *[]){ "Find", "FindNext", "FindPrev", "SelectAll" })[i]),
                                     text);
    }
    gtk_action_set_sensitive(act(w, "Copy"), view_has_selection(w->view));
    gtk_action_set_sensitive(act(w, "Back"), view_can_history(w->view, -1));
    gtk_action_set_sensitive(act(w, "Forward"), view_can_history(w->view, 1));
    gtk_widget_set_sensitive(w->page_entry, has);
}

static void
on_view_changed(DogView *v, DogWindow *w)
{
    char *s;

    if (!w->doc) {
        gtk_entry_set_text(GTK_ENTRY(w->page_entry), "");
        gtk_label_set_text(GTK_LABEL(w->page_total), "");
        gtk_label_set_text(GTK_LABEL(w->page_label), "");
        gtk_label_set_text(GTK_LABEL(w->zoom_label), "");
        gtk_label_set_text(GTK_LABEL(w->file_label), "");
        gtk_label_set_text(GTK_LABEL(w->info_label), "");
        gtk_label_set_text(GTK_LABEL(w->paper_label), "");
        update_actions(w);
        return;
    }
    if (!gtk_widget_has_focus(w->page_entry)) {
        char *label = doc_page_label(w->doc, view_page(v));
        gtk_entry_set_text(GTK_ENTRY(w->page_entry), label);
        g_free(label);
    }
    s = g_strdup_printf(_("of %d"), w->doc->n_pages);
    gtk_label_set_text(GTK_LABEL(w->page_total), s);
    g_free(s);
    {
        int   p = view_page(v);
        char *label = doc_page_label(w->doc, p), *num = g_strdup_printf("%d", p + 1);
        /* con el rótulo, si la página tiene uno propio («Página 12 (x) de 300») */
        if (strcmp(label, num) != 0)
            s = g_strdup_printf(_("Page %d (%s) of %d"), p + 1, label, w->doc->n_pages);
        else
            s = g_strdup_printf(_("Page %d of %d"), p + 1, w->doc->n_pages);
        gtk_label_set_text(GTK_LABEL(w->page_label), s);
        g_free(s);
        g_free(label);
        g_free(num);
        s = w->doc->pixels ? g_strdup_printf(_("%.0f × %.0f pixels"), w->doc->pw[p] * 96 / 72,
                                             w->doc->ph[p] * 96 / 72)
                           : doc_paper_name(w->doc->pw[p], w->doc->ph[p]);
        gtk_label_set_text(GTK_LABEL(w->paper_label), s);
        g_free(s);
    }
    s = g_strdup_printf("%.0f %%", view_zoom(v) * 100);
    gtk_label_set_text(GTK_LABEL(w->zoom_label), s);
    g_free(s);

    syncing = TRUE;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "FitWidth")), view_fit(v) == FIT_WIDTH);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "FitPage")), view_fit(v) == FIT_PAGE);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Dual")), view_dual(v));
    syncing = FALSE;
    update_actions(w);
    sidebar_page_changed(w);
}

/* ---- abrir ----------------------------------------------------------- */

static char *
ask_password(DogWindow *w, const char *name, gboolean again)
{
    GtkWidget *d, *box, *label, *entry;
    char      *msg, *pass = NULL;

    d = gtk_dialog_new_with_buttons(_("Password"), GTK_WINDOW(w->win), GTK_DIALOG_MODAL,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OPEN, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    msg = g_markup_printf_escaped(again ? _("The password is wrong. Try again:")
                                        : _("«<b>%s</b>» is protected with a password:"), name);
    label = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(label), msg);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    g_free(msg);
    entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK)
        pass = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(d);
    return pass;
}

static void
error_dialog(GtkWindow *parent, const char *primary, const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                          GTK_BUTTONS_CLOSE, "%s", primary);
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static void save_place(DogWindow *w);
static void watch_file(DogWindow *w);

/* nombre, formato y tamaño en la barra de estado */
static void
set_doc_info(DogWindow *w)
{
    DogDoc *doc = w->doc;
    char   *name, *size, *info;

    if (!doc)
        return;
    name = g_filename_display_basename(doc->path);
    size = g_format_size(doc->size);
    gtk_label_set_text(GTK_LABEL(w->file_label), name);
    gtk_widget_set_tooltip_text(w->file_label, doc->path);
    info = g_strdup_printf("%s · %s", doc->format, size);
    gtk_label_set_text(GTK_LABEL(w->info_label), info);
    g_free(info);
    g_free(size);
    g_free(name);
}

static void
set_doc(DogWindow *w, DogDoc *doc)
{
    if (w->doc)
        doc_unref(w->doc);
    w->doc = doc;
    view_set_doc(w->view, doc);
    sidebar_set_doc(w);
    find_doc_changed(w);
    annots_clear_undo(w);
    set_doc_info(w);
    set_title(w);
    watch_file(w);
    on_view_changed(w->view, w);
}

gboolean
dog_window_open(DogWindow *w, const char *path)
{
    GError  *err = NULL;
    DogDoc  *doc;
    char    *pass = NULL, *name = g_filename_display_basename(path);
    gboolean again = FALSE;
    int      page;
    double   zoom;
    DogFit   fit;
    gboolean dual;

    for (;;) {
        doc = doc_open(path, pass, &err);
        if (doc || !g_error_matches(err, POPPLER_ERROR, POPPLER_ERROR_ENCRYPTED))
            break;
        g_clear_error(&err);
        g_free(pass);
        pass = ask_password(w, name, again);
        again = TRUE;
        if (!pass)
            break;
    }
    g_free(pass);
    if (!doc) {
        if (err) {
            char *msg = g_strdup_printf(_("Could not open «%s»"), name);
            error_dialog(GTK_WINDOW(w->win), msg, err->message);
            g_free(msg);
            g_error_free(err);
        }
        g_free(name);
        return FALSE;
    }
    g_free(name);
    if (w->doc)
        save_place(w);
    /* cómo se estaba leyendo la última vez */
    if (history_get(doc->path, &page, &zoom, &fit, &dual)) {
        view_set_dual(w->view, dual);
        if (fit == FIT_NONE)
            view_set_zoom(w->view, zoom);
        else
            view_set_fit(w->view, fit);
    } else {
        page = 0;
        view_set_dual(w->view, prefs.dual);
        if (prefs.fit == FIT_NONE)
            view_set_zoom(w->view, prefs.zoom);
        else
            view_set_fit(w->view, prefs.fit);
    }
    set_doc(w, doc);
    marks_load(w);
    if (page > 0 && page < doc->n_pages)
        view_go_page(w->view, page);
    gtk_widget_grab_focus(view_area(w->view));
    return TRUE;
}

DogWindow *
dog_open_file(DogWindow *from, const char *path)
{
    DogWindow *w = from && !from->doc ? from : dog_window_new();

    gtk_widget_show(w->win);
    if (!dog_window_open(w, path) && w != from && !w->doc) {
        gtk_widget_destroy(w->win);
        return NULL;
    }
    return w;
}

/* ---- recargar cuando el archivo cambia ------------------------------- */

static void
reload(DogWindow *w, gboolean quiet)
{
    GError *err = NULL;
    DogDoc *doc;
    int     page;
    double  x, y;

    if (!w->doc)
        return;
    doc = doc_open(w->doc->path, w->doc->password, &err);
    if (!doc) {
        /* a medio escribir (LaTeX compilando…): queda el que estaba */
        if (!quiet) {
            char *name = g_filename_display_basename(w->doc->path);
            char *msg = g_strdup_printf(_("Could not reload «%s»"), name);
            error_dialog(GTK_WINDOW(w->win), msg, err ? err->message : NULL);
            g_free(msg);
            g_free(name);
        }
        g_clear_error(&err);
        return;
    }
    view_get_point(w->view, &page, &x, &y);
    set_doc(w, doc);
    view_go_point(w->view, page, x, y);
}

static gboolean
reload_later(gpointer data)
{
    DogWindow *w = data;
    w->reload_id = 0;
    reload(w, TRUE);
    return FALSE;
}

static void
on_file_changed(GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent ev, DogWindow *w)
{
    if (ev != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && ev != G_FILE_MONITOR_EVENT_CREATED &&
        ev != G_FILE_MONITOR_EVENT_CHANGED)
        return;
    /* lo acabamos de guardar nosotros, o hay campos completados sin guardar
     * (recargar los perdería) */
    if (g_get_monotonic_time() - w->saved_at < 3 * G_USEC_PER_SEC || (w->doc && w->doc->modified))
        return;
    /* se espera a que el otro programa termine de escribir */
    if (w->reload_id)
        g_source_remove(w->reload_id);
    w->reload_id = g_timeout_add(700, reload_later, w);
}

static void
watch_file(DogWindow *w)
{
    GFile *f;

    if (w->monitor) {
        g_file_monitor_cancel(w->monitor);
        g_object_unref(w->monitor);
        w->monitor = NULL;
    }
    if (!w->doc)
        return;
    f = g_file_new_for_path(w->doc->path);
    w->monitor = g_file_monitor_file(f, G_FILE_MONITOR_NONE, NULL, NULL);
    if (w->monitor)
        g_signal_connect(w->monitor, "changed", G_CALLBACK(on_file_changed), w);
    g_object_unref(f);
}

/* ---- acciones -------------------------------------------------------- */

static void
a_open(GtkAction *a, DogWindow *w)
{
    GtkWidget     *d;
    GtkFileFilter *f;
    GSList        *files, *l;

    d = gtk_file_chooser_dialog_new(_("Open PDF"), GTK_WINDOW(w->win), GTK_FILE_CHOOSER_ACTION_OPEN,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("All documents"));
    {
        static const char *pats[] = { "pdf", "djvu", "djv", "cbz", "cbr", "cb7", "cbt", "tif", "tiff", NULL };
        int k;
        for (k = 0; pats[k]; k++) {
            char *lo = g_strdup_printf("*.%s", pats[k]), *up = g_ascii_strup(lo, -1);
            gtk_file_filter_add_pattern(f, lo);
            gtk_file_filter_add_pattern(f, up);
            g_free(lo);
            g_free(up);
        }
    }
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("PDF documents"));
    gtk_file_filter_add_mime_type(f, "application/pdf");
    gtk_file_filter_add_pattern(f, "*.pdf");
    gtk_file_filter_add_pattern(f, "*.PDF");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("DjVu documents"));
    gtk_file_filter_add_pattern(f, "*.djvu");
    gtk_file_filter_add_pattern(f, "*.djv");
    gtk_file_filter_add_pattern(f, "*.DJVU");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Comic books (CBZ, CBR, CB7)"));
    gtk_file_filter_add_pattern(f, "*.cb[zr7t]");
    gtk_file_filter_add_pattern(f, "*.CB[ZR7T]");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("TIFF pictures (scans, faxes)"));
    gtk_file_filter_add_pattern(f, "*.tif");
    gtk_file_filter_add_pattern(f, "*.tiff");
    gtk_file_filter_add_pattern(f, "*.TIF");
    gtk_file_filter_add_pattern(f, "*.TIFF");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("All files"));
    gtk_file_filter_add_pattern(f, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    if (w->doc) {
        char *dir = g_path_get_dirname(w->doc->path);
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dir);
        g_free(dir);
    } else
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d),
                                            prefs.last_dir ? prefs.last_dir : g_get_home_dir());
    if (gtk_dialog_run(GTK_DIALOG(d)) != GTK_RESPONSE_ACCEPT) {
        gtk_widget_destroy(d);
        return;
    }
    g_free(prefs.last_dir);
    prefs.last_dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(d));
    files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d));
    gtk_widget_destroy(d);
    /* cada documento en su ventana; el primero en esta, si está vacía */
    for (l = files; l; l = l->next)
        dog_open_file(w, l->data);
    g_slist_free_full(files, g_free);
    prefs_save();
}

static void
a_reload(GtkAction *a, DogWindow *w)
{
    if (w->doc && w->doc->modified) {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                              GTK_BUTTONS_NONE, "%s",
                                              _("Reload and lose what you filled in?"));
        int        r;
        gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                               GTK_STOCK_REFRESH, GTK_RESPONSE_OK, NULL);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (r != GTK_RESPONSE_OK)
            return;
    }
    reload(w, FALSE);
}
static void a_close(GtkAction *a, DogWindow *w)    { dog_window_close(w); }
static void a_zoom_in(GtkAction *a, DogWindow *w)  { view_zoom_step(w->view, 1); }
static void a_zoom_out(GtkAction *a, DogWindow *w) { view_zoom_step(w->view, -1); }
static void a_zoom_real(GtkAction *a, DogWindow *w) { view_set_zoom(w->view, 1.0); }
static void a_prev(GtkAction *a, DogWindow *w)     { view_scroll_pages(w->view, -1); }
static void a_next(GtkAction *a, DogWindow *w)     { view_scroll_pages(w->view, 1); }
static void a_first(GtkAction *a, DogWindow *w)    { view_jump(w->view, 0); }
static void a_back(GtkAction *a, DogWindow *w)     { view_history(w->view, -1); }
static void a_forward(GtkAction *a, DogWindow *w)  { view_history(w->view, 1); }
static void a_shortcuts(GtkAction *a, DogWindow *w) { shortcuts_show(w); }
static void a_print(GtkAction *a, DogWindow *w)     { print_doc(w); }
static void a_undo_annot(GtkAction *a, DogWindow *w) { annots_undo(w); }

static void
a_tool(GtkRadioAction *a, GtkRadioAction *cur, DogWindow *w)
{
    DogTool t = gtk_radio_action_get_current_value(cur);

    view_set_tool(w->view, t);
    if (t != TOOL_NONE && !gtk_widget_get_visible(w->annotbar))
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "AnnotBar")), TRUE);
    annots_sync_colors(w);
}

static void
a_annotbar(GtkToggleAction *a, DogWindow *w)
{
    gboolean on = gtk_toggle_action_get_active(a);

    gtk_widget_set_visible(w->annotbar, on);
    if (!on)   /* sin la barra, se vuelve a leer y seleccionar */
        gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act(w, "ToolNone")), TOOL_NONE);
}
static void a_find(GtkAction *a, DogWindow *w)      { find_show(w); }
static void a_find_next(GtkAction *a, DogWindow *w) { find_step(w, 1); }
static void a_find_prev(GtkAction *a, DogWindow *w) { find_step(w, -1); }
static void a_select_all(GtkAction *a, DogWindow *w) { view_select_all(w->view); }

static void
a_copy(GtkAction *a, DogWindow *w)
{
    char *t = view_selection_text(w->view);
    if (*t)
        gtk_clipboard_set_text(gtk_widget_get_clipboard(w->win, GDK_SELECTION_CLIPBOARD), t, -1);
    g_free(t);
}
static void
show_tab(DogWindow *w, int tab)
{
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Sidebar")), TRUE);
    sidebar_show_tab(w, tab);
    sidebar_focus(w);
}

static void a_side_index(GtkAction *a, DogWindow *w) { show_tab(w, 0); }
static void a_side_pages(GtkAction *a, DogWindow *w) { show_tab(w, 1); }
static void a_side_marks(GtkAction *a, DogWindow *w) { show_tab(w, 2); }

static void
a_focus_side(GtkAction *a, DogWindow *w)
{
    GtkWidget *side = gtk_paned_get_child1(GTK_PANED(w->paned));
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(w->win));

    /* Ctrl+F6 va al panel y, si ya está ahí, vuelve a las páginas */
    if (focus && gtk_widget_is_ancestor(focus, side))
        gtk_widget_grab_focus(view_area(w->view));
    else
        show_tab(w, sidebar_tab(w));
}

static gboolean
sync_side_later(gpointer data)
{
    DogWindow *w = data;
    if (g_list_find(windows, w))
        sidebar_page_changed(w);
    return FALSE;
}

static void
a_sidebar(GtkToggleAction *a, DogWindow *w)
{
    gboolean on = gtk_toggle_action_get_active(a);
    gtk_widget_set_visible(gtk_paned_get_child1(GTK_PANED(w->paned)), on);
    prefs.sidebar = on;
    if (on)   /* cuando ya tenga tamaño, la página actual a la vista */
        g_idle_add_full(G_PRIORITY_LOW, sync_side_later, w, NULL);
}

static void a_manage_marks(GtkAction *a, DogWindow *w) { marks_manage(w); }
static void a_prev_mark(GtkAction *a, DogWindow *w) { marks_step(w, -1); }
static void a_next_mark(GtkAction *a, DogWindow *w) { marks_step(w, 1); }
static void a_save(GtkAction *a, DogWindow *w)     { dog_window_save(w); }

/* Guardar una copia: el PDF con lo completado, en otro lado; el que está
 * abierto sigue siendo el original */
static void
a_save_copy(GtkAction *a, DogWindow *w)
{
    GtkWidget *d;
    char      *dir, *name, *base, *dot;
    GError    *err = NULL;

    if (!w->doc)
        return;
    d = gtk_file_chooser_dialog_new(_("Save a Copy"), GTK_WINDOW(w->win), GTK_FILE_CHOOSER_ACTION_SAVE,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    dir = g_path_get_dirname(w->doc->path);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dir);
    base = g_path_get_basename(w->doc->path);
    dot = strrchr(base, '.');
    if (dot)
        *dot = '\0';
    /* «examen.pdf» -> «examen (copia).pdf»; un DjVu o un cómic, con su extensión */
    if (!doc_is_pdf(w->doc) && dot && dot[1]) {
        char *two = g_strdup_printf(_("%s (copy).pdf"), base), *ext = strrchr(two, '.');
        if (ext)
            *ext = '\0';
        name = g_strdup_printf("%s.%s", two, dot + 1);
        g_free(two);
    } else
        name = g_strdup_printf(_("%s (copy).pdf"), base);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
    g_free(name);
    g_free(base);
    g_free(dir);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        gtk_widget_hide(d);
        if (g_strcmp0(path, w->doc->path) == 0)
            dog_window_save(w);
        else if (!doc_save(w->doc, path, &err)) {
            error_dialog(GTK_WINDOW(w->win), _("Could not save the copy"), err->message);
            g_error_free(err);
        }
        g_free(path);
    }
    gtk_widget_destroy(d);
}

static void
a_add_mark(GtkAction *a, DogWindow *w)
{
    int    page;
    double y;

    if (!w->doc)
        return;
    /* donde empieza lo que se ve */
    view_get_point(w->view, &page, NULL, &y);
    marks_add(w, page, y + 18);
}

static void
a_last(GtkAction *a, DogWindow *w)
{
    if (w->doc)
        view_jump(w->view, w->doc->n_pages - 1);
}

static void
a_goto(GtkAction *a, DogWindow *w)
{
    gtk_widget_grab_focus(w->page_entry);
}

static void
a_quit(GtkAction *a, DogWindow *w)
{
    GList *l, *copy = g_list_copy(windows);
    /* una por una: si en alguna se cancela (marcadores sin guardar), se para */
    for (l = copy; l; l = l->next)
        if (!dog_window_close(l->data))
            break;
    g_list_free(copy);
}

static void
a_fit_width(GtkToggleAction *a, DogWindow *w)
{
    if (syncing)
        return;
    if (gtk_toggle_action_get_active(a))
        view_set_fit(w->view, FIT_WIDTH);
    else if (view_fit(w->view) == FIT_WIDTH)
        view_set_fit(w->view, FIT_NONE);
    prefs.fit = view_fit(w->view);
}

static void
a_fit_page(GtkToggleAction *a, DogWindow *w)
{
    if (syncing)
        return;
    if (gtk_toggle_action_get_active(a))
        view_set_fit(w->view, FIT_PAGE);
    else if (view_fit(w->view) == FIT_PAGE)
        view_set_fit(w->view, FIT_NONE);
    prefs.fit = view_fit(w->view);
}

static void
a_dual(GtkToggleAction *a, DogWindow *w)
{
    if (syncing)
        return;
    view_set_dual(w->view, gtk_toggle_action_get_active(a));
    prefs.dual = view_dual(w->view);
}

static void
a_fullscreen(GtkToggleAction *a, DogWindow *w)
{
    if (gtk_toggle_action_get_active(a))
        gtk_window_fullscreen(GTK_WINDOW(w->win));
    else
        gtk_window_unfullscreen(GTK_WINDOW(w->win));
}

static void
a_about(GtkAction *a, DogWindow *w)
{
    /* toda la información en el recuadro principal, igual en toda la
     * familia: sin botones de créditos ni de licencia */
    char *info = g_strdup_printf("%s\n%s", "Copyright © 2026 Santiago Roland Alvarez (@asterismo)",
                                 _("License: GNU GPL version 3 or later"));
    /* el logo grande (el animal con su objeto), no el ícono de la ventana */
    GdkPixbuf *logo = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "dogreader-logo",
                                               128, 0, NULL);
    gtk_show_about_dialog(GTK_WINDOW(w->win),
        "program-name", DOG_NAME,
        "version", DOG_VERSION,
        "logo", logo,
        "comments", _("The dog keeps your place.\n"
                      "A lightweight PDF reader in GTK2."),
        "copyright", info,
        "website", "https://github.com/asterismo",
        "website-label", "github.com/asterismo",
        NULL);
    if (logo)
        g_object_unref(logo);
    g_free(info);
}

static const GtkActionEntry entries[] = {
    { "FileMenu", NULL, N_("_File"), NULL, NULL, NULL },
    { "EditMenu", NULL, N_("_Edit"), NULL, NULL, NULL },
    { "ViewMenu", NULL, N_("_View"), NULL, NULL, NULL },
    { "GoMenu",   NULL, N_("_Go"), NULL, NULL, NULL },
    { "MarksMenu", NULL, N_("_Bookmarks"), NULL, NULL, NULL },
    { "CorrectMenu", NULL, N_("_Correct"), NULL, NULL, NULL },
    { "HelpMenu", NULL, N_("_Help"), NULL, NULL, NULL },
    { "UndoAnnot", GTK_STOCK_UNDO, N_("_Undo the Last Comment"), "<control>Z", N_("Remove the last comment you made"), G_CALLBACK(a_undo_annot) },

    { "Open",     GTK_STOCK_OPEN,    N_("_Open…"),   "<control>O", N_("Open a PDF (each one in its own window)"), G_CALLBACK(a_open) },
    { "Reload",   GTK_STOCK_REFRESH, N_("_Reload"),  "F5", N_("Read the file again"), G_CALLBACK(a_reload) },
    { "Print",    GTK_STOCK_PRINT,   N_("_Print…"),  "<control>P", N_("Print the document"), G_CALLBACK(a_print) },
    { "Copy",     GTK_STOCK_COPY,    N_("_Copy"),    "<control>C", N_("Copy the selected text"), G_CALLBACK(a_copy) },
    { "SelectAll", GTK_STOCK_SELECT_ALL, N_("Select _All"), "<control>A", N_("Select the text of the whole document"), G_CALLBACK(a_select_all) },
    { "Find",     GTK_STOCK_FIND,    N_("_Find…"),   "<control>F", N_("Find text in the document"), G_CALLBACK(a_find) },
    { "FindNext", NULL,              N_("Find _Next"), "F3", NULL, G_CALLBACK(a_find_next) },
    { "FindPrev", NULL,              N_("Find Pre_vious"), "<shift>F3", NULL, G_CALLBACK(a_find_prev) },
    { "Close",    GTK_STOCK_CLOSE,   N_("_Close"),   "<control>W", NULL, G_CALLBACK(a_close) },
    { "Quit",     GTK_STOCK_QUIT,    N_("_Quit"),    "<control>Q", N_("Close every window"), G_CALLBACK(a_quit) },

    { "ZoomIn",   GTK_STOCK_ZOOM_IN,  N_("Zoom _In"),   "<control>plus", N_("Zoom in"), G_CALLBACK(a_zoom_in) },
    { "ZoomOut",  GTK_STOCK_ZOOM_OUT, N_("Zoom _Out"),  "<control>minus", N_("Zoom out"), G_CALLBACK(a_zoom_out) },
    { "ZoomReal", GTK_STOCK_ZOOM_100, N_("_Actual Size"), "<control>0", N_("The real size of the paper"), G_CALLBACK(a_zoom_real) },

    { "PrevPage",  GTK_STOCK_GO_UP,     N_("_Previous Page"), "<control>Page_Up", N_("Go to the previous page"), G_CALLBACK(a_prev) },
    { "NextPage",  GTK_STOCK_GO_DOWN,   N_("_Next Page"),     "<control>Page_Down", N_("Go to the next page"), G_CALLBACK(a_next) },
    { "FirstPage", GTK_STOCK_GOTO_TOP,  N_("_First Page"),    "<control>Home", NULL, G_CALLBACK(a_first) },
    { "LastPage",  GTK_STOCK_GOTO_BOTTOM, N_("_Last Page"),   "<control>End", NULL, G_CALLBACK(a_last) },
    { "GoTo",      GTK_STOCK_JUMP_TO,   N_("_Go to Page…"),   "<control>G", N_("Type the page number"), G_CALLBACK(a_goto) },
    { "Back",      GTK_STOCK_GO_BACK,   N_("_Back"),          "<alt>Left", N_("Back to where you were before the jump"), G_CALLBACK(a_back) },
    { "Forward",   GTK_STOCK_GO_FORWARD, N_("_Forward"),      "<alt>Right", NULL, G_CALLBACK(a_forward) },

    { "AddMark",     DOG_STOCK_BOOKMARK, N_("_Add Bookmark…"), "<control>D", N_("A bookmark with a text where this screen begins (right click: in another place)"), G_CALLBACK(a_add_mark) },
    { "ManageMarks", GTK_STOCK_EDIT,    N_("_Manage Bookmarks…"), "<control>B", N_("Go to, rename or remove the bookmarks"), G_CALLBACK(a_manage_marks) },
    { "PrevMark",    GTK_STOCK_GO_UP,    N_("_Previous Bookmark"), "<alt>Up", NULL, G_CALLBACK(a_prev_mark) },
    { "NextMark",    GTK_STOCK_GO_DOWN,  N_("_Next Bookmark"), "<alt>Down", NULL, G_CALLBACK(a_next_mark) },
    { "Save",        GTK_STOCK_SAVE,     N_("_Save"), "<control>S", N_("Save the filled-in form in the PDF, and the bookmarks (those in DogReader)"), G_CALLBACK(a_save) },
    { "SaveCopy",    GTK_STOCK_SAVE_AS,  N_("Save a _Copy…"), "<control><shift>S", N_("Save the PDF with what you filled in, with another name"), G_CALLBACK(a_save_copy) },

    { "SideIndex", GTK_STOCK_INDEX, N_("_Contents"), "<control><alt>1", N_("The table of contents in the side panel"), G_CALLBACK(a_side_index) },
    { "SidePages", GTK_STOCK_DND_MULTIPLE, N_("_Thumbnails"), "<control><alt>2", N_("The pages in thumbnails in the side panel"), G_CALLBACK(a_side_pages) },
    { "SideMarks", DOG_STOCK_BOOKMARK, N_("_Bookmarks"), "<control><alt>3", N_("The bookmarks in the side panel"), G_CALLBACK(a_side_marks) },
    { "FocusSide", NULL, N_("Go to the Side _Panel"), "<control>F6", N_("The keyboard goes to the side panel, and back"), G_CALLBACK(a_focus_side) },
    { "SideMenu", NULL, N_("Side Pa_nel Shows"), NULL, NULL, NULL },

    { "Shortcuts", NULL,             N_("_Keyboard Shortcuts"), "F1", NULL, G_CALLBACK(a_shortcuts) },
    { "About",     GTK_STOCK_ABOUT,  N_("_About"), NULL, NULL, G_CALLBACK(a_about) },
};

static const GtkToggleActionEntry toggles[] = {
    { "AnnotBar", DOG_STOCK_CORRECT, N_("_Correcting Tools"), "<control>K", N_("Note, highlight, underline, strike out, rectangle and circle, saved in the PDF"), G_CALLBACK(a_annotbar), FALSE },
    { "Sidebar", GTK_STOCK_INDEX, N_("Side _Panel"), "F9", N_("Contents, thumbnails and bookmarks on the left"), G_CALLBACK(a_sidebar), FALSE },
    { "FitWidth", DOG_STOCK_FIT_WIDTH, N_("Fit _Width"), "<control>2", N_("The page as wide as the window"), G_CALLBACK(a_fit_width), FALSE },
    { "FitPage",  DOG_STOCK_FIT_PAGE,  N_("Fit _Page"),  "<control>1", N_("The whole page in the window, top to bottom"), G_CALLBACK(a_fit_page), FALSE },
    { "Dual",     DOG_STOCK_DUAL,      N_("_Dual Page"), "<control>3", N_("Two pages side by side, like an open book"), G_CALLBACK(a_dual), FALSE },
    { "Fullscreen", GTK_STOCK_FULLSCREEN, N_("_Full Screen"), "F11", NULL, G_CALLBACK(a_fullscreen), FALSE },
    { "ToolbarCompact", NULL, N_("_Compact Toolbar"), TBSTYLE_ACCEL, N_("Only small icons in the toolbar, without the names"), NULL, FALSE },
};

static const GtkRadioActionEntry tools[] = {
    { "ToolNone",      DOG_STOCK_POINTER,   N_("_Read and Select"), "<control><alt>P", N_("Back to reading and selecting text (Esc)"), TOOL_NONE },
    { "ToolNote",      DOG_STOCK_NOTE,      N_("_Note"), "<control><alt>N", N_("A note with a text where you click"), TOOL_NOTE },
    { "ToolHighlight", DOG_STOCK_HIGHLIGHT, N_("_Highlight"), "<control><alt>M", N_("Highlight text (or, on a scanned page, a box)"), TOOL_HIGHLIGHT },
    { "ToolUnderline", DOG_STOCK_UNDERLINE, N_("_Underline"), "<control><alt>U", N_("Underline text"), TOOL_UNDERLINE },
    { "ToolStrike",    DOG_STOCK_STRIKE,    N_("_Strike Out"), "<control><alt>S", N_("Strike out text"), TOOL_STRIKE },
    { "ToolRect",      DOG_STOCK_RECT,      N_("_Rectangle"), "<control><alt>R", N_("A rectangle around something"), TOOL_RECT },
    { "ToolCircle",    DOG_STOCK_CIRCLE,    N_("C_ircle"), "<control><alt>C", N_("A circle around something"), TOOL_CIRCLE },
};

/* los que van solo en la barra compacta (en la normal, solo los de un
 * clic que más se usan) */
static const char *compact_only[] = {
    "Reload", "FirstPage", "LastPage", "Back", "Forward", "ZoomReal", "Dual", "Fullscreen", "AddMark", "ManageMarks", NULL
};

static const char *ui_xml =
"<ui>"
" <menubar name='Menu'>"
"  <menu action='FileMenu'>"
"   <menuitem action='Open'/><menuitem action='Reload'/>"
"   <separator/><menuitem action='Save'/><menuitem action='SaveCopy'/><menuitem action='Print'/>"
"   <separator/><menuitem action='Close'/><menuitem action='Quit'/>"
"  </menu>"
"  <menu action='EditMenu'>"
"   <menuitem action='Copy'/><menuitem action='SelectAll'/>"
"   <separator/><menuitem action='Find'/><menuitem action='FindNext'/><menuitem action='FindPrev'/>"
"  </menu>"
"  <menu action='ViewMenu'>"
"   <menuitem action='ZoomIn'/><menuitem action='ZoomOut'/><menuitem action='ZoomReal'/>"
"   <separator/><menuitem action='FitPage'/><menuitem action='FitWidth'/>"
"   <menuitem action='Dual'/>"
"   <separator/><menuitem action='Sidebar'/>"
"   <menu action='SideMenu'><menuitem action='SideIndex'/><menuitem action='SidePages'/><menuitem action='SideMarks'/></menu>"
"   <menuitem action='FocusSide'/>"
"   <separator/><menuitem action='Fullscreen'/><menuitem action='ToolbarCompact'/>"
"  </menu>"
"  <menu action='GoMenu'>"
"   <menuitem action='PrevPage'/><menuitem action='NextPage'/>"
"   <menuitem action='FirstPage'/><menuitem action='LastPage'/>"
"   <separator/><menuitem action='GoTo'/>"
"   <separator/><menuitem action='Back'/><menuitem action='Forward'/>"
"  </menu>"
"  <menu action='MarksMenu'>"
"   <menuitem action='AddMark'/><menuitem action='ManageMarks'/>"
"   <separator/><menuitem action='PrevMark'/><menuitem action='NextMark'/>"
"   <separator/><placeholder name='MarksHere'/>"
"  </menu>"
"  <menu action='CorrectMenu'>"
"   <menuitem action='AnnotBar'/><separator/>"
"   <menuitem action='ToolNone'/><menuitem action='ToolNote'/><menuitem action='ToolHighlight'/>"
"   <menuitem action='ToolUnderline'/><menuitem action='ToolStrike'/><menuitem action='ToolRect'/>"
"   <menuitem action='ToolCircle'/><separator/><menuitem action='UndoAnnot'/>"
"  </menu>"
"  <menu action='HelpMenu'><menuitem action='Shortcuts'/><menuitem action='About'/></menu>"
" </menubar>"
" <toolbar name='Toolbar'>"
"  <toolitem action='Open'/><toolitem action='Print'/><toolitem action='Reload'/>"
"  <separator/><toolitem action='Sidebar'/>"
"  <separator/>"
"  <toolitem action='Back'/><toolitem action='Forward'/>"
"  <toolitem action='FirstPage'/><toolitem action='PrevPage'/>"
"  <placeholder name='PageHere'/>"
"  <toolitem action='NextPage'/><toolitem action='LastPage'/>"
"  <separator/>"
"  <toolitem action='ZoomOut'/><toolitem action='ZoomIn'/><toolitem action='ZoomReal'/>"
"  <toolitem action='FitWidth'/><toolitem action='FitPage'/><toolitem action='Dual'/>"
"  <toolitem action='Fullscreen'/>"
"  <separator/><toolitem action='Find'/><toolitem action='AddMark'/><toolitem action='ManageMarks'/>"
"  <toolitem action='AnnotBar'/>"
" </toolbar>"
" <toolbar name='AnnotBar'>"
"  <toolitem action='ToolNone'/><separator/>"
"  <toolitem action='ToolNote'/><toolitem action='ToolHighlight'/><toolitem action='ToolUnderline'/>"
"  <toolitem action='ToolStrike'/><toolitem action='ToolRect'/><toolitem action='ToolCircle'/>"
"  <separator/><placeholder name='Colors'/><separator/><toolitem action='UndoAnnot'/>"
" </toolbar>"
"</ui>";

/* ---- la barra: el cuadro de la página y los botones de la compacta --- */

static void
on_page_activate(GtkEntry *e, DogWindow *w)
{
    const char *t = gtk_entry_get_text(e);
    char       *end;
    long        n;
    int         page;

    if (!w->doc)
        return;
    page = doc_find_label(w->doc, t);
    if (page < 0) {
        n = strtol(t, &end, 10);
        if (end != t && *end == '\0')
            page = CLAMP((int)n, 1, w->doc->n_pages) - 1;
    }
    if (page >= 0)
        view_jump(w->view, page);
    gtk_widget_grab_focus(view_area(w->view));
    on_view_changed(w->view, w);
}

static gboolean
on_page_key(GtkWidget *e, GdkEventKey *ev, DogWindow *w)
{
    if (ev->keyval == GDK_Escape) {
        gtk_widget_grab_focus(view_area(w->view));
        on_view_changed(w->view, w);
        return TRUE;
    }
    return FALSE;
}

static gboolean
on_page_focus_out(GtkWidget *e, GdkEventFocus *ev, DogWindow *w)
{
    on_view_changed(w->view, w);
    return FALSE;
}

static GtkToolItem *
page_item(DogWindow *w)
{
    GtkToolItem *it = gtk_tool_item_new();
    GtkWidget   *box = gtk_hbox_new(FALSE, 4), *al;

    w->page_entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(w->page_entry), 5);
    gtk_entry_set_alignment(GTK_ENTRY(w->page_entry), 1);
    gtk_widget_set_tooltip_text(w->page_entry, _("Page: type a number and press Enter (Ctrl+G)"));
    g_signal_connect(w->page_entry, "activate", G_CALLBACK(on_page_activate), w);
    g_signal_connect(w->page_entry, "key-press-event", G_CALLBACK(on_page_key), w);
    g_signal_connect(w->page_entry, "focus-out-event", G_CALLBACK(on_page_focus_out), w);
    w->page_total = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(box), w->page_entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), w->page_total, FALSE, FALSE, 0);
    al = gtk_alignment_new(.5, .5, 0, 0);
    gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 0, 4, 4);
    gtk_container_add(GTK_CONTAINER(al), box);
    gtk_container_add(GTK_CONTAINER(it), al);
    return it;
}

static void
sync_compact(DogWindow *w)
{
    GSList *l;
    for (l = w->compact_only; l; l = l->next)
        gtk_widget_set_visible(GTK_WIDGET(l->data), tbstyle_compact());
}

static void
on_compact_toggled(GtkToggleAction *a, DogWindow *w)
{
    sync_compact(w);
}

/* ---- arrastrar un PDF a la ventana ----------------------------------- */

static void
on_drop(GtkWidget *wid, GdkDragContext *ctx, int x, int y, GtkSelectionData *data,
        guint info, guint time, DogWindow *w)
{
    char **uris = gtk_selection_data_get_uris(data);
    int    i;

    for (i = 0; uris && uris[i]; i++) {
        char *path = g_filename_from_uri(uris[i], NULL, NULL);
        if (path)
            dog_open_file(w, path);
        g_free(path);
    }
    g_strfreev(uris);
    gtk_drag_finish(ctx, uris != NULL, FALSE, time);
}

/* ---- ventana --------------------------------------------------------- */

static void
save_place(DogWindow *w)
{
    if (!w->doc)
        return;
    history_set(w->doc->path, view_page(w->view), view_zoom(w->view), view_fit(w->view),
                view_dual(w->view));
}

static void
on_paned_moved(GObject *o, GParamSpec *ps, DogWindow *w)
{
    GtkWidget *side = gtk_paned_get_child1(GTK_PANED(w->paned));
    if (gtk_widget_get_visible(side) && GTK_WIDGET_REALIZED(side))
        prefs.sidebar_width = gtk_paned_get_position(GTK_PANED(w->paned));
}

static gboolean
on_key_press(GtkWidget *win, GdkEventKey *ev, DogWindow *w)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();

    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(win));

    /* en un cuadro de texto (la página, la búsqueda), las teclas son suyas
     * primero: Ctrl+C copia lo escrito, Ctrl+A lo selecciona, Inicio va al
     * principio… */
    if (GTK_IS_EDITABLE(focus) && ev->keyval != GDK_Escape &&
        !(ev->keyval >= GDK_F1 && ev->keyval <= GDK_F12) &&
        gtk_window_propagate_key_event(GTK_WINDOW(win), ev))
        return TRUE;
    if (ev->keyval == GDK_Escape && w->fullscreen) {
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Fullscreen")), FALSE);
        return TRUE;
    }
    if (ev->keyval == GDK_Escape && view_tool(w->view) != TOOL_NONE) {
        gtk_radio_action_set_current_value(GTK_RADIO_ACTION(act(w, "ToolNone")), TOOL_NONE);
        return TRUE;
    }
    if (ev->keyval == GDK_Escape && focus == view_area(w->view) && view_has_selection(w->view)) {
        view_clear_selection(w->view);
        return TRUE;
    }
    /* más teclas para el zoom: Ctrl+= y las del teclado numérico */
    if (mods == GDK_CONTROL_MASK || mods == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) {
        switch (ev->keyval) {
        case GDK_equal:
        case GDK_KP_Add:
            if (w->doc)
                view_zoom_step(w->view, 1);
            return TRUE;
        case GDK_KP_Subtract:
        case GDK_underscore:
            if (w->doc)
                view_zoom_step(w->view, -1);
            return TRUE;
        case GDK_KP_0:
        case GDK_KP_Insert:
            if (w->doc)
                view_set_zoom(w->view, 1.0);
            return TRUE;
        }
    }
    return FALSE;
}

static gboolean
on_window_state(GtkWidget *win, GdkEventWindowState *ev, DogWindow *w)
{
    if (ev->changed_mask & GDK_WINDOW_STATE_FULLSCREEN) {
        w->fullscreen = (ev->new_window_state & GDK_WINDOW_STATE_FULLSCREEN) != 0;
        gtk_widget_set_visible(w->menubar, !w->fullscreen);
        gtk_widget_set_visible(w->toolbar, !w->fullscreen);
        gtk_widget_set_visible(w->statusbar, !w->fullscreen);
        syncing = TRUE;
        gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Fullscreen")), w->fullscreen);
        syncing = FALSE;
    }
    return FALSE;
}

static gboolean
on_configure(GtkWidget *win, GdkEventConfigure *ev, DogWindow *w)
{
    if (!w->fullscreen && !(gdk_window_get_state(win->window) & GDK_WINDOW_STATE_MAXIMIZED)) {
        prefs.width = ev->width;
        prefs.height = ev->height;
    }
    return FALSE;
}

gboolean
dog_window_save(DogWindow *w)
{
    GError  *err = NULL;
    gboolean ok = TRUE;

    if (!w->doc)
        return TRUE;
    if (w->doc->modified) {
        w->saved_at = g_get_monotonic_time();   /* el monitor va a avisar: es lo propio */
        if (doc_save(w->doc, w->doc->path, &err)) {
            GStatBuf st;
            w->doc->modified = FALSE;
            if (g_stat(w->doc->path, &st) == 0)
                w->doc->size = st.st_size;
            set_doc_info(w);
        } else {
            char *name = g_filename_display_basename(w->doc->path);
            char *msg = g_strdup_printf(_("Could not save «%s»"), name);
            error_dialog(GTK_WINDOW(w->win), msg, err ? err->message : NULL);
            g_free(msg);
            g_free(name);
            g_clear_error(&err);
            ok = FALSE;
        }
    }
    if (w->marks_dirty)
        ok = marks_save(w) && ok;
    dog_window_update_title(w);
    return ok;
}

/* Al cerrar con cambios: guardar, no guardar o cancelar (FALSE) */
static gboolean
ask_save(DogWindow *w)
{
    GtkWidget *d;
    GString   *what;
    char      *name;
    int        r;

    if (!w->doc || (!w->doc->modified && !w->marks_dirty))
        return TRUE;
    gtk_window_present(GTK_WINDOW(w->win));
    name = g_filename_display_basename(w->doc->path);
    d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                               GTK_BUTTONS_NONE, _("Save the changes to «%s»?"), name);
    what = g_string_new(NULL);
    if (w->doc->modified)
        g_string_append(what, _("You filled in fields of the form: they are saved in the PDF."));
    if (w->marks_dirty) {
        if (what->len)
            g_string_append_c(what, '\n');
        g_string_append(what, _("You changed bookmarks: DogReader keeps them, the PDF is not changed."));
    }
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", what->str);
    g_string_free(what, TRUE);
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("Do_n't Save"), GTK_RESPONSE_NO,
                           GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_SAVE, GTK_RESPONSE_YES, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_YES);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(name);
    if (r == GTK_RESPONSE_YES)
        return dog_window_save(w);
    return r == GTK_RESPONSE_NO;
}

/* Cerrar la ventana, si no hay cambios sin guardar o se contestó */
gboolean
dog_window_close(DogWindow *w)
{
    if (!ask_save(w))
        return FALSE;
    gtk_widget_destroy(w->win);
    return TRUE;
}

static gboolean
on_delete(GtkWidget *win, GdkEvent *ev, DogWindow *w)
{
    return !ask_save(w);   /* TRUE: no se cierra */
}

/* ---- clic derecho en la página --------------------------------------- */

typedef struct {
    DogWindow    *w;
    int           page, mark, annot_page;
    double        y;
    PopplerAnnot *annot;
} MenuCtx;

static void
free_ctx(gpointer p)
{
    MenuCtx *c = p;
    if (c->annot)
        g_object_unref(c->annot);
    g_free(c);
}

static void
m_open_annot(GtkMenuItem *mi, MenuCtx *c)
{
    annots_open(c->annot_page, c->annot, c->w);
}

static void
m_remove_annot(GtkMenuItem *mi, MenuCtx *c)
{
    annots_remove(c->w, c->annot_page, c->annot);
}

static void
m_add(GtkMenuItem *mi, MenuCtx *c)
{
    marks_add(c->w, c->page, c->y);
}

static void
m_edit(GtkMenuItem *mi, MenuCtx *c)
{
    marks_edit(c->w, c->mark);
}

static void
m_remove(GtkMenuItem *mi, MenuCtx *c)
{
    marks_remove(c->w, c->mark);
}

static GtkWidget *
menu_item(GtkWidget *menu, const char *stock, const char *label, const char *accel,
          GCallback cb, MenuCtx *c)
{
    GtkWidget *mi = gtk_image_menu_item_new_with_mnemonic(label);

    if (stock)
        gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(mi),
                                      gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU));
    if (accel) {   /* solo para que se vea la tecla */
        guint           key;
        GdkModifierType mods;
        gtk_accelerator_parse(accel, &key, &mods);
        if (key) {
            GtkWidget *l = gtk_bin_get_child(GTK_BIN(mi));
            if (GTK_IS_ACCEL_LABEL(l)) {
                GtkAccelGroup *ag = gtk_accel_group_new();
                gtk_widget_add_accelerator(mi, "activate", ag, key, mods, GTK_ACCEL_VISIBLE);
                g_object_unref(ag);
            }
        }
    }
    g_signal_connect(mi, "activate", cb, c);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

void
dog_page_menu(DogWindow *w, GdkEventButton *ev, int page, double y, int mark)
{
    GtkWidget *menu = gtk_menu_new();
    MenuCtx   *c = g_new0(MenuCtx, 1);

    c->w = w;
    c->page = page;
    c->y = y;
    c->mark = mark;
    g_object_set_data_full(G_OBJECT(menu), "ctx", c, free_ctx);
    {   /* sobre un comentario: abrirlo o quitarlo */
        int           apage;
        PopplerAnnot *an = view_annot_at(w->view, ev->x, ev->y, &apage);
        if (an) {
            c->annot = g_object_ref(an);
            c->annot_page = apage;
            menu_item(menu, GTK_STOCK_EDIT, _("_Open the Comment…"), NULL, G_CALLBACK(m_open_annot), c);
            menu_item(menu, GTK_STOCK_DELETE, _("Re_move the Comment"), NULL, G_CALLBACK(m_remove_annot), c);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        }
    }
    if (mark >= 0) {
        menu_item(menu, GTK_STOCK_EDIT, _("_Edit Bookmark…"), NULL, G_CALLBACK(m_edit), c);
        menu_item(menu, GTK_STOCK_REMOVE, _("_Remove Bookmark"), NULL, G_CALLBACK(m_remove), c);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    }
    menu_item(menu, DOG_STOCK_BOOKMARK, _("_Add Bookmark Here…"), NULL, G_CALLBACK(m_add), c);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    gtk_container_add(GTK_CONTAINER(menu), gtk_action_create_menu_item(act(w, "ManageMarks")));
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
}

static void
on_page_menu(GdkEventButton *ev, int page, double y, int mark, gpointer data)
{
    dog_page_menu(data, ev, page, y, mark);
}

static void
on_destroy(GtkWidget *win, DogWindow *w)
{
    save_place(w);
    if (w->reload_id)
        g_source_remove(w->reload_id);
    if (w->monitor) {
        g_file_monitor_cancel(w->monitor);
        g_object_unref(w->monitor);
    }
    marks_free(w);
    annots_clear_undo(w);
    if (w->undo)
        g_array_free(w->undo, TRUE);
    find_free(w);
    sidebar_free(w);
    view_free(w->view);
    if (w->doc)
        doc_unref(w->doc);
    g_slist_free(w->compact_only);
    g_object_unref(w->ui);
    windows = g_list_remove(windows, w);
    g_free(w);
    if (!windows) {
        prefs_save();
        gtk_main_quit();
    }
}

DogWindow *
dog_window_new(void)
{
    static const GtkTargetEntry drop[] = { { "text/uri-list", 0, 0 } };
    DogWindow *w = g_new0(DogWindow, 1);
    GtkWidget *frame, *status, *ph;
    GError    *err = NULL;
    int        i, pos;

    windows = g_list_append(windows, w);
    w->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(w->win), prefs.width, prefs.height);
    gtk_window_set_icon_name(GTK_WINDOW(w->win), DOG_APP);
    gtk_window_set_role(GTK_WINDOW(w->win), "documento");

    w->ag = gtk_action_group_new("dog");
    gtk_action_group_set_translation_domain(w->ag, GETTEXT_PACKAGE);
    gtk_action_group_add_actions(w->ag, entries, G_N_ELEMENTS(entries), w);
    gtk_action_group_add_toggle_actions(w->ag, toggles, G_N_ELEMENTS(toggles), w);
    gtk_action_group_add_radio_actions(w->ag, tools, G_N_ELEMENTS(tools), TOOL_NONE, G_CALLBACK(a_tool), w);
    /* en la barra normal el nombre va abajo del ícono: corto */
    g_object_set(act(w, "PrevPage"), "short-label", _("Previous"), NULL);
    g_object_set(act(w, "NextPage"), "short-label", _("Next"), NULL);
    g_object_set(act(w, "ZoomIn"), "short-label", _("Zoom In"), NULL);
    g_object_set(act(w, "ZoomOut"), "short-label", _("Zoom Out"), NULL);
    g_object_set(act(w, "FitWidth"), "short-label", _("Width"), NULL);
    g_object_set(act(w, "FitPage"), "short-label", _("Height"), NULL);
    g_object_set(act(w, "Dual"), "short-label", _("Dual"), NULL);
    g_object_set(act(w, "Open"), "short-label", _("Open"), NULL);
    g_object_set(act(w, "ZoomReal"), "short-label", _("100 %"), NULL);
    g_object_set(act(w, "FirstPage"), "short-label", _("First"), NULL);
    g_object_set(act(w, "LastPage"), "short-label", _("Last"), NULL);
    g_object_set(act(w, "AddMark"), "short-label", _("Bookmark"), NULL);
    g_object_set(act(w, "Sidebar"), "short-label", _("Panel"), NULL);
    g_object_set(act(w, "Print"), "short-label", _("Print"), NULL);
    g_object_set(act(w, "Find"), "short-label", _("Find"), NULL);
    g_object_set(act(w, "AnnotBar"), "short-label", _("Correct"), NULL);
    g_object_set(act(w, "ToolNone"), "short-label", _("Read"), NULL);
    g_object_set(act(w, "ToolStrike"), "short-label", _("Strike"), NULL);
    g_object_set(act(w, "UndoAnnot"), "short-label", _("Undo"), NULL);
    g_object_set(act(w, "ManageMarks"), "short-label", _("Bookmarks"), NULL);

    w->ui = gtk_ui_manager_new();
    gtk_ui_manager_insert_action_group(w->ui, w->ag, 0);
    if (!gtk_ui_manager_add_ui_from_string(w->ui, ui_xml, -1, &err)) {
        g_warning("UI: %s", err->message);
        g_error_free(err);
    }
    gtk_window_add_accel_group(GTK_WINDOW(w->win), gtk_ui_manager_get_accel_group(w->ui));
    w->menubar = gtk_ui_manager_get_widget(w->ui, "/Menu");
    w->toolbar = gtk_ui_manager_get_widget(w->ui, "/Toolbar");

    /* el cuadro de la página, entre Anterior y Siguiente */
    ph = gtk_ui_manager_get_widget(w->ui, "/Toolbar/NextPage");
    pos = gtk_toolbar_get_item_index(GTK_TOOLBAR(w->toolbar), GTK_TOOL_ITEM(ph));
    gtk_toolbar_insert(GTK_TOOLBAR(w->toolbar), page_item(w), pos);
    for (i = 0; compact_only[i]; i++) {
        char      *path = g_strconcat("/Toolbar/", compact_only[i], NULL);
        GtkWidget *it = gtk_ui_manager_get_widget(w->ui, path);
        if (it) {
            gtk_widget_set_no_show_all(it, TRUE);
            w->compact_only = g_slist_prepend(w->compact_only, it);
        }
        g_free(path);
    }
    tbstyle_add(w->toolbar);   /* normal o compacta (Ctrl+Alt+H) */
    /* la barra de Corregir, abajo de la otra (Ctrl+K) */
    w->annotbar = gtk_ui_manager_get_widget(w->ui, "/AnnotBar");
    {
        GtkWidget *phw = gtk_ui_manager_get_widget(w->ui, "/AnnotBar/UndoAnnot");
        int        at = gtk_toolbar_get_item_index(GTK_TOOLBAR(w->annotbar), GTK_TOOL_ITEM(phw));
        gtk_toolbar_insert(GTK_TOOLBAR(w->annotbar), annots_colors_item(w), at - 1);
    }
    tbstyle_add(w->annotbar);
    gtk_widget_set_no_show_all(w->annotbar, FALSE);
    tbstyle_watch(act(w, "ToolbarCompact"));
    g_signal_connect(act(w, "ToolbarCompact"), "toggled", G_CALLBACK(on_compact_toggled), w);

    w->view = view_new();
    view_set_changed_cb(w->view, G_CALLBACK(on_view_changed), w);
    view_set_menu_cb(w->view, on_page_menu, w);
    view_set_form_cb(w->view, forms_activate, w);
    view_set_annot_cb(w->view, annots_create, annots_open, w);
    marks_init(w);
    gtk_drag_dest_set(view_area(w->view), GTK_DEST_DEFAULT_ALL, drop, 1, GDK_ACTION_COPY);
    g_signal_connect(view_area(w->view), "drag-data-received", G_CALLBACK(on_drop), w);

    /* barra de estado: archivo | formato y tamaño | hoja | página | zoom */
    status = gtk_hbox_new(FALSE, 12);
    gtk_container_set_border_width(GTK_CONTAINER(status), 2);
    w->file_label = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(w->file_label), 0, .5);
    gtk_label_set_ellipsize(GTK_LABEL(w->file_label), PANGO_ELLIPSIZE_MIDDLE);
    w->page_label = gtk_label_new("");
    w->zoom_label = gtk_label_new("");
    w->info_label = gtk_label_new("");
    w->paper_label = gtk_label_new("");
    gtk_widget_set_tooltip_text(w->info_label, _("Format and size of the file"));
    gtk_widget_set_tooltip_text(w->paper_label, _("Paper size of this page"));
    gtk_label_set_width_chars(GTK_LABEL(w->zoom_label), 6);
    gtk_misc_set_alignment(GTK_MISC(w->zoom_label), 1, .5);
    gtk_box_pack_start(GTK_BOX(status), w->file_label, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(status), w->info_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), gtk_vseparator_new(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), w->paper_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), gtk_vseparator_new(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), w->page_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), gtk_vseparator_new(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(status), w->zoom_label, FALSE, FALSE, 4);
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(frame), status);
    w->statusbar = frame;

    w->vbox = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(w->vbox), w->menubar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(w->vbox), w->toolbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(w->vbox), w->annotbar, FALSE, FALSE, 0);
    /* panel lateral | páginas */
    w->paned = gtk_hpaned_new();
    gtk_paned_pack1(GTK_PANED(w->paned), sidebar_new(w), FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(w->paned), view_widget(w->view), TRUE, TRUE);
    gtk_paned_set_position(GTK_PANED(w->paned), prefs.sidebar_width);
    g_signal_connect(w->paned, "notify::position", G_CALLBACK(on_paned_moved), w);
    gtk_box_pack_start(GTK_BOX(w->vbox), w->paned, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(w->vbox), find_bar_new(w), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(w->vbox), frame, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->win), w->vbox);
    gtk_widget_show_all(w->vbox);
    gtk_widget_hide(w->annotbar);
    sync_compact(w);
    annots_sync_colors(w);
    gtk_action_set_sensitive(act(w, "UndoAnnot"), FALSE);
    sidebar_show_tab(w, prefs.sidebar_tab);
    gtk_widget_set_visible(gtk_paned_get_child1(GTK_PANED(w->paned)), prefs.sidebar);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Sidebar")), prefs.sidebar);

    g_signal_connect(w->win, "key-press-event", G_CALLBACK(on_key_press), w);
    g_signal_connect(w->win, "configure-event", G_CALLBACK(on_configure), w);
    g_signal_connect(w->win, "window-state-event", G_CALLBACK(on_window_state), w);
    g_signal_connect(w->win, "delete-event", G_CALLBACK(on_delete), w);
    g_signal_connect(w->win, "destroy", G_CALLBACK(on_destroy), w);

    syncing = TRUE;
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "FitWidth")), prefs.fit == FIT_WIDTH);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "FitPage")), prefs.fit == FIT_PAGE);
    gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(act(w, "Dual")), prefs.dual);
    syncing = FALSE;
    set_title(w);
    on_view_changed(w->view, w);
    gtk_widget_grab_focus(view_area(w->view));
    return w;
}
