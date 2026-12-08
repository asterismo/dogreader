/* dogreader.h - DogReader: lector de PDF liviano en GTK2
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef DOGREADER_H
#define DOGREADER_H

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <glib/gi18n.h>
#include <poppler.h>

#define DOG_NAME    "DogReader"
#define DOG_APP     "dogreader"
#ifndef DOG_VERSION
#define DOG_VERSION "0.1.0"
#endif

/* ---- documento (doc.c) ---------------------------------------------- */

/* Un PDF abierto. Poppler no se puede usar desde dos hilos a la vez con
 * el mismo documento: toda llamada a poppler va entre doc_lock() y
 * doc_unlock() (el hilo que dibuja las páginas hace lo mismo). */
typedef struct {
    PopplerDocument *pdf;
    GMutex           lock;
    int              n_pages;
    double          *pw, *ph;      /* tamaño de cada página, en puntos */
    PopplerPage    **pages;        /* se piden a poppler la primera vez */
    char           **labels;       /* rótulo de cada página (NULL: el número) */
    char            *path;         /* ruta absoluta */
    char            *uri;
    char            *title;        /* el del PDF, o el nombre del archivo */
    char            *password;
    char            *format;       /* «PDF 1.7» */
    gint64           size;         /* bytes del archivo */
    gboolean         modified;     /* campos completados sin guardar */
    gpointer         fmt;          /* DjVu, cómic o TIFF (formats.c); NULL: PDF */
    gboolean         pixels;       /* imágenes sin medida real (cómics): se muestran en píxeles */
    int              refs;
} DogDoc;

DogDoc      *doc_open(const char *path, const char *password, GError **err);
DogDoc      *doc_ref(DogDoc *d);
void         doc_unref(DogDoc *d);
void         doc_lock(DogDoc *d);
gboolean     doc_trylock(DogDoc *d);
void         doc_unlock(DogDoc *d);
PopplerPage *doc_page(DogDoc *d, int i);   /* con el lock tomado; no hacer unref */
char        *doc_page_label(DogDoc *d, int i);
int          doc_find_label(DogDoc *d, const char *text);   /* -1 si no está */
char        *doc_paper_name(double w, double h);   /* «A4, 210 × 297 mm» */
/* dibuja la página en cr, ya escalado a puntos; con el lock tomado */
void         doc_render(DogDoc *d, int page, cairo_t *cr, gboolean printing);
gboolean     doc_is_pdf(DogDoc *d);
gboolean     doc_has_text(DogDoc *d);   /* PDF, o DjVu (con o sin OCR) */
char        *doc_file_filter_patterns(void);
gboolean     doc_save(DogDoc *d, const char *path, GError **err);   /* forms.c */

/* ---- el texto de las páginas (text.c) -------------------------------- */

typedef struct {
    double x1, y1, x2, y2;          /* en puntos, desde arriba a la izquierda */
} DogRect;

typedef struct {
    int      page;
    char    *text;                  /* UTF-8 */
    int      n;                     /* letras */
    int     *offs;                  /* byte de cada letra (n + 1) */
    DogRect *rects;                 /* rectángulo de cada letra */
} PageText;

typedef struct _TextCache TextCache;

TextCache *text_cache_new(void);
void       text_cache_clear(TextCache *c);
void       text_cache_free(TextCache *c);
PageText  *text_get(TextCache *c, DogDoc *doc, int page);   /* toma el lock */
int        text_index_at(PageText *t, double x, double y);
void       text_word_at(PageText *t, int i, gboolean line, int *a, int *b);
char      *text_range(PageText *t, int a, int b);
void       text_paint_range(PageText *t, int a, int b, cairo_t *cr, double ox, double oy, double s);
GArray    *text_range_rects(PageText *t, int a, int b);   /* DogRect por renglón */

/* ---- otros formatos (formats.c) -------------------------------------- */

typedef gpointer (*FmtOutlineAdd)(gpointer parent, const char *title, int page, gpointer data);

gboolean fmt_detect(const char *path);     /* DjVu, cómic o TIFF */
gboolean fmt_open(DogDoc *d, GError **err);
void     fmt_close(DogDoc *d);
void     fmt_render(DogDoc *d, int page, cairo_t *cr, gboolean printing);
gboolean fmt_has_text(DogDoc *d);
gboolean fmt_page_text(DogDoc *d, int page, char **text, DogRect **rects, int *n);
void     fmt_outline(DogDoc *d, FmtOutlineAdd add, gpointer data);
GArray  *text_find(PageText *t, const char *needle, gboolean match_case, gboolean words);

/* ---- dibujo de las páginas en un hilo aparte (render.c) -------------- */

typedef struct {
    guint            owner;        /* la vista que lo pidió */
    guint            gen;          /* para descartar lo viejo */
    guint            stamp;        /* versión de la página (cambia al completar un campo) */
    int              page;
    double           scale;        /* píxeles por punto */
    GdkRectangle     rect;         /* parte de la página, en píxeles a esa escala */
    gboolean         low;          /* la versión rápida de baja resolución */
    cairo_surface_t *surface;      /* el resultado */
} RenderJob;

typedef void (*RenderDone)(RenderJob *job, gpointer data);

void  render_init(void);
guint render_owner_new(RenderDone done, gpointer data);
void  render_owner_free(guint owner);
/* prio: menor primero */
void  render_request(guint owner, DogDoc *doc, guint gen, int page, double scale,
                     const GdkRectangle *rect, gboolean low, int prio, guint stamp);
void  render_drop_old(guint owner, guint gen);   /* olvida lo pedido antes de gen */
void  render_job_free(RenderJob *job);
gsize render_bytes(void);                       /* para la barra de estado de depuración */

/* ---- la vista de las páginas (view.c) -------------------------------- */

typedef enum { FIT_NONE, FIT_WIDTH, FIT_PAGE } DogFit;

/* herramientas para corregir (comentarios) */
typedef enum {
    TOOL_NONE, TOOL_NOTE, TOOL_HIGHLIGHT, TOOL_UNDERLINE, TOOL_STRIKE, TOOL_RECT, TOOL_CIRCLE, N_TOOLS
} DogTool;

/* Un marcador: un lugar del documento con un texto («Ecuación de Newton») */
typedef struct {
    int    page;
    double y;        /* en puntos, desde arriba de la página */
    char  *text;
} DogMark;

/* clic derecho en la página: mark es el marcador que está ahí, o -1 */
typedef void (*ViewMenuFunc)(GdkEventButton *ev, int page, double y, int mark, gpointer data);
/* se marcó algo con una herramienta: box es el rectángulo (en puntos, desde
 * arriba) y lines, para resaltar/subrayar/tachar texto, un DogRect por
 * renglón (o NULL) */
typedef void (*ViewAnnotFunc)(int page, DogTool tool, const DogRect *box, GArray *lines, gpointer data);
/* abrir un comentario que ya está (clic en una nota, doble clic en otro) */
typedef void (*ViewAnnotOpenFunc)(int page, PopplerAnnot *annot, gpointer data);
/* clic en un campo de formulario; r: dónde está, en la ventana de la vista */
typedef void (*ViewFormFunc)(int page, PopplerFormField *field, const GdkRectangle *r,
                             GdkEventButton *ev, gpointer data);

typedef struct _DogView DogView;
typedef struct _DogSidebar DogSidebar;
typedef struct _DogFind DogFind;

DogView   *view_new(void);
GtkWidget *view_widget(DogView *v);       /* la tabla con el área y las barras */
GtkWidget *view_area(DogView *v);         /* el área de dibujo (para el foco) */
void       view_free(DogView *v);
void       view_set_doc(DogView *v, DogDoc *doc);
DogDoc    *view_doc(DogView *v);
void       view_set_changed_cb(DogView *v, GCallback cb, gpointer data);
void       view_set_menu_cb(DogView *v, ViewMenuFunc cb, gpointer data);
void       view_set_marks(DogView *v, GArray *marks);   /* DogMark; los dibuja al costado */
void       view_marks_changed(DogView *v);
void       view_jump_point(DogView *v, int page, double y);   /* con historial */
/* selección de texto */
gboolean   view_has_selection(DogView *v);
char      *view_selection_text(DogView *v);
void       view_select_all(DogView *v);
void       view_clear_selection(DogView *v);
/* lo encontrado al buscar: por página, un GArray de DogRect (o NULL) */
void       view_set_find(DogView *v, GPtrArray *pages, int cur_page, int cur_idx);
void       view_show_rect(DogView *v, int page, const DogRect *r);
/* formularios */
void       view_set_form_cb(DogView *v, ViewFormFunc cb, gpointer data);
void       view_page_changed(DogView *v, int page);
void       view_forget_fields(DogView *v);
/* comentarios */
void       view_set_tool(DogView *v, DogTool tool);
DogTool    view_tool(DogView *v);
void       view_set_annot_cb(DogView *v, ViewAnnotFunc cb, ViewAnnotOpenFunc open, gpointer data);
PopplerAnnot *view_annot_at(DogView *v, double wx, double wy, int *page);
void       view_annots_changed(DogView *v, int page);

int        view_page(DogView *v);         /* la página que se está leyendo */
void       view_go_page(DogView *v, int page);     /* arriba de esa página */
void       view_jump(DogView *v, int page);        /* igual, pero se puede volver con Alt+← */
void       view_history(DogView *v, int dir);      /* -1 atrás, +1 adelante */
gboolean   view_can_history(DogView *v, int dir);
void       view_go_point(DogView *v, int page, double x, double y);  /* puntos */
void       view_get_point(DogView *v, int *page, double *x, double *y);
void       view_scroll_pages(DogView *v, int delta);   /* ±1: página siguiente/anterior */
void       view_scroll_screen(DogView *v, int delta);  /* ±1: una pantalla */
void       view_go_start(DogView *v);
void       view_go_end(DogView *v);

double     view_zoom(DogView *v);         /* 1.0 = tamaño real */
void       view_set_zoom(DogView *v, double zoom);
void       view_zoom_step(DogView *v, int dir);   /* +1 acercar, -1 alejar */
DogFit     view_fit(DogView *v);
void       view_set_fit(DogView *v, DogFit fit);
gboolean   view_dual(DogView *v);
void       view_set_dual(DogView *v, gboolean dual);

/* ---- ventana (window.c) ---------------------------------------------- */

typedef struct {
    GtkWidget      *win;
    GtkWidget      *menubar, *toolbar, *statusbar, *vbox;
    GtkWidget      *page_entry, *page_total;
    GtkWidget      *zoom_label, *page_label, *file_label, *info_label, *paper_label;
    GtkWidget      *empty;          /* lo que se ve sin documento */
    GtkWidget      *paned;
    DogSidebar     *side;           /* panel lateral (sidebar.c) */
    DogFind        *find;           /* barra de búsqueda (search.c) */
    GtkUIManager   *ui;
    GtkActionGroup *ag;
    GSList         *compact_only;   /* botones que van solo en la barra compacta */
    DogView        *view;
    DogDoc         *doc;
    GFileMonitor   *monitor;
    guint           reload_id;
    gboolean        fullscreen;
    /* marcadores (marks.c) */
    GArray         *marks;          /* DogMark, ordenados por página y altura */
    gboolean        marks_dirty;    /* hay cambios sin guardar */
    GtkActionGroup *marks_ag;
    guint           marks_merge;
    GtkWidget      *marks_win;      /* Administrar marcadores */
    gint64          saved_at;       /* cuándo se guardó (para no recargar lo propio) */
    /* corregir (annots.c) */
    GtkWidget      *annotbar, *colors;
    GArray         *undo;           /* los comentarios recién hechos, para Ctrl+Z */
    gboolean        syncing_colors;
    GtkListStore   *marks_store;
} DogWindow;

DogWindow *dog_window_new(void);
gboolean   dog_window_open(DogWindow *w, const char *path);   /* en esta ventana */
DogWindow *dog_open_file(DogWindow *from, const char *path);   /* en esta si está vacía, si no en otra */
int        dog_window_count(void);

/* ---- atajos (shortcuts.c), íconos (icons.c), preferencias (prefs.c) -- */

gboolean dog_window_close(DogWindow *w);   /* FALSE si se canceló (cambios sin guardar) */
void     dog_window_update_title(DogWindow *w);
gboolean dog_window_save(DogWindow *w);    /* el PDF (si cambió) y los marcadores */
void     forms_activate(int page, PopplerFormField *f, const GdkRectangle *r, GdkEventButton *ev,
                        gpointer data);

/* ---- marcadores (marks.c) -------------------------------------------- */

void     marks_init(DogWindow *w);
void     marks_free(DogWindow *w);
void     marks_load(DogWindow *w);           /* los del documento abierto */
gboolean marks_save(DogWindow *w);
void     marks_add(DogWindow *w, int page, double y);
void     marks_edit(DogWindow *w, int i);
void     marks_remove(DogWindow *w, int i);
void     marks_step(DogWindow *w, int dir);   /* el siguiente o el anterior */
void     marks_manage(DogWindow *w);
void     marks_update_ui(DogWindow *w);

void shortcuts_show(DogWindow *w);
void dog_page_menu(DogWindow *w, GdkEventButton *ev, int page, double y, int mark);

/* ---- buscar (search.c) e imprimir (print.c) -------------------------- */

GtkWidget *find_bar_new(DogWindow *w);
void       find_show(DogWindow *w);
void       find_hide(DogWindow *w);
void       find_step(DogWindow *w, int dir);   /* +1 siguiente, -1 anterior */
void       find_doc_changed(DogWindow *w);
void       find_free(DogWindow *w);
void       print_doc(DogWindow *w);

/* ---- comentarios (annots.c) ------------------------------------------ */

void         annots_create(int page, DogTool tool, const DogRect *box, GArray *lines, gpointer data);
void         annots_open(int page, PopplerAnnot *a, gpointer data);
void         annots_remove(DogWindow *w, int page, PopplerAnnot *a);
void         annots_undo(DogWindow *w);
void         annots_clear_undo(DogWindow *w);
void         annots_sync_colors(DogWindow *w);
GtkToolItem *annots_colors_item(DogWindow *w);

/* ---- panel lateral (sidebar.c) --------------------------------------- */

GtkWidget *sidebar_new(DogWindow *w);
void       sidebar_set_doc(DogWindow *w);
void       sidebar_page_changed(DogWindow *w);
void       sidebar_marks_changed(DogWindow *w);
void       sidebar_page_dirty(DogWindow *w, int page);
void       sidebar_show_tab(DogWindow *w, int tab);   /* 0 índice, 1 páginas, 2 marcadores */
int        sidebar_tab(DogWindow *w);
void       sidebar_focus(DogWindow *w);
void       sidebar_free(DogWindow *w);
void icons_init(void);

typedef struct {
    int      width, height;
    gboolean dual;
    DogFit   fit;
    double   zoom;
    char    *last_dir;
    gboolean sidebar;
    int      sidebar_width, sidebar_tab;
    char    *tool_color[N_TOOLS];   /* «#d0202e»; NULL: el de siempre */
} DogPrefs;

extern DogPrefs prefs;
void prefs_load(void);
void prefs_save(void);
/* lo último que se leyó de cada documento: página, zoom, ajuste */
gboolean history_get(const char *path, int *page, double *zoom, DogFit *fit, gboolean *dual);
void     history_set(const char *path, int page, double zoom, DogFit fit, gboolean dual);

#endif
