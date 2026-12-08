/* marks.c - marcadores con texto («Ecuación de Newton») en las páginas
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Los marcadores son tuyos, no del documento: se guardan en
 * ~/.config/dogreader/marcadores.ini y el PDF no se toca (sirve con los
 * PDF de solo lectura, con los que te mandan y con los que se vuelven a
 * generar, como un LaTeX). Cada documento es una sección con su ruta; además
 * se guarda una «huella» (tamaño y md5 del principio del archivo), así si
 * el PDF se mueve o se renombra, sus marcadores lo encuentran igual.
 *
 * Los cambios quedan en memoria hasta Guardar (Ctrl+S); al cerrar la
 * ventana, si hay cambios sin guardar, pregunta.
 */
#include <string.h>
#include <glib/gstdio.h>
#include "dogreader.h"

#define FP_BYTES (256 * 1024)

enum { C_PAGE, C_TEXT, C_INDEX, N_C };

static char *
db_path(void)
{
    return g_build_filename(g_get_user_config_dir(), DOG_APP, "marcadores.ini", NULL);
}

/* tamaño y md5 del principio del archivo */
static char *
fingerprint(const char *path)
{
    FILE      *f = fopen(path, "rb");
    GChecksum *ck;
    guchar    *buf;
    size_t     n;
    char      *out;
    GStatBuf   st;

    if (!f)
        return NULL;
    if (g_stat(path, &st) != 0) {
        fclose(f);
        return NULL;
    }
    buf = g_malloc(FP_BYTES);
    n = fread(buf, 1, FP_BYTES, f);
    fclose(f);
    ck = g_checksum_new(G_CHECKSUM_MD5);
    g_checksum_update(ck, buf, n);
    out = g_strdup_printf("%" G_GINT64_FORMAT ":%s", (gint64)st.st_size, g_checksum_get_string(ck));
    g_checksum_free(ck);
    g_free(buf);
    return out;
}

static void
mark_clear(gpointer p)
{
    g_free(((DogMark *)p)->text);
}

static gint
by_place(gconstpointer a, gconstpointer b)
{
    const DogMark *x = a, *y = b;
    if (x->page != y->page)
        return x->page - y->page;
    return x->y < y->y ? -1 : x->y > y->y;
}

static void
changed(DogWindow *w, gboolean dirty)
{
    g_array_sort(w->marks, by_place);
    if (dirty)
        w->marks_dirty = TRUE;
    view_marks_changed(w->view);
    marks_update_ui(w);
}

/* ---- leer y guardar -------------------------------------------------- */

static void
read_group(DogWindow *w, GKeyFile *kf, const char *group)
{
    char **keys = g_key_file_get_keys(kf, group, NULL, NULL);
    int    i;

    for (i = 0; keys && keys[i]; i++) {
        char  **v;
        gsize   n;
        DogMark m;
        if (!g_str_has_prefix(keys[i], "m"))
            continue;
        v = g_key_file_get_string_list(kf, group, keys[i], &n, NULL);
        if (v && n >= 3) {
            m.page = atoi(v[0]) - 1;
            m.y = g_ascii_strtod(v[1], NULL);
            m.text = g_strdup(v[2]);
            if (m.page >= 0)
                g_array_append_val(w->marks, m);
            else
                g_free(m.text);
        }
        g_strfreev(v);
    }
    g_strfreev(keys);
}

void
marks_load(DogWindow *w)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = db_path();

    g_array_set_size(w->marks, 0);
    w->marks_dirty = FALSE;
    if (w->doc && g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        if (g_key_file_has_group(kf, w->doc->path))
            read_group(w, kf, w->doc->path);
        else {
            /* ¿se movió o se renombró? se busca por la huella */
            char  *fp = fingerprint(w->doc->path);
            char **groups = g_key_file_get_groups(kf, NULL);
            int    i;
            for (i = 0; fp && groups[i]; i++) {
                char *h = g_key_file_get_string(kf, groups[i], "huella", NULL);
                gboolean same = h && g_str_equal(h, fp) &&
                                !g_file_test(groups[i], G_FILE_TEST_EXISTS);
                g_free(h);
                if (same) {
                    read_group(w, kf, groups[i]);
                    /* que se guarden con la ruta nueva */
                    w->marks_dirty = w->marks->len > 0;
                    break;
                }
            }
            g_strfreev(groups);
            g_free(fp);
        }
    }
    g_key_file_free(kf);
    g_free(path);
    changed(w, FALSE);
}

gboolean
marks_save(DogWindow *w)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = db_path(), *dir, *data, *fp, **groups;
    GError   *err = NULL;
    guint     i;
    gboolean  ok;

    if (!w->doc)
        return TRUE;
    g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    fp = fingerprint(w->doc->path);
    /* si venían de una ruta que ya no existe (archivo movido), esa se va */
    groups = g_key_file_get_groups(kf, NULL);
    for (i = 0; fp && groups[i]; i++) {
        char *h = g_key_file_get_string(kf, groups[i], "huella", NULL);
        if (h && g_str_equal(h, fp) && !g_file_test(groups[i], G_FILE_TEST_EXISTS))
            g_key_file_remove_group(kf, groups[i], NULL);
        g_free(h);
    }
    g_strfreev(groups);
    g_key_file_remove_group(kf, w->doc->path, NULL);
    if (w->marks->len > 0) {
        if (fp)
            g_key_file_set_string(kf, w->doc->path, "huella", fp);
        for (i = 0; i < w->marks->len; i++) {
            DogMark    *m = &g_array_index(w->marks, DogMark, i);
            char        key[16], page[16], y[G_ASCII_DTOSTR_BUF_SIZE];
            const char *v[3];
            g_snprintf(key, sizeof key, "m%03u", i + 1);
            g_snprintf(page, sizeof page, "%d", m->page + 1);
            g_ascii_formatd(y, sizeof y, "%.1f", m->y);
            v[0] = page;
            v[1] = y;
            v[2] = m->text;
            g_key_file_set_string_list(kf, w->doc->path, key, v, 3);
        }
    }
    data = g_key_file_to_data(kf, NULL, NULL);
    dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0700);
    ok = g_file_set_contents(path, data, -1, &err);
    if (ok)
        w->marks_dirty = FALSE;
    else {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                              GTK_BUTTONS_CLOSE, _("Could not save the bookmarks"));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", err->message);
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_error_free(err);
    }
    g_free(dir);
    g_free(data);
    g_free(fp);
    g_free(path);
    g_key_file_free(kf);
    marks_update_ui(w);
    return ok;
}

gboolean
marks_ask_save(DogWindow *w)
{
    GtkWidget *d;
    char      *name;
    int        r;

    if (!w->doc || !w->marks_dirty)
        return TRUE;
    gtk_window_present(GTK_WINDOW(w->win));
    name = g_filename_display_basename(w->doc->path);
    d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                               GTK_BUTTONS_NONE, _("Save the bookmarks of «%s»?"), name);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("They are kept by DogReader, not in the PDF: the file is not changed."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("Do_n't Save"), GTK_RESPONSE_NO,
                           GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_SAVE, GTK_RESPONSE_YES, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_YES);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(name);
    if (r == GTK_RESPONSE_YES)
        return marks_save(w);
    return r == GTK_RESPONSE_NO;
}

/* ---- agregar, cambiar, quitar ---------------------------------------- */

/* El texto del marcador; NULL si se cancela */
static char *
ask_text(DogWindow *w, const char *title, const char *text, int page)
{
    GtkWidget *d, *box, *label, *entry;
    char      *msg, *out = NULL;

    d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(w->win), GTK_DIALOG_MODAL,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    msg = g_strdup_printf(_("Bookmark on page %d:"), page + 1);
    label = gtk_label_new(msg);
    gtk_misc_set_alignment(GTK_MISC(label), 0, .5);
    g_free(msg);
    entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 36);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_text(GTK_ENTRY(entry), text ? text : "");
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        out = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))));
        if (!*out) {
            g_free(out);
            out = g_strdup_printf(_("Page %d"), page + 1);
        }
    }
    gtk_widget_destroy(d);
    return out;
}

void
marks_add(DogWindow *w, int page, double y)
{
    DogMark m;

    if (!w->doc)
        return;
    m.text = ask_text(w, _("Add Bookmark"), NULL, page);
    if (!m.text)
        return;
    m.page = page;
    m.y = y;
    g_array_append_val(w->marks, m);
    changed(w, TRUE);
}

void
marks_edit(DogWindow *w, int i)
{
    DogMark *m;
    char    *t;

    if (i < 0 || (guint)i >= w->marks->len)
        return;
    m = &g_array_index(w->marks, DogMark, i);
    t = ask_text(w, _("Edit Bookmark"), m->text, m->page);
    if (!t)
        return;
    g_free(m->text);
    m->text = t;
    changed(w, TRUE);
}

void
marks_remove(DogWindow *w, int i)
{
    if (i < 0 || (guint)i >= w->marks->len)
        return;
    g_array_remove_index(w->marks, i);
    changed(w, TRUE);
}

void
marks_step(DogWindow *w, int dir)
{
    int    page, i, best = -1;
    double x, y;

    if (!w->doc || w->marks->len == 0)
        return;
    view_get_point(w->view, &page, &x, &y);
    y += 18 + 1;   /* lo que muestra view_jump_point */
    if (dir > 0) {
        for (i = 0; i < (int)w->marks->len && best < 0; i++) {
            DogMark *m = &g_array_index(w->marks, DogMark, i);
            if (m->page > page || (m->page == page && m->y > y + 1))
                best = i;
        }
    } else {
        for (i = (int)w->marks->len - 1; i >= 0 && best < 0; i--) {
            DogMark *m = &g_array_index(w->marks, DogMark, i);
            if (m->page < page || (m->page == page && m->y < y - 2))
                best = i;
        }
    }
    if (best >= 0) {
        DogMark *m = &g_array_index(w->marks, DogMark, best);
        view_jump_point(w->view, m->page, m->y);
    }
}

/* ---- el menú Marcadores ---------------------------------------------- */

static void
on_mark_item(GtkAction *a, DogWindow *w)
{
    guint i = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(a), "mark"));
    if (i < w->marks->len) {
        DogMark *m = &g_array_index(w->marks, DogMark, i);
        view_jump_point(w->view, m->page, m->y);
    }
}

static void fill_store(DogWindow *w);

void
marks_update_ui(DogWindow *w)
{
    GList *acts, *l;
    guint  i, n = MIN(w->marks->len, 40);   /* el resto, en Administrar */

    if (w->marks_merge)
        gtk_ui_manager_remove_ui(w->ui, w->marks_merge);
    acts = gtk_action_group_list_actions(w->marks_ag);
    for (l = acts; l; l = l->next)
        gtk_action_group_remove_action(w->marks_ag, l->data);
    g_list_free(acts);
    gtk_ui_manager_ensure_update(w->ui);
    w->marks_merge = gtk_ui_manager_new_merge_id(w->ui);
    for (i = 0; i < n; i++) {
        DogMark   *m = &g_array_index(w->marks, DogMark, i);
        char       name[24], *label, *esc;
        GtkAction *a;
        g_snprintf(name, sizeof name, "Mark%u", i);
        /* "_" marcaría una tecla: se duplica */
        {
            char **parts = g_strsplit(m->text, "_", -1);
            esc = g_strjoinv("__", parts);
            g_strfreev(parts);
        }
        label = g_strdup_printf(_("p. %d — %s"), m->page + 1, esc);
        a = gtk_action_new(name, label, NULL, NULL);
        g_object_set_data(G_OBJECT(a), "mark", GUINT_TO_POINTER(i));
        g_signal_connect(a, "activate", G_CALLBACK(on_mark_item), w);
        gtk_action_group_add_action(w->marks_ag, a);
        g_object_unref(a);
        gtk_ui_manager_add_ui(w->ui, w->marks_merge, "/Menu/MarksMenu/MarksHere", name, name,
                              GTK_UI_MANAGER_MENUITEM, FALSE);
        g_free(label);
        g_free(esc);
    }
    {
        GtkAction *save = gtk_action_group_get_action(w->ag, "SaveMarks");
        gboolean   has = w->doc != NULL;
        gtk_action_set_sensitive(save, has && w->marks_dirty);
        gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "AddMark"), has);
        gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "ManageMarks"), has);
        gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "PrevMark"), has && w->marks->len);
        gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "NextMark"), has && w->marks->len);
    }
    if (w->marks_win)
        fill_store(w);
    sidebar_marks_changed(w);
}

/* ---- Administrar marcadores ------------------------------------------ */

static void
fill_store(DogWindow *w)
{
    guint i;

    gtk_list_store_clear(w->marks_store);
    for (i = 0; i < w->marks->len; i++) {
        DogMark *m = &g_array_index(w->marks, DogMark, i);
        gtk_list_store_insert_with_values(w->marks_store, NULL, -1, C_PAGE, m->page + 1,
                                          C_TEXT, m->text, C_INDEX, i, -1);
    }
}

static int
selected(DogWindow *w, GtkTreeView *tv)
{
    GtkTreeModel *model;
    GtkTreeIter   it;
    int           i = -1;

    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tv), &model, &it))
        gtk_tree_model_get(model, &it, C_INDEX, &i, -1);
    return i;
}

static void
on_row_activated(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *col, DogWindow *w)
{
    int i = selected(w, tv);
    if (i >= 0) {
        DogMark *m = &g_array_index(w->marks, DogMark, i);
        view_jump_point(w->view, m->page, m->y);
    }
}

static void
on_text_edited(GtkCellRendererText *r, char *path, char *text, DogWindow *w)
{
    GtkTreeIter it;
    int         i;

    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(w->marks_store), &it, path))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(w->marks_store), &it, C_INDEX, &i, -1);
    text = g_strstrip(g_strdup(text));
    if (*text && i >= 0 && (guint)i < w->marks->len) {
        DogMark *m = &g_array_index(w->marks, DogMark, i);
        if (strcmp(m->text, text) != 0) {
            g_free(m->text);
            m->text = text;
            text = NULL;
            changed(w, TRUE);
        }
    }
    g_free(text);
}

static void
on_go(GtkButton *b, DogWindow *w)
{
    GtkTreeView *tv = g_object_get_data(G_OBJECT(w->marks_win), "tree");
    GtkTreePath *p;
    gtk_tree_view_get_cursor(tv, &p, NULL);
    if (p) {
        on_row_activated(tv, p, NULL, w);
        gtk_tree_path_free(p);
    }
}

static void
on_rename(GtkButton *b, DogWindow *w)
{
    GtkTreeView *tv = g_object_get_data(G_OBJECT(w->marks_win), "tree");
    GtkTreePath *p;
    gtk_tree_view_get_cursor(tv, &p, NULL);
    if (p) {
        gtk_tree_view_set_cursor(tv, p, gtk_tree_view_get_column(tv, 1), TRUE);
        gtk_tree_path_free(p);
    }
}

static void
on_delete(GtkButton *b, DogWindow *w)
{
    GtkTreeView *tv = g_object_get_data(G_OBJECT(w->marks_win), "tree");
    marks_remove(w, selected(w, tv));
}

static void
on_save(GtkButton *b, DogWindow *w)
{
    marks_save(w);
}

static gboolean
on_manage_key(GtkWidget *win, GdkEventKey *ev, DogWindow *w)
{
    GtkTreeView *tv = g_object_get_data(G_OBJECT(win), "tree");
    guint        mods = ev->state & gtk_accelerator_get_default_mod_mask();

    if (GTK_IS_ENTRY(gtk_window_get_focus(GTK_WINDOW(win))))
        return FALSE;   /* cambiando un texto: Esc y Supr son de la edición */
    if (ev->keyval == GDK_Escape) {
        gtk_widget_destroy(win);
        return TRUE;
    }
    if (gtk_widget_has_focus(GTK_WIDGET(tv)) && mods == 0) {
        if (ev->keyval == GDK_Delete || ev->keyval == GDK_KP_Delete) {
            on_delete(NULL, w);
            return TRUE;
        }
        if (ev->keyval == GDK_F2) {
            on_rename(NULL, w);
            return TRUE;
        }
    }
    if (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_s || ev->keyval == GDK_S)) {
        marks_save(w);
        return TRUE;
    }
    if (mods == GDK_CONTROL_MASK && (ev->keyval == GDK_w || ev->keyval == GDK_W ||
                                     ev->keyval == GDK_b || ev->keyval == GDK_B)) {
        gtk_widget_destroy(win);
        return TRUE;
    }
    return FALSE;
}

static GtkWidget *
button(const char *stock, const char *label, const char *tip, GCallback cb, DogWindow *w)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);
    gtk_button_set_image(GTK_BUTTON(b), gtk_image_new_from_stock(stock, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, w);
    return b;
}

void
marks_manage(DogWindow *w)
{
    GtkWidget         *win, *vbox, *scroll, *tv, *bb;
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;
    char              *title, *name;

    if (!w->doc)
        return;
    if (w->marks_win) {
        gtk_window_present(GTK_WINDOW(w->marks_win));
        return;
    }
    win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    w->marks_win = win;
    g_signal_connect(win, "destroy", G_CALLBACK(gtk_widget_destroyed), &w->marks_win);
    name = g_filename_display_basename(w->doc->path);
    title = g_strdup_printf(_("Bookmarks of %s"), name);
    gtk_window_set_title(GTK_WINDOW(win), title);
    g_free(title);
    g_free(name);
    gtk_window_set_icon_name(GTK_WINDOW(win), DOG_APP);
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(w->win));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), 420, 360);
    gtk_container_set_border_width(GTK_CONTAINER(win), 8);

    if (!w->marks_store)
        w->marks_store = gtk_list_store_new(N_C, G_TYPE_INT, G_TYPE_STRING, G_TYPE_INT);
    fill_store(w);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(w->marks_store));
    g_object_set_data(G_OBJECT(win), "tree", tv);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(tv), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(tv), C_TEXT);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "xalign", 1.0, NULL);
    c = gtk_tree_view_column_new_with_attributes(_("Page"), r, "text", C_PAGE, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "editable", TRUE, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    g_signal_connect(r, "edited", G_CALLBACK(on_text_edited), w);
    c = gtk_tree_view_column_new_with_attributes(_("Bookmark"), r, "text", C_TEXT, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    g_signal_connect(tv, "row-activated", G_CALLBACK(on_row_activated), w);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), tv);

    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    gtk_container_add(GTK_CONTAINER(bb), button(GTK_STOCK_JUMP_TO, _("_Go"), _("Go to the bookmark (Enter)"), G_CALLBACK(on_go), w));
    gtk_container_add(GTK_CONTAINER(bb), button(GTK_STOCK_EDIT, _("_Rename"), _("Change the text (F2)"), G_CALLBACK(on_rename), w));
    gtk_container_add(GTK_CONTAINER(bb), button(GTK_STOCK_REMOVE, _("Re_move"), _("Remove the bookmark (Delete)"), G_CALLBACK(on_delete), w));
    gtk_container_add(GTK_CONTAINER(bb), button(GTK_STOCK_SAVE, _("_Save"), _("Save the bookmarks (Ctrl+S)"), G_CALLBACK(on_save), w));
    {
        GtkWidget *close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
        g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), win);
        gtk_container_add(GTK_CONTAINER(bb), close);
    }
    vbox = gtk_vbox_new(FALSE, 8);
    gtk_box_pack_start(GTK_BOX(vbox), scroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), bb, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(win), vbox);
    g_signal_connect(win, "key-press-event", G_CALLBACK(on_manage_key), w);
    gtk_widget_show_all(win);
    gtk_widget_grab_focus(tv);
}

/* ---- arranque -------------------------------------------------------- */

void
marks_init(DogWindow *w)
{
    w->marks = g_array_new(FALSE, TRUE, sizeof(DogMark));
    g_array_set_clear_func(w->marks, mark_clear);
    w->marks_ag = gtk_action_group_new("marks");
    gtk_ui_manager_insert_action_group(w->ui, w->marks_ag, 1);
    view_set_marks(w->view, w->marks);
}

void
marks_free(DogWindow *w)
{
    if (w->marks_win)
        gtk_widget_destroy(w->marks_win);
    if (w->marks_store)
        g_object_unref(w->marks_store);
    g_array_free(w->marks, TRUE);
    g_object_unref(w->marks_ag);
}
