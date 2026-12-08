/* render.c - las páginas se dibujan en un hilo aparte
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Un solo hilo para todo el programa (en una máquina vieja, dos hilos
 * dibujando a la vez no terminan antes). Las vistas piden partes de
 * páginas con una prioridad; cada vez que la vista se mueve, sube su
 * «generación» y lo que había pedido antes y todavía no empezó se descarta,
 * así nunca se dibujan páginas que ya pasaron. El resultado vuelve al hilo
 * principal con g_idle_add y va a la vista solo si sigue viva.
 */
#include <string.h>
#include "dogreader.h"

typedef struct {
    RenderJob job;
    DogDoc   *doc;
    int       prio;
    guint     seq;
} Pending;

typedef struct {
    RenderDone done;
    gpointer   data;
} Owner;

static GMutex      qlock;
static GCond       qcond;
static GList      *queue;      /* Pending*, ordenada por prioridad */
static Pending    *running;    /* el que se está dibujando (para no repetirlo) */
static GHashTable *owners;     /* id -> Owner*, solo en el hilo principal */
static guint       next_owner = 1, next_seq;
static gsize       bytes;      /* memoria de lo dibujado que todavía no se liberó */

void
render_job_free(RenderJob *job)
{
    if (!job)
        return;
    if (job->surface) {
        g_atomic_pointer_add(&bytes, -(gssize)(cairo_image_surface_get_stride(job->surface) *
                                               cairo_image_surface_get_height(job->surface)));
        cairo_surface_destroy(job->surface);
    }
    g_free(job);
}

gsize
render_bytes(void)
{
    return (gsize)g_atomic_pointer_get(&bytes);
}

static gboolean
deliver(gpointer data)
{
    RenderJob *job = data;
    Owner     *o = g_hash_table_lookup(owners, GUINT_TO_POINTER(job->owner));

    if (o && job->surface)
        o->done(job, o->data);   /* la vista se queda con job o lo libera */
    else
        render_job_free(job);
    return FALSE;
}

static gint
by_prio(gconstpointer a, gconstpointer b)
{
    const Pending *x = a, *y = b;
    if (x->prio != y->prio)
        return x->prio - y->prio;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static cairo_surface_t *
draw(Pending *p)
{
    cairo_surface_t *s;
    cairo_t         *cr;
    PopplerPage     *page;
    GdkRectangle    *r = &p->job.rect;

    if (r->width <= 0 || r->height <= 0)
        return NULL;
    s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, r->width, r->height);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(s);
        return NULL;
    }
    cr = cairo_create(s);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_translate(cr, -r->x, -r->y);
    cairo_scale(cr, p->job.scale, p->job.scale);
    doc_lock(p->doc);
    page = doc_page(p->doc, p->job.page);
    if (page)
        poppler_page_render(page, cr);
    doc_unlock(p->doc);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    g_atomic_pointer_add(&bytes, cairo_image_surface_get_stride(s) * r->height);
    return s;
}

static gpointer
worker(gpointer unused)
{
    for (;;) {
        Pending   *p;
        RenderJob *job;

        g_mutex_lock(&qlock);
        while (!queue)
            g_cond_wait(&qcond, &qlock);
        p = queue->data;
        queue = g_list_delete_link(queue, queue);
        running = p;
        g_mutex_unlock(&qlock);

        job = g_new(RenderJob, 1);
        *job = p->job;
        job->surface = draw(p);

        g_mutex_lock(&qlock);
        running = NULL;
        g_mutex_unlock(&qlock);
        doc_unref(p->doc);
        g_free(p);
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE - 10, deliver, job, NULL);
    }
    return NULL;
}

void
render_init(void)
{
    if (owners)
        return;
    owners = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
    g_thread_unref(g_thread_new("render", worker, NULL));
}

guint
render_owner_new(RenderDone done, gpointer data)
{
    Owner *o = g_new(Owner, 1);
    guint  id = next_owner++;

    o->done = done;
    o->data = data;
    g_hash_table_insert(owners, GUINT_TO_POINTER(id), o);
    return id;
}

void
render_owner_free(guint owner)
{
    render_drop_old(owner, G_MAXUINT);
    g_hash_table_remove(owners, GUINT_TO_POINTER(owner));
}

static gboolean
same(const RenderJob *a, guint owner, int page, double scale, const GdkRectangle *r, gboolean low,
     guint stamp)
{
    return a->stamp == stamp && a->owner == owner && a->page == page && a->scale == scale && a->low == low &&
           a->rect.x == r->x && a->rect.y == r->y && a->rect.width == r->width &&
           a->rect.height == r->height;
}

void
render_request(guint owner, DogDoc *doc, guint gen, int page, double scale,
               const GdkRectangle *rect, gboolean low, int prio, guint stamp)
{
    GList   *l;
    Pending *p;

    g_mutex_lock(&qlock);
    if (running && same(&running->job, owner, page, scale, rect, low, stamp)) {
        g_mutex_unlock(&qlock);
        return;
    }
    for (l = queue; l; l = l->next) {
        p = l->data;
        if (same(&p->job, owner, page, scale, rect, low, stamp)) {
            p->job.gen = gen;    /* sigue haciendo falta */
            p->prio = prio;
            queue = g_list_sort(queue, by_prio);
            g_mutex_unlock(&qlock);
            return;
        }
    }
    p = g_new0(Pending, 1);
    p->job.owner = owner;
    p->job.gen = gen;
    p->job.page = page;
    p->job.scale = scale;
    p->job.rect = *rect;
    p->job.low = low;
    p->job.stamp = stamp;
    p->doc = doc_ref(doc);
    p->prio = prio;
    p->seq = next_seq++;
    queue = g_list_insert_sorted(queue, p, by_prio);
    g_cond_signal(&qcond);
    g_mutex_unlock(&qlock);
}

void
render_drop_old(guint owner, guint gen)
{
    GList *l, *next;

    g_mutex_lock(&qlock);
    for (l = queue; l; l = next) {
        Pending *p = l->data;
        next = l->next;
        if (p->job.owner == owner && p->job.gen < gen) {
            doc_unref(p->doc);
            g_free(p);
            queue = g_list_delete_link(queue, l);
        }
    }
    g_mutex_unlock(&qlock);
}
