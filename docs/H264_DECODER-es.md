# Transform decodificador de H.264: msmpeg2vdec.dll con FFmpeg

[English](H264_DECODER.md) | [Español](H264_DECODER-es.md)

Algunos programas decodifican H.264 por su cuenta con el transform de Windows (`CLSID_MSH264DecoderMFT`, `msmpeg2vdec.dll`), en vez de pedirle a Media Foundation que reproduzca un archivo. World's End Club (Steam 1570020, Unity, 64 bits) lo hace a través de su middleware de video, y se cerraba con un error.

**Estado:** comprobado en el host contra el decodificador del propio Windows. Todavía no corrió en una consola, y World's End Club no se probó con él.

## Por qué fallaba

El `msmpeg2vdec.dll` de Wine solo crea el decodificador de `winegstreamer`. El runtime de la PS4 no tiene GStreamer, así que el programa no recibía ningún transform: el log de World's End Club tiene `h264_decoder_create GStreamer doesn't support H.264 decoding`, seguido de una lectura a través de un puntero nulo dentro de `cri_ware_unity.dll`. Que lo primero cause lo segundo es la explicación probable, no una confirmada.

## Qué incluye OrbisDesk

`tools/build-wmadmod-hw.py` construye `msmpeg2vdec.dll` para x86_64 e i386, junto con [wmadmod.dll](WMA_DECODER-es.md). Las dos usan las mismas `avcodec-pw-63.dll` y `avutil-pw-61.dll`, que ahora tienen el decodificador y el parser `h264` de FFmpeg e hilos de Windows.

- **`native/msmpeg2vdec/pw_h264_ffmpeg.c`**: el núcleo de decodificación, sin ninguna dependencia de Windows. Encola las muestras, las une en imágenes completas, las decodifica y copia los frames.
- **`native/msmpeg2vdec/h264_decoder.c`**: el `IMFTransform`. Los tipos de medio, los atributos y la información del stream son los de `dlls/winegstreamer/video_decoder.c` de Wine. Sus mensajes de log empiezan con `PWH264`.
- **`dlls/msmpeg2vdec/msmpeg2vdec.c` de Wine**, sin cambios: el objeto de clase y el registro. La fuente se fija por SHA-256.

`tools/build-wine-hardware.py` la pone en lugar de la DLL de Wine en `system32`/`syswow64` y en las carpetas builtin. El prefijo ya tiene el registro de Wine para este transform en las dos vistas; un prefijo que no lo tenga recibe las mismas claves.

### Los videos que reproduce Media Foundation

No usan este transform. El `winedmo` de OrbisDesk decodifica H.264 dentro del demuxer y entrega frames I420, así que al Source Reader no le queda nada por decodificar. Esa ruta no cambia.

## Qué hace

| Área | Comportamiento |
| --- | --- |
| Entrada | `H264` y `H264_ES`, en Annex-B. Una muestra puede tener una imagen completa o una sola unidad NAL. `MF_MT_MPEG_SEQUENCE_HEADER` se usa si está en Annex-B |
| Salida | NV12, YV12, IYUV, I420 y YUY2, en buffers de memoria, buffers 2D o superficies del dispositivo Direct3D del programa |
| Tamaño | El primer frame, y cualquier cambio de tamaño, recorte o rango, da `MF_E_TRANSFORM_STREAM_CHANGE`. El tamaño del frame es el codificado (1920x1088) y las aperturas de pantalla tienen la parte visible (1920x1080). Así se corrige un tamaño ausente o equivocado en el tipo de entrada |
| Orden y tiempo | Los frames salen en orden de presentación, con el tiempo y la duración de su propia muestra. Sin tiempos, se siguen uno a otro a la frecuencia del tipo de entrada |
| Drain y flush | Un drain entrega todos los frames pendientes. Un flush los descarta y conserva los parameter sets |
| Cola llena | Después de 16 muestras sin leer, `ProcessInput` devuelve `MF_E_NOTACCEPTING` |
| Datos dañados | Una imagen que no se puede decodificar se saltea, con un solo error `PWH264` en el log. FFmpeg disimula los daños menores |

### Lo que no admite

- **H.264 de 10 bits, 4:2:2 y 4:4:4:** `ProcessOutput` falla con `MF_E_UNSUPPORTED_FORMAT` y lo registra. No hay un clip de prueba para este caso.
- **Muestras con prefijos de longitud (`avc1`)** en vez de los códigos de inicio de Annex-B.
- **Decodificación por hardware.** Todo el trabajo lo hace la CPU, sin código ensamblador. Con un administrador de dispositivos Direct3D, los frames se copian a sus superficies.
- **Las otras exportaciones de `msmpeg2vdec.dll`** (`GetH264DecoderFunctionTable`, `CVIDEOfilter_CreateInstance`), que en Wine también son stubs.

## Velocidad

En la PC de desarrollo, un clip de 1920x1080 en perfil High de unos 18 Mbit/s tardó 20 ms por frame en un núcleo, y 8 ms con los cuatro hilos que usa el transform. Los núcleos de la consola son mucho más lentos, así que no se sabe si ahí 1080p se reproduce a velocidad completa. Con `MF_LOW_LATENCY`, los frames no se decodifican en paralelo, porque eso los retrasaría.

## Comprobado

- **Contra el decodificador de Windows 11, x86_64 e i386:** `tests/h264_mft_test.c` hace las mismas llamadas en Windows y en Wine del host, e imprime el tiempo, la duración, la longitud y el hash de la imagen de cada frame. Los clips tienen frames B, en 176x144, 320x180, 1280x720 y 1920x1080. En 22 de 29 casos todas las líneas son iguales. En otros dos, los frames son iguales y difiere el orden de las llamadas o los cambios de stream: un drain en el medio, y un cambio de formato de salida, donde OrbisDesk sigue los tests de Wine. Con los parameter sets solo en el tipo de entrada, Windows pierde las imágenes hasta el siguiente frame clave y OrbisDesk las entrega todas. Los otros cuatro tienen datos dañados o truncados, que cada decodificador disimula a su manera; la cantidad de frames es la misma.
- **Los tests de Wine para el transform de H.264, x86_64 e i386:** 19.351 comprobaciones y ninguna falla, salvo cinco que Wine marca como fallas esperadas y que ahora pasan. El test de Direct3D se salteó, porque el Wine del host no tenía driver gráfico.
- **Direct3D 11:** la DLL se cargó en el propio Windows, con un dispositivo real. Los frames son iguales que en buffers de memoria, en las dos arquitecturas.
- **El núcleo, con los sanitizers de direcciones y de comportamiento indefinido:** `tests/test_h264_decoder_host.py` compara 600 frames de `fixtures/h264/moving-blocks.h264` con los de Windows y le da al núcleo datos truncados y dañados, con drains y flushes en cualquier punto. Una corrida más larga, de 5.600 rondas, también salió limpia.
- **Reproducción existente:** los frames del Source Reader para un MP4 H.264 y dos archivos WMV, y los resultados de los tests de Wine del decodificador WMA, son iguales con las DLL de antes y de después de este cambio.

No se probaron streams entrelazados. Los clips son un patrón sintético en movimiento, hecho para estas pruebas con el codificador H.264 de Windows.

Para repetir el test del núcleo, primero hay que correr `tools/build-wmadmod-hw.py`, que desempaqueta FFmpeg:

```sh
python3 tests/test_h264_decoder_host.py
```

## Licencias

FFmpeg sigue siendo LGPL-2.1-or-later: no se activa ninguna opción GPL ni nonfree, y el builder se detiene si FFmpeg informa otra licencia. Ver [Terceros](../THIRD_PARTY-es.md) y [licencias del release](RELEASE_LICENSES-es.md).
