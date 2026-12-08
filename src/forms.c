/* forms.c - completar formularios PDF y guardar el PDF
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Un clic en un campo:
 *   - casilla o botón de opción: se marca o se desmarca;
 *   - texto: aparece un cuadro para escribir justo encima del campo
 *     (Enter, Tab o un clic afuera lo guardan; Esc lo deja como estaba;
 *     en los de varios renglones, Ctrl+Enter);
 *   - lista o combo: un menú con las opciones.
 * Los cambios van al documento en memoria (con el lock: el hilo que dibuja
 * lo está usando) y la página se vuelve a dibujar. Ctrl+S los guarda en el
 * mismo PDF: se escribe un archivo nuevo al lado y después se lo pone en
 * lugar del original, así un corte de luz a mitad de camino no lo rompe.
 */
#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>
#include "dogreader.h"

/* ---- guardar --------------------------------------------------------- */

gboolean
doc_save(DogDoc *d, const char *path, GError **err)
{
    char    *tmp, *uri;
    gboolean ok;

    if (!d->pdf) {   /* otros formatos: no cambian, se copia el archivo */
        GFile *from = g_file_new_for_path(d->path), *to = g_file_new_for_path(path);
        ok = g_file_equal(from, to) ||
             g_file_copy(from, to, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, err);
        g_object_unref(from);
        g_object_unref(to);
        return ok;
    }

    /* siempre a un archivo nuevo en la misma carpeta y después rename():
     * poppler todavía está leyendo el original */
    tmp = g_strdup_printf("%s.dogreader-%d.tmp", path, (int)getpid());
    uri = g_filename_to_uri(tmp, NULL, err);
    if (!uri) {
        g_free(tmp);
        return FALSE;
    }
    doc_lock(d);
    ok = poppler_document_save(d->pdf, uri, err);
    doc_unlock(d);
    g_free(uri);
    if (ok && g_rename(tmp, path) != 0) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), "%s", g_strerror(errno));
        ok = FALSE;
    }
    if (!ok)
        g_unlink(tmp);
    g_free(tmp);
    return ok;
}

/* ---- después de un cambio -------------------------------------------- */

static void
changed(DogWindow *w, int page)
{
    w->doc->modified = TRUE;
    view_page_changed(w->view, page);
    sidebar_page_dirty(w, page);
    dog_window_update_title(w);
}

/* ---- casillas y botones de opción ------------------------------------ */

static void
toggle_button(DogWindow *w, int page, PopplerFormField *f)
{
    PopplerFormButtonType t = poppler_form_field_button_get_button_type(f);
    gboolean              on;

    if (t == POPPLER_FORM_BUTTON_PUSH)
        return;
    doc_lock(w->doc);
    on = poppler_form_field_button_get_state(f);
    /* un botón de opción no se desmarca tocándolo: se marca otro */
    if (t == POPPLER_FORM_BUTTON_RADIO)
        poppler_form_field_button_set_state(f, TRUE);
    else
        poppler_form_field_button_set_state(f, !on);
    doc_unlock(w->doc);
    if (t == POPPLER_FORM_BUTTON_RADIO && on)
        return;
    changed(w, page);
}

/* ---- texto ----------------------------------------------------------- */

typedef struct {
    DogWindow        *w;
    PopplerFormField *field;
    int               page;
    GtkWidget        *popup, *edit;   /* GtkEntry o GtkTextView */
    gboolean          multi, done;
} TextEdit;

static char *
edit_text(TextEdit *te)
{
    if (!te->multi)
        return g_strdup(gtk_entry_get_text(GTK_ENTRY(te->edit)));
    {
        GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(te->edit));
        GtkTextIter    s, e;
        gtk_text_buffer_get_bounds(b, &s, &e);
        return gtk_text_buffer_get_text(b, &s, &e, FALSE);
    }
}

static void
finish(TextEdit *te, gboolean keep)
{
    if (te->done)
        return;
    te->done = TRUE;
    if (keep) {
        char *now = edit_text(te), *before;
        doc_lock(te->w->doc);
        before = poppler_form_field_text_get_text(te->field);
        if (g_strcmp0(before ? before : "", now) != 0) {
            poppler_form_field_text_set_text(te->field, now);
            doc_unlock(te->w->doc);
            changed(te->w, te->page);
        } else
            doc_unlock(te->w->doc);
        g_free(before);
        g_free(now);
    }
    gdk_keyboard_ungrab(GDK_CURRENT_TIME);
    gdk_pointer_ungrab(GDK_CURRENT_TIME);
    gtk_grab_remove(te->popup);
    gtk_widget_grab_focus(view_area(te->w->view));
    gtk_widget_destroy(te->popup);   /* libera te: lo último */
}

static gboolean
on_edit_key(GtkWidget *wid, GdkEventKey *ev, TextEdit *te)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();

    switch (ev->keyval) {
    case GDK_Escape:
        finish(te, FALSE);
        return TRUE;
    case GDK_Tab:
    case GDK_ISO_Left_Tab:
        finish(te, TRUE);
        return TRUE;
    case GDK_Return:
    case GDK_KP_Enter:
        /* en uno de varios renglones, Enter es un renglón nuevo */
        if (!te->multi || mods == GDK_CONTROL_MASK) {
            finish(te, TRUE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* un clic afuera del cuadro lo guarda (con el grab, los clics en el resto
 * de la ventana también llegan acá) */
static gboolean
on_popup_press(GtkWidget *popup, GdkEventButton *ev, TextEdit *te)
{
    int w, h;

    gdk_drawable_get_size(popup->window, &w, &h);
    if (gdk_window_get_toplevel(ev->window) != popup->window ||
        (ev->window == popup->window && (ev->x < 0 || ev->y < 0 || ev->x > w || ev->y > h))) {
        finish(te, TRUE);
        return TRUE;
    }
    return FALSE;
}

static void
on_popup_destroy(GtkWidget *popup, TextEdit *te)
{
    g_object_unref(te->field);
    g_free(te);
}

static void
edit_text_field(DogWindow *w, int page, PopplerFormField *f, const GdkRectangle *r, guint32 time)
{
    TextEdit             *te = g_new0(TextEdit, 1);
    GtkWidget            *popup, *frame;
    PangoFontDescription *font;
    char                 *text;
    int                   ox, oy, px;

    te->w = w;
    te->field = g_object_ref(f);
    te->page = page;
    doc_lock(w->doc);
    text = poppler_form_field_text_get_text(f);
    te->multi = poppler_form_field_text_get_text_type(f) == POPPLER_FORM_TEXT_MULTILINE;
    doc_unlock(w->doc);

    te->popup = popup = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_transient_for(GTK_WINDOW(popup), GTK_WINDOW(w->win));
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_OUT);
    /* la letra, del tamaño del campo (ni muy chica ni enorme) */
    px = te->multi ? 13 : CLAMP(r->height * 6 / 10, 9, 28);
    font = pango_font_description_from_string("Sans");
    pango_font_description_set_absolute_size(font, px * PANGO_SCALE);
    if (te->multi) {
        GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        te->edit = gtk_text_view_new();
        gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(te->edit), GTK_WRAP_WORD_CHAR);
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(te->edit)), text ? text : "", -1);
        gtk_container_add(GTK_CONTAINER(sw), te->edit);
        gtk_container_add(GTK_CONTAINER(frame), sw);
    } else {
        te->edit = gtk_entry_new();
        gtk_entry_set_has_frame(GTK_ENTRY(te->edit), FALSE);
        gtk_entry_set_text(GTK_ENTRY(te->edit), text ? text : "");
        {
            int max = poppler_form_field_text_get_max_len(f);
            if (max > 0)
                gtk_entry_set_max_length(GTK_ENTRY(te->edit), max);
        }
        if (poppler_form_field_text_is_password(f))
            gtk_entry_set_visibility(GTK_ENTRY(te->edit), FALSE);
        gtk_container_add(GTK_CONTAINER(frame), te->edit);
    }
    gtk_widget_modify_font(te->edit, font);
    pango_font_description_free(font);
    g_free(text);
    gtk_container_add(GTK_CONTAINER(popup), frame);
    gdk_window_get_origin(view_area(w->view)->window, &ox, &oy);
    gtk_window_move(GTK_WINDOW(popup), ox + r->x, oy + r->y);
    gtk_widget_set_size_request(popup, MAX(r->width, 80),
                                te->multi ? MAX(r->height, 70) : MAX(r->height, px + 8));
    g_signal_connect(te->edit, "key-press-event", G_CALLBACK(on_edit_key), te);
    g_signal_connect(popup, "button-press-event", G_CALLBACK(on_popup_press), te);
    g_signal_connect(popup, "destroy", G_CALLBACK(on_popup_destroy), te);
    gtk_widget_add_events(popup, GDK_BUTTON_PRESS_MASK);
    gtk_widget_show_all(popup);
    gtk_widget_grab_focus(te->edit);
    /* el cuadro se queda con el teclado y con los clics, como un menú */
    gtk_grab_add(popup);
    gdk_keyboard_grab(popup->window, TRUE, time);
    gdk_pointer_grab(popup->window, TRUE, GDK_BUTTON_PRESS_MASK, NULL, NULL, time);
    if (!te->multi)
        gtk_editable_set_position(GTK_EDITABLE(te->edit), -1);
}

/* ---- listas y combos ------------------------------------------------- */

typedef struct {
    DogWindow        *w;
    PopplerFormField *field;
    int               page, item;
} ChoiceItem;

static void
on_choice(GtkMenuItem *mi, ChoiceItem *ci)
{
    DogWindow        *w = ci->w;
    PopplerFormField *f = ci->field;

    doc_lock(w->doc);
    if (poppler_form_field_choice_can_select_multiple(f))
        poppler_form_field_choice_toggle_item(f, ci->item);
    else {
        poppler_form_field_choice_unselect_all(f);
        poppler_form_field_choice_select_item(f, ci->item);
    }
    doc_unlock(w->doc);
    changed(w, ci->page);
}

static void
free_choice(gpointer data, GClosure *c)
{
    ChoiceItem *ci = data;
    g_object_unref(ci->field);
    g_free(ci);
}

static void
choose(DogWindow *w, int page, PopplerFormField *f, GdkEventButton *ev, const GdkRectangle *r)
{
    GtkWidget *menu = gtk_menu_new();
    int        i, n;
    gboolean   multi;

    doc_lock(w->doc);
    n = poppler_form_field_choice_get_n_items(f);
    multi = poppler_form_field_choice_can_select_multiple(f);
    for (i = 0; i < n; i++) {
        char       *label = poppler_form_field_choice_get_item(f, i);
        gboolean    sel = poppler_form_field_choice_is_item_selected(f, i);
        GtkWidget  *mi;
        ChoiceItem *ci = g_new(ChoiceItem, 1);
        mi = gtk_check_menu_item_new_with_label(label ? label : "");
        gtk_check_menu_item_set_draw_as_radio(GTK_CHECK_MENU_ITEM(mi), !multi);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), sel);
        ci->w = w;
        ci->field = g_object_ref(f);
        ci->page = page;
        ci->item = i;
        g_signal_connect_data(mi, "activate", G_CALLBACK(on_choice), ci, free_choice, 0);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
        g_free(label);
    }
    doc_unlock(w->doc);
    if (n == 0) {
        gtk_widget_destroy(menu);
        return;
    }
    (void)r;
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
}

/* ---- el clic --------------------------------------------------------- */

void
forms_activate(int page, PopplerFormField *f, const GdkRectangle *r, GdkEventButton *ev, gpointer data)
{
    DogWindow *w = data;

    switch (poppler_form_field_get_field_type(f)) {
    case POPPLER_FORM_FIELD_BUTTON:
        toggle_button(w, page, f);
        break;
    case POPPLER_FORM_FIELD_TEXT:
        edit_text_field(w, page, f, r, ev->time);
        break;
    case POPPLER_FORM_FIELD_CHOICE:
        choose(w, page, f, ev, r);
        break;
    default:
        break;
    }
}
