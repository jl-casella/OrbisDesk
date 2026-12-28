# Benchmark controlado de rendimiento Vulkan

[English](PERFORMANCE_BENCHMARK.md) | [Español](PERFORMANCE_BENCHMARK-es.md)

Este benchmark de desarrollo complementa los [experimentos independientes de rendimiento](PERFORMANCE_EXPERIMENTS-es.md). Mide cargas Vulkan fijas a través del loader Windows distribuido, Wine y RADV. Es un microbenchmark, no aceptación de juegos ni una calibración absoluta de GPU. La aceptación física debe corresponder al manifiesto exacto de compilación y a la evidencia guardada de esa corrida. Los cambios de configuración siguen siendo optativos, mediante una campaña armada explícitamente.

## Cargas y resultados

`fixtures/win32/perfbench64.c` se compila como `C:\orbis\perfbench64.exe`. Es una herramienta de desarrollo: no aparece en el menú Inicio del producto. Una actualización retira el acceso anterior de Graphics Tools. Para ejecutarlo manualmente, abrí `C:\\orbis\\perfbench64.exe` desde el administrador de archivos; ejecuta las cinco cargas bajo la configuración actual. Esa ejecución manual no cambia flags ni reinicia el título. Su campo de flags esperados es desconocido (`UINT32_MAX`) salvo que se indique explícitamente; los marcadores nativos del backend identifican los flags reales.

| Carga | Trabajo fijo por iteración medida | Objetivo |
| --- | --- | --- |
| `submit` | Ocho envíos consecutivos a la cola; cada uno rellena una parte disjunta de 128 KiB de un buffer de 1 MiB; un fence después del último envío. | `submit_batch` |
| `copy` | Un `vkCmdCopyBuffer2[KHR]` con 256 regiones contiguas de 4 KiB entre buffers distintos. | `copy_coalesce` |
| `update` | 2.048 llamadas `vkCmdUpdateBuffer` de 512 bytes que cubren 1 MiB. Cada llamada está por debajo del umbral inline de RADV de 1.024 bytes. | `stream_updates` |
| `upload` | La CPU copia un payload persistente de 1 MiB desde heap CPU normal a dieciséis buffers coherentes de 64 KiB mapeados; luego la GPU copia 1 MiB en total. Se prefiere un tipo de destino visible por CPU sin caché y se registra su asignación/tipo real. | `upload_onion` |
| `wait` | Treinta y dos rellenos GPU ordenados de 1 MiB, seguidos de una espera real de fence en CPU. | `wait_spin` |

Cada iteración también limpia y presenta una imagen de swapchain. Se prefiere presentación inmediata; se registra el modo real y hay que considerar un fallback FIFO al comparar. Se registran propiedades de memoria, tamaños de asignación, dispositivo y capacidades de timestamps. APIs necesarias no soportadas, cambios de tamaño/swapchains desactualizadas, timeouts, cancelación y diferencias en la lectura GPU hacen fallar la corrida en lugar de informar éxito. Cerrar la ventana o pulsar Escape cancela.

Se copia de vuelta y verifica el destino completo de 1 MiB después del calentamiento y después de medir. Esto comprueba la salida GPU real en esos límites, no cada cuadro intermedio. No requiere compilación de shaders/pipelines. Las muestras medidas se guardan en RAM y se escriben después de medir, conservando latencia de iteración CPU, intervalo opcional de timestamps GPU y tiempo de upload CPU. La capacidad máxima de muestras es explícita; alcanzarla hace fallar en lugar de truncar silenciosamente.

El esquema de carga 2 (07.01) corrige el origen de upload usado en 07.00: esa versión leía la entrada desde un mapeo Vulkan sin caché. El payload nuevo de heap CPU se inicializa fuera de la medición, se reutiliza durante calentamiento/medición y varía por índice de palabra; la lectura GPU valida cada palabra destino contra su posición correspondiente de origen. El log registra explícitamente `upload_source=cpu_heap upload_pattern=indexed-v1`. No compares cifras de upload antiguas y corregidas como un A/B de optimización: cambió la propia carga. El trabajo GPU emitido por Copy se mantiene.

La latencia CPU incluye acquire, grabación de comandos, envíos, encolado de present y finalización del fence. No es latencia de visualización en pantalla. El throughput de present también incluye lectura de queries, mensajes y actualizaciones del título de progreso. El tiempo GPU es el intervalo de timestamps de los comandos, no un porcentaje de uso calibrado independientemente. Los timestamps no soportados se registran como no disponibles, nunca como cero. Se calculan p50/p95/p99 por rango más cercano, media, máximo y contadores fijos de cuadros largos desde las muestras crudas. Son iteraciones medidas del microbenchmark, no percentiles de cuadros de GTA.

## Campaña automática A/B/A

El controlador optativo `native/hw_perf_benchmark.h` ejecuta **apagado → un flag encendido → apagado** entre inicios completos del título PS4, antes de crear RADV y fijar cada configuración experimental. La suite predeterminada `all` tiene quince etapas. El esquema de controlador 2 agrega `copy-onion` y entre una y cinco repeticiones; tres repeticiones de esa suite son dieciocho etapas, alternando Copy A/B/A con Onion A/B/A. Suite, repeticiones y progreso se conservan entre inicios. El tiempo predeterminado sigue siendo dos segundos de calentamiento y ocho de medición por etapa. El plan de repetición enfocado usa tres segundos de calentamiento y quince de medición; sus 324 segundos de cargas excluyen dieciocho inicios normales del título.

Sólo un `/data/orbisdesk/perf-benchmark/request.txt` explícito arma el controlador. Guarda el contenido del archivo de control de rendimiento existente (o su ausencia) antes de cambiarlo. Cada etapa completa debe dejar un marcador exacto de sesión/etapa/flags/caso; las etapas fallidas o interrumpidas abortan en el siguiente inicio. Se conserva el estado completo o abortado como evidencia. El control original se restaura al finalizar o abortar; si se modificó externamente, se conserva ese cambio. No se pisa un programa pendiente del usuario. No cambies manualmente los controles ni abras juegos durante una campaña armada. Un crash/bloqueo puede requerir cerrar y reabrir el título para restaurar.

La herramienta host no instala ni inicia el título PS4. Primero hay que compilar y transferir el paquete **y runtime** correspondientes, instalarlo, iniciarlo una vez y cerrarlo. `arm` verifica el último marcador de build/código de consola y el hash del EXE. Requiere confirmar explícitamente que el título está cerrado. Luego iniciá OrbisDesk una vez normalmente y dejalo avanzar; vuelve al escritorio después de la última etapa.

```sh
# Sólo preparación; sin acceso a consola. El manifiesto debe incluir el productor del benchmark.
python3 tools/perf-benchmark.py prepare --out reports/perfbench/campaign01

# Campaña enfocada con carga corregida: 18 etapas, disponible con esquema de controlador 2.
python3 tools/perf-benchmark.py prepare --out reports/perfbench/copy-onion-repeated \
  --suite copy-onion --repeats 3 --warmup-ms 3000 --measure-ms 15000

# Sólo después de instalar, iniciar una vez y cerrar el build correspondiente.
python3 tools/perf-benchmark.py arm --prepared reports/perfbench/campaign01 \
  --host CURRENT_PS4_IP --port 2121 --title-closed

# Después de finalizar/recibir feedback, recolectar una vez y validar la evidencia guardada.
python3 tools/perf-benchmark.py collect --prepared reports/perfbench/campaign01 \
  --host CURRENT_PS4_IP --port 2121 --out reports/perfbench/campaign01-results
python3 tools/perf-benchmark.py analyse reports/perfbench/campaign01-results \
  --out reports/perfbench/campaign01-results/analysis.json
```

Los resultados quedan en `C:\orbis\perf-benchmark` y el estado de campaña en `/data/orbisdesk/perf-benchmark`. Los IDs de sesión evitan sobrescribir resultados anteriores. El analizador rechaza archivos faltantes, identidad de finalización inválida, muestras truncadas, pacing/flags backend incorrectos, identidades de código mezcladas y marcadores de crash nativo. Recalcula estadísticas desde CSV en lugar de confiar en los percentiles resumidos. Informa cambios de latencia A/B/A y variación de la referencia; el umbral de variación es un diagnóstico, no significancia estadística. Revisá los contadores nativos de trabajo para comprobar que cada ruta objetivo se ejecutó antes de interpretar diferencias.

Para suites repetidas, el analizador informa cada triplete por separado, su número de repetición, la mediana del cambio de latencia entre repeticiones, consistencia de dirección y máxima variación de referencias. Valida esquema de carga y marcadores del origen para que no se mezclen silenciosamente muestras corregidas de upload con evidencia 07.00. Los planes antiguos completos siguen siendo analizables. Las pruebas del controlador cubren tanto la campaña histórica de quince etapas como la enfocada de dieciocho; las pruebas sintéticas del analizador son datos temporales de test, no evidencia de consola.

## Compilación y validación

### Suite de sincronización CPU para la candidata 07.04

`syncbench.c --cpu-suite` agrega una carga CPU separada; la suite Vulkan y los paquetes congelados 07.03/07.04 no cambian. `tools/build-cpu-syncbench.py` genera ejecutables PE32/PE64 con hashes independientes y manifiestos de compilador/fuentes. La campaña física usa **PE32 nativo directo** para que la máscara 7 pueda ejecutar la ruta PE. PE64 sirve como referencia/diagnóstico y no valida la aceleración PE.

Los veinte casos cubren:

| Grupo | Casos |
| --- | --- |
| Operaciones inmediatamente listas | Espera de evento manual, set/wait de evento automático, set/reset de evento, release/wait de semáforo, mutex recursivo, orden de wait-any, wait-all |
| Rutas normales obligatorias | Timeout cero, timeout finito, espera alertable, salida de estado previo no nula, acceso insuficiente, desborde de semáforo |
| Ciclo de vida y contención | Cerrar/recrear handles, mutex compartido con 2/4/6 hilos, eventos privados con 2/4/6 hilos |

El mutex compartido verifica el contador protegido; las operaciones comprueban retornos y estados reales. También debe pasar una prueba separada de abandono. Las esperas de terminación acotadas y un watchdog hacen fallar el ejecutable sin marcador de finalización exitosa si se cuelga. Cada muestra contiene 256 operaciones compuestas, con QPC fuera del lote y escritura fuera del bucle medido. El calentamiento usa hilos/objetos separados; el primer lote medido incluye los efectos de preparar objetos/caché nuevos. El CSV conserva cada lote e índice de hilo. Los resultados incluyen throughput, costo medio por operación compuesta y p50/p95/p99/máximo de **latencia del lote**. No son tiempos de cuadros ni percentiles de cola por operación. Las llamadas del guest no establecen por sí solas la seguridad de entrega de señales nativas; se mantienen las pruebas nativas de sanitizers/señales.

`tools/cpu-sync-benchmark.py` prepara 0/1/0, 1/3/1 y 3/7/3. Con tres repeticiones son **27 arranques completos y 540 casos medidos**; `--repeats 1` da nueve arranques y 180 casos. Este controlador externo prepara una etapa por vez sobre la 07.04 congelada; su controlador Vulkan automático existente no avanza etapas CPU. Hay que cerrar el título completamente entre etapas, armar la siguiente e iniciarlo normalmente. La preparación no consulta la consola, inicia el título ni cambia flags. Todavía no se aceptó ninguna campaña CPU en hardware.

```sh
python3 tools/build-cpu-syncbench.py
python3 tests/test_cpu_sync_benchmark.py
python3 tools/cpu-sync-benchmark.py prepare --manifest out/perf-build-07.04/manifest.json \
  --out reports/cpu-syncbench/campaign --session cpu0704 --repeats 3
# Solo después de completar 07.03 e instalar, iniciar y cerrar la 07.04 coincidente:
python3 tools/cpu-sync-benchmark.py arm-step --prepared reports/cpu-syncbench/campaign \
  --step 0 --host CURRENT_PS4_IP --port 2121 --title-closed
# Después del aviso del usuario de que terminó la etapa:
python3 tools/cpu-sync-benchmark.py collect-step --prepared reports/cpu-syncbench/campaign \
  --step 0 --host CURRENT_PS4_IP --port 2121
# Repetir para las etapas siguientes. Después de recolectar todas:
python3 tools/cpu-sync-benchmark.py analyse --prepared reports/cpu-syncbench/campaign \
  --out reports/cpu-syncbench/campaign/analysis.json
python3 tools/cpu-sync-benchmark.py restore --prepared reports/cpu-syncbench/campaign \
  --host CURRENT_PS4_IP --port 2121 --title-closed
```

El controlador guarda los controles originales de CPU, perfil, detalle y GPU; conserva los flags GPU (incluido Copy), exige trazas activadas/sin límite/FG cero y solo cambia la etiqueta de corrida GPU para correlacionar. Transfiere el ejecutable independiente y la solicitud de arranque con lectura de vuelta y backups. Rechaza arranques/campañas pendientes, etapas reutilizadas, controles modificados o una etapa previa sin recolectar. La restauración preserva cambios externos y recupera los bytes originales o la ausencia original. Ejecutar `restore` al terminar o interrumpir; es explícito, no automático al volver al escritorio.

Si faltan los tres archivos de resultados, `arm-step --retry-missing-results` permite repetir explícitamente esa misma etapa con el mismo ejecutable/flags en una carpeta nueva de salida. Exige título cerrado, una preparación previa completa y la etapa anterior validada; rechaza cualquier resultado existente o colección local parcial. Archiva el recibo previo y limita la recolección a logs nativos posteriores al reintento, conservando la evidencia del intento anterior. Un código de salida cero sin CSV/log/marcador de finalización no valida una etapa. Los resultados parciales requieren investigación en lugar de este reintento.

Las etapas nuevas usan `C:\orbis\cpu-sync-benchmark-sNN`; los reintentos agregan el sufijo `-rNN`. Los recibos existentes conservan sus rutas originales. Solo cambia dónde se guarda la salida, con el mismo ejecutable y trabajo medido; recolección/restauración siguen la carpeta registrada. La evidencia original de la carpeta compartida queda intacta.

`--retry-corrupt-csv` es una recuperación separada y acotada para un CSV guardado con bytes nulos. Exige originales locales/remotos idénticos, resúmenes de casos completos/exitosos y marcador de finalización, más coincidencia de lanzamiento/build/flags CPU nativos. Archiva los originales y logs nativos sin reparar muestras y repite la misma etapa en una carpeta nueva. No permite repetir un caso de corrección fallido ni aceptar los datos corruptos. Mantené la consola encendida y recolectá antes de una transición a reposo/apagado/reinicio.

El análisis rechaza referencias host, arquitectura/build/código/flags CPU o GPU incorrectos, finalización ausente, muestras faltantes/duplicadas, medición prematura y crashes nativos. Recalcula estadísticas e informa cada contraste A/B/A adyacente y su deriva, más la mediana entre repeticiones. Una deriva de baseline mayor al 10% deja esa comparación sin aptitud para interpretarla. La máscara 7 también requiere hits observados en `PWPEFAST`; la ausencia de contadores o cero hits no valida PE. Los contadores corresponden a la etapa, no a un caso individual. Las referencias Windows solo validan la carga; no validan flags PS4 ni predicen FPS de juegos.

`tools/build-perfbench.py` necesita un compilador MinGW, headers Vulkan y biblioteca de importación del loader Windows existentes. El builder de hardware lo invoca, verifica su manifiesto de fuentes, agrega el EXE, regenera Inicio y registra la identidad del productor/controlador. No reutiliza un benchmark descargado sin verificar. Seguí el [grafo normal de dependencias de compilación](../AGENTS-es.md#5-compilación-seguir-el-grafo-de-dependencias).

```sh
python3 tools/build-perfbench.py
python3 tests/test_perf_benchmark_host.py
python3 tests/test_perf_benchmark_analysis.py
```

Las pruebas host ASan/UBSan cubren las transiciones reales del controlador, restauración exacta, archivo original ausente, etapas interrumpidas/no coincidentes, preservación de cambios externos/programas pendientes y límites de percentiles. La aceptación física exige conservar manifiestos, muestras originales, marcadores de lectura GPU y logs nativos coincidentes. Una referencia Windows solo valida ese entorno. Los resultados del origen antiguo de upload no validan el esquema 2 corregido. El contador de espera de secuencia no cubre todas las esperas de fence/syncobj.
