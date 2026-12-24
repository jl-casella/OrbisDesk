# Actualizaciones de OrbisDesk

[English](RELEASE_UPDATES.md) | [Español](RELEASE_UPDATES-es.md)

## Diseño

El cliente de Steam Big Picture integrado empieza a comprobar si hay una versión nueva de OrbisDesk en segundo plano
durante el inicio, cuando la red y el paquete de certificados ya están listos. La comprobación no bloquea el inicio ni
la carga de la biblioteca. Si encuentra una versión nueva, aparece un pequeño aviso en la barra superior que
indica dónde encontrarla en Settings. Settings también incluye una fila **OrbisDesk updates** para comprobar
manualmente y descargar la actualización.

Solo se consideran publicaciones de OrbisDesk ya publicadas: se ignoran los borradores, los artefactos de CI y las
versiones con otras etiquetas. El flujo actual etiqueta las versiones beta publicadas como preliminares, así que esas
publicaciones sí son válidas. La versión más reciente debe tener la etiqueta `orbisdesk-NN.NN-<12-hex-SHA>` y un
archivo `OrbisDesk.pkg` con el resumen SHA-256 publicado.

El usuario confirma la descarga. Se guarda como
`/data/pkg/OrbisDesk-NN.NN-<12-hex-SHA>.pkg.part` durante la transferencia y solo pasa a `.pkg` después de verificar
el tamaño, los rangos y SHA-256. Las descargas interrumpidas se reanudan desde el archivo parcial. La aplicación no
instala el PKG; el usuario lo instala desde Package Installer de GoldHEN. Las URL y redirecciones se limitan a los
hosts de archivos de GitHub Releases.

## Estado actual del canal de versiones

Al implementar esta función, el flujo de publicación marcaba las versiones de OrbisDesk como preliminares. El
actualizador lee la lista de publicaciones en lugar del endpoint `releases/latest`, que solo incluye versiones
estables, así que puede ofrecer el paquete beta publicado y sigue ignorando los borradores.

## Canal de actualizaciones

Settings tiene una fila **OrbisDesk update channel** encima de **OrbisDesk updates**. Izquierda, derecha o Cruz la
cambian entre dos canales:

| Canal | Valor mostrado | Publicaciones consideradas | Se descarga como |
| --- | --- | --- | --- |
| Predeterminado | `RELEASES` | Publicaciones `orbisdesk-NN.NN-<12-hex-SHA>` hechas desde `main` (sin cambios) | `/data/pkg/OrbisDesk-NN.NN-<sha>.pkg` |
| Dev | `DEV BUILDS` | Publicaciones preliminares `orbisdesk-dev-NN.NN-<12-hex-SHA>` hechas desde `dev` | `/data/pkg/OrbisDesk-dev-NN.NN-<sha>.pkg` |

La elección se guarda en la consola como `/data/orbisdesk/update-channel.txt` (`channel=dev` o `channel=default`).
Si el archivo no existe o tiene un valor no reconocido, el usuario todavía no eligió: se usa el canal del paquete
instalado, `DEV BUILDS` para un build de dev y `RELEASES` para cualquier otro. Así, quien instala por primera vez un
build de dev bajado de GitHub sigue recibiendo builds de dev, y una consola con versiones publicadas se comporta
exactamente como antes. El constructor compila el canal dentro del paquete (`HW_DEV_BUILD`, a partir de
`ORBISDESK_RELEASE_CHANNEL`; los builds locales cuentan como versiones publicadas) y no se escribe nada hasta que el
usuario cambia la opción. Una elección guardada siempre tiene prioridad. **OrbisDesk updates** muestra la versión
instalada, con `(dev build)` si es un build de dev. El archivo es de la consola: ni los paquetes ni `tools/upload-hardware.py` lo escriben, así
que se conserva entre actualizaciones y subidas. No se puede cambiar mientras hay una comprobación o descarga en
curso. Un cambio borra el último resultado y comprueba enseguida el canal nuevo. La barra superior muestra
`DEV UPDATE NN.NN` para un build de dev. Cada canal ignora las etiquetas del otro.

Una publicación de dev existe solo después de un build exitoso. `Build PKG and release` lanzado sobre `dev` con
`publish` marcado ejecuta las mismas comprobaciones y el mismo build limpio del producto que `main`. Su trabajo de
publicación corre solo si todos los trabajos requeridos terminaron bien. Crea la etiqueta
`orbisdesk-dev-<NN.NN>-<SHA de 12 caracteres>` en el commit construido y una publicación preliminar en borrador
llamada `OrbisDesk dev NN.NN`, que nunca se marca como la última. El borrador se publica solo cuando el inventario
remoto de archivos y todos los resúmenes coinciden. Por eso un build fallido, cancelado o en curso no tiene
publicación, y el actualizador nunca lo ve. Los push a `dev` no disparan este workflow de producto. Las ejecuciones solo de build (`publish`
sin marcar) no publican nada. El `C:\orbis\licenses\SOURCE.txt` del paquete nombra la etiqueta de dev, porque el
workflow le pasa `ORBISDESK_RELEASE_CHANNEL=dev` al constructor del paquete. El publicador rechaza un paquete cuyo
`release_tag` registrado difiere de la etiqueta que crearía.

El canal dev aplica la misma verificación que el predeterminado: el archivo debe ser `OrbisDesk.pkg` en la URL de
GitHub esperada, con tamaño y resumen SHA-256 publicados; se verifican los rangos y se calcula el hash del archivo
completo antes de renombrarlo desde `.part`. Si falla la comprobación o la descarga, o si el tamaño o el hash no
coinciden, Settings lo informa y el build instalado queda como está. Nada se instala automáticamente.

La lista de publicaciones se lee de a 100 entradas por página, de la más nueva a la más vieja. La comparten los
bloques de dependencias precompilados y el otro canal. La comprobación conserva la versión válida más alta del canal elegido entre hasta cinco páginas y se detiene antes si una página tiene menos de 100 entradas. El orden por commit de GitHub no garantiza el orden de las versiones de paquete.

Los dos canales comparten el contador de versión SFO, que es el número de ejecución del workflow. Por eso las
versiones se pueden comparar entre canales. Al volver desde un build de dev más nuevo, el canal predeterminado
no encuentra una versión más nueva hasta que se publique.

## Cuándo comprueba

Esta primera implementación comprueba al iniciar el cliente Steam Big Picture integrado. No comprueba al iniciar solo
el escritorio de Windows, no se ejecuta de forma programada ni instala actualizaciones automáticamente.

## Validación y comprobación en consola

```sh
python3 tests/test_steam_release_update_host.py
python3 -m unittest discover -s tools/ci -p 'test_*.py'
```

La prueba host compila las funciones reales del actualizador con el parser JSON fijado, ASan/UBSan y respuestas HTTP/almacenamiento simuladas. Comprueba separación de canales, borradores/paquetes inválidos, preferencias ausentes o inválidas, escritura fallida, bloqueo durante operaciones, versiones entre páginas, errores de páginas y transferencia de propiedad del worker que termina inmediatamente. No publica ni descarga paquetes reales ni demuestra funcionamiento en PS4.

Pendiente en consola: abrir Settings, comprobar RELEASES por defecto (DEV BUILDS y `(dev build)` con un paquete de dev y sin elección guardada), cambiar a DEV BUILDS y verificar que persiste al reiniciar; comprobar que cada canal ofrece solamente sus publicaciones y que no cambia mientras comprueba/descarga. Con una publicación adecuada disponible, verificar descarga a /data/pkg, errores visibles y ausencia de instalación automática; volver a RELEASES y comprobar que escritorio y Big Picture siguen respondiendo.
