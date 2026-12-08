/* formats.c - los formatos que no son PDF: DjVu, cómics (CBZ, CBR, CB7,
 * CBT) y TIFF de varias páginas
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 *
 * Cada formato llena lo mismo que poppler en doc.c (cantidad de páginas y
 * su tamaño en puntos) y sabe dibujar una página en un cairo_t ya escalado
 * a puntos. Todo se llama con el lock del documento tomado, así que cada
 * biblioteca se usa desde un solo hilo a la vez.
 *
 *  - DjVu (djvulibre): se dibuja solo el pedazo que hace falta, a la
 *    resolución justa. Tiene texto (si el DjVu trae OCR: buscar,
 *    seleccionar y copiar) e índice.
 *  - Cómics (libarchive + gdk-pixbuf): un ZIP, RAR, 7z o tar con imágenes,
 *    ordenadas por nombre como lo haría una persona (2 antes que 10).
 *  - TIFF (libtiff): cada «directorio» es una página, como en los escaneos
 *    y los faxes.
 *
 * Las imágenes de cómics y TIFF se decodifican enteras y se guardan las
 * dos últimas, así la versión rápida y la buena no decodifican dos veces.
 */
#include <string.h>
#include <math.h>
#include <glib/gstdio.h>
#include <libdjvu/ddjvuapi.h>
#include <libdjvu/miniexp.h>
#include <archive.h>
#include <archive_entry.h>
#include <tiffio.h>
#include "dogreader.h"

/* puntos por píxel en las imágenes sin resolución (cómics): 96 ppp, como
 * la pantalla, así al 100 % se ven a su tamaño */
#define SCREEN_DPI 96.0
/* resolución para imprimir DjVu */
#define PRINT_DPI  300.0
/* tope para una imagen decodificada (256 Mpx: 1 GB) */
#define MAX_PIXELS (256 * 1024 * 1024)

typedef enum { FMT_DJVU = 1, FMT_COMIC, FMT_TIFF } FmtKind;

typedef struct {
    int              page;
    cairo_surface_t *img;
} Decoded;

typedef struct {
    FmtKind           kind;
    char             *path;
    /* DjVu */
    ddjvu_context_t  *ctx;
    ddjvu_document_t *djvu;
    int              *dpi;
    /* cómics: índice de cada página dentro del archivo, en el orden del archivo */
    int              *entry;
    /* TIFF */
    TIFF             *tiff;
    Decoded           cache[2];
} Fmt;

/* ---- utilidades ------------------------------------------------------- */

/* el «tamaño» de un cairo_t en píxeles por unidad */
static double
device_scale(cairo_t *cr)
{
    double x = 1, y = 0;
    cairo_user_to_device_distance(cr, &x, &y);
    return hypot(x, y);
}

static void
alloc_pages(DogDoc *d, int n)
{
    d->n_pages = n;
    d->pw = g_new(double, MAX(n, 1));
    d->ph = g_new(double, MAX(n, 1));
    d->labels = g_new0(char *, MAX(n, 1) + 1);
}

/* GdkPixbuf → superficie de cairo (RGB24 o ARGB32 premultiplicado) */
static cairo_surface_t *
pixbuf_to_surface(GdkPixbuf *pb)
{
    int              w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
    int              nch = gdk_pixbuf_get_n_channels(pb), sstride = gdk_pixbuf_get_rowstride(pb);
    gboolean         alpha = gdk_pixbuf_get_has_alpha(pb);
    const guchar    *src = gdk_pixbuf_get_pixels(pb);
    cairo_surface_t *s = cairo_image_surface_create(alpha ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, w, h);
    guchar          *dst;
    int              dstride, x, y;

    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(s);
        return NULL;
    }
    cairo_surface_flush(s);
    dst = cairo_image_surface_get_data(s);
    dstride = cairo_image_surface_get_stride(s);
    for (y = 0; y < h; y++) {
        const guchar *p = src + y * sstride;
        guint32      *q = (guint32 *)(dst + y * dstride);
        for (x = 0; x < w; x++, p += nch) {
            guint a = alpha ? p[3] : 255;
            guint r = p[0] * a / 255, g = p[1] * a / 255, b = p[2] * a / 255;
            q[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    cairo_surface_mark_dirty(s);
    return s;
}

/* Dibuja una imagen decodificada ocupando toda la página */
static void
paint_image(DogDoc *d, int page, cairo_t *cr, cairo_surface_t *img)
{
    int iw = cairo_image_surface_get_width(img), ih = cairo_image_surface_get_height(img);

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, d->pw[page], d->ph[page]);
    cairo_clip(cr);
    cairo_scale(cr, d->pw[page] / iw, d->ph[page] / ih);
    cairo_set_source_surface(cr, img, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr),
                             device_scale(cr) < 1 ? CAIRO_FILTER_GOOD : CAIRO_FILTER_BILINEAR);
    cairo_paint(cr);
    cairo_restore(cr);
}

static void
cache_clear(Fmt *f)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (f->cache[i].img)
            cairo_surface_destroy(f->cache[i].img);
        f->cache[i].img = NULL;
    }
}

/* ---- DjVu ------------------------------------------------------------- */

static void
djvu_pump(ddjvu_context_t *ctx, gboolean wait)
{
    if (wait)
        ddjvu_message_wait(ctx);
    while (ddjvu_message_peek(ctx))
        ddjvu_message_pop(ctx);
}

static gboolean
djvu_open(DogDoc *d, Fmt *f, GError **err)
{
    int i, n;

    f->ctx = ddjvu_context_create(DOG_APP);
    if (!f->ctx)
        return FALSE;
    ddjvu_cache_set_size(f->ctx, 16 * 1024 * 1024);
    f->djvu = ddjvu_document_create_by_filename(f->ctx, f->path, TRUE);
    if (!f->djvu) {
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("Could not open the DjVu document"));
        return FALSE;
    }
    while (!ddjvu_document_decoding_done(f->djvu))
        djvu_pump(f->ctx, TRUE);
    if (ddjvu_document_decoding_error(f->djvu)) {
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("The DjVu document is damaged"));
        return FALSE;
    }
    n = ddjvu_document_get_pagenum(f->djvu);
    alloc_pages(d, n);
    f->dpi = g_new(int, MAX(n, 1));
    for (i = 0; i < n; i++) {
        ddjvu_pageinfo_t info;
        ddjvu_status_t   r;
        while ((r = ddjvu_document_get_pageinfo(f->djvu, i, &info)) < DDJVU_JOB_OK)
            djvu_pump(f->ctx, TRUE);
        if (r == DDJVU_JOB_OK && info.width > 0 && info.height > 0) {
            int dpi = info.dpi > 0 ? info.dpi : 300;
            gboolean turned = info.rotation == 1 || info.rotation == 3;
            f->dpi[i] = dpi;
            d->pw[i] = (turned ? info.height : info.width) * 72.0 / dpi;
            d->ph[i] = (turned ? info.width : info.height) * 72.0 / dpi;
        } else {
            f->dpi[i] = 300;
            d->pw[i] = 612;
            d->ph[i] = 792;
        }
    }
    d->format = g_strdup("DjVu");
    return TRUE;
}

static void
djvu_render(DogDoc *d, Fmt *f, int page, cairo_t *cr, gboolean printing)
{
    static unsigned int masks[4] = { 0xff0000, 0xff00, 0xff, 0xff000000 };
    ddjvu_page_t       *pg;
    ddjvu_format_t     *fmt;
    ddjvu_rect_t        prect, rrect;
    cairo_surface_t    *img;
    double              ds = device_scale(cr), x1, y1, x2, y2;
    int                 rx, ry, rx2, ry2;
    gboolean            grey;

    if (printing)
        ds = MAX(ds, PRINT_DPI / 72);
    cairo_clip_extents(cr, &x1, &y1, &x2, &y2);
    rx = floor(MAX(0, x1) * ds);
    ry = floor(MAX(0, y1) * ds);
    rx2 = ceil(MIN(d->pw[page], x2) * ds);
    ry2 = ceil(MIN(d->ph[page], y2) * ds);
    if (rx2 <= rx || ry2 <= ry || (gint64)(rx2 - rx) * (ry2 - ry) > MAX_PIXELS / 4)
        return;
    pg = ddjvu_page_create_by_pageno(f->djvu, page);
    if (!pg)
        return;
    while (!ddjvu_page_decoding_done(pg))
        djvu_pump(f->ctx, TRUE);
    if (ddjvu_page_decoding_error(pg)) {
        ddjvu_page_release(pg);
        return;
    }
    prect.x = prect.y = 0;
    prect.w = lround(d->pw[page] * ds);
    prect.h = lround(d->ph[page] * ds);
    rrect.x = rx;
    rrect.y = ry;
    rrect.w = MIN(rx2, (int)prect.w) - rx;
    rrect.h = MIN(ry2, (int)prect.h) - ry;
    if ((int)rrect.w <= 0 || (int)rrect.h <= 0) {
        ddjvu_page_release(pg);
        return;
    }
    /* al imprimir una página en blanco y negro (un escaneo común), en grises:
     * lo que va a la impresora pesa un tercio */
    grey = printing && ddjvu_page_get_type(pg) == DDJVU_PAGETYPE_BITONAL;
    img = cairo_image_surface_create(grey ? CAIRO_FORMAT_A8 : CAIRO_FORMAT_RGB24, rrect.w, rrect.h);
    fmt = grey ? ddjvu_format_create(DDJVU_FORMAT_GREY8, 0, NULL)
               : ddjvu_format_create(DDJVU_FORMAT_RGBMASK32, 4, masks);
    ddjvu_format_set_row_order(fmt, 1);     /* de arriba hacia abajo */
    ddjvu_format_set_y_direction(fmt, 1);   /* y hacia abajo, como cairo */
    cairo_surface_flush(img);
    if (cairo_surface_status(img) == CAIRO_STATUS_SUCCESS &&
        ddjvu_page_render(pg, DDJVU_RENDER_COLOR, &prect, &rrect, fmt,
                          cairo_image_surface_get_stride(img), (char *)cairo_image_surface_get_data(img))) {
        cairo_save(cr);
        cairo_scale(cr, 1 / ds, 1 / ds);
        if (grey) {   /* gris → tinta: lo oscuro, opaco, como máscara negra */
            guchar *px = cairo_image_surface_get_data(img);
            int     y, x, st = cairo_image_surface_get_stride(img);
            for (y = 0; y < (int)rrect.h; y++)
                for (x = 0; x < (int)rrect.w; x++)
                    px[y * st + x] = 255 - px[y * st + x];
            cairo_surface_mark_dirty(img);
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_mask_surface(cr, img, rx, ry);
        } else {
            cairo_surface_mark_dirty(img);
            cairo_set_source_surface(cr, img, rx, ry);
            cairo_paint(cr);
        }
        cairo_restore(cr);
    }
    cairo_surface_destroy(img);
    ddjvu_format_release(fmt);
    ddjvu_page_release(pg);
}

/* El texto del OCR: (page x0 y0 x1 y1 (line … (word x0 y0 x1 y1 "texto")))
 * en píxeles desde abajo a la izquierda. */
typedef struct {
    GString *text;
    GArray  *rects;
    double   k, h;   /* puntos por píxel, alto de la página en píxeles */
    DogRect  last;
    gboolean any;
} DjText;

static void
dj_add_char(DjText *t, gunichar c, DogRect r)
{
    g_string_append_unichar(t->text, c);
    g_array_append_val(t->rects, r);
}

static void
dj_sep(DjText *t, gunichar c)
{
    DogRect r = { t->last.x2, t->last.y1, t->last.x2, t->last.y2 };
    if (!t->any || (t->text->len && (t->text->str[t->text->len - 1] == '\n' ||
                                      (c == ' ' && t->text->str[t->text->len - 1] == ' '))))
        return;
    if (c == '\n' && t->text->str[t->text->len - 1] == ' ') {   /* «palabra \n» → «palabra\n» */
        t->text->str[t->text->len - 1] = '\n';
        return;
    }
    dj_add_char(t, c, r);
}

static void
dj_walk(DjText *t, miniexp_t e)
{
    miniexp_t   rest;
    const char *kind;
    int         c[4], i;

    if (!miniexp_consp(e) || !miniexp_symbolp(miniexp_car(e)))
        return;
    kind = miniexp_to_name(miniexp_car(e));
    rest = miniexp_cdr(e);
    for (i = 0; i < 4; i++) {
        if (!miniexp_numberp(miniexp_car(rest)))
            return;
        c[i] = miniexp_to_int(miniexp_car(rest));
        rest = miniexp_cdr(rest);
    }
    if (miniexp_stringp(miniexp_car(rest))) {
        const char *s = miniexp_to_str(miniexp_car(rest));
        int         n = g_utf8_strlen(s, -1), k = 0;
        DogRect     box = { c[0] * t->k, (t->h - c[3]) * t->k, c[2] * t->k, (t->h - c[1]) * t->k };
        if (!g_utf8_validate(s, -1, NULL) || n == 0)
            return;
        if (t->any && t->text->len && t->text->str[t->text->len - 1] != '\n' &&
            t->text->str[t->text->len - 1] != ' ')
            dj_sep(t, ' ');
        for (; *s; s = g_utf8_next_char(s), k++) {
            DogRect r = box;
            r.x1 = box.x1 + (box.x2 - box.x1) * k / n;
            r.x2 = box.x1 + (box.x2 - box.x1) * (k + 1) / n;
            dj_add_char(t, g_utf8_get_char(s), r);
        }
        t->last = box;
        t->any = TRUE;
        return;
    }
    for (; miniexp_consp(rest); rest = miniexp_cdr(rest))
        dj_walk(t, miniexp_car(rest));
    if (strcmp(kind, "line") == 0 || strcmp(kind, "para") == 0 || strcmp(kind, "region") == 0 ||
        strcmp(kind, "column") == 0)
        dj_sep(t, '\n');
}

static gboolean
djvu_text(DogDoc *d, Fmt *f, int page, char **text, DogRect **rects, int *n)
{
    miniexp_t r;
    DjText    t;

    while ((r = ddjvu_document_get_pagetext(f->djvu, page, "word")) == miniexp_dummy)
        djvu_pump(f->ctx, TRUE);
    t.text = g_string_new(NULL);
    t.rects = g_array_new(FALSE, FALSE, sizeof(DogRect));
    t.k = 72.0 / f->dpi[page];
    t.h = d->ph[page] / t.k;
    t.any = FALSE;
    if (r != miniexp_nil)
        dj_walk(&t, r);
    ddjvu_miniexp_release(f->djvu, r);
    while (t.text->len && t.text->str[t.text->len - 1] == '\n') {   /* sin el último salto */
        g_string_truncate(t.text, t.text->len - 1);
        g_array_set_size(t.rects, t.rects->len - 1);
    }
    *n = t.rects->len;
    *rects = (DogRect *)g_array_free(t.rects, FALSE);
    *text = g_string_free(t.text, FALSE);
    return TRUE;
}

/* «#12» o «#nombre-del-archivo» → página (desde 0) */
static int
djvu_link_page(Fmt *f, const char *url)
{
    int i, n;

    if (!url || url[0] != '#')
        return -1;
    url++;
    if (*url && strspn(url, "0123456789") == strlen(url))
        return atoi(url) - 1;
    n = ddjvu_document_get_filenum(f->djvu);
    for (i = 0; i < n; i++) {
        ddjvu_fileinfo_t fi;
        if (ddjvu_document_get_fileinfo(f->djvu, i, &fi) == DDJVU_JOB_OK && fi.type == 'P' &&
            ((fi.id && strcmp(fi.id, url) == 0) || (fi.name && strcmp(fi.name, url) == 0) ||
             (fi.title && strcmp(fi.title, url) == 0)))
            return fi.pageno;
    }
    return -1;
}

static void
djvu_outline_walk(Fmt *f, miniexp_t list, gpointer parent, FmtOutlineAdd add, gpointer data)
{
    for (; miniexp_consp(list); list = miniexp_cdr(list)) {
        miniexp_t   it = miniexp_car(list);
        const char *title, *url;
        gpointer    row;

        if (!miniexp_consp(it) || !miniexp_stringp(miniexp_car(it)))
            continue;
        title = miniexp_to_str(miniexp_car(it));
        url = miniexp_stringp(miniexp_cadr(it)) ? miniexp_to_str(miniexp_cadr(it)) : NULL;
        row = add(parent, g_utf8_validate(title, -1, NULL) ? title : "?", djvu_link_page(f, url), data);
        djvu_outline_walk(f, miniexp_cddr(it), row, add, data);
    }
}

/* ---- cómics ----------------------------------------------------------- */

typedef struct {
    char *name, *key;
    int   index;          /* lugar en el archivo */
    int   w, h;
} Entry;

static gboolean
is_image_name(const char *name)
{
    static const char *ext[] = { ".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", ".tif", ".tiff",
                                 ".jxl", ".avif", NULL };
    const char *base = strrchr(name, '/');
    char       *low;
    gboolean    ok = FALSE;
    int         i;

    base = base ? base + 1 : name;
    if (base[0] == '.' || strstr(name, "__MACOSX/"))
        return FALSE;
    low = g_ascii_strdown(base, -1);
    for (i = 0; ext[i] && !ok; i++)
        ok = g_str_has_suffix(low, ext[i]);
    g_free(low);
    return ok;
}

static struct archive *
comic_open_archive(const char *path)
{
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a);
    archive_read_support_format_tar(a);
    if (archive_read_open_filename(a, path, 64 * 1024) != ARCHIVE_OK) {
        archive_read_free(a);
        return NULL;
    }
    return a;
}

static void
size_prepared(GdkPixbufLoader *l, int w, int h, int *size)
{
    size[0] = w;
    size[1] = h;
}

/* Lee del archivo solo hasta saber el tamaño de la imagen */
static void
entry_size(struct archive *a, Entry *e)
{
    GdkPixbufLoader *l = gdk_pixbuf_loader_new();
    int              size[2] = { 0, 0 };
    guchar           buf[16384];
    la_ssize_t       got;
    gint64           total = 0;

    g_signal_connect(l, "size-prepared", G_CALLBACK(size_prepared), size);
    while (!size[0] && total < 8 * 1024 * 1024 && (got = archive_read_data(a, buf, sizeof buf)) > 0) {
        total += got;
        if (!gdk_pixbuf_loader_write(l, buf, got, NULL))
            break;
    }
    gdk_pixbuf_loader_close(l, NULL);
    g_object_unref(l);
    e->w = size[0];
    e->h = size[1];
}

static gint
by_key(gconstpointer a, gconstpointer b)
{
    const Entry *x = a, *y = b;
    return strcmp(x->key, y->key);
}

static gboolean
comic_open(DogDoc *d, Fmt *f, GError **err)
{
    struct archive       *a = comic_open_archive(f->path);
    struct archive_entry *ent;
    GArray               *list;
    int                   index = 0, r;
    guint                 i;
    const char           *kind = "CBZ";

    if (!a) {
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("Could not open the comic book"));
        return FALSE;
    }
    list = g_array_new(FALSE, FALSE, sizeof(Entry));
    while ((r = archive_read_next_header(a, &ent)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
        const char *name = archive_entry_pathname_utf8(ent);
        if (!name)
            name = archive_entry_pathname(ent);
        switch (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) {
        case ARCHIVE_FORMAT_RAR: case ARCHIVE_FORMAT_RAR_V5: kind = "CBR"; break;
        case ARCHIVE_FORMAT_7ZIP: kind = "CB7"; break;
        case ARCHIVE_FORMAT_TAR: kind = "CBT"; break;
        default: break;
        }
        if (name && archive_entry_filetype(ent) == AE_IFREG && is_image_name(name)) {
            Entry e = { NULL, NULL, index, 0, 0 };
            entry_size(a, &e);
            if (e.w > 0 && e.h > 0) {
                char *valid = g_utf8_make_valid(name, -1);
                e.name = valid;
                e.key = g_utf8_collate_key_for_filename(valid, -1);
                g_array_append_val(list, e);
            }
        }
        index++;
    }
    archive_read_free(a);
    if (list->len == 0) {
        g_array_free(list, TRUE);
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("There are no pictures in the comic book"));
        return FALSE;
    }
    g_array_sort(list, by_key);
    alloc_pages(d, list->len);
    f->entry = g_new(int, list->len);
    for (i = 0; i < list->len; i++) {
        Entry *e = &g_array_index(list, Entry, i);
        f->entry[i] = e->index;
        d->pw[i] = e->w * 72.0 / SCREEN_DPI;
        d->ph[i] = e->h * 72.0 / SCREEN_DPI;
        g_free(e->name);
        g_free(e->key);
    }
    g_array_free(list, TRUE);
    d->format = g_strdup(kind);
    d->pixels = TRUE;
    return TRUE;
}

static cairo_surface_t *
comic_load(DogDoc *d, Fmt *f, int page)
{
    struct archive       *a = comic_open_archive(f->path);
    struct archive_entry *ent;
    cairo_surface_t      *s = NULL;
    int                   index = 0, r;

    if (!a)
        return NULL;
    while ((r = archive_read_next_header(a, &ent)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
        if (index++ == f->entry[page]) {
            GdkPixbufLoader *l = gdk_pixbuf_loader_new();
            guchar           buf[65536];
            la_ssize_t       got;
            GdkPixbuf       *pb;
            gboolean         ok = TRUE;
            while (ok && (got = archive_read_data(a, buf, sizeof buf)) > 0)
                ok = gdk_pixbuf_loader_write(l, buf, got, NULL);
            gdk_pixbuf_loader_close(l, NULL);
            pb = gdk_pixbuf_loader_get_pixbuf(l);
            if (pb && (gint64)gdk_pixbuf_get_width(pb) * gdk_pixbuf_get_height(pb) <= MAX_PIXELS) {
                GdkPixbuf *o = gdk_pixbuf_apply_embedded_orientation(pb);
                s = pixbuf_to_surface(o ? o : pb);
                if (o)
                    g_object_unref(o);
            }
            g_object_unref(l);
            break;
        }
    }
    archive_read_free(a);
    return s;
}

/* ---- TIFF ------------------------------------------------------------- */

static gboolean
tiff_open(DogDoc *d, Fmt *f, GError **err)
{
    int i, n;

    TIFFSetWarningHandler(NULL);
    TIFFSetErrorHandler(NULL);
    f->tiff = TIFFOpen(f->path, "r");
    if (!f->tiff) {
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("Could not open the TIFF picture"));
        return FALSE;
    }
    n = TIFFNumberOfDirectories(f->tiff);
    alloc_pages(d, n);
    for (i = 0; i < n; i++) {
        guint32 w = 0, h = 0;
        float   xr = 0, yr = 0;
        guint16 unit = RESUNIT_INCH;
        TIFFSetDirectory(f->tiff, i);
        TIFFGetField(f->tiff, TIFFTAG_IMAGEWIDTH, &w);
        TIFFGetField(f->tiff, TIFFTAG_IMAGELENGTH, &h);
        TIFFGetFieldDefaulted(f->tiff, TIFFTAG_RESOLUTIONUNIT, &unit);
        if (!TIFFGetField(f->tiff, TIFFTAG_XRESOLUTION, &xr) || xr <= 0)
            xr = 0;
        if (!TIFFGetField(f->tiff, TIFFTAG_YRESOLUTION, &yr) || yr <= 0)
            yr = xr;
        if (unit == RESUNIT_CENTIMETER) {
            xr *= 2.54;
            yr *= 2.54;
        } else if (unit == RESUNIT_NONE)
            xr = yr = 0;
        if (xr < 10) {   /* sin resolución, o una que no tiene sentido */
            xr = yr = SCREEN_DPI;
            d->pixels = TRUE;
        }
        d->pw[i] = MAX(w, 1) * 72.0 / xr;
        d->ph[i] = MAX(h, 1) * 72.0 / yr;
    }
    d->format = g_strdup("TIFF");
    return TRUE;
}

static cairo_surface_t *
tiff_load(DogDoc *d, Fmt *f, int page)
{
    guint32          w = 0, h = 0, *p;
    cairo_surface_t *s;
    gint64           i, n;

    if (!TIFFSetDirectory(f->tiff, page))
        return NULL;
    TIFFGetField(f->tiff, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(f->tiff, TIFFTAG_IMAGELENGTH, &h);
    if (!w || !h || (gint64)w * h > MAX_PIXELS)
        return NULL;
    s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS || cairo_image_surface_get_stride(s) != (int)w * 4) {
        cairo_surface_destroy(s);
        return NULL;
    }
    cairo_surface_flush(s);
    p = (guint32 *)cairo_image_surface_get_data(s);
    if (!TIFFReadRGBAImageOriented(f->tiff, w, h, p, ORIENTATION_TOPLEFT, 0)) {
        cairo_surface_destroy(s);
        return NULL;
    }
    /* libtiff deja A B G R (R en el byte bajo); cairo quiere 0xffRRGGBB.
     * Las partes transparentes, sobre blanco. */
    for (i = 0, n = (gint64)w * h; i < n; i++) {
        guint32 v = p[i], a = TIFFGetA(v);
        guint32 r = TIFFGetR(v) + 255 - a, g = TIFFGetG(v) + 255 - a, b = TIFFGetB(v) + 255 - a;
        p[i] = 0xff000000u | (MIN(r, 255) << 16) | (MIN(g, 255) << 8) | MIN(b, 255);
    }
    cairo_surface_mark_dirty(s);
    return s;
}

/* ---- lo común --------------------------------------------------------- */

static cairo_surface_t *
decoded(DogDoc *d, Fmt *f, int page)
{
    cairo_surface_t *s;

    if (f->cache[0].img && f->cache[0].page == page)
        return f->cache[0].img;
    if (f->cache[1].img && f->cache[1].page == page) {
        Decoded t = f->cache[0];
        f->cache[0] = f->cache[1];
        f->cache[1] = t;
        return f->cache[0].img;
    }
    s = f->kind == FMT_COMIC ? comic_load(d, f, page) : tiff_load(d, f, page);
    if (!s)
        return NULL;
    if (f->cache[1].img)
        cairo_surface_destroy(f->cache[1].img);
    f->cache[1] = f->cache[0];
    f->cache[0].page = page;
    f->cache[0].img = s;
    return s;
}

/* Qué formato es, por los primeros bytes (no por la extensión) */
static FmtKind
sniff(const char *path)
{
    guchar b[16] = { 0 };
    FILE  *fp = g_fopen(path, "rb");
    size_t n;

    if (!fp)
        return 0;
    n = fread(b, 1, sizeof b, fp);
    fclose(fp);
    if (n < 8)
        return 0;
    if (memcmp(b, "AT&TFORM", 8) == 0)
        return FMT_DJVU;
    if (memcmp(b, "II*\0", 4) == 0 || memcmp(b, "MM\0*", 4) == 0 ||
        memcmp(b, "II+\0", 4) == 0 || memcmp(b, "MM\0+", 4) == 0)
        return FMT_TIFF;
    if (memcmp(b, "PK\3\4", 4) == 0 || memcmp(b, "Rar!\x1a\x07", 6) == 0 ||
        memcmp(b, "7z\xbc\xaf\x27\x1c", 6) == 0)
        return FMT_COMIC;
    if (n >= 16) {   /* tar: «ustar» en el byte 257 */
        guchar t[6] = { 0 };
        fp = g_fopen(path, "rb");
        if (fp) {
            if (fseek(fp, 257, SEEK_SET) == 0 && fread(t, 1, 5, fp) == 5 && memcmp(t, "ustar", 5) == 0)
                n = 0;
            fclose(fp);
            if (n == 0)
                return FMT_COMIC;
        }
    }
    return 0;
}

gboolean
fmt_detect(const char *path)
{
    return sniff(path) != 0;
}

gboolean
fmt_open(DogDoc *d, GError **err)
{
    Fmt     *f = g_new0(Fmt, 1);
    gboolean ok = FALSE;

    f->kind = sniff(d->path);
    f->path = g_strdup(d->path);
    f->cache[0].page = f->cache[1].page = -1;
    d->fmt = f;
    switch (f->kind) {
    case FMT_DJVU:  ok = djvu_open(d, f, err); break;
    case FMT_COMIC: ok = comic_open(d, f, err); break;
    case FMT_TIFF:  ok = tiff_open(d, f, err); break;
    default:
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("Unknown file format"));
    }
    if (ok && d->n_pages <= 0) {
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("The document has no pages"));
        ok = FALSE;
    }
    return ok;
}

void
fmt_close(DogDoc *d)
{
    Fmt *f = d->fmt;

    if (!f)
        return;
    cache_clear(f);
    if (f->djvu)
        ddjvu_document_release(f->djvu);
    if (f->ctx)
        ddjvu_context_release(f->ctx);
    if (f->tiff)
        TIFFClose(f->tiff);
    g_free(f->dpi);
    g_free(f->entry);
    g_free(f->path);
    g_free(f);
    d->fmt = NULL;
}

void
fmt_render(DogDoc *d, int page, cairo_t *cr, gboolean printing)
{
    Fmt             *f = d->fmt;
    cairo_surface_t *img;

    if (!f || page < 0 || page >= d->n_pages)
        return;
    if (f->kind == FMT_DJVU) {
        djvu_render(d, f, page, cr, printing);
        return;
    }
    img = decoded(d, f, page);
    if (img)
        paint_image(d, page, cr, img);
}

gboolean
fmt_has_text(DogDoc *d)
{
    Fmt *f = d->fmt;
    return f && f->kind == FMT_DJVU;
}

gboolean
fmt_page_text(DogDoc *d, int page, char **text, DogRect **rects, int *n)
{
    Fmt *f = d->fmt;

    *text = NULL;
    *rects = NULL;
    *n = 0;
    if (!f || f->kind != FMT_DJVU || page < 0 || page >= d->n_pages)
        return FALSE;
    return djvu_text(d, f, page, text, rects, n);
}

void
fmt_outline(DogDoc *d, FmtOutlineAdd add, gpointer data)
{
    Fmt      *f = d->fmt;
    miniexp_t o;

    if (!f || f->kind != FMT_DJVU)
        return;
    while ((o = ddjvu_document_get_outline(f->djvu)) == miniexp_dummy)
        djvu_pump(f->ctx, TRUE);
    if (miniexp_consp(o) && miniexp_car(o) == miniexp_symbol("bookmarks"))
        djvu_outline_walk(f, miniexp_cdr(o), NULL, add, data);
    ddjvu_miniexp_release(f->djvu, o);
}
