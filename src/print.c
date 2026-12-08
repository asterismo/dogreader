/* print.c - imprimir (Ctrl+P), con el diálogo de impresión de GTK
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Cada página se dibuja con poppler_page_render_for_printing (la versión
 * para imprimir: con los comentarios y campos de formulario que se marcaron
 * como imprimibles), ajustada al papel elegido y centrada. Si la página es
 * apaisada y el papel no (o al revés), se gira. El diálogo de GTK ya trae
 * la impresora, las copias, las páginas («la actual», «1-3, 7»), dos
 * páginas por hoja, imprimir a un PDF o a un PostScript, etc.
 */
#include "dogreader.h"

static GtkPrintSettings *last_settings;   /* lo elegido la última vez */

/* el documento que se está imprimiendo (si mientras tanto se recarga, la
 * ventana tiene otro) */
static DogDoc *
op_doc(GtkPrintOperation *op)
{
    return g_object_get_data(G_OBJECT(op), "dogreader-doc");
}

static void
begin(GtkPrintOperation *op, GtkPrintContext *ctx, DogWindow *w)
{
    gtk_print_operation_set_n_pages(op, op_doc(op)->n_pages);
}

static void
draw_page(GtkPrintOperation *op, GtkPrintContext *ctx, int n, DogWindow *w)
{
    cairo_t     *cr = gtk_print_context_get_cairo_context(ctx);
    double       cw = gtk_print_context_get_width(ctx), ch = gtk_print_context_get_height(ctx);
    DogDoc      *doc = op_doc(op);
    double       pw = doc->pw[n], ph = doc->ph[n], s;
    gboolean     rotate = (pw > ph) != (cw > ch);
    PopplerPage *page;

    if (rotate) {   /* girada un cuarto de vuelta */
        double t = pw;
        pw = ph;
        ph = t;
    }
    s = MIN(cw / pw, ch / ph);
    cairo_translate(cr, (cw - pw * s) / 2, (ch - ph * s) / 2);
    cairo_scale(cr, s, s);
    if (rotate) {
        cairo_translate(cr, pw, 0);
        cairo_rotate(cr, G_PI / 2);
    }
    doc_lock(doc);
    /* una página nueva, sin guardarla: así no queda en memoria todo lo impreso */
    page = poppler_document_get_page(doc->pdf, n);
    if (page) {
        poppler_page_render_for_printing(page, cr);
        g_object_unref(page);
    }
    doc_unlock(doc);
}

void
print_doc(DogWindow *w)
{
    GtkPrintOperation      *op;
    GtkPrintOperationResult res;
    GError                 *err = NULL;
    char                   *name;

    if (!w->doc)
        return;
    op = gtk_print_operation_new();
    if (last_settings)
        gtk_print_operation_set_print_settings(op, last_settings);
    name = g_filename_display_basename(w->doc->path);
    gtk_print_operation_set_job_name(op, name);
    g_free(name);
    gtk_print_operation_set_current_page(op, view_page(w->view));
    gtk_print_operation_set_use_full_page(op, FALSE);
    gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
    gtk_print_operation_set_embed_page_setup(op, TRUE);
    gtk_print_operation_set_show_progress(op, TRUE);
    {   /* el papel, el de la primera página si es uno común */
        GtkPageSetup *ps = gtk_page_setup_new();
        GtkPaperSize *paper = gtk_paper_size_new_custom("dogreader", "", w->doc->pw[0], w->doc->ph[0],
                                                        GTK_UNIT_POINTS);
        GList        *all = gtk_paper_size_get_paper_sizes(FALSE), *l;
        for (l = all; l; l = l->next) {
            GtkPaperSize *p = l->data;
            if (ABS(gtk_paper_size_get_width(p, GTK_UNIT_POINTS) - MIN(w->doc->pw[0], w->doc->ph[0])) < 6 &&
                ABS(gtk_paper_size_get_height(p, GTK_UNIT_POINTS) - MAX(w->doc->pw[0], w->doc->ph[0])) < 6) {
                gtk_paper_size_free(paper);
                paper = gtk_paper_size_copy(p);
                break;
            }
        }
        g_list_free_full(all, (GDestroyNotify)gtk_paper_size_free);
        if (gtk_paper_size_is_custom(paper)) {   /* un tamaño raro: el papel de siempre */
            gtk_paper_size_free(paper);
            paper = gtk_paper_size_new(NULL);
        }
        gtk_page_setup_set_paper_size_and_default_margins(ps, paper);
        if (w->doc->pw[0] > w->doc->ph[0])
            gtk_page_setup_set_orientation(ps, GTK_PAGE_ORIENTATION_LANDSCAPE);
        gtk_print_operation_set_default_page_setup(op, ps);
        g_object_unref(ps);
        gtk_paper_size_free(paper);
    }
    g_signal_connect(op, "begin-print", G_CALLBACK(begin), w);
    g_signal_connect(op, "draw-page", G_CALLBACK(draw_page), w);
    g_object_set_data_full(G_OBJECT(op), "dogreader-doc", doc_ref(w->doc), (GDestroyNotify)doc_unref);
    res = gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, GTK_WINDOW(w->win), &err);
    if (res == GTK_PRINT_OPERATION_RESULT_APPLY) {
        if (last_settings)
            g_object_unref(last_settings);
        last_settings = g_object_ref(gtk_print_operation_get_print_settings(op));
    } else if (res == GTK_PRINT_OPERATION_RESULT_ERROR) {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(w->win), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                              GTK_BUTTONS_CLOSE, _("Could not print"));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", err ? err->message : "");
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_clear_error(&err);
    }
    g_object_unref(op);
}
