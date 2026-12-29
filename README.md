<p align="center"><img src="data/icons/hicolor/128x128/apps/dogreader-logo.png" alt="DogReader" width="128"></p>

# DogReader

*El perro te guarda la página.* — *Lightweight GTK2 reader in C for PDF,
DjVu, comic books (CBZ/CBR) and TIFF: smooth scrolling, outline sidebar,
forms, comments and printing. Made for grading scanned work.*

Lector de PDF liviano, escrito en C con GTK+ 2 y poppler-glib. También lee
DjVu, cómics (CBZ, CBR, CB7) y TIFF de varias páginas. Abre cada
documento en su propia ventana, se mueve sin trabarse aunque el PDF sea un
examen escaneado de 40 MB y anda bien en una máquina con poca memoria.
Está pensado para leer y, sobre todo, para corregir: escritos escaneados,
parciales y exámenes.

<p align="center"><img src="data/screenshots/lectura.png" alt="DogReader, ajustado al ancho" width="640"></p>

## La familia

Ocho programas chicos y rápidos en C con GTK+ 2, con el mismo aspecto, el
mismo instalador y las mismas traducciones. Andan bien en máquinas viejas y
en Slackware 15.0 de 32 bits. Los logos son del mismo juego, en estilo
GNUstep / WindowMaker: cada animal, de perfil, con su objeto. En la barra
de tareas y en el dock, el ícono muestra lo que hace cada programa, con su
forma y su color para reconocerlo de un vistazo, y el animalito chico. La barra de herramientas
(RhinoChat no tiene, como Pidgin) se ve igual en todos: normal, con los íconos y el nombre abajo, o compacta,
solo con íconos chicos (*Ver → Barra de herramientas compacta*, *Ctrl+Alt+H*).

| Logo | Ícono | Programa | Para qué |
|---|---|---|---|
| <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/48x48/apps/lynxview-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/32x32/apps/lynxview.png" width="32" alt=""> | [**LynxView**](https://github.com/asterismo/lynxview) | visor de imágenes al estilo IrfanView |
| <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-logo-48.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-32.png" width="32" alt=""> | [**RhinoChat**](https://github.com/asterismo/rhinochat) | mensajería XMPP (Jabber) al estilo Pidgin |
| <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/48x48/apps/pelicanmail-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/32x32/apps/pelicanmail.png" width="32" alt=""> | [**PelicanMail**](https://github.com/asterismo/pelicanmail) | correo al estilo Sylpheed, con OpenPGP |
| <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/48x48/apps/otternews-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/32x32/apps/otternews.png" width="32" alt=""> | [**OtterNews**](https://github.com/asterismo/otternews) | grupos de noticias (Usenet/NNTP) leídos como un foro |
| <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/48x48/apps/crowfiler-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/32x32/apps/crowfiler.png" width="32" alt=""> | [**CrowFiler**](https://github.com/asterismo/crowfiler) | archivos, a medio camino entre ROX-Filer y PCManFM |
| <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/48x48/apps/owledit-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/32x32/apps/owledit.png" width="32" alt=""> | [**OwlEdit**](https://github.com/asterismo/owledit) | editor de texto al estilo Geany, con edición en varias columnas |
| <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/48x48/apps/dogreader-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/32x32/apps/dogreader.png" width="32" alt=""> | [**DogReader**](https://github.com/asterismo/dogreader) | lector de PDF liviano, para leer y corregir con comentarios |
| <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/48x48/apps/batradio-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/32x32/apps/batradio.png" width="32" alt=""> | [**BatRadio**](https://github.com/asterismo/batradio) | radio por internet, al estilo Goodvibes |

Todos se compilan con `make`, se instalan con `make install` y traen
SlackBuild; los que ya tienen `./install.sh` y `./uninstall.sh` los usan
igual.

## Estado

**Versión 0.1.0: etapas 1 a 5 de 6, más los marcadores y otros
formatos.** Abrir, mostrar, scroll fluido, zoom, ajustar al ancho o al
alto, doble página, panel lateral (índice, miniaturas y marcadores),
buscar, seleccionar y copiar texto, imprimir, completar formularios,
corregir con comentarios, y DjVu, cómics y TIFF. Falta el pulido final
(ver [Plan](#plan)).

## Qué hace (versión 0.1.0)

- **Una ventana por documento.** `dogreader a.pdf b.pdf` abre dos
  ventanas, y *Archivo → Abrir* (*Ctrl+O*) abre cada PDF elegido en una
  ventana nueva (en la misma, si estaba vacía). Se puede correr varias
  veces; cada ventana es independiente y cerrar una no cierra las otras.
  *Ctrl+W* cierra la ventana y *Ctrl+Q*, todas.
- **Arrastrar un PDF** desde CrowFiler (o cualquier otro programa) a la
  ventana lo abre.
- **Scroll fluido**, también en una máquina vieja:
  - Las páginas se dibujan en un **hilo aparte**: la ventana nunca espera
    a poppler, ni siquiera con un examen escaneado de 40 MB.
  - Al aparecer, cada página se muestra primero en una **versión rápida de
    baja resolución**, que enseguida se reemplaza por la buena.
  - Al moverse, lo que ya está dibujado se corre y solo se pinta la franja
    nueva (`gdk_window_scroll`).
  - **Solo se guardan las páginas que se ven y sus vecinas** (la de antes
    y la de después). Las demás se liberan: un libro de 1000 páginas usa
    la misma memoria que uno de 10. Si al pasar rápido una página ya no
    se ve, se descarta antes de dibujarla.
  - A mucho zoom no se dibuja la página entera, sino la parte que se ve y
    un margen: a 800 % una hoja A4 no ocupa 400 MB.
  - Con un PDF de texto de 60 páginas o un escaneado de 20 hojas, DogReader
    ocupa unos 70 MB, y no crece al recorrerlo entero. Sin documento,
    unos 35 MB.
- **Zoom** del 10 % al 800 %: *Ctrl+rueda* (acerca o aleja alrededor del
  mouse), `+` y `-`, *Ctrl++* y *Ctrl+-*, y *Ctrl+0* para el tamaño real
  de la hoja. Mientras llega la versión nueva, se ve la anterior estirada,
  sin parpadeos.
- **Ajustar al ancho** (*Ctrl+2*) y **ajustar al alto** (*Ctrl+1*, la
  página entera en la ventana). Se mantienen al agrandar o achicar la
  ventana. Si en el PDF hay una sola hoja apaisada entre muchas verticales
  (pasa con los escaneos), el ajuste se hace con las verticales.
- **Doble página** (*Ctrl+3*): dos páginas una al lado de la otra, como un
  libro abierto. Se combina con los ajustes y el zoom.
- **Moverse**: flechas, *RePág*/*AvPág*, *Espacio* y *Mayús+Espacio*,
  *Inicio*/*Fin*. *←* y *→* pasan de página cuando la página entra a lo
  ancho. *Ctrl+RePág*/*Ctrl+AvPág* van a la página anterior o siguiente,
  *Ctrl+Inicio*/*Ctrl+Fin* a la primera o la última. Arrastrar con el
  botón del medio mueve la hoja como con la mano (en las páginas
  escaneadas, también con el izquierdo).
- **Ir a una página**: el cuadro de la barra (*Ctrl+G*) acepta el número
  o el rótulo de la página, si el PDF los tiene («xii», «A-3»).
- **Enlaces**: los enlaces internos (el índice de un libro hecho con LaTeX,
  por ejemplo) llevan a su página; los de internet se abren en el
  navegador. **Atrás** y **Adelante** (*Alt+←*, *Alt+→* y los botones
  laterales del mouse) vuelven a donde estabas antes de un salto.
- **Abre con el panel lateral desplegado y la página entera a la vista**
  (ajustada al alto). Si cambiás el ajuste o cerrás el panel, la próxima
  vez abre como lo dejaste.
- **Seleccionar y copiar texto**, cuando el PDF lo tiene:
  - Arrastrar con el botón izquierdo selecciona; doble clic, la palabra;
    triple clic, el renglón; *Mayús+clic* agranda la selección. Pasa de
    una página a otra, y arrastrando contra el borde la página se corre
    sola.
  - *Ctrl+C* copia; lo seleccionado también queda para pegar con el botón
    del medio, como en cualquier programa de X. *Ctrl+A* selecciona todo
    el documento y *Esc* quita la selección.
  - En una página escaneada (sin texto), arrastrar con el botón izquierdo
    mueve la hoja, como el botón del medio en cualquier página.
  - El texto de cada página se pide una sola vez y se guardan las últimas
    ocho: seleccionar nunca espera al hilo que dibuja.
- **Buscar** (*Ctrl+F*): una barra abajo, como en Firefox.
  - Busca mientras escribís, desde la página que estás leyendo hacia
    adelante: la primera coincidencia aparece enseguida aunque el libro
    tenga mil páginas, y la ventana no se traba (se busca de a una página,
    sin esperar al hilo que dibuja).
  - Todas las coincidencias se marcan en amarillo y la actual en naranja.
    *Enter* o *F3* va a la siguiente; *Mayús+Enter* o *Mayús+F3*, a la
    anterior. Dice cuántas hay (*892 coincidencias*) o *No se encontró*
    (y el cuadro se pone rojizo).
  - *Mayúsculas y minúsculas* y *Palabras enteras*. Con texto seleccionado,
    *Ctrl+F* busca eso. *Esc* cierra la barra.
- **Otros formatos**, además del PDF (se reconocen por el contenido, no
  por la extensión):
  - **DjVu** (libros y revistas escaneados): se dibuja solo lo que se ve, a
    la resolución justa, así un libro de 500 páginas abre enseguida. Con el
    índice del DjVu en el panel y, si trae el texto del OCR, **buscar,
    seleccionar y copiar** igual que en un PDF.
  - **Cómics**: CBZ (ZIP), CBR (RAR, también RAR5), CB7 (7-Zip) y CBT
    (tar). Las páginas van ordenadas por nombre como lo haría una persona
    (*2* antes que *10*); en la barra de estado, el tamaño en píxeles.
  - **TIFF de varias páginas** (escaneos y faxes), con su medida real si
    la imagen la trae.
  - En estos formatos no hay formularios ni comentarios (*Corregir* queda
    apagado). *Guardar una copia* copia el archivo.

<p align="center"><img src="data/screenshots/djvu.png" alt="Un DjVu con su índice y buscando en el texto del OCR" width="640"></p>

- **Imprimir** (*Ctrl+P*, o el botón *Imprimir*): el diálogo de impresión
  de GTK, con la impresora (CUPS), las copias, las páginas («la actual»,
  «1-3, 30»), dos o cuatro páginas por hoja o imprimir a un PDF.
  - Cada página va ajustada al papel y centrada; si es apaisada y el papel
    no, se gira.
  - Se imprimen también los comentarios y los campos de formulario que el
    PDF marca como imprimibles.
  - También DjVu, cómics y TIFF. Un DjVu va a 300 ppp, y las páginas en
    blanco y negro (casi todos los escaneos) van en grises: a la impresora
    le llega un tercio.
  - **Desde la terminal o un administrador de archivos**: `dogreader -p
    examen.pdf` abre directamente el diálogo de imprimir y, al terminar,
    cierra la ventana. En CrowFiler (o cualquier otro) se puede agregar
    como acción *Imprimir* con `dogreader -p %f`.
  - El papel propuesto es el del documento (A4, Carta…), y lo elegido en
    la impresora se recuerda mientras el programa está abierto. La vista
    previa se abre en DogReader.
- **Corregir con comentarios**, guardados en el mismo PDF (se ven y se
  imprimen en cualquier lector de PDF). Pensado para corregir escritos
  escaneados y exámenes:
  - *Corregir* (*Ctrl+K*, o el botón de la barra) muestra la barra de
    herramientas: **Nota**, **Resaltar**, **Subrayar**, **Tachar**,
    **Rectángulo** y **Círculo**, el color, y **Deshacer** (*Ctrl+Z*).
    Cada una tiene su atajo (*Ctrl+Alt+N*, *M*, *U*, *S*, *R*, *C*) y
    *Esc* vuelve a leer y seleccionar.
  - **Resaltar, subrayar y tachar** se hacen arrastrando sobre el texto,
    como al seleccionar, aunque sean varios renglones o páginas. En una
    página escaneada (sin texto) se arrastra un recuadro.
  - **Rectángulo** y **círculo**: arrastrando, para encerrar un error o
    una respuesta.
  - **Nota**: un clic donde va y se escribe el texto. Un clic en una nota
    la abre para leerla o cambiarla; los demás comentarios, con doble clic
    (o el clic derecho: *Abrir el comentario*, *Quitar el comentario*). Al
    pasar el mouse se ve su texto.
  - **Colores**: rojo, amarillo, verde, azul, naranja y negro. Cada
    herramienta recuerda el suyo (por defecto, resaltado amarillo y lo
    demás en rojo, como una birome de corregir).
  - Cada comentario lleva tu nombre como autor (el del usuario del
    sistema).
  - Se guardan con *Ctrl+S*, junto con los formularios, o en una copia
    (*Ctrl+Mayús+S*), así el original del alumno queda como estaba.
  - El **trazo a mano alzada** no está: poppler-glib no tiene cómo crearlo
    (ni en la 21.12 de Slackware ni en las más nuevas). Los que ya traiga
    el PDF se ven igual.
- **Completar formularios PDF** y guardarlos en el mismo PDF:
  - Los campos que se pueden completar se ven con un tono celeste; el
    puntero cambia encima.
  - Un clic en una **casilla** la marca o la desmarca; en un **botón de
    opción**, lo elige (y se desmarcan los otros del grupo).
  - En un **campo de texto** aparece un cuadro para escribir justo encima,
    con la letra a su medida (respeta el largo máximo y los campos de
    contraseña). *Enter*, *Tab* o un clic afuera lo dejan; *Esc* lo deja
    como estaba. En los de varios renglones, *Enter* es un renglón nuevo y
    *Ctrl+Enter* lo deja.
  - Las **listas** y los **combos** muestran sus opciones en un menú (las
    de selección múltiple, con casillas).
  - **Guardar** (*Ctrl+S*) escribe lo completado en el mismo PDF: primero
    a un archivo nuevo al lado y después lo pone en lugar del original,
    así un corte de luz a mitad de camino no lo rompe. *Guardar una copia*
    (*Ctrl+Mayús+S*) lo guarda con otro nombre (*examen (copia).pdf*) y
    deja el original como estaba.
  - Con cambios sin guardar, el título lleva un `*`; al cerrar o salir,
    pregunta (*Guardar*, *No guardar*, *Cancelar*), junto con los
    marcadores. Mientras haya campos sin guardar no se recarga solo, y
    *F5* pregunta antes.
- **Panel lateral izquierdo** (*F9*, o el botón *Panel*), con tres
  pestañas:
  - **Índice** (*Ctrl+Alt+1*): los capítulos y secciones del PDF, con su
    página; un clic lleva ahí. Se arma la primera vez que se mira.
  - **Miniaturas** (*Ctrl+Alt+2*): las páginas en chiquito, con su número;
    la de la página que se lee queda marcada y acompaña al scroll. Las
    dibuja el mismo hilo que las páginas, después de ellas, y solo las que
    se ven en el panel: un libro de 1000 páginas no llena la memoria.
  - **Marcadores** (*Ctrl+Alt+3*): un clic va al marcador; *F2* le cambia
    el texto y *Supr* lo quita.
  - *Ctrl+F6* lleva el teclado al panel y de vuelta a las páginas. El
    ancho del panel, si estaba abierto y la pestaña se recuerdan.
- **Barra de estado**: el nombre del archivo (con la ruta completa en el
  globito), el formato y el tamaño (*PDF 1.4 · 15,0 MB*), la hoja de la
  página que se lee (*A4, 210 × 297 mm*, *Carta*, *Oficio*, o apaisada),
  la página (con su rótulo, si tiene: *Página 12 (x) de 300*) y el zoom.
- **Marcadores con texto**, para volver a una parte del documento
  («Segunda ley de Newton», «Ejercicio 4: revisar unidades»):
  - *Ctrl+D* (o el botón *Marcador* de la barra compacta) agrega uno donde empieza lo que se
    ve, y el **clic derecho** sobre la página, justo a esa altura. Se
    escribe el texto y listo.
  - Cada marcador es una **cinta roja** en el margen de la página; con el
    mouse encima se ve su texto. Clic derecho sobre la cinta: cambiarlo o
    quitarlo.
  - Están en el menú *Marcadores* (pág. 7 — Ley de Hooke…), y
    *Alt+↓*/*Alt+↑* van al siguiente o al anterior.
  - *Administrar marcadores* (*Ctrl+B*): la lista, para ir (*Enter*),
    cambiar el texto (*F2*, o escribiendo en la lista) o quitar (*Supr*).
  - **No se guardan en el PDF, sino en DogReader**
    (`~/.config/dogreader/marcadores.ini`): el archivo no se modifica, así
    sirve con los PDF de solo lectura, los que te mandan y los que se
    vuelven a generar (un LaTeX recompilado conserva sus marcadores).
    Cada documento va con su ruta y una «huella» (tamaño y md5 del
    principio): si el PDF se mueve o se renombra, sus marcadores lo
    encuentran igual.
  - Se guardan con *Ctrl+S* (*Archivo → Guardar*). Al
    cerrar la ventana (o salir con *Ctrl+Q*), si hay cambios sin guardar,
    pregunta: *Guardar*, *No guardar* o *Cancelar*.
- **Recuerda dónde quedaste** en cada documento: la página, el zoom, el
  ajuste y la doble página (`~/.config/dogreader/historial.ini`, los
  últimos 300).
- **Se recarga solo** si el archivo cambia (por ejemplo, al compilar un
  LaTeX), en la misma página. Si queda a medio escribir, sigue mostrando
  el que había. *F5* recarga a mano.
- **PDF con contraseña**: la pide al abrir.
- **Pantalla completa** (*F11*; *Esc* sale).
- **Barra de herramientas** normal (íconos de 24 px con el nombre abajo,
  solo los botones de un clic que más se usan) o compacta (todos los
  botones, íconos de 16 px), con *Ver → Barra de herramientas compacta*
  (*Ctrl+Alt+H*), como en toda la familia.
- **Atajos de teclado** (*F1*): la lista de todos, armada a partir de los
  menús (así nunca queda desactualizada), más los de moverse y del mouse.
- **Archivos de más de 2 GB** también en 32 bits (`-D_FILE_OFFSET_BITS=64`).
- Recuerda el tamaño de la ventana, el ajuste, la doble página y la última
  carpeta en `~/.config/dogreader/dogreader.conf`.

<p align="center"><img src="data/screenshots/corregir.png" alt="Corregir: resaltado, subrayado, tachado, rectángulo y círculo" width="640"></p>

<p align="center"><img src="data/screenshots/formulario.png" alt="Un formulario completado" width="640"></p>

| Seleccionar texto | Buscar |
|---|---|
| <img src="data/screenshots/seleccion.png" width="390" alt="Texto seleccionado en tres renglones"> | <img src="data/screenshots/buscar.png" width="390" alt="Buscar: las coincidencias en amarillo y la actual en naranja"> |

<p align="center"><img src="data/screenshots/panel.png" alt="El panel lateral con el índice" width="640"></p>

<p align="center"><img src="data/screenshots/marcadores.png" alt="El menú Marcadores y la cinta de un marcador en la página" width="640"></p>

<p align="center"><img src="data/screenshots/doble.png" alt="Doble página, ajustada al alto" width="640"></p>

| Sin documento |
|---|
| <img src="data/screenshots/vacia.png" width="390" alt="DogReader sin documento"> |

## Dependencias

**Slackware 15.0** (32 o 64 bits)

| Paquete | Serie | Para qué |
|---|---|---|
| `gtk+2`, `glib2` | l | interfaz |
| `poppler`, `poppler-data` | l | leer y dibujar los PDF |
| `djvulibre` | l | DjVu |
| `libarchive` | l | cómics (CBZ, CBR, CB7, CBT) |
| `libtiff` | l | TIFF |
| `shared-mime-info` | l | reconocer los PDF en el diálogo de abrir |
| `xdg-utils` | x | abrir los enlaces de internet (respaldo de `xdg-open`) |
| `cups` | ap | imprimir (el diálogo también imprime a un PDF sin él) |
| `gcc`, `make`, `pkg-config` | d | compilar |
| `gettext-tools` | d | traducciones (opcional) |

Todo viene en la instalación completa de Slackware 15.0 (GTK+ 2.24.33,
GLib 2.70, poppler 21.12, djvulibre 3.5.28, libarchive 3.5, libtiff 4.3). DogReader no usa nada de GLib más nuevo que la
2.70 (`make check-glib` lo comprueba) ni de poppler más nuevo que la 21.12.

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config gettext libgtk2.0-dev libpoppler-glib-dev \
                 libdjvulibre-dev libarchive-dev libtiff-dev
```

## Instalar

La forma fácil, desde la carpeta del código:

```sh
./install.sh                  # compila e instala en /usr/local
./install.sh --deps           # además instala lo que falte (Debian/Ubuntu)
./install.sh --prefix /usr    # en otro lugar
```

`install.sh` detecta el sistema y revisa las dependencias. Si falta algo,
dice qué instalar; con `--deps` lo instala solo con `apt` en
Debian/Ubuntu. En Slackware no hace falta, porque ya viene todo. Pide la
contraseña de root (con `sudo` o `su`) solo para el paso de instalar.

Queda en el menú, en *Oficina*, con su ícono en todos los tamaños, y como
programa para abrir PDF (CrowFiler y el escritorio lo ofrecen en *Abrir
con*).

**A mano, con make**

```sh
make
sudo make install             # PREFIX=/usr/local por defecto
```

**Paquete de Slackware (SlackBuild)**

```sh
./install.sh --package
```

Eso usa `slackbuild/build-all.sh`, que arma el `.tgz` de DogReader con
`slackbuild/dogreader.SlackBuild` y lo instala con `upgradepkg`. Los
paquetes quedan en `/tmp`. El SlackBuild detecta solo si la máquina es
i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org, con `dogreader-0.1.0.tar.gz` en `slackbuild/`.

## Desinstalar

```sh
./uninstall.sh                # quita lo que instaló install.sh o el paquete
./uninstall.sh --purge        # además borra tu configuración (pregunta antes)
```

Si se instaló como paquete de Slackware, `uninstall.sh` usa `removepkg`
(también se puede correr `removepkg dogreader` directamente). Si se instaló
a mano: `sudo make uninstall`, con el mismo `PREFIX`.

`--purge` borra `~/.config/dogreader` (las preferencias, en qué página
quedó cada documento y los marcadores). Tus PDF no se tocan.

## Idiomas

| Idioma | Código |
|---|---|
| Español (rioplatense) | `es` |
| English (idioma base del código) | `en` |

DogReader usa el idioma del sistema (`LANG`). Para probar otro sin cambiar
nada:

```sh
LANGUAGE=en dogreader
```

Las traducciones están en `po/` y se compilan con `msgfmt` (paquete
`gettext-tools` en Slackware, `gettext` en Debian/Ubuntu). Sin él, el
programa se compila igual, pero solo en inglés. Si el idioma del sistema
no está en la lista, aparece en inglés. Las correcciones son bienvenidas:
se editan en `po/LANG.po` y se prueban con `make` y `./dogreader`. Para
agregar un idioma:

```sh
msginit -i po/dogreader.pot -o po/pt.po -l pt_BR.UTF-8   # crear y traducir
echo pt >> po/LINGUAS
make
```

Después de cambiar textos en el código, `make pot` actualiza la plantilla
y los `.po`.

## Atajos de teclado

| Tecla | Función | Tecla | Función |
|---|---|---|---|
| `Ctrl+O` | Abrir (cada PDF en su ventana) | `F5` | Recargar |
| `Ctrl+P` | Imprimir | `Ctrl+F` | Buscar |
| `F3` / `Mayús+F3` | Coincidencia siguiente / anterior | `Ctrl+C` | Copiar el texto seleccionado |
| `Ctrl+A` | Seleccionar todo | doble / triple clic | Seleccionar la palabra / el renglón |
| `Ctrl+W` | Cerrar la ventana | `Ctrl+Q` | Salir (todas las ventanas) |
| `Ctrl++`, `+`, `Ctrl+rueda` | Acercar | `Ctrl+-`, `-` | Alejar |
| `Ctrl+0` | Tamaño real | `Ctrl+1` / `Ctrl+2` | Ajustar al alto / al ancho |
| `Ctrl+3` | Doble página | `F11` | Pantalla completa |
| `Ctrl+RePág` / `Ctrl+AvPág` | Página anterior / siguiente | `Ctrl+Inicio` / `Ctrl+Fin` | Primera / última página |
| `Ctrl+G` | Ir a la página… | `Alt+←` / `Alt+→` | Atrás / adelante |
| `RePág` / `AvPág`, `Espacio` | Una pantalla arriba / abajo | `Inicio` / `Fin` | Principio / final |
| `←` / `→` | Página anterior / siguiente (si entra a lo ancho) | `Mayús+rueda` | De costado |
| `F9` | Panel lateral | `Ctrl+Alt+1` / `2` / `3` | Índice / miniaturas / marcadores |
| `Ctrl+F6` | Ir al panel lateral y volver | | |
| `Ctrl+D`, clic derecho | Agregar un marcador | `Ctrl+B` | Administrar marcadores |
| `Alt+↓` / `Alt+↑` | Marcador siguiente / anterior | `Ctrl+S` | Guardar (formulario y marcadores) |
| `Ctrl+Mayús+S` | Guardar una copia | `Ctrl+K` | Herramientas para corregir |
| `Ctrl+Alt+N` / `M` / `U` / `S` | Nota / resaltar / subrayar / tachar | `Ctrl+Alt+R` / `C` | Rectángulo / círculo |
| `Ctrl+Z` | Deshacer el último comentario | `Esc` | Volver a leer y seleccionar |
| `Ctrl+Alt+H` | Barra de herramientas compacta | `F1` | Atajos de teclado |

## Uso

```
dogreader                         # una ventana vacía
dogreader examen.pdf              # el documento, donde lo dejaste
dogreader juan.pdf maria.pdf      # una ventana para cada uno
```

## Plan

1. ~~Ventana, abrir, mostrar, scroll fluido (hilo aparte, caché de lo
   visible y las vecinas, primero en baja resolución), zoom, ajustar al
   ancho y al alto, doble página~~ ✔
2. ~~Panel lateral izquierdo con el índice (capítulos), las páginas en
   miniatura y los marcadores; buscar texto; seleccionar y copiar texto~~ ✔
3. ~~Imprimir (`GtkPrintOperation` con `poppler_page_render_for_printing`)~~ ✔
4. ~~Completar formularios PDF y guardarlos~~ ✔
5. ~~Comentarios: ver los que tiene el PDF y agregar los propios (nota,
   resaltado, subrayado, tachado, rectángulo y círculo), guardados en el
   mismo PDF, para corregir escritos escaneados y exámenes~~ ✔
6. Pulido, atajos de teclado (*F1*) y README

Fuera de plan, ya hechos: ~~marcadores con texto, guardados en DogReader~~ ✔,
~~otros formatos con lo que trae Slackware 15.0: DjVu (djvulibre), cómics
CBZ/CBR/CB7/CBT (libarchive) y TIFF de varias páginas (libtiff)~~ ✔

## Estructura

```
data/           logo (SVG y PNG de 16 a 256 px), lanzador .desktop y capturas
data/icons/make_icons.py  dibuja el logo, igual en toda la familia (make icons)
po/             traducciones (plantilla .pot y un .po por idioma)
slackbuild/     SlackBuild y build-all.sh para el paquete .tgz
install.sh      instalador; uninstall.sh lo deshace
src/main.c      arranque, argumentos
src/window.c    ventana: menú, barra de herramientas, barra de estado, abrir,
                recargar cuando el archivo cambia
src/view.c      la vista: disposición de las páginas, scroll, zoom, ajustes,
                doble página, enlaces, atrás y adelante
src/render.c    el hilo que dibuja las páginas: cola con prioridades,
                descarte de lo que ya no se ve
src/formats.c   DjVu, cómics y TIFF: abrir, dibujar, texto e índice
src/doc.c       el documento abierto (poppler), compartido con el hilo
src/text.c      el texto de las páginas: seleccionar, palabra, renglón, copiar
src/search.c    buscar: la barra de abajo y la búsqueda de a una página
src/print.c     imprimir con el diálogo de GTK
src/annots.c    corregir: crear, abrir, quitar y deshacer comentarios; colores
src/forms.c     completar formularios (casillas, opciones, texto, listas) y
                guardar el PDF (a un archivo nuevo y rename)
src/sidebar.c   panel lateral: índice, miniaturas (por el hilo de dibujo,
                solo las visibles) y marcadores
src/marks.c     marcadores: agregar, cambiar, quitar, el menú, Administrar
                marcadores y guardarlos en marcadores.ini (con la huella)
src/icons.c     íconos propios dibujados con cairo (ajustes, doble página,
                marcador, herramientas para corregir)
src/shortcuts.c Ayuda → Atajos de teclado, armada desde los menús
src/tbstyle.c   barra de herramientas normal o compacta (igual en la familia)
src/prefs.c     preferencias y en qué página quedó cada documento
```

## Ícono

Hay dos dibujos, los dos en `data/icons/make_icons.py`, el mismo archivo en
los ocho programas de la familia, así todos siguen siendo del mismo juego
(estilo GNUstep / WindowMaker: luz arriba a la izquierda, sombra suave y
contorno fino):

- **El ícono** (`dogreader.svg` y PNG de 16 a 256 px): una hoja roja con la
  esquina doblada y «PDF» en letras blancas (dibujadas, no son el logo de
  Adobe), en grande y llenando el cuadrado, con el sabueso chico abajo a la
  izquierda. De 16 a 24 px va sin el animalito y con el contorno más grueso.
  Es el de la ventana, la barra de tareas, el menú y el dock de WindowMaker:
  cada programa de la familia tiene su forma y su color, para reconocerlo de
  un vistazo.
- **El logo** (`dogreader-logo.svg` y PNG de 48 a 256 px): un sabueso
  rojizo de orejas largas colgando, arrugas en la frente y cachetes caídos,
  con el libro abierto. Va
  en *Ayuda → Acerca de* y en este README.

<p align="center"><img src="data/icons/hicolor/48x48/apps/dogreader.png" alt="ícono a 48 px" width="48" height="48"> &nbsp; <img src="data/icons/hicolor/24x24/apps/dogreader.png" alt="ícono a 24 px" width="24" height="24"> &nbsp; <img src="data/icons/hicolor/16x16/apps/dogreader.png" alt="ícono a 16 px" width="16" height="16"> &nbsp; &nbsp; &nbsp; <img src="data/icons/hicolor/64x64/apps/dogreader-logo.png" alt="logo" width="64" height="64"></p>
<p align="center"><sub>El ícono a 48, 24 y 16 px (como en la barra de tareas) y el logo.</sub></p>

Para retocarlos se edita ese archivo y se corre `make icons`.
Necesita `rsvg-convert` (librsvg, serie l de Slackware; `librsvg2-bin` en
Debian/Ubuntu). `python3 data/icons/make_icons.py --hoja logos.png` dibuja
los ocho juntos, íconos y logos.

## Apoyá el proyecto

Este programa y los demás de la familia son software libre, hechos en
Uruguay en mis ratos libres. Si te sirven y querés ayudar a que la manada
siga creciendo, podés hacer una donación por PayPal:

<p align="center"><a href="https://www.paypal.com/donate/?hosted_button_id=79X56QG5C8SQ6"><img src="https://img.shields.io/badge/Donar_con-PayPal-00457C?style=for-the-badge" alt="Donar con PayPal"></a></p>

También ayuda mucho avisar de errores, proponer mejoras o sumar una
traducción. ¡Gracias!

## Licencia

Código: GNU GPL v3 o posterior (ver `COPYING`). Copyright © 2026 Santiago Roland Alvarez (@asterismo).
Ícono: CC BY-SA 4.0.
