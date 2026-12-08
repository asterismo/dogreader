/* annots.c - comentarios para corregir: nota, resaltado, subrayado,
 * tachado, rectángulo y círculo, guardados en el mismo PDF
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Con una herramienta elegida (la barra de Corregir, Ctrl+K), la vista
 * avisa qué se marcó (view.c) y acá se crea la anotación de PDF que
 * corresponde, con poppler-glib (todo lo que se usa existe desde poppler
 * 0.26; Slackware 15.0 trae la 21.12). Poppler les arma la apariencia, así
 * se ven y se imprimen en cualquier lector. Con Ctrl+S se guardan en el
 * PDF, junto con los formularios.
 *
 * El trazo a mano alzada (anotación «Ink») no está: poppler-glib no tiene
 * cómo crearlo, ni en la 21.12 ni en las más nuevas. Los que ya traiga el
 * PDF se ven igual.
 */
#include <string.h>
#include "dogreader.h"

typedef struct {
    int           page;
    PopplerAnnot *annot;
} Undo;

/* colores por herramienta (los de una birome roja y un resaltador) */
static const char *default_color[N_TOOLS] = {
    NULL, "#f5d327", "#ffe14a", "#d0202e", "#d0202e", "#d0202e", "#d0202e"
};

static const char *palette[] = { "#d0202e", "#ffe14a", "#3c9a2e", "#2a62b8", "#f08c1a", "#1c1c22" };

/* ---- colores --------------------------------------------------------- */

static const char *
tool_color(DogTool t)
{
    if (prefs.tool_color[t] && *prefs.tool_color[t])
        return prefs.tool_color[t];
    return default_color[t] ? default_color[t] : "#d0202e";
}

static PopplerColor
poppler_color(const char *spec)
{
    GdkColor     c;
    PopplerColor p = { 0xd000, 0x2000, 0x2e00 };

    if (gdk_color_parse(spec, &c)) {
        p.red = c.red;
        p.green = c.green;
        p.blue = c.blue;
    }
    return p;
}

/* ---- después de un cambio -------------------------------------------- */

static void
changed(DogWindow *w, int page)
{
    w->doc->modified = TRUE;
    view_annots_changed(w->view, page);
    sidebar_page_dirty(w, page);
    dog_window_update_title(w);
    gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "UndoAnnot"), w->undo && w->undo->len);
}

static void
push_undo(DogWindow *w, int page, PopplerAnnot *a)
{
    Undo u = { page, g_object_ref(a) };

    if (!w->undo)
        w->undo = g_array_new(FALSE, FALSE, sizeof(Undo));
    g_array_append_val(w->undo, u);
}

static void
forget_undo(DogWindow *w, PopplerAnnot *a)
{
    guint i;

    for (i = 0; w->undo && i < w->undo->len; i++) {
        Undo *u = &g_array_index(w->undo, Undo, i);
        if (u->annot == a) {
            g_object_unref(u->annot);
            g_array_remove_index(w->undo, i);
            return;
        }
    }
}

void
annots_clear_undo(DogWindow *w)
{
    guint i;

    for (i = 0; w->undo && i < w->undo->len; i++)
        g_object_unref(g_array_index(w->undo, Undo, i).annot);
    if (w->undo)
        g_array_set_size(w->undo, 0);
    gtk_action_set_sensitive(gtk_action_group_get_action(w->ag, "UndoAnnot"), FALSE);
}

/* ---- el texto de una nota o de un comentario ------------------------- */

static const char *
type_name(PopplerAnnot *a)
{
    switch (poppler_annot_get_annot_type(a)) {
    case POPPLER_ANNOT_TEXT:      return _("Note");
    case POPPLER_ANNOT_HIGHLIGHT: return _("Highlight");
    case POPPLER_ANNOT_UNDERLINE: return _("Underline");
    case POPPLER_ANNOT_SQUIGGLY:  return _("Squiggly underline");
    case POPPLER_ANNOT_STRIKE_OUT: return _("Strikeout");
    case POPPLER_ANNOT_SQUARE:    return _("Rectangle");
    case POPPLER_ANNOT_CIRCLE:    return _("Circle");
    case POPPLER_ANNOT_FREE_TEXT: return _("Text box");
    case POPPLER_ANNOT_INK:       return _("Freehand");
    case POPPLER_ANNOT_STAMP:     return _("Stamp");
    case POPPLER_ANNOT_LINE:      return _("Line");
    default:                      return _("Comment");
    }
}

enum { R_REMOVE = 1 };

/* El diálogo para escribir o leer el texto. Devuelve la respuesta y, con
 * GTK_RESPONSE_OK, el texto en *out. */
static int
text_dialog(DogWindow *w, const char *title, const char *info, const char *text, gboolean can_remove,
            char **out)
{
    GtkWidget     *d, *box, *label, *sw, *tv;
    GtkTextBuffer *b;
    int            r;

    d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(w->win), GTK_DIALOG_MODAL, NULL, NULL);
    if (can_remove) {
        GtkWidget *rm = gtk_dialog_add_button(GTK_DIALOG(d), _("_Remove the Comment"), R_REMOVE);
        gtk_button_set_image(GTK_BUTTON(rm), gtk_image_new_from_stock(GTK_STOCK_DELETE, GTK_ICON_SIZE_BUTTON));
    }
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(d), 380, 220);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    if (info) {
        label = gtk_label_new(info);
        gtk_misc_set_alignment(GTK_MISC(label), 0, .5);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    }
    tv = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(b, text ? text : "", -1);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
    label = gtk_label_new(_("Ctrl+Enter: OK"));
    gtk_misc_set_alignment(GTK_MISC(label), 1, .5);
    gtk_widget_set_sensitive(label, FALSE);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    {   /* Ctrl+Enter acepta; Enter solo es un renglón nuevo */
        GtkAccelGroup *ag = gtk_accel_group_new();
        GtkWidget     *ok = gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
        gtk_window_add_accel_group(GTK_WINDOW(d), ag);
        gtk_widget_add_accelerator(ok, "clicked", ag, GDK_Return, GDK_CONTROL_MASK, 0);
        gtk_widget_add_accelerator(ok, "clicked", ag, GDK_KP_Enter, GDK_CONTROL_MASK, 0);
        g_object_unref(ag);
    }
    gtk_widget_show_all(d);
    gtk_widget_grab_focus(tv);
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (r == GTK_RESPONSE_OK && out) {
        GtkTextIter s, e;
        gtk_text_buffer_get_bounds(b, &s, &e);
        *out = gtk_text_buffer_get_text(b, &s, &e, FALSE);
    }
    gtk_widget_destroy(d);
    return r;
}

/* ---- crear ----------------------------------------------------------- */

/* De puntos desde arriba (DogRect) al rectángulo de PDF (desde abajo) */
static PopplerRectangle
pdf_rect(DogDoc *doc, int page, const DogRect *r)
{
    double           h = doc->ph[page];
    PopplerRectangle p = { r->x1, h - r->y2, r->x2, h - r->y1 };
    return p;
}

void
annots_create(int page, DogTool tool, const DogRect *box, GArray *lines, gpointer data)
{
    DogWindow       *w = data;
    DogDoc          *doc = w->doc;
    PopplerPage     *p;
    PopplerAnnot    *a = NULL;
    PopplerRectangle r;
    PopplerColor     col = poppler_color(tool_color(tool));
    char            *text = NULL;
    const char      *author = g_get_real_name();

    if (!doc)
        return;
    if (!author || !*author || g_str_equal(author, "Unknown"))
        author = g_get_user_name();
    if (tool == TOOL_NOTE) {
        char *info = g_strdup_printf(_("Note on page %d"), page + 1);
        int   res = text_dialog(w, _("New Note"), info, NULL, FALSE, &text);
        g_free(info);
        if (res != GTK_RESPONSE_OK) {
            g_free(text);
            return;
        }
    }
    doc_lock(doc);
    p = doc_page(doc, page);
    if (!p) {
        doc_unlock(doc);
        g_free(text);
        return;
    }
    switch (tool) {
    case TOOL_NOTE: {
        /* el iconito de 20 puntos, con la punta donde se hizo clic */
        DogRect nr = { box->x1, box->y1, MIN(box->x1 + 20, doc->pw[page]), MIN(box->y1 + 20, doc->ph[page]) };
        r = pdf_rect(doc, page, &nr);
        a = poppler_annot_text_new(doc->pdf, &r);
        poppler_annot_text_set_icon(POPPLER_ANNOT_TEXT(a), POPPLER_ANNOT_TEXT_ICON_COMMENT);
        poppler_annot_set_contents(a, text ? text : "");
        break;
    }
    case TOOL_HIGHLIGHT:
    case TOOL_UNDERLINE:
    case TOOL_STRIKE: {
        GArray *quads = g_array_new(FALSE, FALSE, sizeof(PopplerQuadrilateral));
        double  h = doc->ph[page];
        guint   k;
        for (k = 0; lines && k < lines->len; k++) {
            DogRect             *lr = &g_array_index(lines, DogRect, k);
            PopplerQuadrilateral q;
            q.p1.x = lr->x1; q.p1.y = h - lr->y1;
            q.p2.x = lr->x2; q.p2.y = h - lr->y1;
            q.p3.x = lr->x1; q.p3.y = h - lr->y2;
            q.p4.x = lr->x2; q.p4.y = h - lr->y2;
            g_array_append_val(quads, q);
        }
        r = pdf_rect(doc, page, box);
        if (tool == TOOL_HIGHLIGHT)
            a = poppler_annot_text_markup_new_highlight(doc->pdf, &r, quads);
        else if (tool == TOOL_UNDERLINE)
            a = poppler_annot_text_markup_new_underline(doc->pdf, &r, quads);
        else
            a = poppler_annot_text_markup_new_strikeout(doc->pdf, &r, quads);
        g_array_free(quads, TRUE);
        break;
    }
    case TOOL_RECT:
    case TOOL_CIRCLE:
        r = pdf_rect(doc, page, box);
        a = tool == TOOL_RECT ? poppler_annot_square_new(doc->pdf, &r) : poppler_annot_circle_new(doc->pdf, &r);
        break;
    default:
        break;
    }
    if (a) {
        poppler_annot_set_color(a, &col);
        poppler_annot_set_flags(a, POPPLER_ANNOT_FLAG_PRINT);
        if (POPPLER_IS_ANNOT_MARKUP(a))
            poppler_annot_markup_set_label(POPPLER_ANNOT_MARKUP(a), author);
        poppler_page_add_annot(p, a);
    }
    doc_unlock(doc);
    g_free(text);
    if (a) {
        push_undo(w, page, a);
        g_object_unref(a);
        changed(w, page);
    }
}

/* ---- abrir, cambiar, quitar ------------------------------------------ */

void
annots_remove(DogWindow *w, int page, PopplerAnnot *a)
{
    PopplerPage *p;

    if (!w->doc)
        return;
    g_object_ref(a);
    doc_lock(w->doc);
    p = doc_page(w->doc, page);
    if (p)
        poppler_page_remove_annot(p, a);
    doc_unlock(w->doc);
    forget_undo(w, a);
    g_object_unref(a);
    changed(w, page);
}

void
annots_open(int page, PopplerAnnot *a, gpointer data)
{
    DogWindow *w = data;
    char      *text, *who = NULL, *when, *info, *out = NULL;
    int        r;

    g_object_ref(a);
    doc_lock(w->doc);
    text = poppler_annot_get_contents(a);
    if (POPPLER_IS_ANNOT_MARKUP(a))
        who = poppler_annot_markup_get_label(POPPLER_ANNOT_MARKUP(a));
    when = poppler_annot_get_modified(a);
    doc_unlock(w->doc);
    info = g_strdup_printf("%s · %s %d%s%s", type_name(a), _("page"), page + 1,
                           who && *who ? " · " : "", who && *who ? who : "");
    r = text_dialog(w, type_name(a), info, text, TRUE, &out);
    if (r == R_REMOVE)
        annots_remove(w, page, a);
    else if (r == GTK_RESPONSE_OK && g_strcmp0(out, text ? text : "") != 0) {
        doc_lock(w->doc);
        poppler_annot_set_contents(a, out);
        doc_unlock(w->doc);
        changed(w, page);
    }
    g_free(out);
    g_free(info);
    g_free(text);
    g_free(who);
    g_free(when);
    g_object_unref(a);
}

void
annots_undo(DogWindow *w)
{
    Undo u;

    if (!w->undo || !w->undo->len)
        return;
    u = g_array_index(w->undo, Undo, w->undo->len - 1);
    annots_remove(w, u.page, u.annot);   /* también la saca de la lista */
}

/* ---- la barra de Corregir: los colores ------------------------------- */

static GdkPixbuf *
swatch(const char *spec, int size)
{
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, size, size), *in;
    GdkColor   c = { 0, 0, 0, 0 };

    gdk_color_parse(spec, &c);
    gdk_pixbuf_fill(pb, 0x3a3d52ff);
    in = gdk_pixbuf_new_subpixbuf(pb, 1, 1, size - 2, size - 2);
    gdk_pixbuf_fill(in, ((guint32)(c.red >> 8) << 24) | ((guint32)(c.green >> 8) << 16) |
                        ((guint32)(c.blue >> 8) << 8) | 0xff);
    g_object_unref(in);
    return pb;
}

static void
on_color(GtkToggleButton *b, DogWindow *w)
{
    DogTool t = view_tool(w->view);

    if (w->syncing_colors || !gtk_toggle_button_get_active(b))
        return;
    if (t == TOOL_NONE)
        return;
    g_free(prefs.tool_color[t]);
    prefs.tool_color[t] = g_strdup(g_object_get_data(G_OBJECT(b), "color"));
}

/* el color elegido de la herramienta, marcado en la barra */
void
annots_sync_colors(DogWindow *w)
{
    DogTool     t = view_tool(w->view);
    const char *c = tool_color(t);
    GList      *l, *kids = gtk_container_get_children(GTK_CONTAINER(w->colors));

    w->syncing_colors = TRUE;
    for (l = kids; l; l = l->next) {
        const char *bc = g_object_get_data(G_OBJECT(l->data), "color");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(l->data), bc && g_ascii_strcasecmp(bc, c) == 0);
        gtk_widget_set_sensitive(GTK_WIDGET(l->data), t != TOOL_NONE);
    }
    g_list_free(kids);
    w->syncing_colors = FALSE;
}

GtkToolItem *
annots_colors_item(DogWindow *w)
{
    static const char *names[] = { N_("Red"), N_("Yellow"), N_("Green"), N_("Blue"), N_("Orange"), N_("Black") };
    GtkToolItem *it = gtk_tool_item_new();
    GtkWidget   *box = gtk_hbox_new(TRUE, 1), *al;
    GSList      *group = NULL;
    guint        i;

    for (i = 0; i < G_N_ELEMENTS(palette); i++) {
        GtkWidget *b = gtk_radio_button_new(group);
        GdkPixbuf *pb = swatch(palette[i], 14);
        group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(b));
        gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        gtk_container_add(GTK_CONTAINER(b), gtk_image_new_from_pixbuf(pb));
        g_object_unref(pb);
        g_object_set_data(G_OBJECT(b), "color", (gpointer)palette[i]);
        gtk_widget_set_tooltip_text(b, _(names[i]));
        g_signal_connect(b, "toggled", G_CALLBACK(on_color), w);
        gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    }
    w->colors = box;
    al = gtk_alignment_new(.5, .5, 0, 0);
    gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 0, 6, 6);
    gtk_container_add(GTK_CONTAINER(al), box);
    gtk_container_add(GTK_CONTAINER(it), al);
    gtk_widget_set_tooltip_text(GTK_WIDGET(it), _("Color of the tool"));
    return it;
}
