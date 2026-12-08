/* main.c - DogReader: lector de PDF liviano en GTK2
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Este programa es software libre: podés redistribuirlo y/o modificarlo
 * bajo los términos de la Licencia Pública General GNU publicada por la
 * Free Software Foundation, versión 3 o (a tu elección) cualquier
 * versión posterior. Se distribuye SIN NINGUNA GARANTÍA. Ver COPYING.
 */
#include <locale.h>
#include "dogreader.h"
#include "tbstyle.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share"
#endif
#ifndef LOCALEDIR
#define LOCALEDIR DATADIR "/locale"
#endif

static void
usage(const char *prog)
{
    g_print(_("Usage: %s [-p] [FILE ...]\n\n"
              "Opens each document in its own window: PDF, DjVu, comic books\n"
              "(CBZ, CBR, CB7, CBT) and TIFF.\n\n"
              "  -p, --print     open the Print dialog for each document, and close\n"
              "                  it after printing (for «Print» in a file manager)\n"
              "  -v, --version   show the version\n"), prog);
}

/* -p: el diálogo de imprimir apenas se abre la ventana, y después se cierra */
static gboolean
print_now(gpointer data)
{
    DogWindow *w = data;
    print_doc(w);
    dog_window_close(w);
    return FALSE;
}

int
main(int argc, char **argv)
{
    int      i, opened = 0;
    gboolean print = FALSE;

    setlocale(LC_ALL, "");
    /* sin instalar (./dogreader desde el código) usa las traducciones de ./locale */
    if (g_file_test("locale/es/LC_MESSAGES/dogreader.mo", G_FILE_TEST_EXISTS) &&
        !g_file_test(LOCALEDIR "/es/LC_MESSAGES/dogreader.mo", G_FILE_TEST_EXISTS))
        bindtextdomain(GETTEXT_PACKAGE, "locale");
    else
        bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    for (i = 1; i < argc; i++) {
        if (g_str_equal(argv[i], "-h") || g_str_equal(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        }
        if (g_str_equal(argv[i], "-v") || g_str_equal(argv[i], "--version")) {
            g_print("%s %s\n", DOG_NAME, DOG_VERSION);
            return 0;
        }
    }

    gtk_init(&argc, &argv);
    tbstyle_init(DOG_APP);   /* barra normal o compacta */
    g_set_application_name(DOG_NAME);
    g_set_prgname(DOG_APP);

    /* Ícono: el instalado, o el de ./data/icons si se ejecuta sin instalar */
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), DATADIR "/icons");
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), "data/icons");
    gtk_window_set_default_icon_name(DOG_APP);

    prefs_load();
    icons_init();
    {   /* la vista previa de Imprimir, en DogReader mismo (no en evince) */
        char *exe = g_file_read_link("/proc/self/exe", NULL);
        char *cmd = g_strdup_printf("'%s' %%f", exe ? exe : DOG_APP);
        g_object_set(gtk_settings_get_default(), "gtk-print-preview-command", cmd, NULL);
        g_free(cmd);
        g_free(exe);
    }

    for (i = 1; i < argc; i++) {
        GFile     *f;
        char      *path;
        DogWindow *w;
        if (g_str_equal(argv[i], "-p") || g_str_equal(argv[i], "--print")) {
            print = TRUE;
            continue;
        }
        f = g_file_new_for_commandline_arg(argv[i]);
        path = g_file_get_path(f);
        if (path) {
            w = dog_open_file(NULL, path);
            if (w && print)
                g_idle_add(print_now, w);
            opened = dog_window_count();
        }
        g_free(path);
        g_object_unref(f);
    }
    if (!opened)
        gtk_widget_show(dog_window_new()->win);
    gtk_main();
    return 0;
}
