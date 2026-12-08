/* icons.c - íconos propios para lo que GTK2 no trae de stock (ajustar al
 * ancho, a la página, doble página…). Se dibujan con cairo en cada tamaño
 * que pide el tema, así salen nítidos en el menú (16 px) y en la barra
 * (24 px), como en LynxView.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <math.h>
#include "dogreader.h"
#include "icons.h"

typedef void (*DrawFn)(cairo_t *cr);

#define INK   0x3A3D52
#define RED   0xC8283A
#define BLUE  0x3465A4

static void
rgb(cairo_t *cr, guint32 c)
{
    cairo_set_source_rgb(cr, ((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0,
                         (c & 255) / 255.0);
}

/* una hoja blanca con contorno, en coordenadas de 24x24 */
static void
sheet(cairo_t *cr, double x, double y, double w, double h)
{
    cairo_pattern_t *g = cairo_pattern_create_linear(x, y, x + w, y + h);

    cairo_pattern_add_color_stop_rgb(g, 0, 1, 1, 1);
    cairo_pattern_add_color_stop_rgb(g, 1, .85, .87, .9);
    cairo_rectangle(cr, x + .5, y + .5, w - 1, h - 1);
    cairo_set_source(cr, g);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(g);
    rgb(cr, INK);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

static void
lines(cairo_t *cr, double x, double y, double w, int n)
{
    int i;

    rgb(cr, 0x8A8F96);
    cairo_set_line_width(cr, 1);
    for (i = 0; i < n; i++) {
        cairo_move_to(cr, x, y + i * 2.5 + .5);
        cairo_line_to(cr, x + w - (i % 3 == 2 ? 3 : 0), y + i * 2.5 + .5);
    }
    cairo_stroke(cr);
}

/* flecha de doble punta horizontal o vertical */
static void
arrow2(cairo_t *cr, double x1, double y1, double x2, double y2)
{
    double a = atan2(y2 - y1, x2 - x1), hl = 3.2;
    int    k;

    rgb(cr, BLUE);
    cairo_set_line_width(cr, 1.8);
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
    for (k = 0; k < 2; k++) {
        double px = k ? x2 : x1, py = k ? y2 : y1, b = k ? a : a + G_PI;
        cairo_move_to(cr, px + cos(b) * 1.2, py + sin(b) * 1.2);
        cairo_line_to(cr, px - cos(b - .6) * hl, py - sin(b - .6) * hl);
        cairo_line_to(cr, px - cos(b + .6) * hl, py - sin(b + .6) * hl);
        cairo_close_path(cr);
        cairo_fill(cr);
    }
}

static void
draw_fit_width(cairo_t *cr)
{
    sheet(cr, 2, 3, 20, 18);
    lines(cr, 5, 6.5, 14, 2);
    arrow2(cr, 3.6, 13.5, 20.4, 13.5);
}

static void
draw_fit_page(cairo_t *cr)
{
    sheet(cr, 5, 1, 14, 22);
    lines(cr, 7.5, 4.5, 9, 2);
    arrow2(cr, 12, 9, 12, 21.4);
}

static void
draw_dual(cairo_t *cr)
{
    sheet(cr, 1, 4, 11, 16);
    sheet(cr, 12, 4, 11, 16);
    lines(cr, 3, 7.5, 7, 5);
    lines(cr, 14, 7.5, 7, 5);
}

/* una hoja con la cinta roja de marcador colgando arriba */
static void
draw_bookmark(cairo_t *cr)
{
    sheet(cr, 3, 2, 16, 20);
    lines(cr, 5.5, 11, 10, 4);
    cairo_move_to(cr, 12.5, 1);
    cairo_line_to(cr, 19.5, 1);
    cairo_line_to(cr, 19.5, 14);
    cairo_line_to(cr, 16, 10.8);
    cairo_line_to(cr, 12.5, 14);
    cairo_close_path(cr);
    rgb(cr, RED);
    cairo_fill_preserve(cr);
    rgb(cr, 0x6B0F1A);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_move_to(cr, 14.3, 2.5);
    cairo_line_to(cr, 14.3, 10.5);
    cairo_set_source_rgba(cr, 1, 1, 1, .5);
    cairo_stroke(cr);
}

static GdkPixbuf *
render(DrawFn fn, int size)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t         *cr = cairo_create(s);
    GdkPixbuf       *pb;
    guchar          *src, *dst;
    int              x, y, ss, ds;

    cairo_scale(cr, size / 24.0, size / 24.0);
    fn(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    /* ARGB premultiplicado de cairo -> RGBA de GdkPixbuf */
    pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
    src = cairo_image_surface_get_data(s);
    dst = gdk_pixbuf_get_pixels(pb);
    ss = cairo_image_surface_get_stride(s);
    ds = gdk_pixbuf_get_rowstride(pb);
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            guint32 p = *(guint32 *)(src + y * ss + x * 4);
            guint   a = p >> 24;
            guchar *d = dst + y * ds + x * 4;
            if (a) {
                d[0] = (((p >> 16) & 255) * 255 + a / 2) / a;
                d[1] = (((p >> 8) & 255) * 255 + a / 2) / a;
                d[2] = ((p & 255) * 255 + a / 2) / a;
            } else
                d[0] = d[1] = d[2] = 0;
            d[3] = a;
        }
    cairo_surface_destroy(s);
    return pb;
}

void
icons_init(void)
{
    static const struct { const char *id; DrawFn fn; } icons[] = {
        { DOG_STOCK_FIT_WIDTH, draw_fit_width },
        { DOG_STOCK_FIT_PAGE,  draw_fit_page },
        { DOG_STOCK_DUAL,      draw_dual },
        { DOG_STOCK_BOOKMARK,  draw_bookmark },
    };
    static const GtkIconSize sizes[] = {
        GTK_ICON_SIZE_MENU, GTK_ICON_SIZE_SMALL_TOOLBAR, GTK_ICON_SIZE_LARGE_TOOLBAR,
        GTK_ICON_SIZE_BUTTON, GTK_ICON_SIZE_DND, GTK_ICON_SIZE_DIALOG
    };
    GtkIconFactory *fac = gtk_icon_factory_new();
    guint           i, j;

    for (i = 0; i < G_N_ELEMENTS(icons); i++) {
        GtkIconSet    *set = gtk_icon_set_new();
        GtkIconSource *src;
        GdkPixbuf     *pb;
        int            w, h;

        for (j = 0; j < G_N_ELEMENTS(sizes); j++) {
            if (!gtk_icon_size_lookup(sizes[j], &w, &h))
                continue;
            pb = render(icons[i].fn, MIN(w, h));
            src = gtk_icon_source_new();
            gtk_icon_source_set_pixbuf(src, pb);
            gtk_icon_source_set_size(src, sizes[j]);
            gtk_icon_source_set_size_wildcarded(src, FALSE);
            gtk_icon_set_add_source(set, src);
            gtk_icon_source_free(src);
            g_object_unref(pb);
        }
        pb = render(icons[i].fn, 48);   /* comodín para cualquier otro tamaño */
        src = gtk_icon_source_new();
        gtk_icon_source_set_pixbuf(src, pb);
        gtk_icon_set_add_source(set, src);
        gtk_icon_source_free(src);
        g_object_unref(pb);
        gtk_icon_factory_add(fac, icons[i].id, set);
        gtk_icon_set_unref(set);
    }
    gtk_icon_factory_add_default(fac);
    g_object_unref(fac);
}
