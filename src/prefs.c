/* prefs.c - preferencias (~/.config/dogreader/dogreader.conf) y lo último
 * que se leyó de cada documento (~/.config/dogreader/historial.ini)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include "dogreader.h"

#define HISTORY_MAX 300   /* documentos que se recuerdan */

/* por defecto: la página entera (ajustar al alto) y el panel lateral abierto */
DogPrefs prefs = { 1000, 720, FALSE, FIT_PAGE, 1.0, NULL, TRUE, 200, 1, { NULL } };

static char *
conf_path(const char *name)
{
    return g_build_filename(g_get_user_config_dir(), DOG_APP, name, NULL);
}

static void
save_keyfile(GKeyFile *kf, const char *name)
{
    char *path = conf_path(name), *dir = g_path_get_dirname(path);
    char *data = g_key_file_to_data(kf, NULL, NULL);

    g_mkdir_with_parents(dir, 0700);
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
}

void
prefs_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path("dogreader.conf");

    if (g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        GError *e = NULL;
        int     n;
        double  z;
        char   *s;

        n = g_key_file_get_integer(kf, "ventana", "ancho", &e);
        if (!e && n > 200)
            prefs.width = n;
        g_clear_error(&e);
        n = g_key_file_get_integer(kf, "ventana", "alto", &e);
        if (!e && n > 200)
            prefs.height = n;
        g_clear_error(&e);
        prefs.dual = g_key_file_get_boolean(kf, "vista", "doble_pagina", NULL);
        s = g_key_file_get_string(kf, "vista", "ajuste", NULL);
        if (s)
            prefs.fit = g_str_equal(s, "alto") ? FIT_PAGE : g_str_equal(s, "ninguno") ? FIT_NONE : FIT_WIDTH;
        g_free(s);
        z = g_key_file_get_double(kf, "vista", "zoom", &e);
        if (!e && z >= .1 && z <= 8)
            prefs.zoom = z;
        g_clear_error(&e);
        prefs.last_dir = g_key_file_get_string(kf, "archivos", "ultima_carpeta", NULL);
        {   /* colores de las herramientas de corregir */
            static const char *keys[N_TOOLS] = { NULL, "nota", "resaltar", "subrayar", "tachar",
                                                 "rectangulo", "circulo" };
            int t;
            for (t = 1; t < N_TOOLS; t++)
                prefs.tool_color[t] = g_key_file_get_string(kf, "colores", keys[t], NULL);
        }
        if (g_key_file_has_key(kf, "panel", "visible", NULL))
            prefs.sidebar = g_key_file_get_boolean(kf, "panel", "visible", NULL);
        n = g_key_file_get_integer(kf, "panel", "ancho", &e);
        if (!e)
            prefs.sidebar_width = CLAMP(n, 120, 600);
        g_clear_error(&e);
        n = g_key_file_get_integer(kf, "panel", "pestana", &e);
        if (!e)
            prefs.sidebar_tab = CLAMP(n, 0, 2);
        g_clear_error(&e);
    }
    g_key_file_free(kf);
    g_free(path);
}

void
prefs_save(void)
{
    GKeyFile *kf = g_key_file_new();

    g_key_file_set_integer(kf, "ventana", "ancho", prefs.width);
    g_key_file_set_integer(kf, "ventana", "alto", prefs.height);
    g_key_file_set_boolean(kf, "vista", "doble_pagina", prefs.dual);
    g_key_file_set_string(kf, "vista", "ajuste",
                          prefs.fit == FIT_PAGE ? "alto" : prefs.fit == FIT_NONE ? "ninguno" : "ancho");
    g_key_file_set_double(kf, "vista", "zoom", prefs.zoom);
    if (prefs.last_dir)
        g_key_file_set_string(kf, "archivos", "ultima_carpeta", prefs.last_dir);
    {
        static const char *keys[N_TOOLS] = { NULL, "nota", "resaltar", "subrayar", "tachar",
                                             "rectangulo", "circulo" };
        int t;
        for (t = 1; t < N_TOOLS; t++)
            if (prefs.tool_color[t])
                g_key_file_set_string(kf, "colores", keys[t], prefs.tool_color[t]);
    }
    g_key_file_set_boolean(kf, "panel", "visible", prefs.sidebar);
    g_key_file_set_integer(kf, "panel", "ancho", prefs.sidebar_width);
    g_key_file_set_integer(kf, "panel", "pestana", prefs.sidebar_tab);
    save_keyfile(kf, "dogreader.conf");
    g_key_file_free(kf);
}

/* ---- historial: una sección por documento ---------------------------- */

static GKeyFile *
history_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path("historial.ini");

    g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL);
    g_free(path);
    return kf;
}

gboolean
history_get(const char *path, int *page, double *zoom, DogFit *fit, gboolean *dual)
{
    GKeyFile *kf = history_load();
    gboolean  ok = g_key_file_has_group(kf, path);

    if (ok) {
        char *f;
        *page = g_key_file_get_integer(kf, path, "pagina", NULL);
        *zoom = g_key_file_get_double(kf, path, "zoom", NULL);
        if (*zoom < .1 || *zoom > 8)
            *zoom = 1;
        f = g_key_file_get_string(kf, path, "ajuste", NULL);
        *fit = !f ? FIT_WIDTH : g_str_equal(f, "alto") ? FIT_PAGE : g_str_equal(f, "ninguno") ? FIT_NONE : FIT_WIDTH;
        g_free(f);
        *dual = g_key_file_get_boolean(kf, path, "doble_pagina", NULL);
    }
    g_key_file_free(kf);
    return ok;
}

void
history_set(const char *path, int page, double zoom, DogFit fit, gboolean dual)
{
    GKeyFile *kf = history_load();
    gsize     n;
    char    **groups;

    /* el más reciente queda al final: se borra y se vuelve a agregar */
    g_key_file_remove_group(kf, path, NULL);
    g_key_file_set_integer(kf, path, "pagina", page);
    g_key_file_set_double(kf, path, "zoom", zoom);
    g_key_file_set_string(kf, path, "ajuste",
                          fit == FIT_PAGE ? "alto" : fit == FIT_NONE ? "ninguno" : "ancho");
    g_key_file_set_boolean(kf, path, "doble_pagina", dual);
    groups = g_key_file_get_groups(kf, &n);
    if (n > HISTORY_MAX) {
        gsize i;
        for (i = 0; i < n - HISTORY_MAX; i++)
            g_key_file_remove_group(kf, groups[i], NULL);
    }
    g_strfreev(groups);
    save_keyfile(kf, "historial.ini");
    g_key_file_free(kf);
}
