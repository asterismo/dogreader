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

/* letras grandes «ab» para subrayado y tachado */
static void
letters(cairo_t *cr)
{
    cairo_select_font_face(cr, "Serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 14);
    rgb(cr, INK);
    cairo_move_to(cr, 3, 15);
    cairo_show_text(cr, "ab");
}

static void
draw_underline(cairo_t *cr)
{
    letters(cr);
    rgb(cr, RED);
    cairo_set_line_width(cr, 2);
    cairo_move_to(cr, 2, 19);
    cairo_line_to(cr, 22, 19);
    cairo_stroke(cr);
}

static void
draw_strike(cairo_t *cr)
{
    letters(cr);
    rgb(cr, RED);
    cairo_set_line_width(cr, 2);
    cairo_move_to(cr, 2, 10.5);
    cairo_line_to(cr, 22, 10.5);
    cairo_stroke(cr);
}

/* un resaltador amarillo sobre un renglón */
static void
draw_highlight(cairo_t *cr)
{
    cairo_set_source_rgba(cr, 1, .86, .1, .9);
    cairo_rectangle(cr, 2, 13, 17, 6);
    cairo_fill(cr);
    lines(cr, 3, 15.5, 15, 1);
    cairo_save(cr);
    cairo_translate(cr, 15, 9);
    cairo_rotate(cr, -.8);
    cairo_rectangle(cr, -3, -10, 6, 12);
    rgb(cr, 0xF1C935);
    cairo_fill_preserve(cr);
    rgb(cr, INK);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_move_to(cr, -3, 2);
    cairo_line_to(cr, -1.5, 5);
    cairo_line_to(cr, 1.5, 5);
    cairo_line_to(cr, 3, 2);
    rgb(cr, 0x6B4A10);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void
draw_note(cairo_t *cr)
{
    cairo_pattern_t *g = cairo_pattern_create_linear(0, 3, 0, 21);

    cairo_pattern_add_color_stop_rgb(g, 0, 1, .96, .66);
    cairo_pattern_add_color_stop_rgb(g, 1, .95, .79, .21);
    cairo_move_to(cr, 3.5, 3.5);
    cairo_line_to(cr, 20.5, 3.5);
    cairo_line_to(cr, 20.5, 15.5);
    cairo_line_to(cr, 14.5, 20.5);
    cairo_line_to(cr, 3.5, 20.5);
    cairo_close_path(cr);
    cairo_set_source(cr, g);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(g);
    rgb(cr, INK);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_move_to(cr, 20.5, 15.5);
    cairo_line_to(cr, 14.5, 15.5);
    cairo_line_to(cr, 14.5, 20.5);
    cairo_stroke(cr);
    lines(cr, 6, 7.5, 11, 3);
}

static void
draw_rect(cairo_t *cr)
{
    rgb(cr, RED);
    cairo_set_line_width(cr, 2);
    cairo_rectangle(cr, 3, 5, 18, 14);
    cairo_stroke(cr);
}

static void
draw_circle(cairo_t *cr)
{
    rgb(cr, RED);
    cairo_set_line_width(cr, 2);
    cairo_save(cr);
    cairo_translate(cr, 12, 12);
    cairo_scale(cr, 9.5, 7.5);
    cairo_arc(cr, 0, 0, 1, 0, 2 * G_PI);
    cairo_restore(cr);
    cairo_stroke(cr);
}

/* la flechita del mouse, para volver a leer y seleccionar */
static void
draw_pointer(cairo_t *cr)
{
    cairo_move_to(cr, 7, 3);
    cairo_line_to(cr, 7, 19);
    cairo_line_to(cr, 11, 15);
    cairo_line_to(cr, 14, 21);
    cairo_line_to(cr, 16.5, 20);
    cairo_line_to(cr, 13.5, 14);
    cairo_line_to(cr, 18.5, 14);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_fill_preserve(cr);
    rgb(cr, INK);
    cairo_set_line_width(cr, 1.2);
    cairo_stroke(cr);
}

/* Corregir: una hoja con la tilde roja y una birome */
static void
draw_correct(cairo_t *cr)
{
    sheet(cr, 2, 2, 16, 20);
    lines(cr, 4.5, 6, 10, 3);
    rgb(cr, RED);
    cairo_set_line_width(cr, 2);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_move_to(cr, 5, 15);
    cairo_line_to(cr, 8, 18.5);
    cairo_line_to(cr, 14, 11);
    cairo_stroke(cr);
    cairo_save(cr);
    cairo_translate(cr, 19, 10);
    cairo_rotate(cr, .5);
    cairo_rectangle(cr, -1.8, -8, 3.6, 13);
    rgb(cr, 0x2A62B8);
    cairo_fill_preserve(cr);
    rgb(cr, INK);
    cairo_set_line_width(cr, .8);
    cairo_stroke(cr);
    cairo_move_to(cr, -1.8, 5);
    cairo_line_to(cr, 0, 8.5);
    cairo_line_to(cr, 1.8, 5);
    rgb(cr, RED);
    cairo_fill(cr);
    cairo_restore(cr);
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
        { DOG_STOCK_CORRECT,   draw_correct },
        { DOG_STOCK_POINTER,   draw_pointer },
        { DOG_STOCK_NOTE,      draw_note },
        { DOG_STOCK_HIGHLIGHT, draw_highlight },
        { DOG_STOCK_UNDERLINE, draw_underline },
        { DOG_STOCK_STRIKE,    draw_strike },
        { DOG_STOCK_RECT,      draw_rect },
        { DOG_STOCK_CIRCLE,    draw_circle },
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
