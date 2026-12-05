# Imágenes de disco y Agregar o quitar programas

[English](DISC_IMAGES.md) | [Español](DISC_IMAGES-es.md)

Estado: agregado el 2026-12-05. El lector se comprobó en la PC (`tests/test_disc_image_host.py`, y con imágenes hechas por otras herramientas); `disc-image.exe` se ejecutó con el Wine de la PC. Todavía no se probó en la consola.

## Qué obtiene el usuario

- **Agregar o quitar programas → Install...** (Inicio → Panel de control) muestra instaladores (`*instal*.exe`, `*setup*.exe`, `*.msi`) e imágenes de disco (`*.iso`). El archivo elegido se abre como cualquier archivo: un instalador se ejecuta y un `.iso` se monta.
- **Montar un `.iso`** (desde Install..., abriéndolo en File Manager o con Inicio → System Tools → **Mount Disc Image**): sus archivos pasan a ser la unidad **M:**, un CD-ROM con la etiqueta del propio disco. Si el disco tiene un programa de instalación (`open=` de `autorun.inf`, o `setup.exe`, `install.exe`, `autorun.exe` en su raíz), OrbisDesk ofrece iniciarlo.
- **Expulsar** (Inicio → System Tools → **Eject Disc Image**): M: desaparece y se borran sus archivos copiados. El archivo `.iso` se conserva.
- Una imagen a la vez. Montar otra pregunta antes de reemplazar la actual.
- **Big Picture** (2026-12-05): Ajustes → **Install a program or disc image** hace lo que hace Install..., desde la interfaz para mando, y **Eject disc image** está ahí mientras M: tiene un disco. Los juegos instalados de cualquiera de las dos formas se suman solos a la biblioteca de Big Picture, por sus accesos directos del Escritorio y de Inicio ([Steam Big Picture](STEAM_BIG_PICTURE-es.md#juegos-no-steam)).

## Cómo funciona

La consola no le da a un título ninguna forma de montar un archivo de imagen (no hay dispositivo loop), y el `mountmgr` de Wine no corre en el proceso único de OrbisDesk. Por eso "montar" copia los archivos de la imagen, una vez, y la unidad M: apunta a la copia.

| Parte | Qué hace |
| --- | --- |
| [`native/disc_image/disc_image.c`](../native/disc_image/disc_image.c) | Lee la imagen: UDF 1.02–2.60 (particiones tipo 1, sparable y de metadatos) cuando el disco lo tiene; si no, ISO 9660 a través de su árbol Joliet cuando lo hay. La etiqueta y el número de serie son los que Windows informa para el mismo disco, calculados como lo hace el `mountmgr` de Wine. No se lee: Rock Ridge, archivos intercalados de ISO 9660, UDF grabado por paquetes (VAT). |
| [`native/disc_image/orbis_disc_image.c`](../native/disc_image/orbis_disc_image.c) → `C:\orbis\disc-image.exe` | Copia los archivos a `Z:\orbisdesk\discs\extracting` con una ventana de progreso (Cancel detiene y borra la copia), comprueba antes el espacio libre cuando la consola lo informa, escribe `Z:\orbisdesk\discs\mounted.txt` (etiqueta, número de serie, sistema de archivos, ruta de la imagen) y renombra la carpeta a `mounted`, así M: nunca muestra un disco a medias. `/eject` la renombra y la borra. |
| [`platform/ps4/pw_wine_fs.c`](../platform/ps4/pw_wine_fs.c) | M: está siempre en la tabla de unidades, apuntando a `/data/orbisdesk/discs/mounted`. Aparece mientras esa carpeta existe (`GetLogicalDrives` prueba cada raíz, W105), así que aparece y desaparece con la copia; el vigilante de unidades de Explorer envía entonces `WM_DEVICECHANGE`. `pw_wine_fs_disc_image_fd` indica si un descriptor está en M:. |
| [`tools/build-wine-directory-ps4.py`](../tools/build-wine-directory-ps4.py) (`file.c` de ntdll) | Para un archivo o carpeta de M:, ntdll responde como Windows para un CD-ROM: `FileFsDeviceInformation` es `FILE_DEVICE_CD_ROM_FILE_SYSTEM` en un medio extraíble de solo lectura (`GetDriveType` da `DRIVE_CDROM`), y la consulta de `mountmgr` responde con la etiqueta, el número de serie y el sistema de archivos (`CDFS` o `UDF`) del disco, tomados de `mounted.txt`. Los instaladores que buscan su disco por la etiqueta lo encuentran. |
| [`tools/build-guest-hw.py`](../tools/build-guest-hw.py) | Compila `appwiz.cpl` (64 bits) con `*.iso` en el filtro de instaladores de Install.... |
| [`tools/build-wine-hardware.py`](../tools/build-wine-hardware.py), [`tools/make-start-menu.py`](../tools/make-start-menu.py) | Ponen `disc-image.exe` en `C:\orbis`, asocian `.iso` con él (`OrbisDesk.DiscImage`, "Mount", el ícono de unidad óptica) y agregan Mount/Eject Disc Image a System Tools. |

La copia necesita tanto espacio libre como ocupan los archivos del disco, y algo de tiempo: pasa por las llamadas de archivos de Wine. El log tiene una línea por paso, `PWDISCIMG open|mounted|eject|setup ...` (con las trazas de OrbisDesk activas), y cada paso queda también en `Z:\orbisdesk\discs\disc-image.txt`.

## Prueba en la consola

1. Inicio → Panel de control → Agregar o quitar programas → **Install...**. Elegir un instalador `.exe`: se inicia.
2. Install... otra vez, y elegir un `.iso` (cambiar el filtro a "All files" si no aparece): la ventana de progreso, luego "… is now drive M:" y la oferta de iniciar su programa de instalación.
3. File Manager muestra M: con la etiqueta del disco; sus archivos se abren.
4. Inicio → System Tools → **Eject Disc Image**: M: desaparece; `Z:\orbisdesk\discs` no tiene carpeta `mounted`.
5. El log de la corrida tiene `PWDISCIMG open`, `PWDISCIMG mounted ... renamed=1` y `PWDISCIMG eject removed=1`.
