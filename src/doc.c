/* doc.c - un documento PDF abierto, compartido entre la vista y el hilo
 * que dibuja
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <math.h>
#include <glib/gstdio.h>
#include "dogreader.h"

DogDoc *
doc_open(const char *path, const char *password, GError **err)
{
    PopplerDocument *pdf;
    DogDoc          *d;
    char            *abs, *uri;
    int              i;

    abs = g_path_is_absolute(path) ? g_strdup(path)
                                   : g_build_filename(g_get_current_dir(), path, NULL);
    uri = g_filename_to_uri(abs, NULL, err);
    if (!uri) {
        g_free(abs);
        return NULL;
    }
    if (fmt_detect(abs)) {   /* DjVu, cómic o TIFF */
        GStatBuf st;
        d = g_new0(DogDoc, 1);
        g_mutex_init(&d->lock);
        d->path = abs;
        d->uri = uri;
        d->refs = 1;
        if (!fmt_open(d, err)) {
            doc_unref(d);
            return NULL;
        }
        d->pages = g_new0(PopplerPage *, MAX(d->n_pages, 1));
        for (i = 0; i < d->n_pages; i++) {
            d->pw[i] = MAX(d->pw[i], 1);
            d->ph[i] = MAX(d->ph[i], 1);
        }
        d->title = g_filename_display_basename(abs);
        d->size = g_stat(abs, &st) == 0 ? (gint64)st.st_size : 0;
        return d;
    }
    pdf = poppler_document_new_from_file(uri, password, err);
    if (!pdf) {
        g_free(uri);
        g_free(abs);
        return NULL;
    }
    d = g_new0(DogDoc, 1);
    g_mutex_init(&d->lock);
    d->pdf = pdf;
    d->path = abs;
    d->uri = uri;
    d->password = g_strdup(password);
    d->refs = 1;
    d->n_pages = poppler_document_get_n_pages(pdf);
    d->pw = g_new(double, MAX(d->n_pages, 1));
    d->ph = g_new(double, MAX(d->n_pages, 1));
    d->pages = g_new0(PopplerPage *, MAX(d->n_pages, 1));
    d->labels = g_new0(char *, MAX(d->n_pages, 1) + 1);
    for (i = 0; i < d->n_pages; i++) {
        PopplerPage *p = poppler_document_get_page(pdf, i);
        if (p) {
            char *num = g_strdup_printf("%d", i + 1), *label = poppler_page_get_label(p);
            poppler_page_get_size(p, &d->pw[i], &d->ph[i]);
            /* el rótulo se guarda ahora, así después no hay que esperar al
             * hilo que dibuja para mostrarlo */
            if (label && *label && strcmp(label, num) != 0)
                d->labels[i] = label;
            else
                g_free(label);
            g_free(num);
            g_object_unref(p);   /* se vuelve a pedir al dibujarla: así no quedan todas en memoria */
        } else {
            d->pw[i] = 612;
            d->ph[i] = 792;
        }
        if (d->pw[i] < 1)
            d->pw[i] = 1;
        if (d->ph[i] < 1)
            d->ph[i] = 1;
    }
    /* en el título de la ventana va el nombre del archivo: con varios
     * exámenes abiertos, el título interno del PDF («untitled»,
     * «Microsoft Word - …») no sirve para distinguirlos */
    d->title = g_filename_display_basename(abs);
    {
        GStatBuf st;
        char    *v = poppler_document_get_pdf_version_string(pdf);
        d->size = g_stat(abs, &st) == 0 ? (gint64)st.st_size : 0;
        /* poppler dice «PDF-1.7» */
        d->format = v && g_str_has_prefix(v, "PDF-") ? g_strdup_printf("PDF %s", v + 4)
                                                     : g_strdup("PDF");
        g_free(v);
    }
    return d;
}

DogDoc *
doc_ref(DogDoc *d)
{
    g_atomic_int_inc(&d->refs);
    return d;
}

void
doc_unref(DogDoc *d)
{
    int i;

    if (!d || !g_atomic_int_dec_and_test(&d->refs))
        return;
    for (i = 0; d->pages && i < d->n_pages; i++)
        if (d->pages[i])
            g_object_unref(d->pages[i]);
    g_free(d->pages);
    for (i = 0; d->labels && i < d->n_pages; i++)
        g_free(d->labels[i]);
    g_free(d->labels);
    fmt_close(d);
    if (d->pdf)
        g_object_unref(d->pdf);
    g_mutex_clear(&d->lock);
    g_free(d->pw);
    g_free(d->ph);
    g_free(d->path);
    g_free(d->uri);
    g_free(d->title);
    g_free(d->password);
    g_free(d->format);
    g_free(d);
}

void
doc_lock(DogDoc *d)
{
    g_mutex_lock(&d->lock);
}

/* Sin esperar: FALSE si el hilo que dibuja lo está usando */
gboolean
doc_trylock(DogDoc *d)
{
    return g_mutex_trylock(&d->lock);
}

void
doc_unlock(DogDoc *d)
{
    g_mutex_unlock(&d->lock);
}

/* La página i, guardada para la próxima vez. Hay que tener el lock. */
PopplerPage *
doc_page(DogDoc *d, int i)
{
    if (!d->pdf || i < 0 || i >= d->n_pages)
        return NULL;
    if (!d->pages[i])
        d->pages[i] = poppler_document_get_page(d->pdf, i);
    return d->pages[i];
}

/* El rótulo de la página (en algunos libros, «xii» o «A-3»); si no hay,
 * el número. */
char *
doc_page_label(DogDoc *d, int i)
{
    if (i >= 0 && i < d->n_pages && d->labels[i])
        return g_strdup(d->labels[i]);
    return g_strdup_printf("%d", i + 1);
}

/* Página con ese rótulo (sin importar mayúsculas), o -1. */
int
doc_find_label(DogDoc *d, const char *text)
{
    int i;

    for (i = 0; i < d->n_pages; i++)
        if (d->labels[i] && g_ascii_strcasecmp(d->labels[i], text) == 0)
            return i;
    return -1;
}

/* El nombre de la hoja, si es una de las comunes, y su medida en mm */
char *
doc_paper_name(double w, double h)
{
    static const struct { const char *name; double w, h; } papers[] = {
        { "A3", 297, 420 }, { "A4", 210, 297 }, { "A5", 148, 210 }, { "A6", 105, 148 },
        { "B5", 176, 250 }, { N_("Letter"), 215.9, 279.4 }, { N_("Legal"), 215.9, 355.6 },
        { N_("Oficio"), 216, 330 },
    };
    double mw = w * 25.4 / 72, mh = h * 25.4 / 72;
    guint  i;

    for (i = 0; i < G_N_ELEMENTS(papers); i++) {
        gboolean port = fabs(mw - papers[i].w) < 3 && fabs(mh - papers[i].h) < 3;
        gboolean land = fabs(mh - papers[i].w) < 3 && fabs(mw - papers[i].h) < 3;
        if (port || land)
            return g_strdup_printf(land ? _("%s landscape, %.0f × %.0f mm") : "%s, %.0f × %.0f mm",
                                   _(papers[i].name), mw, mh);
    }
    return g_strdup_printf("%.0f × %.0f mm", mw, mh);
}

/* Dibuja la página i en cr, que ya tiene la escala de puntos. Con el lock
 * tomado. printing: la versión para imprimir (en PDF, sin lo que no se
 * imprime; en DjVu, a buena resolución). */
void
doc_render(DogDoc *d, int i, cairo_t *cr, gboolean printing)
{
    if (!d->pdf) {
        fmt_render(d, i, cr, printing);
        return;
    }
    if (printing) {
        /* una página nueva, sin guardarla: así no queda en memoria todo lo impreso */
        PopplerPage *p = poppler_document_get_page(d->pdf, i);
        if (p) {
            poppler_page_render_for_printing(p, cr);
            g_object_unref(p);
        }
    } else {
        PopplerPage *p = doc_page(d, i);
        if (p)
            poppler_page_render(p, cr);
    }
}

gboolean
doc_is_pdf(DogDoc *d)
{
    return d && d->pdf;
}

gboolean
doc_has_text(DogDoc *d)
{
    return d && (d->pdf || fmt_has_text(d));
}
