/* search.c - buscar texto: la barra de abajo (Ctrl+F) y la búsqueda en
 * segundo plano
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Se busca de a una página por vuelta del bucle principal, empezando por la
 * que se está leyendo y siguiendo hacia adelante (dando la vuelta al
 * final): la primera coincidencia aparece enseguida aunque el libro tenga
 * mil páginas, y la ventana nunca se traba. Si el hilo que dibuja está
 * usando el documento, se espera a la vuelta siguiente en vez de quedarse
 * bloqueado. De cada página se guardan solo los rectángulos encontrados.
 */
#include <string.h>
#include "dogreader.h"

struct _DogFind {
    DogWindow *w;
    GtkWidget *bar, *entry, *prev, *next, *case_btn, *word_btn, *status;
    GPtrArray *pages;       /* por página: GArray de DogRect, o NULL */
    gboolean  *done;        /* páginas ya buscadas */
    int        n, searched, total;
    int        start, at;   /* desde dónde se empezó y por dónde va */
    int        cur_page, cur_idx;
    gboolean   want_first;  /* saltar a la primera que aparezca */
    char      *text;
    guint      idle_id, delay_id;
};

static void
free_array(gpointer a)
{
    if (a)
        g_array_unref(a);
}

static void
free_pages(DogFind *f)
{
    if (f->pages)
        g_ptr_array_free(f->pages, TRUE);
    f->pages = NULL;
    g_free(f->done);
    f->done = NULL;
}

static void
update_status(DogFind *f)
{
    char *s = NULL;

    if (!f->text || !*f->text)
        s = g_strdup("");
    else if (f->total == 0 && f->searched >= f->n)
        s = g_strdup(_("Not found"));
    else if (f->searched < f->n) {
        int pct = f->n ? f->searched * 100 / f->n : 100;
        s = f->total ? g_strdup_printf(_("%d found (searching… %d %%)"), f->total, pct)
                     : g_strdup_printf(_("Searching… %d %%"), pct);
    } else
        s = g_strdup_printf(ngettext("%d match", "%d matches", f->total), f->total);
    gtk_label_set_text(GTK_LABEL(f->status), s);
    g_free(s);
    gtk_widget_set_sensitive(f->prev, f->total > 0);
    gtk_widget_set_sensitive(f->next, f->total > 0);
    /* en rojo claro si no hay nada, como en Firefox */
    if (f->text && *f->text && f->total == 0 && f->searched >= f->n) {
        GdkColor c = { 0, 0xffff, 0xd8d8, 0xd8d8 };
        gtk_widget_modify_base(f->entry, GTK_STATE_NORMAL, &c);
    } else
        gtk_widget_modify_base(f->entry, GTK_STATE_NORMAL, NULL);
}

static void
show_current(DogFind *f)
{
    GArray *a;

    view_set_find(f->w->view, f->pages, f->cur_page, f->cur_idx);
    if (f->cur_page < 0 || !f->pages || !(a = g_ptr_array_index(f->pages, f->cur_page)))
        return;
    view_show_rect(f->w->view, f->cur_page, &g_array_index(a, DogRect, f->cur_idx));
}

static gboolean
search_step(gpointer data)
{
    DogFind         *f = data;
    DogDoc          *doc = f->w->doc;
    PopplerPage     *p;
    PopplerFindFlags flags = POPPLER_FIND_DEFAULT;
    GList           *hits, *l;
    GArray          *a = NULL;
    int              page;

    if (!doc || f->searched >= f->n) {
        f->idle_id = 0;
        update_status(f);
        return FALSE;
    }
    /* el hilo que dibuja tiene el documento: a la próxima */
    if (!doc_trylock(doc))
        return TRUE;
    page = f->at;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(f->case_btn)))
        flags |= POPPLER_FIND_CASE_SENSITIVE;
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(f->word_btn)))
        flags |= POPPLER_FIND_WHOLE_WORDS_ONLY;
    if (!doc->pdf) {   /* DjVu con OCR: se busca en el texto de la página */
        TextCache *tc = text_cache_new();
        doc_unlock(doc);
        a = text_find(text_get(tc, doc, page), f->text,
                      gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(f->case_btn)),
                      gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(f->word_btn)));
        text_cache_free(tc);
        hits = NULL;
        goto found;
    }
    /* una PopplerPage nueva: la guardada en el documento juntaría el texto de
     * todas las páginas buscadas */
    p = poppler_document_get_page(doc->pdf, page);
    hits = p ? poppler_page_find_text_with_options(p, f->text, flags) : NULL;
    if (p)
        g_object_unref(p);
    doc_unlock(doc);

    for (l = hits; l; l = l->next) {
        PopplerRectangle *r = l->data;
        /* poppler mide desde abajo */
        DogRect d = { r->x1, doc->ph[page] - r->y2, r->x2, doc->ph[page] - r->y1 };
        if (!a)
            a = g_array_new(FALSE, FALSE, sizeof(DogRect));
        g_array_append_val(a, d);
        poppler_rectangle_free(r);
    }
    g_list_free(hits);
found:
    if (a) {
        g_ptr_array_index(f->pages, page) = a;
        f->total += a->len;
        if (f->want_first) {
            f->want_first = FALSE;
            f->cur_page = page;
            f->cur_idx = 0;
            show_current(f);
        } else
            view_set_find(f->w->view, f->pages, f->cur_page, f->cur_idx);
    }
    f->done[page] = TRUE;
    f->searched++;
    f->at = (f->at + 1) % f->n;
    if ((f->searched & 7) == 0 || f->searched >= f->n)
        update_status(f);
    if (f->searched >= f->n) {
        f->idle_id = 0;
        update_status(f);
        return FALSE;
    }
    return TRUE;
}

static void
stop(DogFind *f)
{
    if (f->idle_id)
        g_source_remove(f->idle_id);
    f->idle_id = 0;
    if (f->delay_id)
        g_source_remove(f->delay_id);
    f->delay_id = 0;
}

/* Vuelve a buscar desde la página actual */
static void
restart(DogFind *f)
{
    stop(f);
    free_pages(f);
    g_free(f->text);
    f->text = g_strdup(gtk_entry_get_text(GTK_ENTRY(f->entry)));
    f->total = f->searched = 0;
    f->cur_page = -1;
    f->cur_idx = 0;
    view_set_find(f->w->view, NULL, -1, 0);
    if (!f->w->doc || !*f->text) {
        f->n = 0;
        update_status(f);
        return;
    }
    f->n = f->w->doc->n_pages;
    f->pages = g_ptr_array_new_full(f->n, free_array);
    g_ptr_array_set_size(f->pages, f->n);
    f->done = g_new0(gboolean, f->n);
    f->start = f->at = view_page(f->w->view);
    f->want_first = TRUE;
    f->idle_id = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE + 30, search_step, f, NULL);
    update_status(f);
}

static gboolean
restart_later(gpointer data)
{
    DogFind *f = data;
    f->delay_id = 0;
    restart(f);
    return FALSE;
}

static void
on_changed(GtkEditable *e, DogFind *f)
{
    /* se espera a que se deje de escribir */
    if (f->delay_id)
        g_source_remove(f->delay_id);
    f->delay_id = g_timeout_add(250, restart_later, f);
}

static void
on_option(GtkToggleButton *b, DogFind *f)
{
    restart(f);
}

void
find_step(DogWindow *w, int dir)
{
    DogFind *f = w->find;
    int      k, page;
    GArray  *a;

    if (!f || !f->pages || f->total == 0)
        return;
    if (f->cur_page >= 0 && (a = g_ptr_array_index(f->pages, f->cur_page))) {
        int i = f->cur_idx + dir;
        if (i >= 0 && (guint)i < a->len) {
            f->cur_idx = i;
            show_current(f);
            return;
        }
    }
    page = f->cur_page >= 0 ? f->cur_page : view_page(w->view);
    for (k = 1; k <= f->n; k++) {
        int p = ((page + dir * k) % f->n + f->n) % f->n;
        if ((a = g_ptr_array_index(f->pages, p)) && a->len) {
            f->cur_page = p;
            f->cur_idx = dir > 0 ? 0 : (int)a->len - 1;
            show_current(f);
            return;
        }
    }
}

static void
on_next(GtkButton *b, DogFind *f)
{
    find_step(f->w, 1);
}

static void
on_prev(GtkButton *b, DogFind *f)
{
    find_step(f->w, -1);
}

static void
on_activate(GtkEntry *e, DogFind *f)
{
    if (f->delay_id) {   /* Enter antes de que arranque: ya */
        restart(f);
        return;
    }
    find_step(f->w, 1);
}

static gboolean
on_key(GtkWidget *e, GdkEventKey *ev, DogFind *f)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();

    if (ev->keyval == GDK_Escape) {
        find_hide(f->w);
        return TRUE;
    }
    if ((ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter) && mods == GDK_SHIFT_MASK) {
        find_step(f->w, -1);
        return TRUE;
    }
    return FALSE;
}

GtkWidget *
find_bar_new(DogWindow *w)
{
    DogFind   *f = g_new0(DogFind, 1);
    GtkWidget *box, *close, *label;

    w->find = f;
    f->w = w;
    f->cur_page = -1;
    box = gtk_hbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(box), 2);
    close = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
    gtk_button_set_image(GTK_BUTTON(close), gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(close, _("Close the search (Esc)"));
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(find_hide), w);
    label = gtk_label_new_with_mnemonic(_("_Find:"));
    f->entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(f->entry), 24);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), f->entry);
    g_signal_connect(f->entry, "changed", G_CALLBACK(on_changed), f);
    g_signal_connect(f->entry, "activate", G_CALLBACK(on_activate), f);
    g_signal_connect(f->entry, "key-press-event", G_CALLBACK(on_key), f);
    f->prev = gtk_button_new_with_mnemonic(_("_Previous"));
    gtk_button_set_image(GTK_BUTTON(f->prev), gtk_image_new_from_stock(GTK_STOCK_GO_UP, GTK_ICON_SIZE_MENU));
    gtk_button_set_relief(GTK_BUTTON(f->prev), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(f->prev, _("Previous match (Shift+F3, Shift+Enter)"));
    g_signal_connect(f->prev, "clicked", G_CALLBACK(on_prev), f);
    f->next = gtk_button_new_with_mnemonic(_("_Next"));
    gtk_button_set_image(GTK_BUTTON(f->next), gtk_image_new_from_stock(GTK_STOCK_GO_DOWN, GTK_ICON_SIZE_MENU));
    gtk_button_set_relief(GTK_BUTTON(f->next), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(f->next, _("Next match (F3, Enter)"));
    g_signal_connect(f->next, "clicked", G_CALLBACK(on_next), f);
    f->case_btn = gtk_check_button_new_with_mnemonic(_("_Match case"));
    g_signal_connect(f->case_btn, "toggled", G_CALLBACK(on_option), f);
    f->word_btn = gtk_check_button_new_with_mnemonic(_("_Whole words"));
    g_signal_connect(f->word_btn, "toggled", G_CALLBACK(on_option), f);
    f->status = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(f->status), 0, .5);
    gtk_label_set_ellipsize(GTK_LABEL(f->status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(box), close, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), f->entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), f->prev, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), f->next, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), f->case_btn, FALSE, FALSE, 6);
    gtk_box_pack_start(GTK_BOX(box), f->word_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), f->status, TRUE, TRUE, 6);
    f->bar = box;
    gtk_widget_show_all(box);          /* los de adentro, visibles */
    gtk_widget_hide(box);
    gtk_widget_set_no_show_all(box, TRUE);   /* y la barra, solo con Ctrl+F */
    update_status(f);
    return box;
}

void
find_show(DogWindow *w)
{
    DogFind *f = w->find;
    char    *sel;

    if (!w->doc)
        return;
    gtk_widget_show(f->bar);
    /* con texto seleccionado (corto), se busca eso */
    if (view_has_selection(w->view) && (sel = view_selection_text(w->view))) {
        if (*sel && strlen(sel) < 80 && !strchr(sel, '\n'))
            gtk_entry_set_text(GTK_ENTRY(f->entry), sel);
        g_free(sel);
    }
    gtk_widget_grab_focus(f->entry);
    gtk_editable_select_region(GTK_EDITABLE(f->entry), 0, -1);
}

void
find_hide(DogWindow *w)
{
    DogFind *f = w->find;

    stop(f);
    gtk_widget_hide(f->bar);
    view_set_find(w->view, NULL, -1, 0);
    free_pages(f);
    g_free(f->text);
    f->text = NULL;
    f->total = f->searched = f->n = 0;
    gtk_widget_grab_focus(view_area(w->view));
}

/* El documento cambió (recarga): se busca de nuevo si la barra está */
void
find_doc_changed(DogWindow *w)
{
    DogFind *f = w->find;

    if (!f)
        return;
    if (gtk_widget_get_visible(f->bar) && w->doc)
        restart(f);
    else {
        stop(f);
        free_pages(f);
    }
}

void
find_free(DogWindow *w)
{
    DogFind *f = w->find;

    stop(f);
    free_pages(f);
    g_free(f->text);
    g_free(f);
    w->find = NULL;
}
