/* sidebar.c - panel lateral izquierdo: índice, páginas en miniatura y
 * marcadores (F9)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Las miniaturas las dibuja el mismo hilo que las páginas, con menos
 * prioridad (primero lo que se lee), y solo las que se ven en el panel y
 * unas pocas de más. Las que quedan lejos se liberan: con un libro de 1000
 * páginas, el panel no pasa de unos 3 MB.
 */
#include <string.h>
#include "dogreader.h"
#include "icons.h"

#define THUMB_W   112     /* ancho de las miniaturas */
#define THUMB_KEEP 24     /* cuántas se guardan alrededor de las visibles */

enum { I_TITLE, I_PAGE, I_Y, I_PAGESTR, N_I };       /* índice */
enum { T_PAGE, T_PIXBUF, T_LABEL, N_T };              /* miniaturas */
enum { M_PAGE, M_TEXT, M_INDEX, N_M };                /* marcadores */

struct _DogSidebar {
    DogWindow    *w;
    GtkWidget    *notebook, *index_tv, *index_empty, *thumbs_tv, *marks_tv;
    GtkTreeStore *index;
    GtkListStore *thumbs, *marks;
    gboolean      index_done;
    GdkPixbuf    *blank;
    guint         owner, gen, update_id;
    int           th;                     /* alto de las miniaturas */
    gboolean      syncing;
    GSList       *rows;                   /* filas del índice de un DjVu */
};

/* ---- índice ---------------------------------------------------------- */

static void
dest_place(DogDoc *doc, PopplerDest *dest, int *page, double *y)
{
    PopplerDest *named = NULL;

    *page = -1;
    *y = 0;
    if (dest->type == POPPLER_DEST_NAMED) {
        named = poppler_document_find_dest(doc->pdf, dest->named_dest);
        if (!named)
            return;
        dest = named;
    }
    *page = dest->page_num - 1;
    if (*page >= 0 && *page < doc->n_pages && dest->change_top &&
        dest->type != POPPLER_DEST_FIT && dest->type != POPPLER_DEST_FITH)
        *y = MAX(0, doc->ph[*page] - dest->top);
    if (named)
        poppler_dest_free(named);
}

static void
add_index(DogSidebar *s, PopplerIndexIter *it, GtkTreeIter *parent)
{
    do {
        PopplerAction   *a = poppler_index_iter_get_action(it);
        PopplerIndexIter *child;
        GtkTreeIter       row;
        int               page = -1;
        double            y = 0;
        char             *pstr;

        if (a && a->type == POPPLER_ACTION_GOTO_DEST && a->goto_dest.dest)
            dest_place(s->w->doc, a->goto_dest.dest, &page, &y);
        pstr = page >= 0 ? doc_page_label(s->w->doc, page) : g_strdup("");
        gtk_tree_store_insert_with_values(s->index, &row, parent, -1,
                                          I_TITLE, a && a->any.title ? a->any.title : "",
                                          I_PAGE, page, I_Y, y, I_PAGESTR, pstr, -1);
        g_free(pstr);
        child = poppler_index_iter_get_child(it);
        if (child) {
            add_index(s, child, &row);
            poppler_index_iter_free(child);
        }
        if (a)
            poppler_action_free(a);
    } while (poppler_index_iter_next(it));
}

/* una fila del índice de un DjVu; devuelve la fila para sus hijos */
static gpointer
add_outline_row(gpointer parent, const char *title, int page, gpointer data)
{
    DogSidebar  *s = data;
    GtkTreeIter *row = g_new(GtkTreeIter, 1);
    char        *pstr;

    if (page >= s->w->doc->n_pages)
        page = -1;
    pstr = page >= 0 ? doc_page_label(s->w->doc, page) : g_strdup("");
    gtk_tree_store_insert_with_values(s->index, row, parent, -1, I_TITLE, title, I_PAGE, page, I_Y, 0.0,
                                      I_PAGESTR, pstr, -1);
    g_free(pstr);
    /* las filas se liberan con el sidebar: pocas y chicas */
    s->rows = g_slist_prepend(s->rows, row);
    return row;
}

/* El índice se arma la primera vez que se mira */
static void
build_index(DogSidebar *s)
{
    PopplerIndexIter *it;
    gboolean          any;

    if (s->index_done || !s->w->doc)
        return;
    s->index_done = TRUE;
    gtk_tree_store_clear(s->index);
    g_slist_free_full(s->rows, g_free);
    s->rows = NULL;
    doc_lock(s->w->doc);
    if (s->w->doc->pdf) {
        it = poppler_index_iter_new(s->w->doc->pdf);
        if (it) {
            add_index(s, it, NULL);
            poppler_index_iter_free(it);
        }
    } else
        fmt_outline(s->w->doc, add_outline_row, s);
    doc_unlock(s->w->doc);
    any = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(s->index), NULL) > 0;
    gtk_widget_set_visible(gtk_widget_get_parent(s->index_tv), any);
    gtk_widget_set_visible(s->index_empty, !any);
    /* abierto el primer nivel, como en evince */
    if (any) {
        GtkTreeIter it2;
        GtkTreePath *p;
        gtk_tree_model_get_iter_first(GTK_TREE_MODEL(s->index), &it2);
        do {
            p = gtk_tree_model_get_path(GTK_TREE_MODEL(s->index), &it2);
            if (gtk_tree_model_iter_n_children(GTK_TREE_MODEL(s->index), &it2) <= 12)
                gtk_tree_view_expand_row(GTK_TREE_VIEW(s->index_tv), p, FALSE);
            gtk_tree_path_free(p);
        } while (gtk_tree_model_iter_next(GTK_TREE_MODEL(s->index), &it2));
    }
}

static void
on_index_activated(GtkTreeView *tv, GtkTreePath *path, GtkTreeViewColumn *c, DogSidebar *s)
{
    GtkTreeIter it;
    int         page;
    double      y;

    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(s->index), &it, path))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(s->index), &it, I_PAGE, &page, I_Y, &y, -1);
    if (page >= 0)
        view_jump_point(s->w->view, page, y + 18);
}

/* un clic alcanza (como en el índice de un libro) */
static void
on_index_changed(GtkTreeSelection *sel, DogSidebar *s)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    GtkTreePath  *p;

    if (s->syncing || !gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    p = gtk_tree_model_get_path(m, &it);
    on_index_activated(NULL, p, NULL, s);
    gtk_tree_path_free(p);
}

/* ---- miniaturas ------------------------------------------------------ */

static GdkPixbuf *
surface_to_pixbuf(cairo_surface_t *cs)
{
    int        w = cairo_image_surface_get_width(cs), h = cairo_image_surface_get_height(cs);
    int        ss = cairo_image_surface_get_stride(cs), ds, x, y;
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w + 2, h + 2);
    guchar    *src = cairo_image_surface_get_data(cs), *dst;

    gdk_pixbuf_fill(pb, 0x55585cff);   /* el borde */
    dst = gdk_pixbuf_get_pixels(pb);
    ds = gdk_pixbuf_get_rowstride(pb);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            guint32 p = *(guint32 *)(src + y * ss + x * 4);
            guchar *d = dst + (y + 1) * ds + (x + 1) * 3;
            d[0] = (p >> 16) & 255;
            d[1] = (p >> 8) & 255;
            d[2] = p & 255;
        }
    return pb;
}

static double
thumb_scale(DogSidebar *s, int page)
{
    return THUMB_W / s->w->doc->pw[page];
}

static void
on_thumb(RenderJob *job, gpointer data)
{
    DogSidebar *s = data;
    GtkTreeIter it;

    if (s->w->doc && job->page < s->w->doc->n_pages &&
        gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(s->thumbs), &it, NULL, job->page)) {
        GdkPixbuf *pb = surface_to_pixbuf(job->surface);
        gtk_list_store_set(s->thumbs, &it, T_PIXBUF, pb, -1);
        g_object_unref(pb);
    }
    render_job_free(job);
}

static gboolean
update_thumbs(gpointer data)
{
    DogSidebar  *s = data;
    GtkTreePath *a, *b;
    int          first, last, i, n;
    GtkTreeIter  it;

    s->update_id = 0;
    if (!s->w->doc || !gtk_widget_get_visible(s->notebook) || !GTK_WIDGET_REALIZED(s->thumbs_tv) ||
        gtk_notebook_get_current_page(GTK_NOTEBOOK(s->notebook)) != 1)
        return FALSE;
    if (!gtk_tree_view_get_visible_range(GTK_TREE_VIEW(s->thumbs_tv), &a, &b))
        return FALSE;
    first = gtk_tree_path_get_indices(a)[0];
    last = gtk_tree_path_get_indices(b)[0];
    gtk_tree_path_free(a);
    gtk_tree_path_free(b);
    n = s->w->doc->n_pages;
    s->gen++;
    render_drop_old(s->owner, s->gen);
    /* después de lo que se está leyendo: prioridad 300 en adelante */
    for (i = MAX(0, first - 2); i <= MIN(n - 1, last + 3); i++) {
        GdkPixbuf *pb;
        gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(s->thumbs), &it, NULL, i);
        gtk_tree_model_get(GTK_TREE_MODEL(s->thumbs), &it, T_PIXBUF, &pb, -1);
        if (pb)
            g_object_unref(pb);
        else {
            double       sc = thumb_scale(s, i);
            GdkRectangle r = { 0, 0, THUMB_W, MAX(1, (int)(s->w->doc->ph[i] * sc + .5)) };
            render_request(s->owner, s->w->doc, s->gen, i, sc, &r, FALSE,
                           300 + (i >= first && i <= last ? 0 : 50) + i - first, 0);
        }
    }
    /* las lejanas se liberan */
    if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(s->thumbs), &it)) {
        i = 0;
        do {
            if (i < first - THUMB_KEEP || i > last + THUMB_KEEP) {
                GdkPixbuf *pb;
                gtk_tree_model_get(GTK_TREE_MODEL(s->thumbs), &it, T_PIXBUF, &pb, -1);
                if (pb) {
                    g_object_unref(pb);
                    gtk_list_store_set(s->thumbs, &it, T_PIXBUF, NULL, -1);
                }
            }
            i++;
        } while (gtk_tree_model_iter_next(GTK_TREE_MODEL(s->thumbs), &it));
    }
    return FALSE;
}

static void
schedule_thumbs(DogSidebar *s)
{
    if (!s->update_id)
        s->update_id = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE + 20, update_thumbs, s, NULL);
}

static void
on_thumbs_scrolled(GtkAdjustment *adj, DogSidebar *s)
{
    schedule_thumbs(s);
}

/* mientras llega, una hoja en blanco del mismo tamaño */
static void
thumb_cell(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
    DogSidebar *s = data;
    GdkPixbuf  *pb;

    gtk_tree_model_get(m, it, T_PIXBUF, &pb, -1);
    g_object_set(r, "pixbuf", pb ? pb : s->blank, NULL);
    if (pb)
        g_object_unref(pb);
}

static void
on_thumb_changed(GtkTreeSelection *sel, DogSidebar *s)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    int           page;

    if (s->syncing || !gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    gtk_tree_model_get(m, &it, T_PAGE, &page, -1);
    view_jump(s->w->view, page - 1);
}

/* ---- marcadores ------------------------------------------------------ */

void
sidebar_marks_changed(DogWindow *w)
{
    DogSidebar *s = w->side;
    guint       i;

    if (!s)
        return;
    s->syncing = TRUE;
    gtk_list_store_clear(s->marks);
    for (i = 0; i < w->marks->len; i++) {
        DogMark *m = &g_array_index(w->marks, DogMark, i);
        gtk_list_store_insert_with_values(s->marks, NULL, -1, M_PAGE, m->page + 1, M_TEXT, m->text,
                                          M_INDEX, i, -1);
    }
    s->syncing = FALSE;
}

static int
selected_mark(DogSidebar *s)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    int           i = -1;

    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->marks_tv)), &m, &it))
        gtk_tree_model_get(m, &it, M_INDEX, &i, -1);
    return i;
}

static void
on_mark_changed(GtkTreeSelection *sel, DogSidebar *s)
{
    int i;

    if (s->syncing)
        return;
    i = selected_mark(s);
    if (i >= 0 && (guint)i < s->w->marks->len) {
        DogMark *m = &g_array_index(s->w->marks, DogMark, i);
        view_jump_point(s->w->view, m->page, m->y);
    }
}

static gboolean
on_marks_key(GtkWidget *tv, GdkEventKey *ev, DogSidebar *s)
{
    if (ev->state & gtk_accelerator_get_default_mod_mask())
        return FALSE;
    if (ev->keyval == GDK_Delete || ev->keyval == GDK_KP_Delete) {
        marks_remove(s->w, selected_mark(s));
        return TRUE;
    }
    if (ev->keyval == GDK_F2) {
        marks_edit(s->w, selected_mark(s));
        return TRUE;
    }
    return FALSE;
}

static gboolean
on_marks_press(GtkWidget *tv, GdkEventButton *ev, DogSidebar *s)
{
    GtkTreePath *p;

    if (ev->button != 3 || ev->type != GDK_BUTTON_PRESS)
        return FALSE;
    if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(tv), (int)ev->x, (int)ev->y, &p, NULL, NULL, NULL)) {
        GtkTreeIter it;
        int         i;
        gtk_tree_model_get_iter(GTK_TREE_MODEL(s->marks), &it, p);
        gtk_tree_model_get(GTK_TREE_MODEL(s->marks), &it, M_INDEX, &i, -1);
        gtk_tree_path_free(p);
        if (i >= 0 && (guint)i < s->w->marks->len) {
            DogMark *m = &g_array_index(s->w->marks, DogMark, i);
            /* el mismo menú que sobre la cinta */
            dog_page_menu(s->w, ev, m->page, m->y, i);
        }
        return TRUE;
    }
    return FALSE;
}

/* ---- armar ----------------------------------------------------------- */

/* Listas apretadas, como las de un índice impreso: sin aire entre
 * renglones, la letra un poco más chica y menos sangría por nivel. */
static void
compact_tree(GtkWidget *tv)
{
    static gboolean rc_done;

    if (!rc_done) {
        gtk_rc_parse_string("style \"dogreader-side\" {\n"
                            "  GtkTreeView::vertical-separator = 0\n"
                            "  GtkTreeView::expander-size = 10\n"
                            "  GtkTreeView::horizontal-separator = 2\n"
                            "}\n"
                            "widget \"*.dogreader-side\" style \"dogreader-side\"\n");
        rc_done = TRUE;
    }
    gtk_widget_set_name(tv, "dogreader-side");
}

static GtkCellRenderer *
compact_text(void)
{
    GtkCellRenderer *r = gtk_cell_renderer_text_new();
    g_object_set(r, "ypad", 0, "xpad", 2, "scale", 0.9, NULL);
    return r;
}

static GtkWidget *
scrolled(GtkWidget *child)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), child);
    return sw;
}

static gboolean
sync_later(gpointer data)
{
    DogSidebar *s = data;
    if (s->w->side == s)
        sidebar_page_changed(s->w);
    return FALSE;
}

static void
on_switch(GtkNotebook *nb, gpointer page, guint n, DogSidebar *s)
{
    prefs.sidebar_tab = n;
    if (n == 0)
        build_index(s);
    schedule_thumbs(s);
    g_idle_add_full(G_PRIORITY_LOW, sync_later, s, NULL);
}

/* pestañas con solo el ícono (el nombre, en el globito): así entran las
 * tres aunque el panel sea angosto */
static GtkWidget *
tab_label(const char *stock, const char *text, const char *keys)
{
    GtkWidget *img = gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU);
    GtkWidget *ev = gtk_event_box_new();
    char      *tip = g_strdup_printf("%s (%s)", text, keys);

    gtk_event_box_set_visible_window(GTK_EVENT_BOX(ev), FALSE);
    gtk_container_add(GTK_CONTAINER(ev), img);
    gtk_widget_set_tooltip_text(ev, tip);
    gtk_misc_set_padding(GTK_MISC(img), 8, 0);
    gtk_widget_show_all(ev);
    g_free(tip);
    return ev;
}

GtkWidget *
sidebar_new(DogWindow *w)
{
    DogSidebar        *s = g_new0(DogSidebar, 1);
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;
    GtkWidget         *box, *sw;

    w->side = s;
    s->w = w;
    s->owner = render_owner_new(on_thumb, s);
    s->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(s->notebook), TRUE);

    /* índice */
    s->index = gtk_tree_store_new(N_I, G_TYPE_STRING, G_TYPE_INT, G_TYPE_DOUBLE, G_TYPE_STRING);
    s->index_tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->index));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(s->index_tv), FALSE);
    gtk_tree_view_set_enable_tree_lines(GTK_TREE_VIEW(s->index_tv), TRUE);
    gtk_tree_view_set_level_indentation(GTK_TREE_VIEW(s->index_tv), 0);
    compact_tree(s->index_tv);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(s->index_tv), I_TITLE);
    r = compact_text();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", I_TITLE, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->index_tv), c);
    r = compact_text();
    g_object_set(r, "foreground", "#55585c", "xalign", 1.0, NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", I_PAGESTR, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->index_tv), c);
    g_signal_connect(s->index_tv, "row-activated", G_CALLBACK(on_index_activated), s);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->index_tv)), "changed",
                     G_CALLBACK(on_index_changed), s);
    box = gtk_vbox_new(FALSE, 0);
    s->index_empty = gtk_label_new(_("This document has no table of contents."));
    gtk_label_set_line_wrap(GTK_LABEL(s->index_empty), TRUE);
    gtk_widget_set_no_show_all(s->index_empty, TRUE);
    gtk_box_pack_start(GTK_BOX(box), scrolled(s->index_tv), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), s->index_empty, TRUE, TRUE, 12);
    gtk_notebook_append_page(GTK_NOTEBOOK(s->notebook), box, tab_label(GTK_STOCK_INDEX, _("Contents"), "Ctrl+Alt+1"));

    /* miniaturas: todas del mismo alto (fixed-height-mode), así una lista de
     * mil páginas no se mide entera */
    s->thumbs = gtk_list_store_new(N_T, G_TYPE_INT, GDK_TYPE_PIXBUF, G_TYPE_STRING);
    s->thumbs_tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->thumbs));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(s->thumbs_tv), FALSE);
    r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "ypad", 2, "xpad", 2, NULL);
    c = gtk_tree_view_column_new();
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_column_pack_start(c, r, FALSE);
    gtk_tree_view_column_set_cell_data_func(c, r, thumb_cell, s, NULL);
    r = compact_text();
    g_object_set(r, "xalign", 0.0, "foreground", "#55585c", "scale", 0.9, "xpad", 2, NULL);
    gtk_tree_view_column_pack_start(c, r, TRUE);
    gtk_tree_view_column_add_attribute(c, r, "text", T_LABEL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->thumbs_tv), c);
    gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(s->thumbs_tv), TRUE);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(s->thumbs_tv), FALSE);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->thumbs_tv)), "changed",
                     G_CALLBACK(on_thumb_changed), s);
    sw = scrolled(s->thumbs_tv);
    g_signal_connect(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw)), "value-changed",
                     G_CALLBACK(on_thumbs_scrolled), s);
    g_signal_connect_swapped(s->thumbs_tv, "size-allocate", G_CALLBACK(schedule_thumbs), s);
    gtk_notebook_append_page(GTK_NOTEBOOK(s->notebook), sw, tab_label(GTK_STOCK_DND_MULTIPLE, _("Thumbnails"), "Ctrl+Alt+2"));

    /* marcadores */
    s->marks = gtk_list_store_new(N_M, G_TYPE_INT, G_TYPE_STRING, G_TYPE_INT);
    s->marks_tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->marks));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(s->marks_tv), FALSE);
    compact_tree(s->marks_tv);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(s->marks_tv), M_TEXT);
    r = compact_text();
    g_object_set(r, "foreground", "#55585c", "xalign", 1.0, NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", M_PAGE, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->marks_tv), c);
    r = compact_text();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    c = gtk_tree_view_column_new_with_attributes(NULL, r, "text", M_TEXT, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(s->marks_tv), c);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->marks_tv)), "changed",
                     G_CALLBACK(on_mark_changed), s);
    g_signal_connect(s->marks_tv, "key-press-event", G_CALLBACK(on_marks_key), s);
    g_signal_connect(s->marks_tv, "button-press-event", G_CALLBACK(on_marks_press), s);
    gtk_notebook_append_page(GTK_NOTEBOOK(s->notebook), scrolled(s->marks_tv),
                             tab_label(DOG_STOCK_BOOKMARK, _("Bookmarks"), "Ctrl+Alt+3"));

    g_signal_connect_after(s->notebook, "switch-page", G_CALLBACK(on_switch), s);
    gtk_widget_set_size_request(s->notebook, 120, -1);
    return s->notebook;
}

void
sidebar_set_doc(DogWindow *w)
{
    DogSidebar *s = w->side;
    int         i, n;
    double      sc;

    /* lo pedido para el documento anterior ya no sirve */
    render_owner_free(s->owner);
    s->owner = render_owner_new(on_thumb, s);
    s->index_done = FALSE;
    gtk_tree_store_clear(s->index);
    gtk_list_store_clear(s->thumbs);
    if (s->blank)
        g_object_unref(s->blank);
    s->blank = NULL;
    if (!w->doc)
        return;
    n = w->doc->n_pages;
    /* la hoja en blanco, con la medida de la primera página */
    sc = THUMB_W / w->doc->pw[0];
    s->th = MAX(1, (int)(w->doc->ph[0] * sc + .5));
    s->blank = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, THUMB_W + 2, s->th + 2);
    gdk_pixbuf_fill(s->blank, 0x55585cff);
    {
        GdkPixbuf *white = gdk_pixbuf_new_subpixbuf(s->blank, 1, 1, THUMB_W, s->th);
        gdk_pixbuf_fill(white, 0xffffffff);
        g_object_unref(white);
    }
    for (i = 0; i < n; i++) {
        char *label = doc_page_label(w->doc, i);
        gtk_list_store_insert_with_values(s->thumbs, NULL, -1, T_PAGE, i + 1, T_LABEL, label, -1);
        g_free(label);
    }
    if (gtk_notebook_get_current_page(GTK_NOTEBOOK(s->notebook)) == 0 &&
        gtk_widget_get_visible(s->notebook))
        build_index(s);
    schedule_thumbs(s);
}

/* Al cambiar de página: la miniatura (y el capítulo) acompañan */
void
sidebar_page_changed(DogWindow *w)
{
    DogSidebar  *s = w->side;
    GtkTreePath *p;
    int          page;

    if (!s || !w->doc || !gtk_widget_get_visible(s->notebook))
        return;
    page = view_page(w->view);
    s->syncing = TRUE;
    if (gtk_notebook_get_current_page(GTK_NOTEBOOK(s->notebook)) == 1) {
        GtkTreePath *a = NULL, *b = NULL;
        p = gtk_tree_path_new_from_indices(page, -1);
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(s->thumbs_tv)), p);
        /* si no se ve, que aparezca, sin mover el panel si ya está a la vista */
        if (gtk_tree_view_get_visible_range(GTK_TREE_VIEW(s->thumbs_tv), &a, &b) &&
            (gtk_tree_path_compare(p, a) <= 0 || gtk_tree_path_compare(p, b) >= 0))
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(s->thumbs_tv), p, NULL, TRUE, .3, 0);
        if (a)
            gtk_tree_path_free(a);
        if (b)
            gtk_tree_path_free(b);
        gtk_tree_path_free(p);
    }
    s->syncing = FALSE;
}

/* La página cambió (un campo completado, un comentario): su miniatura,
 * de nuevo */
void
sidebar_page_dirty(DogWindow *w, int page)
{
    DogSidebar *s = w->side;
    GtkTreeIter it;

    if (!s || !w->doc)
        return;
    if (gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(s->thumbs), &it, NULL, page))
        gtk_list_store_set(s->thumbs, &it, T_PIXBUF, NULL, -1);
    schedule_thumbs(s);
}

void
sidebar_show_tab(DogWindow *w, int tab)
{
    gtk_notebook_set_current_page(GTK_NOTEBOOK(w->side->notebook), tab);
}

int
sidebar_tab(DogWindow *w)
{
    return gtk_notebook_get_current_page(GTK_NOTEBOOK(w->side->notebook));
}

void
sidebar_focus(DogWindow *w)
{
    DogSidebar *s = w->side;
    GtkWidget  *tv[] = { s->index_tv, s->thumbs_tv, s->marks_tv };
    int         n = gtk_notebook_get_current_page(GTK_NOTEBOOK(s->notebook));
    gtk_widget_grab_focus(tv[CLAMP(n, 0, 2)]);
}

void
sidebar_free(DogWindow *w)
{
    DogSidebar *s = w->side;

    if (s->update_id)
        g_source_remove(s->update_id);
    render_owner_free(s->owner);
    g_object_unref(s->index);
    g_object_unref(s->thumbs);
    g_object_unref(s->marks);
    if (s->blank)
        g_object_unref(s->blank);
    g_slist_free_full(s->rows, g_free);
    g_free(s);
    w->side = NULL;
}
