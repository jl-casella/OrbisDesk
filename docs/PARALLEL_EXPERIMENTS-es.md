# Experimentos optativos de paralelismo en Wine y D3D9

[English](PARALLEL_EXPERIMENTS.md) | [Español](PARALLEL_EXPERIMENTS-es.md)

Ambos controles quedan activos por defecto en el producto. La receta produce los manifiestos separados de DXVK y benchmark antes de empaquetar. La combinación requiere validación en consola y no demuestra más FPS. `--no-parallel-experiments` sigue disponible para builds de diagnóstico.

## Controles y límites

El lanzador lee `/data/orbisdesk/parallel-experiments.txt` una vez por inicio completo del título:

```ini
version=1
object_lanes=1
cs_wake=1
```

Sin archivo se activan ambos controles. Ceros explícitos los desactivan. Claves desconocidas, duplicadas, faltantes o mal formadas rechazan el archivo. `object_lanes=1` requiere máscara CPU 3 o 7 en `cpu-sync-experiments.txt`: lock atómico y señales diferidas activos, sincronización PE optativa mediante la barrera de vida útil. Ver [experimentos CS](CS_EXPERIMENTS-es.md). Una combinación incompatible rechaza toda la configuración de paralelismo. Los flags no pueden cambiar dentro de un mundo Wine en ejecución.

| Máscara | Bloqueos por objeto | Coordinación de despertares CS |
| --- | --- | --- |
| 0 | Apagados | Apagada |
| 1 | Activos | Apagada |
| 2 | Apagados | Activa |
| 3 | Activos | Activa |

Wine utiliza 64 grupos de bloqueos por objeto y una barrera compartida de vida útil para esperas inmediatas de un objeto y operaciones simples sin esperas encoladas sobre eventos, semáforos y mutex. Grupos distintos pueden avanzar en paralelo. Un grupo ocupado, una espera encolada, vigilancia del servidor o un caso no admitido vuelve al lock global original. Creación, cierre, duplicación, abandono y coordinación entre múltiples objetos conservan acceso exclusivo. Las operaciones cortas difieren suspensión y terminación hasta liberar todas las barreras; no asignan memoria, duermen ni llaman al servidor mientras mantienen un bloqueo por objeto.

DXVK 2.7.1 ya intercambia colas bajo un mutex y ejecuta sus listas locales de comandos fuera de él. `cs_wake` agrupa notificaciones mientras el consumidor está ocupado y realiza las necesarias después de liberar el mutex de la cola. Mantiene el orden FIFO, el trabajo prioritario y el único contexto gráfico mutable. No ejecuta una secuencia ordenada de comandos D3D9 en varios núcleos. Sólo la `d3d9.dll` x86 estándar recompilada por separado incorpora este experimento; las versiones alternativas de DXVK no.

Los contadores `PWPARALLELWORK` y `PWDXVKPAR` permiten confirmar que la ruta seleccionada se ejecutó. Los contadores y la barrera adicional tienen un costo, que debe medir la campaña apagado/encendido.

## Productores y campaña automática

```sh
python3 tools/build-dxvk-parallel.py --source /path/to/pinned/dxvk --work /path/to/fresh/private/work
python3 tools/build-parallelbench.py
```

El productor DXVK comprueba el commit `c3dd74be6baec53786d4e064a572185b70347a17`, la limpieza de archivos versionados y los contextos exactos de transformación. Colocar su DLL y manifiesto en `out/dxvk-parallel/` antes de construir para hardware. El productor nunca modifica upstream. Las adaptaciones existentes de DXGI/pantalla completa y video D3D11 permanecen en su preparación habitual.

`parallelbench32.exe` combina los 20 casos de sincronización con trabajo fijo y tres casos D3D9: muchos dibujos pequeños, cargas dinámicas de vértices y dos dispositivos independientes con trabajadores concurrentes. Cada muestra gráfica registra tiempo de envío y trabajo terminado, incluida una lectura de vuelta que comprueba los píxeles del triángulo rojo y fondo azul. Son cargas fuera de pantalla, no FPS de presentación. Los cuantiles CPU describen lotes de 256 operaciones; los tiempos gráficos concurrentes describen cada trabajador, no el rendimiento total del trabajo.

El controlador nativo ejecuta `0/1/0`, `0/2/0`, `0/3/0`, tres veces: 27 inicios completos después de una sola apertura por el usuario. La máscara CPU permanece en 3, Copy activo, limitador y generación de cuadros apagados, y detalle CPU apagado. Guarda y restaura los cinco archivos originales de control y su ausencia. Conserva ediciones externas. Una etapa incompleta aborta la campaña en lugar de reintentar automáticamente. Los resultados deben vaciarse correctamente antes de escribir el marcador exacto de finalización; una referencia de host no puede escribir un marcador de finalización de hardware.

```sh
python3 tools/parallel-benchmark.py prepare --manifest out/perf-build-07.05/manifest.json --out reports/parallel-benchmark/new-session
# Después de transferir, instalar manualmente, iniciar correctamente el escritorio y cerrar el título completo desde PS4:
python3 tools/parallel-benchmark.py arm --prepared reports/parallel-benchmark/new-session --host CURRENT_PS4_IP --title-closed
# Abrir OrbisDesk una vez. Mantener la consola encendida hasta que regrese al escritorio.
# Después del aviso del usuario, recoger una vez:
python3 tools/parallel-benchmark.py collect --prepared reports/parallel-benchmark/new-session --host CURRENT_PS4_IP --out reports/parallel-benchmark/new-results
```

La activación comprueba el marcador de la build instalada y hashes remotos del ejecutable y DLL. La recolección requiere el marcador final de campaña y valida identidades, trabajo fijo, flags, uso de rutas, muestras y logs nativos de todas las etapas antes de comparar cada candidato con sus controles vecinos. Una deriva mayor al 10% entre controles vuelve esa comparación no apta para interpretación. Conservar evidencia fallida y usar una sesión nueva al repetir.

El análisis conserva una medición CPU corta como fallo de duración y excluye la comparación A/B/A completa de ese caso. Los otros casos validados permanecen disponibles. Nunca redondea el tiempo hacia arriba ni modifica muestras. El resumen informa por separado cuántas repeticiones están completas; una repetición faltante impide la elegibilidad completa.

## Aceptación

Los sanitizadores del host, pruebas de concurrencia, interrupciones del controlador y renderizado de referencia en Windows validan solamente sus alcances declarados. El arranque en consola, las 27 etapas y GTA IV siguen siendo pasos separados de aceptación en hardware. Comparar GTA IV en la misma build nueva, con los flags nuevos apagados y los seleccionados activos, usando la misma partida, recorrido, resolución, ritmo, ajuste FSR y calentamiento. Registrar FPS medios, CPU por hilo, percentiles de tiempo de cuadro y cantidades mayores a 50/100 ms. Una mejora del microbenchmark por sí sola no permite afirmar más FPS.

Los contadores requieren `trace=1`; el modo silencioso omite sus incrementos compartidos. El productor DXVK deja su DLL y manifiesto en `out/dxvk-parallel/`, modificable con `--out`.
