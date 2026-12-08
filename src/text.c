/* text.c - el texto de cada página, para seleccionar y copiar
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * De cada página se pide a poppler una sola vez el texto y el rectángulo de
 * cada letra (poppler_page_get_text_layout) y desde ahí todo se hace sin
 * poppler: así arrastrar para seleccionar nunca espera al hilo que dibuja.
 * Se guardan las últimas TEXT_KEEP páginas usadas; para pedirlas se usa una
 * PopplerPage nueva que se libera enseguida (la que queda guardada en el
 * documento acumularía el texto de todas las páginas que se tocaron).
 */
#include <math.h>
#include <string.h>
#include "dogreader.h"

#define TEXT_KEEP 8

struct _TextCache {
    PageText *pages[TEXT_KEEP];   /* el más reciente primero */
};

TextCache *
text_cache_new(void)
{
    return g_new0(TextCache, 1);
}

static void
page_text_free(PageText *t)
{
    if (!t)
        return;
    g_free(t->text);
    g_free(t->offs);
    g_free(t->rects);
    g_free(t);
}

void
text_cache_clear(TextCache *c)
{
    int i;

    for (i = 0; i < TEXT_KEEP; i++) {
        page_text_free(c->pages[i]);
        c->pages[i] = NULL;
    }
}

void
text_cache_free(TextCache *c)
{
    if (!c)
        return;
    text_cache_clear(c);
    g_free(c);
}

PageText *
text_get(TextCache *c, DogDoc *doc, int page)
{
    PageText         *t;
    PopplerPage      *p;
    PopplerRectangle *r = NULL;
    guint             n = 0;
    int               i, k;
    const char       *s;

    for (i = 0; i < TEXT_KEEP; i++)
        if (c->pages[i] && c->pages[i]->page == page) {
            t = c->pages[i];
            memmove(&c->pages[1], &c->pages[0], i * sizeof(PageText *));
            c->pages[0] = t;
            return t;
        }
    t = g_new0(PageText, 1);
    t->page = page;
    doc_lock(doc);
    if (!doc->pdf) {   /* DjVu: el texto del OCR, si tiene */
        char    *txt;
        DogRect *rr;
        int      nn;
        fmt_page_text(doc, page, &txt, &rr, &nn);
        doc_unlock(doc);
        t->text = txt ? txt : g_strdup("");
        t->n = MIN(nn, (int)g_utf8_strlen(t->text, -1));
        t->rects = rr ? rr : g_new(DogRect, 1);
        t->offs = g_new(int, t->n + 1);
        for (k = 0, s = t->text; k < t->n; k++, s = g_utf8_next_char(s))
            t->offs[k] = s - t->text;
        t->offs[t->n] = s - t->text;
        goto keep;
    }
    p = poppler_document_get_page(doc->pdf, page);
    if (p) {
        t->text = poppler_page_get_text(p);
        if (!poppler_page_get_text_layout(p, &r, &n))
            n = 0;
        g_object_unref(p);
    }
    doc_unlock(doc);
    if (!t->text)
        t->text = g_strdup("");
    /* un rectángulo por letra; si no coinciden, solo lo que alcanza */
    t->n = MIN((int)n, (int)g_utf8_strlen(t->text, -1));
    t->rects = g_new(DogRect, MAX(t->n, 1));
    t->offs = g_new(int, t->n + 1);
    for (k = 0, s = t->text; k < t->n; k++, s = g_utf8_next_char(s)) {
        t->offs[k] = s - t->text;
        t->rects[k] = (DogRect){ r[k].x1, r[k].y1, r[k].x2, r[k].y2 };
    }
    t->offs[t->n] = s - t->text;
    g_free(r);
keep:
    page_text_free(c->pages[TEXT_KEEP - 1]);
    memmove(&c->pages[1], &c->pages[0], (TEXT_KEEP - 1) * sizeof(PageText *));
    c->pages[0] = t;
    return t;
}

static gboolean
is_space(PageText *t, int i)
{
    gunichar ch = g_utf8_get_char(t->text + t->offs[i]);
    return g_unichar_isspace(ch);
}

/* La posición (entre letras, de 0 a n) más cercana al punto (x, y), en
 * puntos de la página. Se prefiere el mismo renglón. */
int
text_index_at(PageText *t, double x, double y)
{
    int    i, best = -1;
    double bestd = G_MAXDOUBLE;

    for (i = 0; i < t->n; i++) {
        DogRect *r = &t->rects[i];
        double   dx, dy, d;
        if (r->x2 - r->x1 < .01 || is_space(t, i))
            continue;
        dx = x < r->x1 ? r->x1 - x : x > r->x2 ? x - r->x2 : 0;
        dy = y < r->y1 ? r->y1 - y : y > r->y2 ? y - r->y2 : 0;
        d = dy * 8 + dx;
        if (d < bestd) {
            bestd = d;
            best = i;
        }
    }
    if (best < 0)
        return 0;
    /* pasada la mitad de la letra, la posición es después */
    if (x > (t->rects[best].x1 + t->rects[best].x2) / 2)
        best++;
    return best;
}

/* La palabra (o el renglón) alrededor de la posición i: [*a, *b) */
void
text_word_at(PageText *t, int i, gboolean line, int *a, int *b)
{
    int s = CLAMP(i, 0, MAX(t->n - 1, 0)), e = s;

    if (t->n == 0) {
        *a = *b = 0;
        return;
    }
    if (line) {
        while (s > 0 && t->text[t->offs[s - 1]] != '\n')
            s--;
        while (e < t->n && t->text[t->offs[e]] != '\n')
            e++;
    } else {
        gunichar ch = g_utf8_get_char(t->text + t->offs[s]);
        gboolean word = g_unichar_isalnum(ch);
        if (!word) {
            *a = s;
            *b = s + 1;
            return;
        }
        while (s > 0 && g_unichar_isalnum(g_utf8_get_char(t->text + t->offs[s - 1])))
            s--;
        while (e < t->n && g_unichar_isalnum(g_utf8_get_char(t->text + t->offs[e])))
            e++;
    }
    *a = s;
    *b = e;
}

char *
text_range(PageText *t, int a, int b)
{
    a = CLAMP(a, 0, t->n);
    b = CLAMP(b, 0, t->n);
    if (b <= a)
        return g_strdup("");
    return g_strndup(t->text + t->offs[a], t->offs[b] - t->offs[a]);
}

/* Dibuja la selección [a, b): los rectángulos de las letras, unidos por
 * renglón para que se vea como una franja. ox, oy y s llevan de puntos a
 * píxeles de la ventana. */
void
text_paint_range(PageText *t, int a, int b, cairo_t *cr, double ox, double oy, double s)
{
    int     i;
    DogRect run = { 0, 0, 0, 0 };
    gboolean have = FALSE;

    a = CLAMP(a, 0, t->n);
    b = CLAMP(b, 0, t->n);
    for (i = a; i <= b; i++) {
        DogRect *r = i < b ? &t->rects[i] : NULL;
        gboolean same = r && have && fabs(r->y1 - run.y1) < 2 && fabs(r->y2 - run.y2) < 4 &&
                        r->x1 >= run.x1 - 1;
        if (r && (r->x2 - r->x1 < .01 || t->text[t->offs[i]] == '\n'))
            continue;   /* los saltos de renglón no se pintan */
        if (same) {
            run.x2 = MAX(run.x2, r->x2);
            run.y1 = MIN(run.y1, r->y1);
            run.y2 = MAX(run.y2, r->y2);
            continue;
        }
        if (have)
            cairo_rectangle(cr, ox + run.x1 * s, oy + run.y1 * s, (run.x2 - run.x1) * s,
                            (run.y2 - run.y1) * s);
        have = r != NULL;
        if (r)
            run = *r;
    }
    cairo_fill(cr);
}

/* Los renglones de [a, b) como rectángulos (uno por renglón), para los
 * comentarios de resaltado, subrayado y tachado */
GArray *
text_range_rects(PageText *t, int a, int b)
{
    GArray  *out = g_array_new(FALSE, FALSE, sizeof(DogRect));
    DogRect  run = { 0, 0, 0, 0 };
    gboolean have = FALSE;
    int      i;

    a = CLAMP(a, 0, t->n);
    b = CLAMP(b, 0, t->n);
    for (i = a; i < b; i++) {
        DogRect *r = &t->rects[i];
        if (r->x2 - r->x1 < .01 || t->text[t->offs[i]] == '\n' || is_space(t, i)) {
            continue;
        }
        if (have && fabs(r->y1 - run.y1) < 2 && fabs(r->y2 - run.y2) < 4 && r->x1 >= run.x1 - 1) {
            run.x2 = MAX(run.x2, r->x2);
            run.y1 = MIN(run.y1, r->y1);
            run.y2 = MAX(run.y2, r->y2);
            continue;
        }
        if (have)
            g_array_append_val(out, run);
        run = *r;
        have = TRUE;
    }
    if (have)
        g_array_append_val(out, run);
    return out;
}

/* Busca needle en el texto de la página (para los formatos que no son PDF:
 * en PDF busca poppler). Devuelve un DogRect por renglón de cada
 * coincidencia, o NULL. Los espacios y saltos de renglón valen igual. */
static gunichar
fold(gunichar c, gboolean match_case)
{
    if (g_unichar_isspace(c))
        return ' ';
    return match_case ? c : g_unichar_tolower(c);
}

GArray *
text_find(PageText *t, const char *needle, gboolean match_case, gboolean words)
{
    GArray   *out = NULL;
    gunichar *hay, *nd;
    glong     nn = 0;
    int       i, k;

    if (!t || t->n == 0 || !needle || !*needle)
        return NULL;
    nd = g_utf8_to_ucs4_fast(needle, -1, &nn);
    for (k = 0; k < nn; k++)
        nd[k] = fold(nd[k], match_case);
    hay = g_new(gunichar, t->n);
    for (i = 0; i < t->n; i++)
        hay[i] = fold(g_utf8_get_char(t->text + t->offs[i]), match_case);
    for (i = 0; i + nn <= t->n; i++) {
        for (k = 0; k < nn && hay[i + k] == nd[k]; k++)
            ;
        if (k < nn)
            continue;
        if (words && ((i > 0 && g_unichar_isalnum(hay[i - 1])) ||
                      (i + nn < t->n && g_unichar_isalnum(hay[i + nn]))))
            continue;
        {
            GArray *r = text_range_rects(t, i, i + nn);
            if (r->len) {
                if (!out)
                    out = g_array_new(FALSE, FALSE, sizeof(DogRect));
                g_array_append_vals(out, r->data, r->len);
            }
            g_array_free(r, TRUE);
        }
        i += nn - 1;
    }
    g_free(hay);
    g_free(nd);
    return out;
}
