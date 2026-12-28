# Controles de rendimiento

[English](PERFORMANCE_EXPERIMENTS.md) | [Español](PERFORMANCE_EXPERIMENTS-es.md)

Trece controles quedan activos por defecto: los cinco de GPU descritos aquí, atomic_lock, defer_signals y pe_fast_sync en [sincronización interna](INPROC_SYNC-es.md), object_lanes y cs_wake en [experimentos paralelos](PARALLEL_EXPERIMENTS-es.md), y codec_fixed, format_cache y weak_flush en [controles CS](CS_EXPERIMENTS-es.md). Todos conservan flags de desactivación. Ver los resultados medidos y límites de validación en controles CS; activarlos no demuestra una mejora general de FPS.

## Configuración GPU

El título y el helper Wine separado leen `/data/orbisdesk/perf-experiments.txt` al arrancar, antes de crear su primer dispositivo RADV. Cerrá el título completo de PS4 antes de cambiar controles. Sin archivo se usan estos valores:

```ini
run=product
trace=0
limit=keep
fg=keep
submit_batch=1
copy_coalesce=1
stream_updates=1
upload_onion=1
wait_spin=1
pipe_switch=0
raster_8rb=0
fast_qpc=0
vk_batch_run=1
vk_batch_stage=1
```

Cada optimización acepta `0` o `1`. Los controles GPU omitidos heredan los valores anteriores. Un cero explícito desactiva un control. Claves desconocidas o duplicadas, valores inválidos, líneas largas y errores de lectura rechazan toda la configuración y apagan todos ellos. Se permiten líneas vacías y comentarios con `#`. `run` admite hasta 48 letras ASCII, dígitos, guiones o guiones bajos.

`limit` admite `keep`, `off`, `30` o `60`; `fg` admite `keep`, `0` o `1`. Por defecto conservan las preferencias de presentación guardadas. Para comparar sin límite, indicá `limit=off` y `fg=0`; el juego puede imponer su propio límite o vsync. El helper no implementa limitador ni generación de cuadros. Los valores predeterminados no modifican preferencias guardadas.

| Flag | Cambio | Límite |
| --- | --- | --- |
| `submit_batch` | Agrupa envíos GNM ya encolados. | Hasta 8 trabajos y 64 IB; nunca espera para acumular ni cruza límites de dispositivo/contexto/flip. Conserva fences y manejo de fallos por trabajo lógico. |
| `copy_coalesce` | Une regiones adyacentes dentro de una copia de buffer. | Conserva orden y bytes; rechaza huecos, desbordes, copias sobre el mismo buffer y cadenas de extensiones. Conserva barreras. |
| `stream_updates` | Usa asignación de upload RADV y copias GPU para actualizaciones pequeñas. | Conserva vida útil y sincronización; las copias extra pueden empeorar el rendimiento. |
| `upload_onion` | Usa Onion coherente con caché CPU para asignaciones GTT explícitamente USWC de hasta 256 KiB. | VRAM, asignaciones mayores y las ya cacheadas conservan su ruta. El beneficio depende de la carga. |
| `wait_spin` | Gira con PAUSE hasta 20 microsegundos antes de dormir. | Conserva comprobaciones de estado y vencimiento; el giro puede competir con otros hilos. |
| `pipe_switch` (apagado por defecto) | Un cambio de pipeline gráfico enlaza y emite sólo los shaders que cambian, en vez de todos. | Nunca con teselado, mesh, prólogos ni epílogos; los descriptores y push constants se conservan sólo si ambos pipelines los ubican igual; el cambio posterior a command buffers secundarios enlaza todo. GTA IV en una PS4 Pro no mostró una mejora medible. |
| `raster_8rb` (apagado por defecto) | Usa los 8 render backends en vez de 4 cuando RADV maneja 2 motores gráficos: una PS4 base, o una Pro con PS4 PRO MODE apagado. | No cambia nada con PS4 PRO MODE prendido, que ya usa 8. Sólo ayuda a programas limitados por la salida de píxeles. No se probó en una PS4 base ni se midió la velocidad. |
| `fast_qpc` (apagado por defecto) | `QueryPerformanceCounter` de los programas de 64 bits lee el contador de la CPU, sin llamada al sistema. | Se compara con el reloj de Wine unas cuatro veces por segundo; si no coincide, no se usa. Nunca devuelve un valor menor que el anterior. Los programas de 32 bits no cambian. Todavía no se midió en consola. |
| `vk_batch_run` | Las llamadas Vulkan de programas de 32 bits que un hilo hizo seguidas pasan juntas por el [lote de llamadas](../tools/wine_vk_batch_run.py): una sola búsqueda en los anillos de los hilos, una copia y una comprobación de formato para todas, en vez de una de cada por llamada. | No cambian el orden global de las llamadas, el formato ni los controles de cada llamada antes de ejecutar cualquiera. Los programas de 64 bits no cambian. [Comparado en la PC con el código original](../tests/test_vk_batch_run_host.py), también con varios hilos. En una PS4 Pro (12.50), una vuelta de GTA IV apagado y otra prendido, con la misma build y recorrido: de 27,7 a 31,1 fps en la ciudad y de 30,5 a 25,4 ms por cuadro en el hilo que lo limita. |
| `vk_batch_stage` | Las llamadas Vulkan de programas de 32 bits se escriben una sola vez, [directo en el lote que se ejecuta](../tools/wine_vk_batch_stage.py), en vez de pasar por el buffer del hilo, su anillo y el lote. Mientras está prendido reemplaza el camino de `vk_batch_run`. | Todos los hilos comparten ese buffer con un candado corto, así que el orden de las llamadas sigue siendo exacto entre hilos; si muchos graban a la vez, se esperan entre sí. No cambian el formato ni el control de cada llamada antes de ejecutar cualquiera. Los programas de 64 bits no cambian. [Comparado en la PC con el formato original](../tests/test_vk_batch_stage_host.py), también con varios hilos. En una PS4 Pro (12.50), una vuelta de GTA IV apagado (con `vk_batch_run`) y otra prendido, con la misma build y recorrido: de 30,4 a 32,3 fps en la ciudad y de 25,8 a 22,3 ms por cuadro en el hilo que lo limita. |

Se conservan el worker de envío asíncrono, la identidad/protección de ventana de caché de shaders, la política de descriptores, los controles Neo y la sincronización interna existente. No se omite ningún dibujo, instrucción, espera ni fence. Los flags no debilitan la identidad de fuentes/caché gráfica.

## Prioridades de hilos de Windows (`thread_prio`, apagado por defecto)

Sin este control, todos los hilos de los programas corren con la prioridad normal de la consola, pida lo que pida `SetThreadPriority`. Con `thread_prio=1` en el mismo archivo, algunos de esos pedidos llegan a la consola. El objetivo es tener menos tirones y cortes de audio, no subir el promedio de FPS. Todavía no se probó en consola. Con `thread_prio=0`, o sin la línea, todas las prioridades quedan como antes.

La consola siempre ejecuta el hilo listo con el número más chico y no les da nada a los demás hasta que ese espera. El escritorio, el servidor de Wine y todos los juegos comparten un proceso, por eso el rango es angosto:

| Prioridad | Hilos |
| --- | --- |
| 650 | Hilo de envío de RADV, como antes |
| 670 | Servidor de Wine, mando/mouse/teclado, mezclador de audio, presentador |
| 690 | Hilos `TIME_CRITICAL` de los programas |
| 695 | Hilos `ABOVE_NORMAL` y `HIGHEST` de los programas |
| 700 | Todo lo demás, incluidos `BELOW_NORMAL`, `LOWEST` e `IDLE` |

- **Dos hilos elevados como máximo**, contando todos los programas juntos: primero los de tiempo crítico y después los más antiguos. El título tiene seis núcleos, así que los hilos normales conservan el resto.
- **Nada por debajo de lo normal.** Un hilo rebajado podría tener un lock del proceso compartido mientras los hilos normales que lo necesitan ocupan todos los núcleos. Windows sale de eso subiendo el hilo; la consola no.
- **El servidor va primero.** Un hilo elevado espera a un servidor que ningún hilo de un programa puede frenar. No se eleva ninguno hasta que el servidor está en 670, y todos vuelven a lo normal si no se puede ajustar un hilo de servicio.
- **No se eleva ninguno mientras haya un hilo fijado a menos de cuatro núcleos**, porque podría quedar trabado detrás de uno elevado. Es el caso de Need for Speed Underground 2, fijado a un núcleo.
- **Se ignora la clase de prioridad del proceso**: un solo proceso del servidor contiene todos los programas, así que los movería a todos.
- **Los programas en un proceso separado** conservan sus prioridades; para ellos sólo cambian los servicios compartidos.

`PWPRIO configured` indica si está prendido, `PWPRIO service` nombra los hilos de servicio y hasta 64 líneas `PWPRIO` registran los cambios. Las reglas están en `platform/ps4/pw_thread_priority.h`.

## Diagnóstico y benchmarks

Trazas, perfiles y contadores de investigación quedan apagados por defecto. `trace=1` activa explícitamente resúmenes acotados de rendimiento/backend. Los controles explícitos de trazas verbosas siguen separados. `trace=0` conserva errores y marcadores mínimos de arranque/configuración. El modo silencioso evita relojes de diagnóstico e incrementos de contadores compartidos de investigación.

`PWEXPERIMENT` identifica controles solicitados y `PWEXPBACKEND` los efectivos y la identidad de fuentes compiladas. El diagnóstico incluye `PWEXPWINDOW`/`PWEXPWORK`, `PWPERF`, `PWPRESENT`, `PWQUEUE` y `PWTHREADPERF`. Los contadores son acumulativos: restá instantáneas. Tiempo de pared CPU no es tiempo de ejecución GPU, y resúmenes de cinco segundos no dan percentiles por cuadro.

`/data/orbisdesk/cpu-profile.txt` contiene un nombre de ejecutable, como `GTAIV.exe`, para perfilar PE32 nativo directo. También requiere trazas de rendimiento activadas: el nombre guardado solo no activa perfiles. Se excluye el traductor. `/data/orbisdesk/cpu-detail.txt` acepta exactamente `1` con LF/CRLF opcional y además requiere trazado de operaciones. Activa informes acotados de identidad de hilos, esperas y muestras del lock (`PWTIDENT`, `PWWAITDIAG`, `PWWAITSAMPLE`, `PWLOCKDIAG`). Cerrá el título entre configuraciones. Los intervalos nativos incluyen bloqueos y no representan costo CPU.

El [benchmark Vulkan](PERFORMANCE_BENCHMARK-es.md) y la [campaña paralela automática](PARALLEL_EXPERIMENTS-es.md) siguen requiriendo activación explícita. Ninguna campaña arranca por defecto. Compará trabajo fijo e identidades equivalentes, repetí controles alrededor de candidatos, conservá evidencia fallida y evaluá deriva. Validá juegos por separado con la misma partida, recorrido, calentamiento, resolución y presentación, comprobando el escritorio al salir.

```sh
python3 tests/test_perf_product_defaults.py
python3 tests/test_perf_experiments.py --archive /path/to/mesa-26.0.8.tar.xz --crema /path/to/Crema/port/mesa/ac_ps4_drm.c
python3 tests/test_thread_priority_host.py
python3 tests/test_cpu_profile.py
python3 tests/test_cpu_detail_host.py
python3 tools/perf-experiments.py --help
```

Los controles host usan funciones transformadas reales bajo sanitizers. `tools/check-perf-experiments-build.py` compila privadamente tres unidades Mesa y cuatro nativas con recetas fijadas existentes. Ninguno demuestra aceptación en consola ni FPS de juegos.

## Integración de compilación

Las transformaciones canónicas Mesa, adaptadores nativos y valores predeterminados forman parte de las identidades de productores/caché. La inicialización interna usa el adaptador once Wine de cuatro bytes y almacenamiento de atributos de mutex del tamaño de puntero, en lugar del almacenamiento SDK incompatible. Los productores rechazan imports once directos; pruebas ABI positivas y negativas conservan la reproducción del fallo.

Para paquetes pequeños de desarrollo usá `--package-name OrbisDesk-dev-perf-build.pkg --runtime-outside-package`. El paquete normal sigue siendo `OrbisDesk.pkg`. El empaquetado Linux aislado puede usar `ORBIS_PACKAGE_STAGE` y `ORBIS_PACKAGE_BRIDGE` con `tools/package-windows-bridge.ps1`; sigue requiriendo validación real del paquete. Transferí el runtime requerido además del paquete.
