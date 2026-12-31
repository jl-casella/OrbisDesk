# Auditoría de actualización de Playden y su runtime — 2026-12-31

[English](PLAYDEN-RUNTIME-UPDATE-AUDIT-2026-12-31.md) | [Español](PLAYDEN-RUNTIME-UPDATE-AUDIT-2026-12-31-es.md)

## Línea base

La línea base del código fuente es OrbisDesk `dev`, revisión `a6fef7587e1b8d3f8b41b763baafb24230a1c0e5`. El paquete conservado es `/mnt/obd-scratch/packages/OrbisDesk-08.42.pkg`, SHA-256 `da5441a3746f502df025cf2c2061ec19ea00b811b5ba8ed6779ea9fd842849dd`. Su manifiesto está en `/mnt/obd-scratch/repo/out/wine-hardware-w303/manifest.json` (SHA-256 `6bcd1ecab192b856b01a9fefe750c3cea54ab39cff77da01ed61f9485b67e8fd`); el SHA-256 de eboot es `48e681a2d5116c6f6fe7aec359ac1891bfed28d036ca83f26c103092372ad7f9`. El manifiesto fija Wine en `490f6d5dcbb2a5047345b8af88d114bbcaad69a8` e indica `hardware_status: pending` y `Wine_booted: false`. No se encontraron resultados representativos de consola; por eso es una línea base reproducible del artefacto, pero no una línea base conocida como funcional en consola.

## Comparación de fuentes

La fijación anterior de Playden PS5 era `fb74dbfd6bb96fc19a96afc1f48a4e40a885216b`; ahora se actualizó a `36ef88179bab5dbbb1bcc4119c7a85baba291e32` (integración `0.15.0-beta.2`), la cabecera remota observada durante esta auditoría. Playden PS4 Steam Host sigue fijado en `6b21ed26f974c53afd9a333a9e3f9b885f59b157` y no se actualizó. La cabecera PS5 referencia `leolobato/prospero-win` como submódulo. El repositorio PS4 está archivado y su mantenedor no es el mantenedor de OrbisDesk.

La fijación de Playden PS5 se actualizó en `dependencies.lock.json` y en los cuatro constructores Steam que validan esa revisión. Los directorios y archivos backend esperados por esos constructores existen en la nueva revisión. La línea PS5 también incluye muchos cambios de juegos, tiendas e interfaz específicos de PS5 y referencia otra identidad de Prospero; OrbisDesk no compila ese submódulo como parte del host Steam nativo. La fijación PS4 permanece igual. Wine sigue fijado en la revisión del manifiesto anterior; no se cambiaron las fijaciones gráficas. Aún falta compilar y validar el código Playden PS5 actualizado en host y consola.

## Adaptaciones de OrbisDesk y disposición

| Área | Adaptación actual | Disposición |
| --- | --- | --- |
| Preparación del código Playden | `tools/build-steam-s2.py`, `tools/build-steam-s3.py`, `tools/build-steam-s4.py` y `tools/build-steam-hosted.py` copian directorios seleccionados y aplican `native/steam/patches` a una copia de compilación | Conservar. Se actualizaron la fijación y las cuatro validaciones de revisión a la cabecera PS5 `36ef88179bab5dbbb1bcc4119c7a85baba291e32`; existen las rutas esperadas. Falta verificar la compilación. |
| Red de PS4 | `PLAYDEN_PLATFORM_PS5`, `native/steam/orbis/orbis_net_fix.h`, `storage_none.cpp`, adaptador de reloj e importaciones permitidas | Conservar. Aportan comportamiento del SDK y kernel de PS4; los cambios de PS5 no los sustituyen sin pruebas de compilación e importaciones en PS4. |
| Aplicación Steam | Interfaz de OrbisDesk, almacenamiento de sesión, integración de instalación, preparación de DLL de runtime y empaquetado | Conservar. No se aplicó un reemplazo. |
| Adaptaciones de Prospero/Wine | Entradas de parches generados, constructores PS4, listas de exportaciones y capas de servicios, entrada, gráficos, relocalización y diagnóstico | Conservar sin cambios. Como no se eligió otra revisión de Wine/Prospero, aún no corresponde asignar disposiciones de portación. |
| Fijaciones gráficas | Fijaciones existentes de Mesa/Vulkan y sus archivos | Conservar; no hay evidencia de que Playden requiera cambiarlas. |

## Puertas pendientes

El checkout existente no contenía resultados de consola que demostraran la línea base. No se compiló un runtime candidato, por lo que no se pueden comparar marcadores binarios, exportaciones, paridad del paquete, pruebas del host ni el manifiesto candidato. Tampoco hay resultados de consola para escritorio y mando, inicio de sesión Steam y juego, juegos nativos y traducidos, gráficos y audio, retorno al lanzador o transferencia entre procesos. La actualización de la fijación aún no se compiló ni validó en consola; no está promovida ni lista para una solicitud de cambios.

El siguiente paso es compilar y probar el código Playden PS5 seleccionado en host y PS4, registrar la suite de consola de la línea base y continuar con las puertas documentadas del candidato. Después hay que registrar la suite de consola de la línea base y continuar con la compilación completa y las puertas del candidato documentadas. El paquete indicado arriba queda disponible para restauración.
