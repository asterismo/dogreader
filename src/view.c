/* view.c - la vista de las páginas: scroll, zoom, ajustes, doble página
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Es un GtkDrawingArea con sus dos barras de desplazamiento propias (no
 * un GtkLayout: en X una ventana no puede medir más de 32767 px, y un
 * libro de 500 páginas mide mucho más). Al moverse se corre lo que ya
 * está dibujado con gdk_window_scroll y solo se pinta la franja nueva, así
 * el scroll es fluido también en máquinas viejas.
 *
 * De cada página se guarda, mientras está a la vista o es vecina:
 *   - una versión chica (lo), rápida de dibujar, que se muestra estirada
 *     apenas aparece la página;
 *   - la versión buena (hi), a la escala actual. Si la página entera a ese
 *     zoom ocuparía demasiado, se dibuja solo la parte que se ve, con un
 *     margen. Mientras llega la nueva después de un zoom, se muestra la
 *     anterior estirada.
 * Lo demás se libera: la memoria no crece con el largo del documento.
 */
#include <math.h>
#include <string.h>
#include "dogreader.h"

#define MARGIN   12          /* alrededor de todo, en píxeles */
#define GAP      12          /* entre páginas */
#define MAX_PIX  (4 * 1024 * 1024)   /* píxeles de una página buena: 16 MB */
#define LO_MAX   360         /* lado mayor de la versión rápida */
#define ZOOM_MIN 0.1
#define ZOOM_MAX 8.0

typedef struct {
    cairo_surface_t *hi, *lo;
    double           hi_scale, lo_scale;
    GdkRectangle     hi_rect;      /* qué parte de la página tiene hi, a hi_scale */
    GList           *links;        /* PopplerLinkMapping*, coordenadas de poppler */
    gboolean         links_done;
    GList           *annots;       /* PopplerAnnotMapping* (comentarios) */
    gboolean         annots_done;
    GList           *fields;       /* PopplerFormFieldMapping* (campos de formulario) */
    gboolean         fields_done;
    guint            ver;          /* sube cuando la página cambia (campos, comentarios) */
    gboolean         stale;        /* lo dibujado es de antes del cambio */
} PageCache;

typedef struct {
    int    page;
    double x, y;
} Place;

struct _DogView {
    GtkWidget     *table, *area, *vscroll, *hscroll;
    GtkAdjustment *hadj, *vadj;
    DogDoc        *doc;
    double         zoom, dpi;      /* escala = zoom * dpi (píxeles por punto) */
    DogFit         fit;
    gboolean       dual;
    GdkRectangle  *pos;            /* cada página, en píxeles del documento */
    int            doc_w, doc_h;
    double         last_h, last_v;
    gboolean       in_layout;
    PageCache     *cache;
    guint          owner, gen, update_id;
    void         (*changed)(DogView *, gpointer);
    gpointer       changed_data;
    int            last_page;
    /* arrastrar con el mouse */
    gboolean       dragging, dragged;
    double         drag_x, drag_y, drag_h, drag_v;
    PopplerLinkMapping *press_link;
    int            press_link_page;
    GdkCursor     *hand, *grab;
    gboolean       over_link;
    /* atrás / adelante */
    GArray        *back, *fwd;
    GdkPixbuf     *logo;
    Place          pending;        /* a dónde ir cuando ya tenga tamaño */
    gboolean       has_pending;
    GArray        *marks;          /* DogMark (de la ventana) */
    /* selección de texto: desde (sel_p0, sel_i0) hasta (sel_p1, sel_i1) */
    TextCache     *tc;
    gboolean       selecting, has_sel;
    int            sel_p0, sel_i0, sel_p1, sel_i1;
    /* búsqueda */
    GPtrArray     *find;
    int            find_page, find_idx;
    ViewMenuFunc   menu_cb;
    gpointer       menu_data;
    ViewFormFunc   form_cb;
    gpointer       form_data;
    /* comentarios */
    DogTool        tool;
    ViewAnnotFunc  annot_cb;
    ViewAnnotOpenFunc annot_open;
    gpointer       annot_data;
    gboolean       boxing, tool_sel;
    int            box_page;
    double         box_x0, box_y0, box_x1, box_y1;   /* en puntos */
    GdkCursor     *cross;
    GdkCursor     *ibeam, *cur_cursor;
};

/* la cinta roja de un marcador, en el margen izquierdo de la página */
#define RIBBON_W 9
#define RIBBON_H 16

static double
scale_of(DogView *v)
{
    return v->zoom * v->dpi;
}

static int
pw_px(DogView *v, int i)
{
    return MAX(1, (int)(v->doc->pw[i] * scale_of(v) + .5));
}

static int
ph_px(DogView *v, int i)
{
    return MAX(1, (int)(v->doc->ph[i] * scale_of(v) + .5));
}

static int
area_w(DogView *v)
{
    return MAX(1, v->area->allocation.width);
}

static int
area_h(DogView *v)
{
    return MAX(1, v->area->allocation.height);
}

/* corrimiento horizontal para centrar el documento si es más angosto */
static int
xoff(DogView *v)
{
    return MAX(0, (area_w(v) - v->doc_w) / 2);
}

static void
notify(DogView *v)
{
    if (v->changed)
        v->changed(v, v->changed_data);
}

/* ---- caché ---------------------------------------------------------- */

static void
cache_clear_page(PageCache *c, gboolean lo_too)
{
    if (c->hi)
        cairo_surface_destroy(c->hi);
    c->hi = NULL;
    c->hi_scale = 0;
    if (lo_too) {
        if (c->lo)
            cairo_surface_destroy(c->lo);
        c->lo = NULL;
        c->lo_scale = 0;
        if (c->links)
            poppler_page_free_link_mapping(c->links);
        c->links = NULL;
        c->links_done = FALSE;
        /* los campos no: pueden estar a medio editar; se liberan con el documento */
    }
}

static void
cache_free(DogView *v)
{
    int i;

    if (!v->cache)
        return;
    for (i = 0; i < v->doc->n_pages; i++) {
        cache_clear_page(&v->cache[i], TRUE);
        if (v->cache[i].fields)
            poppler_page_free_form_field_mapping(v->cache[i].fields);
        if (v->cache[i].annots)
            poppler_page_free_annot_mapping(v->cache[i].annots);
    }
    g_free(v->cache);
    v->cache = NULL;
}

/* ---- disposición de las páginas -------------------------------------- */

/* Ancho y alto (en puntos) de la fila más común: un examen escaneado
 * con una sola hoja apaisada no tiene que achicar todas las demás. */
static void
max_row(DogView *v, double *w, double *h)
{
    GHashTable *count = g_hash_table_new(g_direct_hash, g_direct_equal);
    int         i, step = v->dual ? 2 : 1, best = 0;

    *w = *h = 1;
    for (i = 0; i < v->doc->n_pages; i += step) {
        int    k = v->dual && i + 1 < v->doc->n_pages ? i + 1 : i;
        double rw = v->doc->pw[i] + (k != i ? v->doc->pw[k] : 0);
        double rh = MAX(v->doc->ph[i], v->doc->ph[k]);
        guint  key = ((guint)(rw + .5) << 16) | ((guint)(rh + .5) & 0xffff);
        int    n = GPOINTER_TO_INT(g_hash_table_lookup(count, GUINT_TO_POINTER(key))) + 1;
        g_hash_table_insert(count, GUINT_TO_POINTER(key), GINT_TO_POINTER(n));
        if (n > best) {
            best = n;
            *w = rw;
            *h = rh;
        }
        if (i > 2000)   /* con eso alcanza para saber */
            break;
    }
    g_hash_table_destroy(count);
}

static void
apply_fit(DogView *v)
{
    double rw, rh, sw, sh, s;
    int    gap;

    if (!v->doc || v->fit == FIT_NONE || v->area->allocation.width <= 1)
        return;
    max_row(v, &rw, &rh);
    gap = v->dual ? GAP : 0;
    sw = (area_w(v) - 2 * MARGIN - gap) / rw;
    sh = (area_h(v) - 2 * MARGIN) / rh;
    s = v->fit == FIT_WIDTH ? sw : MIN(sw, sh);
    v->zoom = CLAMP(s / v->dpi, ZOOM_MIN, ZOOM_MAX);
}

static void
layout(DogView *v)
{
    int i, y = MARGIN, maxw = 0, step = v->dual ? 2 : 1;
    int n = v->doc ? v->doc->n_pages : 0;

    if (!v->doc) {
        v->doc_w = v->doc_h = 0;
        return;
    }
    for (i = 0; i < n; i += step) {
        int k = v->dual && i + 1 < n ? i + 1 : i;
        int wi = pw_px(v, i), hi = ph_px(v, i);
        int wk = pw_px(v, k), hk = ph_px(v, k);
        int rh = MAX(hi, hk);
        v->pos[i] = (GdkRectangle){ 0, y + (rh - hi) / 2, wi, hi };
        if (k != i)
            v->pos[k] = (GdkRectangle){ wi + GAP, y + (rh - hk) / 2, wk, hk };
        maxw = MAX(maxw, k != i ? wi + GAP + wk : wi);
        y += rh + GAP;
    }
    v->doc_w = maxw + 2 * MARGIN;
    v->doc_h = y - GAP + MARGIN;
    /* cada fila, centrada */
    for (i = 0; i < n; i += step) {
        int k = v->dual && i + 1 < n ? i + 1 : i;
        int rw = k != i ? v->pos[k].x + v->pos[k].width : v->pos[i].width;
        int x0 = MARGIN + (maxw - rw) / 2;
        v->pos[i].x += x0;
        if (k != i)
            v->pos[k].x += x0;
    }
}

static void
set_adjustments(DogView *v, double h, double vv)
{
    int aw = area_w(v), ah = area_h(v);

    v->in_layout = TRUE;
    v->hadj->lower = 0;
    v->hadj->upper = MAX(v->doc_w, aw);
    v->hadj->page_size = aw;
    v->hadj->step_increment = 40;
    v->hadj->page_increment = aw * .9;
    v->vadj->lower = 0;
    v->vadj->upper = MAX(v->doc_h, ah);
    v->vadj->page_size = ah;
    v->vadj->step_increment = 40;
    v->vadj->page_increment = ah * .9;
    gtk_adjustment_changed(v->hadj);
    gtk_adjustment_changed(v->vadj);
    gtk_adjustment_set_value(v->hadj, CLAMP(h, 0, v->hadj->upper - aw));
    gtk_adjustment_set_value(v->vadj, CLAMP(vv, 0, v->vadj->upper - ah));
    v->last_h = v->hadj->value;
    v->last_v = v->vadj->value;
    v->in_layout = FALSE;
    /* la barra de abajo solo si hace falta */
    if (v->doc_w > aw)
        gtk_widget_show(v->hscroll);
    else
        gtk_widget_hide(v->hscroll);
}

/* primera página cuya parte de abajo está por debajo de y */
static int
page_at_y(DogView *v, int y)
{
    int lo = 0, hi = v->doc->n_pages - 1;

    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (v->pos[mid].y + v->pos[mid].height + GAP / 2 < y)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (v->dual && lo > 0 && lo % 2 == 1)
        lo--;   /* la fila empieza en la página par */
    return lo;
}

/* Página y punto (en puntos de la página) bajo un punto de la ventana.
 * Si cae entre páginas, la más cercana. */
static int
point_at(DogView *v, double wx, double wy, double *px, double *py)
{
    double dx = wx + v->hadj->value - xoff(v), dy = wy + v->vadj->value;
    double s = scale_of(v);
    int    i = page_at_y(v, (int)dy), best = i, k;
    double bestd = G_MAXDOUBLE;

    for (k = i; k < MIN(i + 2, v->doc->n_pages); k++) {
        GdkRectangle *r = &v->pos[k];
        double cx = CLAMP(dx, r->x, r->x + r->width), cy = CLAMP(dy, r->y, r->y + r->height);
        double d = hypot(dx - cx, dy - cy);
        if (d < bestd) {
            bestd = d;
            best = k;
        }
    }
    if (px)
        *px = (dx - v->pos[best].x) / s;
    if (py)
        *py = (dy - v->pos[best].y) / s;
    return best;
}

/* valor de la barra horizontal que deja centrada la fila de la página
 * (si entra entera en la ventana; si no, su borde izquierdo) */
static double
center_h(DogView *v, int page)
{
    int a = page, b = page, x0, x1;

    if (v->dual) {
        a = page - page % 2;
        b = MIN(a + 1, v->doc->n_pages - 1);
    }
    x0 = v->pos[a].x;
    x1 = v->pos[b].x + v->pos[b].width;
    if (x1 - x0 + 2 * MARGIN <= area_w(v))
        return (x0 + x1) / 2.0 - area_w(v) / 2.0 + xoff(v);
    return x0 - MARGIN + xoff(v);
}

/* Cambia la escala o la disposición sin que se mueva lo que está en
 * (ax, ay) de la ventana. */
static void
relayout_at(DogView *v, double ax, double ay)
{
    int    page = 0;
    double px = 0, py = 0, s;

    if (!v->doc)
        return;
    if (v->doc_h > 0)
        page = point_at(v, ax, ay, &px, &py);
    apply_fit(v);
    layout(v);
    s = scale_of(v);
    set_adjustments(v, v->fit != FIT_NONE ? center_h(v, page) : v->pos[page].x + px * s - ax + xoff(v),
                    v->pos[page].y + py * s - ay);
    v->gen++;
    gtk_widget_queue_draw(v->area);
    if (v->has_pending && v->area->allocation.width > 1) {
        v->has_pending = FALSE;
        view_go_point(v, v->pending.page, v->pending.x, v->pending.y);
    }
    notify(v);
}

static void schedule_update(DogView *v);

static void
relayout(DogView *v)
{
    relayout_at(v, 0, 0);
    schedule_update(v);
}

/* ---- pedir páginas al hilo ------------------------------------------- */

/* La parte de la página i que conviene tener en buena calidad. */
static void
wanted_rect(DogView *v, int i, GdkRectangle *out)
{
    GdkRectangle *p = &v->pos[i];
    int           ox = xoff(v), aw = area_w(v), ah = area_h(v);
    GdkRectangle  vis, page;
    int           mx, my;

    if ((gint64)p->width * p->height <= MAX_PIX) {
        *out = (GdkRectangle){ 0, 0, p->width, p->height };
        return;
    }
    /* lo que se ve de la página, en sus coordenadas, con medio margen alrededor */
    vis.x = (int)v->hadj->value - ox - p->x;
    vis.y = (int)v->vadj->value - p->y;
    vis.width = aw;
    vis.height = ah;
    mx = aw / 2;
    my = ah / 2;
    vis.x -= mx;
    vis.y -= my;
    vis.width += 2 * mx;
    vis.height += 2 * my;
    /* que no pase del límite: se achica el margen */
    while ((gint64)vis.width * vis.height > MAX_PIX && (mx > 0 || my > 0)) {
        int dx = MIN(mx, 64), dy = MIN(my, 64);
        vis.x += dx;
        vis.width -= 2 * dx;
        vis.y += dy;
        vis.height -= 2 * dy;
        mx -= dx;
        my -= dy;
    }
    page = (GdkRectangle){ 0, 0, p->width, p->height };
    if (!gdk_rectangle_intersect(&vis, &page, out))
        *out = (GdkRectangle){ 0, 0, MIN(p->width, aw), MIN(p->height, ah) };
}

static gboolean
covers(const GdkRectangle *a, const GdkRectangle *b)
{
    return a->x <= b->x && a->y <= b->y && a->x + a->width >= b->x + b->width &&
           a->y + a->height >= b->y + b->height;
}

/* la parte de la página que se ve ahora */
static gboolean
visible_part(DogView *v, int i, GdkRectangle *out)
{
    GdkRectangle *p = &v->pos[i];
    GdkRectangle  vis = { (int)v->hadj->value - xoff(v) - p->x, (int)v->vadj->value - p->y,
                          area_w(v), area_h(v) };
    GdkRectangle  page = { 0, 0, p->width, p->height };
    return gdk_rectangle_intersect(&vis, &page, out);
}

static void
request_page(DogView *v, int i, int prio, gboolean visible)
{
    PageCache   *c = &v->cache[i];
    double       s = scale_of(v);
    GdkRectangle want, seen;

    if (!c->lo) {
        double ls = MIN(s, LO_MAX / MAX(v->doc->pw[i], v->doc->ph[i]));
        GdkRectangle r = { 0, 0, MAX(1, (int)(v->doc->pw[i] * ls + .5)),
                           MAX(1, (int)(v->doc->ph[i] * ls + .5)) };
        render_request(v->owner, v->doc, v->gen, i, ls, &r, TRUE, prio, c->ver);
    }
    wanted_rect(v, i, &want);
    if (c->hi && c->hi_scale == s && !c->stale) {
        if (!visible || !visible_part(v, i, &seen) || covers(&c->hi_rect, &seen))
            if (!visible || covers(&c->hi_rect, &want) || covers(&c->hi_rect, &seen))
                return;
    }
    render_request(v->owner, v->doc, v->gen, i, s, &want, FALSE, c->stale ? prio : prio + 100, c->ver);
}

static gboolean
update(gpointer data)
{
    DogView *v = data;
    int      first, last, i, n, keep0, keep1, lo0, lo1;

    v->update_id = 0;
    if (!v->doc || !GTK_WIDGET_REALIZED(v->area))
        return FALSE;
    n = v->doc->n_pages;
    v->gen++;
    render_drop_old(v->owner, v->gen);
    first = page_at_y(v, (int)v->vadj->value);
    last = page_at_y(v, (int)(v->vadj->value + area_h(v)));
    if (v->dual && last + 1 < n)
        last++;
    /* primero lo que se ve, después las vecinas */
    for (i = first; i <= last; i++)
        request_page(v, i, i - first, TRUE);
    keep0 = MAX(0, first - (v->dual ? 2 : 1));
    keep1 = MIN(n - 1, last + (v->dual ? 2 : 1));
    for (i = last + 1; i <= keep1; i++)
        request_page(v, i, 20 + i - last, FALSE);
    for (i = first - 1; i >= keep0; i--)
        request_page(v, i, 30 + first - i, FALSE);
    /* lo que quedó lejos se libera (la versión chica se guarda unas
     * páginas más, porque ocupa poco) */
    lo0 = MAX(0, first - 6);
    lo1 = MIN(n - 1, last + 6);
    for (i = 0; i < n; i++) {
        if (i >= keep0 && i <= keep1)
            continue;
        cache_clear_page(&v->cache[i], i < lo0 || i > lo1);
    }
    return FALSE;
}

static void
schedule_update(DogView *v)
{
    if (!v->update_id)
        v->update_id = g_idle_add_full(G_PRIORITY_HIGH_IDLE + 30, update, v, NULL);
}

static void
on_rendered(RenderJob *job, gpointer data)
{
    DogView     *v = data;
    PageCache   *c;
    GdkRectangle r;
    double       s = scale_of(v);

    if (!v->doc || job->page >= v->doc->n_pages) {
        render_job_free(job);
        return;
    }
    c = &v->cache[job->page];
    if (job->stamp != c->ver) {   /* de antes de completar un campo */
        render_job_free(job);
        return;
    }
    if (job->low) {
        if (c->lo)
            cairo_surface_destroy(c->lo);
        c->lo = cairo_surface_reference(job->surface);
        c->lo_scale = job->scale;
    } else if (job->scale == s || !c->hi || (c->hi_scale != s && fabs(job->scale - s) < fabs(c->hi_scale - s))) {
        if (c->hi)
            cairo_surface_destroy(c->hi);
        c->hi = cairo_surface_reference(job->surface);
        c->hi_scale = job->scale;
        c->hi_rect = job->rect;
        if (job->scale == s && c->stale) {
            c->stale = FALSE;
            /* la versión chica era la vieja: que se vuelva a hacer */
            if (c->lo)
                cairo_surface_destroy(c->lo);
            c->lo = NULL;
        }
    }
    r = v->pos[job->page];
    render_job_free(job);
    r.x += xoff(v) - (int)v->hadj->value;
    r.y -= (int)v->vadj->value;
    gdk_window_invalidate_rect(v->area->window, &r, FALSE);
}

/* ---- dibujo ---------------------------------------------------------- */

static void
paint_surface(cairo_t *cr, cairo_surface_t *s, double x, double y, double f)
{
    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, f, f);
    cairo_set_source_surface(cr, s, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), f == 1 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_BILINEAR);
    cairo_paint(cr);
    cairo_restore(cr);
}

static void paint_fields(DogView *v, cairo_t *cr, int i, int x, int y);

/* el orden de la selección: (pa, ia) antes que (pb, ib) */
static void
sel_bounds(DogView *v, int *pa, int *ia, int *pb, int *ib)
{
    if (v->sel_p0 < v->sel_p1 || (v->sel_p0 == v->sel_p1 && v->sel_i0 <= v->sel_i1)) {
        *pa = v->sel_p0, *ia = v->sel_i0, *pb = v->sel_p1, *ib = v->sel_i1;
    } else {
        *pa = v->sel_p1, *ia = v->sel_i1, *pb = v->sel_p0, *ib = v->sel_i0;
    }
}

static void
paint_selection(DogView *v, cairo_t *cr, int i, int x, int y)
{
    int       pa, ia, pb, ib;
    PageText *t;

    if (!v->has_sel)
        return;
    sel_bounds(v, &pa, &ia, &pb, &ib);
    if (i < pa || i > pb)
        return;
    t = text_get(v->tc, v->doc, i);
    cairo_set_source_rgba(cr, .2, .4, .8, .35);
    text_paint_range(t, i == pa ? ia : 0, i == pb ? ib : t->n, cr, x, y, scale_of(v));
}

static void
paint_find(DogView *v, cairo_t *cr, int i, int x, int y)
{
    GArray *a;
    guint   k;
    double  s = scale_of(v);

    if (!v->find || (guint)i >= v->find->len || !(a = g_ptr_array_index(v->find, i)))
        return;
    for (k = 0; k < a->len; k++) {
        DogRect *r = &g_array_index(a, DogRect, k);
        gboolean cur = i == v->find_page && (int)k == v->find_idx;
        cairo_rectangle(cr, x + r->x1 * s - 1, y + r->y1 * s - 1, (r->x2 - r->x1) * s + 2,
                        (r->y2 - r->y1) * s + 2);
        if (cur)
            cairo_set_source_rgba(cr, 1, .5, 0, .5);
        else
            cairo_set_source_rgba(cr, 1, .85, 0, .4);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, .6, .3, 0, cur ? .9 : .4);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
}

static void
draw_page(DogView *v, cairo_t *cr, int i, int x, int y)
{
    PageCache    *c = &v->cache[i];
    GdkRectangle *p = &v->pos[i];
    double        s = scale_of(v);

    /* sombra y borde */
    cairo_set_source_rgba(cr, 0, 0, 0, .28);
    cairo_rectangle(cr, x + 3, y + 3, p->width, p->height);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_rectangle(cr, x, y, p->width, p->height);
    cairo_fill(cr);

    cairo_save(cr);
    cairo_rectangle(cr, x, y, p->width, p->height);
    cairo_clip(cr);
    if (c->lo && !(c->hi && c->hi_scale == s && c->hi_rect.width == p->width &&
                   c->hi_rect.height == p->height))
        paint_surface(cr, c->lo, x, y, s / c->lo_scale);
    if (c->hi) {
        double f = s / c->hi_scale;
        paint_surface(cr, c->hi, x + c->hi_rect.x * f, y + c->hi_rect.y * f, f);
    }
    cairo_restore(cr);

    paint_fields(v, cr, i, x, y);
    paint_find(v, cr, i, x, y);
    paint_selection(v, cr, i, x, y);
    if (v->boxing && v->box_page == i) {   /* el rectángulo o el círculo que se está marcando */
        double s = scale_of(v);
        double bx = x + MIN(v->box_x0, v->box_x1) * s, by = y + MIN(v->box_y0, v->box_y1) * s;
        double bw = fabs(v->box_x1 - v->box_x0) * s, bh = fabs(v->box_y1 - v->box_y0) * s;
        double dash[] = { 4, 3 };
        cairo_save(cr);
        if (v->tool == TOOL_CIRCLE && bw > 1 && bh > 1) {
            cairo_translate(cr, bx + bw / 2, by + bh / 2);
            cairo_scale(cr, bw / 2, bh / 2);
            cairo_arc(cr, 0, 0, 1, 0, 2 * G_PI);
            cairo_restore(cr);
            cairo_save(cr);
        } else
            cairo_rectangle(cr, bx + .5, by + .5, bw, bh);
        if (v->tool == TOOL_HIGHLIGHT) {
            cairo_set_source_rgba(cr, 1, .9, 0, .35);
            cairo_fill_preserve(cr);
        }
        cairo_set_source_rgba(cr, .8, .1, .15, .9);
        cairo_set_line_width(cr, 1.5);
        cairo_set_dash(cr, dash, 2, 0);
        cairo_stroke(cr);
        cairo_restore(cr);
    }

    cairo_set_line_width(cr, 1);
    cairo_set_source_rgb(cr, .33, .34, .36);
    cairo_rectangle(cr, x - .5, y - .5, p->width + 1, p->height + 1);
    cairo_stroke(cr);

    if (v->marks) {
        guint k;
        for (k = 0; k < v->marks->len; k++) {
            DogMark *m = &g_array_index(v->marks, DogMark, k);
            double   rx = x - RIBBON_W - 2, ry = y + m->y * s - 3;
            if (m->page != i)
                continue;
            /* cinta con la punta en V, como la de un libro */
            cairo_move_to(cr, rx + .5, ry + .5);
            cairo_line_to(cr, rx + RIBBON_W - .5, ry + .5);
            cairo_line_to(cr, rx + RIBBON_W - .5, ry + RIBBON_H - .5);
            cairo_line_to(cr, rx + RIBBON_W / 2.0, ry + RIBBON_H - 4.5);
            cairo_line_to(cr, rx + .5, ry + RIBBON_H - .5);
            cairo_close_path(cr);
            cairo_set_source_rgb(cr, .78, .16, .23);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, .42, .06, .10);
            cairo_stroke(cr);
            cairo_move_to(cr, rx + 2.5, ry + 2);
            cairo_line_to(cr, rx + 2.5, ry + RIBBON_H - 5);
            cairo_set_source_rgba(cr, 1, 1, 1, .45);
            cairo_stroke(cr);
            /* una raya finita sobre la página marca la altura exacta */
            cairo_move_to(cr, x, ry + 3.5);
            cairo_line_to(cr, x + 14, ry + 3.5);
            cairo_set_source_rgba(cr, .78, .16, .23, .8);
            cairo_stroke(cr);
        }
    }
}

/* el marcador cuya cinta está bajo (wx, wy), o -1 */
static int
mark_at(DogView *v, double wx, double wy)
{
    double s = scale_of(v);
    guint  k;

    if (!v->marks || !v->doc)
        return -1;
    for (k = 0; k < v->marks->len; k++) {
        DogMark *m = &g_array_index(v->marks, DogMark, k);
        double   rx, ry;
        if (m->page < 0 || m->page >= v->doc->n_pages)
            continue;
        rx = v->pos[m->page].x + xoff(v) - v->hadj->value - RIBBON_W - 3;
        ry = v->pos[m->page].y - v->vadj->value + m->y * s - 4;
        if (wx >= rx && wx <= rx + RIBBON_W + 4 && wy >= ry && wy <= ry + RIBBON_H + 2)
            return (int)k;
    }
    return -1;
}

static PopplerAnnotMapping *annot_map_at(DogView *v, double wx, double wy, int *page, gboolean wait);

static gboolean
on_tooltip(GtkWidget *w, int x, int y, gboolean kbd, GtkTooltip *tip, DogView *v)
{
    int k = mark_at(v, x, y);

    if (k < 0 && v->doc) {   /* el texto de un comentario, y quién lo escribió */
        int                  page;
        PopplerAnnotMapping *m = annot_map_at(v, x, y, &page, FALSE);
        char                *text, *who = NULL, *tt;
        if (!m)
            return FALSE;
        text = poppler_annot_get_contents(m->annot);
        if (POPPLER_IS_ANNOT_MARKUP(m->annot))
            who = poppler_annot_markup_get_label(POPPLER_ANNOT_MARKUP(m->annot));
        if (!text || !*text) {   /* sin texto, no hay nada que mostrar */
            g_free(text);
            g_free(who);
            return FALSE;
        }
        tt = who && *who ? g_strdup_printf("%s\n— %s", text ? text : "", who) : g_strdup(text);
        gtk_tooltip_set_text(tip, tt);
        g_free(tt);
        g_free(text);
        g_free(who);
        return TRUE;
    }
    if (k < 0)
        return FALSE;
    gtk_tooltip_set_text(tip, g_array_index(v->marks, DogMark, k).text);
    return TRUE;
}

static void
draw_empty(DogView *v, cairo_t *cr)
{
    PangoLayout *pl;
    int          tw, th, aw = area_w(v), ah = area_h(v), y;
    char        *markup;

    if (!v->logo)
        v->logo = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "dogreader-logo", 128, 0, NULL);
    y = ah / 2 - 110;
    if (v->logo) {
        gdk_cairo_set_source_pixbuf(cr, v->logo, (aw - gdk_pixbuf_get_width(v->logo)) / 2, y);
        cairo_paint_with_alpha(cr, .9);
    }
    pl = gtk_widget_create_pango_layout(v->area, NULL);
    markup = g_markup_printf_escaped("<big><b>%s</b></big>\n%s", DOG_NAME,
                                     _("Open a PDF with Ctrl+O, or drop it here."));
    pango_layout_set_markup(pl, markup, -1);
    pango_layout_set_alignment(pl, PANGO_ALIGN_CENTER);
    pango_layout_get_pixel_size(pl, &tw, &th);
    cairo_set_source_rgb(cr, .16, .17, .19);
    cairo_move_to(cr, (aw - tw) / 2, y + 140);
    pango_cairo_show_layout(cr, pl);
    g_object_unref(pl);
    g_free(markup);
}

static gboolean
on_expose(GtkWidget *w, GdkEventExpose *ev, DogView *v)
{
    cairo_t *cr = gdk_cairo_create(w->window);
    int      i, first, last, ox, hv, vv;

    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, .60, .62, .64);
    cairo_paint(cr);
    if (!v->doc) {
        draw_empty(v, cr);
        cairo_destroy(cr);
        return TRUE;
    }
    ox = xoff(v);
    hv = (int)v->hadj->value;
    vv = (int)v->vadj->value;
    first = page_at_y(v, vv + ev->area.y);
    last = page_at_y(v, vv + ev->area.y + ev->area.height);
    if (v->dual && last + 1 < v->doc->n_pages)
        last++;
    for (i = first; i <= last && i < v->doc->n_pages; i++) {
        GdkRectangle r = v->pos[i];
        r.x += ox - hv;
        r.y -= vv;
        r.x -= RIBBON_W + 3;              /* la cinta de los marcadores */
        r.width += RIBBON_W + 7;
        r.height += 4;
        if (gdk_region_rect_in(ev->region, &r) != GDK_OVERLAP_RECTANGLE_OUT)
            draw_page(v, cr, i, r.x + RIBBON_W + 3, r.y);
    }
    cairo_destroy(cr);
    return TRUE;
}

/* ---- desplazamiento -------------------------------------------------- */

static void
on_scrolled(GtkAdjustment *adj, DogView *v)
{
    int dx, dy, page;

    if (v->in_layout || !GTK_WIDGET_REALIZED(v->area))
        return;
    dx = (int)v->hadj->value - (int)v->last_h;
    dy = (int)v->vadj->value - (int)v->last_v;
    v->last_h = v->hadj->value;
    v->last_v = v->vadj->value;
    if (dx || dy) {
        gdk_window_scroll(v->area->window, -dx, -dy);
        gdk_window_process_updates(v->area->window, FALSE);
    }
    schedule_update(v);
    page = view_page(v);
    if (page != v->last_page) {
        v->last_page = page;
        notify(v);
    }
}

static void
scroll_by(DogView *v, double dx, double dy)
{
    if (dx)
        gtk_adjustment_set_value(v->hadj, CLAMP(v->hadj->value + dx, 0, v->hadj->upper - v->hadj->page_size));
    if (dy)
        gtk_adjustment_set_value(v->vadj, CLAMP(v->vadj->value + dy, 0, v->vadj->upper - v->vadj->page_size));
}

static void
zoom_at(DogView *v, double zoom, double ax, double ay)
{
    zoom = CLAMP(zoom, ZOOM_MIN, ZOOM_MAX);
    if (fabs(zoom - v->zoom) < 1e-6 && v->fit == FIT_NONE)
        return;
    v->fit = FIT_NONE;
    if (v->doc && v->doc_h > 0) {
        int    page;
        double px, py, s;
        page = point_at(v, ax, ay, &px, &py);
        v->zoom = zoom;
        layout(v);
        s = scale_of(v);
        set_adjustments(v, v->pos[page].x + px * s - ax + xoff(v), v->pos[page].y + py * s - ay);
        v->gen++;
        gtk_widget_queue_draw(v->area);
        schedule_update(v);
    } else
        v->zoom = zoom;
    notify(v);
}

static const double steps[] = { .1, .125, .17, .25, .33, .5, .67, .75, .85, 1, 1.15, 1.25, 1.5,
                                 1.75, 2, 2.5, 3, 4, 5, 6, 8 };

static double
next_zoom(double z, int dir)
{
    guint i;

    if (dir > 0) {
        for (i = 0; i < G_N_ELEMENTS(steps); i++)
            if (steps[i] > z * 1.01)
                return steps[i];
        return ZOOM_MAX;
    }
    for (i = G_N_ELEMENTS(steps); i-- > 0;)
        if (steps[i] < z * .99)
            return steps[i];
    return ZOOM_MIN;
}

static gboolean
on_scroll(GtkWidget *w, GdkEventScroll *ev, DogView *v)
{
    guint  mods = ev->state & gtk_accelerator_get_default_mod_mask();
    double step = pow(area_h(v), 2.0 / 3.0);

    if (!v->doc)
        return FALSE;
    if (mods == GDK_CONTROL_MASK) {
        if (ev->direction == GDK_SCROLL_UP)
            zoom_at(v, next_zoom(v->zoom, 1), ev->x, ev->y);
        else if (ev->direction == GDK_SCROLL_DOWN)
            zoom_at(v, next_zoom(v->zoom, -1), ev->x, ev->y);
        return TRUE;
    }
    switch (ev->direction) {
    case GDK_SCROLL_UP:
        if (mods == GDK_SHIFT_MASK)
            scroll_by(v, -step, 0);
        else
            scroll_by(v, 0, -step);
        break;
    case GDK_SCROLL_DOWN:
        if (mods == GDK_SHIFT_MASK)
            scroll_by(v, step, 0);
        else
            scroll_by(v, 0, step);
        break;
    case GDK_SCROLL_LEFT:
        scroll_by(v, -step, 0);
        break;
    case GDK_SCROLL_RIGHT:
        scroll_by(v, step, 0);
        break;
    }
    return TRUE;
}

/* ---- enlaces --------------------------------------------------------- */

static GList *
page_links(DogView *v, int i)
{
    PageCache *c = &v->cache[i];

    if (!c->links_done) {
        PopplerPage *p;
        /* si el hilo está dibujando, se prueba en el próximo movimiento:
         * el mouse nunca espera */
        if (!doc_trylock(v->doc))
            return NULL;
        p = doc_page(v->doc, i);
        c->links = p ? poppler_page_get_link_mapping(p) : NULL;
        doc_unlock(v->doc);
        c->links_done = TRUE;
    }
    return c->links;
}

/* Los campos de formulario de la página; wait: esperar al hilo (al hacer
 * clic) o probar de nuevo después (al mover el mouse) */
static GList *
page_fields(DogView *v, int i, gboolean wait)
{
    PageCache *c = &v->cache[i];

    if (!c->fields_done) {
        PopplerPage *p;
        if (wait)
            doc_lock(v->doc);
        else if (!doc_trylock(v->doc))
            return NULL;
        p = doc_page(v->doc, i);
        c->fields = p ? poppler_page_get_form_field_mapping(p) : NULL;
        doc_unlock(v->doc);
        c->fields_done = TRUE;
    }
    return c->fields;
}

static PopplerFormFieldMapping *
field_at(DogView *v, double wx, double wy, int *page, gboolean wait)
{
    double px, py, h;
    int    i = point_at(v, wx, wy, &px, &py);
    GList *l;

    if (px < 0 || py < 0 || px > v->doc->pw[i] || py > v->doc->ph[i])
        return NULL;
    h = v->doc->ph[i];
    for (l = page_fields(v, i, wait); l; l = l->next) {
        PopplerFormFieldMapping *m = l->data;
        if (px >= m->area.x1 && px <= m->area.x2 && h - py >= m->area.y1 && h - py <= m->area.y2) {
            *page = i;
            return m;
        }
    }
    return NULL;
}

/* Los comentarios de la página (como los campos) */
static GList *
page_annots(DogView *v, int i, gboolean wait)
{
    PageCache *c = &v->cache[i];

    if (!c->annots_done) {
        PopplerPage *p;
        if (wait)
            doc_lock(v->doc);
        else if (!doc_trylock(v->doc))
            return NULL;
        p = doc_page(v->doc, i);
        c->annots = p ? poppler_page_get_annot_mapping(p) : NULL;
        doc_unlock(v->doc);
        c->annots_done = TRUE;
    }
    return c->annots;
}

/* el comentario bajo el punto (el de arriba de todo; los vínculos y los
 * campos de formulario, que también son anotaciones, no cuentan) */
static PopplerAnnotMapping *
annot_map_at(DogView *v, double wx, double wy, int *page, gboolean wait)
{
    double               px, py, h;
    int                  i = point_at(v, wx, wy, &px, &py);
    GList               *l;
    PopplerAnnotMapping *found = NULL;

    if (px < -4 || py < -4 || px > v->doc->pw[i] + 4 || py > v->doc->ph[i] + 4)
        return NULL;
    h = v->doc->ph[i];
    for (l = page_annots(v, i, wait); l; l = l->next) {
        PopplerAnnotMapping *m = l->data;
        PopplerAnnotType     t = poppler_annot_get_annot_type(m->annot);
        if (t == POPPLER_ANNOT_LINK || t == POPPLER_ANNOT_WIDGET || t == POPPLER_ANNOT_POPUP)
            continue;
        if (px >= m->area.x1 - 1 && px <= m->area.x2 + 1 && h - py >= m->area.y1 - 1 && h - py <= m->area.y2 + 1)
            found = m;
    }
    if (found)
        *page = i;
    return found;
}

PopplerAnnot *
view_annot_at(DogView *v, double wx, double wy, int *page)
{
    PopplerAnnotMapping *m;

    if (!v->doc)
        return NULL;
    m = annot_map_at(v, wx, wy, page, TRUE);
    return m ? m->annot : NULL;
}

/* un tono celeste suave sobre los campos que se pueden completar, para
 * que se vean (como en Evince) */
static void
paint_fields(DogView *v, cairo_t *cr, int i, int x, int y)
{
    PageCache *c = &v->cache[i];
    double     s = scale_of(v), h = v->doc->ph[i];
    GList     *l;

    if (!c->fields_done)
        page_fields(v, i, FALSE);
    for (l = c->fields; l; l = l->next) {
        PopplerFormFieldMapping *m = l->data;
        PopplerFormFieldType     t = poppler_form_field_get_field_type(m->field);
        if (t == POPPLER_FORM_FIELD_UNKNOWN || t == POPPLER_FORM_FIELD_SIGNATURE ||
            poppler_form_field_is_read_only(m->field))
            continue;
        if (t == POPPLER_FORM_FIELD_BUTTON &&
            poppler_form_field_button_get_button_type(m->field) == POPPLER_FORM_BUTTON_PUSH)
            continue;
        cairo_rectangle(cr, x + m->area.x1 * s, y + (h - m->area.y2) * s,
                        (m->area.x2 - m->area.x1) * s, (m->area.y2 - m->area.y1) * s);
    }
    cairo_set_source_rgba(cr, .45, .65, 1, .16);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, .25, .45, .85, .35);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

static PopplerLinkMapping *
link_at(DogView *v, double wx, double wy, int *page)
{
    double px, py, h;
    int    i = point_at(v, wx, wy, &px, &py);
    GList *l;

    if (px < 0 || py < 0 || px > v->doc->pw[i] || py > v->doc->ph[i])
        return NULL;
    h = v->doc->ph[i];
    for (l = page_links(v, i); l; l = l->next) {
        PopplerLinkMapping *m = l->data;
        /* poppler mide desde abajo */
        if (px >= m->area.x1 && px <= m->area.x2 && h - py >= m->area.y1 && h - py <= m->area.y2) {
            *page = i;
            return m;
        }
    }
    return NULL;
}

static void
push_place(GArray *a, DogView *v)
{
    Place p;

    view_get_point(v, &p.page, &p.x, &p.y);
    if (a->len > 0) {
        Place *last = &g_array_index(a, Place, a->len - 1);
        if (last->page == p.page && fabs(last->y - p.y) < 1)
            return;
    }
    g_array_append_val(a, p);
    if (a->len > 100)
        g_array_remove_index(a, 0);
}

/* Antes de un salto (enlace, ir a la página): se guarda dónde estaba
 * para volver con Alt+←. */
static void
remember(DogView *v)
{
    if (!v->doc)
        return;
    push_place(v->back, v);
    g_array_set_size(v->fwd, 0);
}

static void
go_dest(DogView *v, PopplerDest *dest)
{
    PopplerDest *named = NULL;
    int          page;

    if (dest->type == POPPLER_DEST_NAMED) {
        doc_lock(v->doc);
        named = poppler_document_find_dest(v->doc->pdf, dest->named_dest);
        doc_unlock(v->doc);
        if (!named)
            return;
        dest = named;
    }
    page = dest->page_num - 1;
    if (page >= 0 && page < v->doc->n_pages) {
        remember(v);
        if (dest->change_top && dest->type != POPPLER_DEST_FIT && dest->type != POPPLER_DEST_FITH)
            view_go_point(v, page, 0, MAX(0, v->doc->ph[page] - dest->top));
        else
            view_go_page(v, page);
    }
    if (named)
        poppler_dest_free(named);
}

static void
follow(DogView *v, PopplerAction *a)
{
    switch (a->type) {
    case POPPLER_ACTION_GOTO_DEST:
        if (a->goto_dest.dest)
            go_dest(v, a->goto_dest.dest);
        break;
    case POPPLER_ACTION_URI:
        if (a->uri.uri) {
            GError *err = NULL;
            if (!gtk_show_uri(gtk_widget_get_screen(v->area), a->uri.uri, GDK_CURRENT_TIME, &err)) {
                char *argv[] = { "xdg-open", a->uri.uri, NULL };
                g_clear_error(&err);
                g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
            }
        }
        break;
    default:
        break;
    }
}

/* ---- mouse ----------------------------------------------------------- */

/* Lo que se copia al soltar (el portapapeles de seleccionar del medio) */
static void
sel_to_primary(DogView *v)
{
    char *t;

    if (!v->has_sel)
        return;
    t = view_selection_text(v);
    if (*t)
        gtk_clipboard_set_text(gtk_widget_get_clipboard(v->area, GDK_SELECTION_PRIMARY), t, -1);
    g_free(t);
}

/* Empieza o cambia la selección en el punto (wx, wy) de la ventana;
 * clicks: 1 letra, 2 palabra, 3 renglón. FALSE si la página no tiene texto
 * (un escaneo): ahí arrastrar mueve la hoja. */
static gboolean
select_at(DogView *v, double wx, double wy, int clicks, gboolean extend)
{
    double    px, py;
    int       page = point_at(v, wx, wy, &px, &py), i, a, b;
    PageText *t = text_get(v->tc, v->doc, page);

    if (t->n == 0 && !extend)
        return FALSE;
    i = text_index_at(t, px, py);
    if (extend && v->has_sel) {
        v->sel_p1 = page;
        v->sel_i1 = i;
    } else if (clicks >= 2) {
        text_word_at(t, i - (i > 0 && i == t->n), clicks >= 3, &a, &b);
        v->sel_p0 = v->sel_p1 = page;
        v->sel_i0 = a;
        v->sel_i1 = b;
        v->has_sel = b > a;
    } else {
        v->sel_p0 = v->sel_p1 = page;
        v->sel_i0 = v->sel_i1 = i;
        v->has_sel = FALSE;   /* todavía vacía */
    }
    gtk_widget_queue_draw(v->area);
    return TRUE;
}

static gboolean
on_press(GtkWidget *w, GdkEventButton *ev, DogView *v)
{
    gtk_widget_grab_focus(w);
    if (!v->doc)
        return FALSE;
    if (ev->button == 1 && ev->type == GDK_2BUTTON_PRESS && v->tool == TOOL_NONE && v->annot_open) {
        int           apage;
        PopplerAnnot *a = view_annot_at(v, ev->x, ev->y, &apage);
        if (a) {   /* doble clic en un comentario: leerlo o cambiarlo */
            v->dragging = v->selecting = FALSE;
            v->annot_open(apage, a, v->annot_data);
            return TRUE;
        }
    }
    if (ev->button == 1 && (ev->type == GDK_2BUTTON_PRESS || ev->type == GDK_3BUTTON_PRESS)) {
        /* doble clic: la palabra; triple: el renglón */
        if (!v->press_link && select_at(v, ev->x, ev->y, ev->type == GDK_2BUTTON_PRESS ? 2 : 3, FALSE)) {
            v->selecting = FALSE;
            v->dragging = FALSE;
            sel_to_primary(v);
            notify(v);
        }
        return TRUE;
    }
    if (ev->type != GDK_BUTTON_PRESS)
        return FALSE;
    if (ev->button == 8 || ev->button == 9) {   /* botones laterales */
        if (ev->button == 8)
            view_history(v, -1);
        else
            view_history(v, 1);
        return TRUE;
    }
    if (ev->button == 3) {
        double px, py;
        int    page = point_at(v, ev->x, ev->y, &px, &py);
        if (v->menu_cb)
            v->menu_cb(ev, page, CLAMP(py, 0, v->doc->ph[page]), mark_at(v, ev->x, ev->y), v->menu_data);
        return TRUE;
    }
    if (ev->button != 1 && ev->button != 2)
        return FALSE;
    if (ev->button == 1 && v->tool != TOOL_NONE && v->annot_cb) {   /* corrigiendo */
        double px, py;
        int    page = point_at(v, ev->x, ev->y, &px, &py);
        px = CLAMP(px, 0, v->doc->pw[page]);
        py = CLAMP(py, 0, v->doc->ph[page]);
        if (v->tool == TOOL_NOTE) {
            DogRect r = { px, py, px, py };
            v->annot_cb(page, TOOL_NOTE, &r, NULL, v->annot_data);
            return TRUE;
        }
        v->dragging = TRUE;
        v->dragged = FALSE;
        v->press_link = NULL;
        v->drag_x = ev->x_root;
        v->drag_y = ev->y_root;
        /* resaltar, subrayar o tachar texto: se elige como al seleccionar;
         * en una página sin texto (o con un rectángulo o un círculo), se
         * marca un rectángulo */
        if ((v->tool == TOOL_HIGHLIGHT || v->tool == TOOL_UNDERLINE || v->tool == TOOL_STRIKE) &&
            select_at(v, ev->x, ev->y, 1, FALSE)) {
            v->selecting = TRUE;
            v->tool_sel = TRUE;
        } else {
            v->boxing = TRUE;
            v->box_page = page;
            v->box_x0 = v->box_x1 = px;
            v->box_y0 = v->box_y1 = py;
        }
        return TRUE;
    }
    if (ev->button == 1 && v->form_cb) {   /* un campo del formulario */
        int                      fpage;
        PopplerFormFieldMapping *m = field_at(v, ev->x, ev->y, &fpage, TRUE);
        if (m && !poppler_form_field_is_read_only(m->field) &&
            poppler_form_field_get_field_type(m->field) != POPPLER_FORM_FIELD_SIGNATURE &&
            poppler_form_field_get_field_type(m->field) != POPPLER_FORM_FIELD_UNKNOWN) {
            GdkRectangle r;
            double       sc = scale_of(v), h = v->doc->ph[fpage];
            r.x = v->pos[fpage].x + xoff(v) - (int)v->hadj->value + (int)(m->area.x1 * sc);
            r.y = v->pos[fpage].y - (int)v->vadj->value + (int)((h - m->area.y2) * sc);
            r.width = MAX(1, (int)((m->area.x2 - m->area.x1) * sc));
            r.height = MAX(1, (int)((m->area.y2 - m->area.y1) * sc));
            v->form_cb(fpage, m->field, &r, ev, v->form_data);
            return TRUE;
        }
    }
    v->dragging = TRUE;
    v->dragged = FALSE;
    v->selecting = FALSE;
    v->drag_x = ev->x_root;
    v->drag_y = ev->y_root;
    v->drag_h = v->hadj->value;
    v->drag_v = v->vadj->value;
    v->press_link = ev->button == 1 ? link_at(v, ev->x, ev->y, &v->press_link_page) : NULL;
    if (ev->button == 1 && !v->press_link && v->annot_open) {   /* un clic en una nota la abre */
        int           apage;
        PopplerAnnot *a = view_annot_at(v, ev->x, ev->y, &apage);
        if (a && poppler_annot_get_annot_type(a) == POPPLER_ANNOT_TEXT) {
            v->dragging = FALSE;
            v->annot_open(apage, a, v->annot_data);
            return TRUE;
        }
    }
    /* el botón izquierdo selecciona texto (con Mayús, extiende la
     * selección); en una página sin texto, mueve la hoja como el del medio */
    if (ev->button == 1 && !v->press_link) {
        gboolean had = v->has_sel;
        if (select_at(v, ev->x, ev->y, 1, (ev->state & GDK_SHIFT_MASK) && had)) {
            v->selecting = TRUE;
            if (had && !(ev->state & GDK_SHIFT_MASK))
                notify(v);   /* la anterior se fue */
        } else if (had) {
            v->has_sel = FALSE;
            gtk_widget_queue_draw(v->area);
            notify(v);
        }
    }
    return TRUE;
}

static gboolean
on_release(GtkWidget *w, GdkEventButton *ev, DogView *v)
{
    if (!v->dragging)
        return FALSE;
    v->dragging = FALSE;
    gdk_window_set_cursor(w->window, v->tool != TOOL_NONE ? v->cross : v->over_link ? v->hand : NULL);
    if (v->boxing) {
        DogRect r = { MIN(v->box_x0, v->box_x1), MIN(v->box_y0, v->box_y1),
                      MAX(v->box_x0, v->box_x1), MAX(v->box_y0, v->box_y1) };
        v->boxing = FALSE;
        gtk_widget_queue_draw(v->area);
        if (r.x2 - r.x1 > 3 && r.y2 - r.y1 > 3 && v->annot_cb) {
            GArray *lines = NULL;
            if (v->tool == TOOL_HIGHLIGHT || v->tool == TOOL_UNDERLINE || v->tool == TOOL_STRIKE) {
                lines = g_array_new(FALSE, FALSE, sizeof(DogRect));
                g_array_append_val(lines, r);
            }
            v->annot_cb(v->box_page, v->tool, &r, lines, v->annot_data);
            if (lines)
                g_array_free(lines, TRUE);
        }
        return TRUE;
    }
    if (v->selecting && v->tool_sel) {   /* el texto a resaltar, subrayar o tachar */
        int pa, ia, pb, ib, p;
        v->selecting = v->tool_sel = FALSE;
        if (v->has_sel && v->annot_cb) {
            sel_bounds(v, &pa, &ia, &pb, &ib);
            for (p = pa; p <= pb && p < v->doc->n_pages; p++) {
                PageText *t = text_get(v->tc, v->doc, p);
                GArray   *lines = text_range_rects(t, p == pa ? ia : 0, p == pb ? ib : t->n);
                if (lines->len) {
                    DogRect box = g_array_index(lines, DogRect, 0);
                    guint   k;
                    for (k = 1; k < lines->len; k++) {
                        DogRect *r = &g_array_index(lines, DogRect, k);
                        box.x1 = MIN(box.x1, r->x1);
                        box.y1 = MIN(box.y1, r->y1);
                        box.x2 = MAX(box.x2, r->x2);
                        box.y2 = MAX(box.y2, r->y2);
                    }
                    v->annot_cb(p, v->tool, &box, lines, v->annot_data);
                }
                g_array_free(lines, TRUE);
            }
        }
        v->has_sel = FALSE;
        gtk_widget_queue_draw(v->area);
        notify(v);
        return TRUE;
    }
    if (v->selecting) {
        v->selecting = FALSE;
        if (v->has_sel) {
            sel_to_primary(v);
            notify(v);
        }
        return TRUE;
    }
    if (!v->dragged && v->press_link) {
        int                 page;
        PopplerLinkMapping *m = link_at(v, ev->x, ev->y, &page);
        if (m == v->press_link)
            follow(v, m->action);
    }
    v->press_link = NULL;
    return TRUE;
}

static gboolean
on_motion(GtkWidget *w, GdkEventMotion *ev, DogView *v)
{
    int      page;
    gboolean link;

    if (!v->doc)
        return FALSE;
    if (v->dragging && v->boxing) {
        double px, py;
        int    page = point_at(v, ev->x, ev->y, &px, &py);
        double s = scale_of(v);
        /* en la página donde empezó, aunque el mouse se vaya de ella */
        px = (ev->x + v->hadj->value - xoff(v) - v->pos[v->box_page].x) / s;
        py = (ev->y + v->vadj->value - v->pos[v->box_page].y) / s;
        (void)page;
        v->box_x1 = CLAMP(px, 0, v->doc->pw[v->box_page]);
        v->box_y1 = CLAMP(py, 0, v->doc->ph[v->box_page]);
        gtk_widget_queue_draw(v->area);
        if (ev->y < 0)
            scroll_by(v, 0, ev->y);
        else if (ev->y > area_h(v))
            scroll_by(v, 0, ev->y - area_h(v));
        gdk_event_request_motions(ev);
        return TRUE;
    }
    if (v->dragging && v->selecting) {
        double px, py;
        int    page = point_at(v, ev->x, ev->y, &px, &py);
        PageText *t = text_get(v->tc, v->doc, page);
        int    i = text_index_at(t, px, py);
        if (page != v->sel_p1 || i != v->sel_i1) {
            v->sel_p1 = page;
            v->sel_i1 = i;
            v->has_sel = v->sel_p0 != v->sel_p1 || v->sel_i0 != v->sel_i1;
            gtk_widget_queue_draw(v->area);
        }
        /* arrastrando contra el borde, la página se corre sola */
        if (ev->y < 0)
            scroll_by(v, 0, ev->y);
        else if (ev->y > area_h(v))
            scroll_by(v, 0, ev->y - area_h(v));
        gdk_event_request_motions(ev);
        return TRUE;
    }
    if (v->dragging) {
        double dx = ev->x_root - v->drag_x, dy = ev->y_root - v->drag_y;
        if (!v->dragged && hypot(dx, dy) > 4) {
            v->dragged = TRUE;
            gdk_window_set_cursor(w->window, v->grab);
        }
        if (v->dragged) {
            gtk_adjustment_set_value(v->hadj, CLAMP(v->drag_h - dx, 0, v->hadj->upper - v->hadj->page_size));
            gtk_adjustment_set_value(v->vadj, CLAMP(v->drag_v - dy, 0, v->vadj->upper - v->vadj->page_size));
        }
        gdk_event_request_motions(ev);
        return TRUE;
    }
    {
        PopplerFormFieldMapping *m = field_at(v, ev->x, ev->y, &page, FALSE);
        GdkCursor               *cur = NULL;
        link = FALSE;
        if (v->tool != TOOL_NONE) {
            cur = v->cross;
            link = TRUE;
        } else if (m && !poppler_form_field_is_read_only(m->field)) {
            PopplerFormFieldType t = poppler_form_field_get_field_type(m->field);
            cur = t == POPPLER_FORM_FIELD_TEXT ? v->ibeam : v->hand;
            link = TRUE;
        } else if (link_at(v, ev->x, ev->y, &page)) {
            cur = v->hand;
            link = TRUE;
        }
        if (link != v->over_link || cur != v->cur_cursor) {
            v->over_link = link;
            v->cur_cursor = cur;
            gdk_window_set_cursor(w->window, cur);
        }
    }
    gdk_event_request_motions(ev);
    return FALSE;
}

/* ---- teclado --------------------------------------------------------- */

static gboolean
on_key(GtkWidget *w, GdkEventKey *ev, DogView *v)
{
    guint mods = ev->state & gtk_accelerator_get_default_mod_mask();

    if (!v->doc || (mods & ~GDK_SHIFT_MASK))
        return FALSE;
    switch (ev->keyval) {
    case GDK_Up:
    case GDK_KP_Up:
        scroll_by(v, 0, -v->vadj->step_increment);
        return TRUE;
    case GDK_Down:
    case GDK_KP_Down:
        scroll_by(v, 0, v->vadj->step_increment);
        return TRUE;
    case GDK_Left:
    case GDK_KP_Left:
        if (v->doc_w > area_w(v))
            scroll_by(v, -v->hadj->step_increment, 0);
        else
            view_scroll_pages(v, -1);
        return TRUE;
    case GDK_Right:
    case GDK_KP_Right:
        if (v->doc_w > area_w(v))
            scroll_by(v, v->hadj->step_increment, 0);
        else
            view_scroll_pages(v, 1);
        return TRUE;
    case GDK_Page_Up:
    case GDK_KP_Page_Up:
    case GDK_BackSpace:
        view_scroll_screen(v, -1);
        return TRUE;
    case GDK_Page_Down:
    case GDK_KP_Page_Down:
        view_scroll_screen(v, 1);
        return TRUE;
    case GDK_space:
        view_scroll_screen(v, mods == GDK_SHIFT_MASK ? -1 : 1);
        return TRUE;
    case GDK_Home:
    case GDK_KP_Home:
        view_go_start(v);
        return TRUE;
    case GDK_End:
    case GDK_KP_End:
        view_go_end(v);
        return TRUE;
    case GDK_plus:
    case GDK_equal:
    case GDK_KP_Add:
        view_zoom_step(v, 1);
        return TRUE;
    case GDK_minus:
    case GDK_KP_Subtract:
        view_zoom_step(v, -1);
        return TRUE;
    }
    return FALSE;
}

/* ---- tamaño ---------------------------------------------------------- */

static void
on_size(GtkWidget *w, GtkAllocation *a, DogView *v)
{
    if (!v->doc) {
        gtk_widget_hide(v->hscroll);
        return;
    }
    if (v->doc_h <= 0 || v->has_pending)
        relayout(v);
    else if (v->fit != FIT_NONE)
        relayout_at(v, area_w(v) / 2.0, 0);
    else
        set_adjustments(v, v->hadj->value, v->vadj->value);
    schedule_update(v);
}

static void
on_realize(GtkWidget *w, DogView *v)
{
    if (v->doc)
        relayout(v);
}

/* ---- público --------------------------------------------------------- */

DogView *
view_new(void)
{
    DogView *v = g_new0(DogView, 1);
    double   res;

    render_init();
    v->zoom = 1;
    res = gdk_screen_get_resolution(gdk_screen_get_default());
    v->dpi = (res > 0 ? res : 96) / 72.0;
    v->fit = FIT_WIDTH;
    v->last_page = -1;
    v->back = g_array_new(FALSE, FALSE, sizeof(Place));
    v->fwd = g_array_new(FALSE, FALSE, sizeof(Place));
    v->owner = render_owner_new(on_rendered, v);
    v->tc = text_cache_new();
    v->hand = gdk_cursor_new(GDK_HAND2);
    v->ibeam = gdk_cursor_new(GDK_XTERM);
    v->cross = gdk_cursor_new(GDK_CROSSHAIR);
    v->grab = gdk_cursor_new(GDK_FLEUR);

    v->hadj = GTK_ADJUSTMENT(gtk_adjustment_new(0, 0, 1, 40, 100, 1));
    v->vadj = GTK_ADJUSTMENT(gtk_adjustment_new(0, 0, 1, 40, 100, 1));
    v->area = gtk_drawing_area_new();
    gtk_widget_set_can_focus(v->area, TRUE);
    gtk_widget_set_double_buffered(v->area, TRUE);
    gtk_widget_add_events(v->area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                   GDK_POINTER_MOTION_MASK | GDK_POINTER_MOTION_HINT_MASK |
                                   GDK_SCROLL_MASK | GDK_KEY_PRESS_MASK);
    gtk_widget_set_size_request(v->area, 120, 120);
    v->vscroll = gtk_vscrollbar_new(v->vadj);
    v->hscroll = gtk_hscrollbar_new(v->hadj);
    gtk_widget_set_no_show_all(v->hscroll, TRUE);
    v->table = gtk_table_new(2, 2, FALSE);
    gtk_table_attach(GTK_TABLE(v->table), v->area, 0, 1, 0, 1, GTK_EXPAND | GTK_FILL,
                     GTK_EXPAND | GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(v->table), v->vscroll, 1, 2, 0, 1, GTK_FILL, GTK_EXPAND | GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(v->table), v->hscroll, 0, 1, 1, 2, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);

    g_signal_connect(v->hadj, "value-changed", G_CALLBACK(on_scrolled), v);
    g_signal_connect(v->vadj, "value-changed", G_CALLBACK(on_scrolled), v);
    g_signal_connect(v->area, "expose-event", G_CALLBACK(on_expose), v);
    g_signal_connect(v->area, "scroll-event", G_CALLBACK(on_scroll), v);
    g_signal_connect(v->area, "button-press-event", G_CALLBACK(on_press), v);
    g_signal_connect(v->area, "button-release-event", G_CALLBACK(on_release), v);
    g_signal_connect(v->area, "motion-notify-event", G_CALLBACK(on_motion), v);
    g_signal_connect(v->area, "key-press-event", G_CALLBACK(on_key), v);
    gtk_widget_set_has_tooltip(v->area, TRUE);
    g_signal_connect(v->area, "query-tooltip", G_CALLBACK(on_tooltip), v);
    g_signal_connect(v->area, "size-allocate", G_CALLBACK(on_size), v);
    g_signal_connect_after(v->area, "realize", G_CALLBACK(on_realize), v);
    return v;
}

GtkWidget *
view_widget(DogView *v)
{
    return v->table;
}

GtkWidget *
view_area(DogView *v)
{
    return v->area;
}

void
view_free(DogView *v)
{
    if (v->update_id)
        g_source_remove(v->update_id);
    render_owner_free(v->owner);
    if (v->doc) {
        cache_free(v);
        doc_unref(v->doc);
    }
    g_free(v->pos);
    text_cache_free(v->tc);
    g_array_free(v->back, TRUE);
    g_array_free(v->fwd, TRUE);
    gdk_cursor_unref(v->hand);
    gdk_cursor_unref(v->ibeam);
    gdk_cursor_unref(v->cross);
    gdk_cursor_unref(v->grab);
    if (v->logo)
        g_object_unref(v->logo);
    g_free(v);
}

void
view_set_doc(DogView *v, DogDoc *doc)
{
    /* lo pedido para el documento anterior ya no sirve */
    render_owner_free(v->owner);
    v->owner = render_owner_new(on_rendered, v);
    if (v->doc) {
        cache_free(v);
        doc_unref(v->doc);
    }
    v->doc = doc ? doc_ref(doc) : NULL;
    g_free(v->pos);
    v->pos = NULL;
    v->doc_w = v->doc_h = 0;
    v->last_page = -1;
    g_array_set_size(v->back, 0);
    g_array_set_size(v->fwd, 0);
    v->has_pending = FALSE;
    text_cache_clear(v->tc);
    v->has_sel = v->selecting = FALSE;
    v->find = NULL;
    if (doc) {
        v->pos = g_new0(GdkRectangle, MAX(doc->n_pages, 1));
        v->cache = g_new0(PageCache, MAX(doc->n_pages, 1));
        if (v->area->allocation.width > 1)
            relayout(v);
    } else
        set_adjustments(v, 0, 0);
    gtk_widget_queue_draw(v->area);
    schedule_update(v);
    notify(v);
}

DogDoc *
view_doc(DogView *v)
{
    return v->doc;
}

void
view_set_changed_cb(DogView *v, GCallback cb, gpointer data)
{
    v->changed = (void (*)(DogView *, gpointer))cb;
    v->changed_data = data;
}

int
view_page(DogView *v)
{
    if (!v->doc || v->doc_h <= 0)
        return 0;
    /* la que ocupa el primer tercio de la pantalla */
    return page_at_y(v, (int)(v->vadj->value + area_h(v) / 3));
}

void
view_go_point(DogView *v, int page, double x, double y)
{
    double s;

    if (!v->doc)
        return;
    page = CLAMP(page, 0, v->doc->n_pages - 1);
    if (v->doc_h <= 0 || v->area->allocation.width <= 1) {   /* todavía sin tamaño: después */
        v->pending = (Place){ page, x, y };
        v->has_pending = TRUE;
        return;
    }
    s = scale_of(v);
    gtk_adjustment_set_value(v->vadj, CLAMP(v->pos[page].y + y * s - (y > 0 ? 0 : MARGIN), 0,
                                            v->vadj->upper - v->vadj->page_size));
    gtk_adjustment_set_value(v->hadj, CLAMP(x > 0 ? v->pos[page].x + x * s : center_h(v, page), 0,
                                            v->hadj->upper - v->hadj->page_size));
    v->last_page = -1;
    on_scrolled(v->vadj, v);
}

void
view_go_page(DogView *v, int page)
{
    view_go_point(v, page, 0, 0);
}

/* Desde afuera (ir a la página, índice): con historial */
void
view_jump(DogView *v, int page)
{
    remember(v);
    view_go_page(v, page);
}

void
view_jump_point(DogView *v, int page, double y)
{
    remember(v);
    /* un poco más arriba, así el renglón marcado no queda pegado al borde */
    view_go_point(v, page, 0, MAX(0, y - 18));
}

void
view_set_menu_cb(DogView *v, ViewMenuFunc cb, gpointer data)
{
    v->menu_cb = cb;
    v->menu_data = data;
}

void
view_set_marks(DogView *v, GArray *marks)
{
    v->marks = marks;
    gtk_widget_queue_draw(v->area);
}

void
view_marks_changed(DogView *v)
{
    gtk_widget_queue_draw(v->area);
}

void
view_get_point(DogView *v, int *page, double *x, double *y)
{
    double px = 0, py = 0;
    int    p = 0;

    if (v->doc && v->doc_h > 0)
        p = point_at(v, area_w(v) / 2.0, 0, &px, &py);
    *page = p;
    if (x)
        *x = MAX(0, px);
    if (y)
        *y = MAX(0, py);
}

void
view_history(DogView *v, int dir)
{
    GArray *from = dir < 0 ? v->back : v->fwd, *to = dir < 0 ? v->fwd : v->back;
    Place   p;

    if (!v->doc || from->len == 0)
        return;
    push_place(to, v);
    p = g_array_index(from, Place, from->len - 1);
    g_array_set_size(from, from->len - 1);
    view_go_point(v, p.page, 0, p.y);
}

gboolean
view_can_history(DogView *v, int dir)
{
    return v->doc && (dir < 0 ? v->back : v->fwd)->len > 0;
}

void
view_scroll_pages(DogView *v, int delta)
{
    int page;

    if (!v->doc)
        return;
    page = page_at_y(v, (int)v->vadj->value + MARGIN + 1);
    /* si la página de arriba no empieza justo arriba, «anterior» va a su principio */
    if (delta < 0 && v->pos[page].y < v->vadj->value - 2 + MARGIN)
        delta++;
    page += delta * (v->dual ? 2 : 1);
    view_go_page(v, CLAMP(page, 0, v->doc->n_pages - 1));
}

void
view_scroll_screen(DogView *v, int delta)
{
    scroll_by(v, 0, delta * (area_h(v) - 40));
}

void
view_go_start(DogView *v)
{
    gtk_adjustment_set_value(v->vadj, 0);
}

void
view_go_end(DogView *v)
{
    gtk_adjustment_set_value(v->vadj, v->vadj->upper - v->vadj->page_size);
}

double
view_zoom(DogView *v)
{
    return v->zoom;
}

void
view_set_zoom(DogView *v, double zoom)
{
    zoom_at(v, zoom, area_w(v) / 2.0, area_h(v) / 2.0);
}

void
view_zoom_step(DogView *v, int dir)
{
    view_set_zoom(v, next_zoom(v->zoom, dir));
}

DogFit
view_fit(DogView *v)
{
    return v->fit;
}

void
view_set_fit(DogView *v, DogFit fit)
{
    v->fit = fit;
    if (v->doc && v->doc_h > 0) {
        int page = view_page(v);
        relayout_at(v, area_w(v) / 2.0, 0);
        if (fit == FIT_PAGE)   /* la página entera: desde su principio */
            view_go_page(v, page);
        schedule_update(v);
    } else
        notify(v);
}

gboolean
view_dual(DogView *v)
{
    return v->dual;
}

void
view_set_dual(DogView *v, gboolean dual)
{
    if (!!dual == v->dual)
        return;
    v->dual = !!dual;
    if (v->doc && v->doc_h > 0) {
        int    page;
        double y;
        view_get_point(v, &page, NULL, &y);
        apply_fit(v);
        layout(v);
        set_adjustments(v, 0, 0);
        view_go_point(v, page, 0, y);
        v->gen++;
        gtk_widget_queue_draw(v->area);
        schedule_update(v);
    }
    notify(v);
}

/* ---- selección y búsqueda -------------------------------------------- */

gboolean
view_has_selection(DogView *v)
{
    return v->doc && v->has_sel;
}

char *
view_selection_text(DogView *v)
{
    GString *out = g_string_new(NULL);
    int      pa, ia, pb, ib, p;

    if (!view_has_selection(v))
        return g_string_free(out, FALSE);
    sel_bounds(v, &pa, &ia, &pb, &ib);
    for (p = pa; p <= pb && p < v->doc->n_pages; p++) {
        PageText *t = text_get(v->tc, v->doc, p);
        char     *s = text_range(t, p == pa ? ia : 0, p == pb ? ib : t->n);
        if (out->len && out->str[out->len - 1] != '\n' && *s)
            g_string_append_c(out, '\n');
        g_string_append(out, s);
        g_free(s);
    }
    return g_string_free(out, FALSE);
}

void
view_select_all(DogView *v)
{
    if (!v->doc)
        return;
    v->sel_p0 = 0;
    v->sel_i0 = 0;
    v->sel_p1 = v->doc->n_pages - 1;
    v->sel_i1 = G_MAXINT / 2;   /* hasta el final de la última */
    v->has_sel = TRUE;
    gtk_widget_queue_draw(v->area);
    notify(v);
}

void
view_clear_selection(DogView *v)
{
    if (!v->has_sel)
        return;
    v->has_sel = FALSE;
    gtk_widget_queue_draw(v->area);
    notify(v);
}

void
view_set_find(DogView *v, GPtrArray *pages, int cur_page, int cur_idx)
{
    v->find = pages;
    v->find_page = cur_page;
    v->find_idx = cur_idx;
    gtk_widget_queue_draw(v->area);
}

/* Que se vea el rectángulo r (de lo encontrado): si no está a la vista, a
 * un tercio de la altura de la ventana */
void
view_show_rect(DogView *v, int page, const DogRect *r)
{
    double s = scale_of(v), x0, y0, x1, y1;

    if (!v->doc || page < 0 || page >= v->doc->n_pages || v->doc_h <= 0)
        return;
    x0 = v->pos[page].x + xoff(v) + r->x1 * s;
    x1 = v->pos[page].x + xoff(v) + r->x2 * s;
    y0 = v->pos[page].y + r->y1 * s;
    y1 = v->pos[page].y + r->y2 * s;
    if (y0 < v->vadj->value || y1 > v->vadj->value + area_h(v)) {
        remember(v);
        gtk_adjustment_set_value(v->vadj, CLAMP(y0 - area_h(v) / 3.0, 0, v->vadj->upper - v->vadj->page_size));
    }
    if (x0 < v->hadj->value || x1 > v->hadj->value + area_w(v))
        gtk_adjustment_set_value(v->hadj, CLAMP(x0 - area_w(v) / 3.0, 0, v->hadj->upper - v->hadj->page_size));
}

/* ---- formularios ----------------------------------------------------- */

void
view_set_form_cb(DogView *v, ViewFormFunc cb, gpointer data)
{
    v->form_cb = cb;
    v->form_data = data;
}

/* La página cambió (un campo completado): se vuelve a dibujar, mostrando
 * mientras tanto lo que había */
void
view_page_changed(DogView *v, int page)
{
    if (!v->doc || page < 0 || page >= v->doc->n_pages)
        return;
    v->cache[page].ver++;
    v->cache[page].stale = TRUE;
    schedule_update(v);
}

/* Para dejar de mostrar los campos (antes de un guardado y recarga) */
void
view_forget_fields(DogView *v)
{
    int i;

    if (!v->doc)
        return;
    for (i = 0; i < v->doc->n_pages; i++) {
        if (v->cache[i].fields)
            poppler_page_free_form_field_mapping(v->cache[i].fields);
        v->cache[i].fields = NULL;
        v->cache[i].fields_done = FALSE;
    }
}

/* ---- comentarios ----------------------------------------------------- */

void
view_set_tool(DogView *v, DogTool tool)
{
    v->tool = tool;
    v->boxing = FALSE;
    if (GTK_WIDGET_REALIZED(v->area)) {
        v->cur_cursor = tool != TOOL_NONE ? v->cross : NULL;
        v->over_link = tool != TOOL_NONE;
        gdk_window_set_cursor(v->area->window, v->cur_cursor);
    }
}

DogTool
view_tool(DogView *v)
{
    return v->tool;
}

void
view_set_annot_cb(DogView *v, ViewAnnotFunc cb, ViewAnnotOpenFunc open, gpointer data)
{
    v->annot_cb = cb;
    v->annot_open = open;
    v->annot_data = data;
}

/* se agregó, cambió o quitó un comentario de la página */
void
view_annots_changed(DogView *v, int page)
{
    PageCache *c;

    if (!v->doc || page < 0 || page >= v->doc->n_pages)
        return;
    c = &v->cache[page];
    if (c->annots)
        poppler_page_free_annot_mapping(c->annots);
    c->annots = NULL;
    c->annots_done = FALSE;
    view_page_changed(v, page);
}
