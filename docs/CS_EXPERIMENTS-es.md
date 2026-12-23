# Experimentos del hilo de comandos y validación automática

[English](CS_EXPERIMENTS.md) | [Español](CS_EXPERIMENTS-es.md)

Estos experimentos amplían los [controles de rendimiento](PERFORMANCE_EXPERIMENTS-es.md). Los valores del producto siguen siendo GPU 31, CPU 3 y paralelismo 3. La aceleración PE, las tres optimizaciones nuevas y sus diagnósticos quedan apagados hasta solicitarlos explícitamente. La instalación no arma campañas.

## PE y bloqueos por objeto

`pe_fast_sync=1` en `cpu-sync-experiments.txt` ahora puede convivir con `object_lanes=1`. Las máscaras CPU 3 y 7 son válidas para lanes. La función PE toma el propietario atómico existente y luego intenta acceso exclusivo a la barrera de vida útil. Si hay un lector activo, libera el propietario y vuelve a Wine; nunca duerme con FS de invitado. Libera la barrera antes de liberar el propietario/reentregar señales. La mutación de colas, cierre, vigilancia del servidor y atomicidad entre objetos mantienen su protección. Esta integración no permite que varias funciones PE modifiquen un objeto simultáneamente.

PE sigue limitado a PE32 nativo directo. El mundo de escritorio, traductor, PE64 y clientes en procesos separados mantienen sus rutas. Usá los marcadores solicitados/efectivos y hits de la corrida actual como evidencia.

## Controles nuevos

Cerrá el título completo antes de editar `/data/orbisdesk/cs-experiments.txt`:

```ini
version=1
codec_fixed=0
format_cache=0
weak_flush=0
trace=0
```

Sin archivo queda todo apagado. Un archivo presente debe tener cada clave exactamente una vez; valores inválidos, claves faltantes/desconocidas/duplicadas, bytes nulos, longitud excesiva y errores de lectura rechazan el archivo completo. Los controles aceptan solamente 0/1. Se fijan antes de arrancar dispositivos y mundos Wine. No modifican los cinco flags GPU, límite, FG ni preferencias guardadas.

| Control | Implementación | Límites |
| --- | --- | --- |
| `codec_fixed` | Especializa copias escalares verificadas de 1/2/4/8 bytes en el codificador PE WineVulkan existente. | Mismos bytes de transporte, comprobaciones de capacidad/solapamiento, ampliación y fallback para otros tamaños. Decodificación Unix y orden no cambian. |
| `format_cache` | FIFO por adaptador de hasta 128 consultas completas de formato de imagen de seis campos en DXVK x86 estándar. | Claves format/type/tiling/usage/flags/tipo de handle. Guarda límites completos y formato no soportado, nunca fallos transitorios. Llama al driver fuera del lock; consultas concurrentes pueden repetirse sin alterar resultados. Vive con el adaptador. |
| `weak_flush` | Aumenta de 6 a 12 el mínimo de chunks para indicaciones débiles de envío implícito de DXVK. | Indicaciones fuertes pendientes, flush/Present explícito, indicaciones fuertes, sincronización y fences mantienen la lógica original. Lotes mayores pueden perjudicar alimentación GPU/latencia y requieren validación en juegos. |
| `trace` | Identidad actual del hilo CS, tiempos inclusivos, conteos de codec/opcodes y evidencia de flush/caché. | Diagnóstico independiente optativo, apagado por defecto; los tiempos incluyen esperas y scopes anidados. |

Los cambios DXVK aplican al proveedor D3D9 x86 estándar recompilado, no a versiones alternativas/async ni a una build D3D11 nueva. El codec compartido Wine cubre consumidores existentes de batching PE32; incluir regresiones OpenGL/wined3d. No se omite ninguna instrucción, dibujo, barrera ni fence.

## Significado de las trazas

`PWCSCONFIG` registra los controles del lanzador. `PWCSIDENT` registra TID Wine, módulo y base actuales de cada hilo `dxvk-cs`; no trasladar IDs numéricos entre corridas. Correlacioná los TID CS decimales con IDs Wine hexadecimales de los informes CPU.

`PWCSCOPE` informa llamadas y nanosegundos transcurridos acumulados por hilo. Fases: 0 ejecución de chunks, 1 publicación de secuencia (incluye adquisición de mutex), 2 reciclaje, 3 consideración de flush D3D9, 4 consulta/caché de formato, 5 dibujo, 6 commit de estado gráfico, 7 bindings de recursos, 8 copia de buffer, 9 flush de lista Vulkan y 10 espera inactiva. Son scopes inclusivos: pueden anidarse y no deben sumarse como CPU exclusiva. Los contadores de usuario/kernel del hilo siguen siendo la fuente de uso CPU real.

`PWCSFORMAT` y `PWCSFLUSH` agregan hits/misses y motivos/decisiones de flush. Los informes están acotados por cantidad de operaciones. `PWCSCODEC` registra intentos, bytes y ticks QPC de encode/append por hilo, muestreados cada 1.024 llamadas; `PWCSOP` cuenta categorías estables del transporte (8 es codificación generada). Se informa inicialmente y cada 16.384 intentos. Fallos/intentos con arena llena no son trabajo GPU exitoso. `PWCSREPLAY` mide collect/replay de proceso, incluye sincronización y no es CPU exclusiva del driver. Los ticks incluyen frecuencia QPC. Los contadores son acumulativos y se reinician con la vida del hilo/proceso; conservar reinicios, no restar a través de ellos.

Para informes CPU de GTA, activá también trazas de rendimiento y seleccioná `GTAIV.exe` con `cpu-profile.txt`. El detalle CPU es independiente y no hace falta activarlo. Un nombre guardado solo no habilita perfiles. El trazado CS habilita logs info en el arranque directo; el modo silencioso mantiene configuración/errores mínimos y no lee relojes nuevos de diagnóstico. Medí perturbación con la misma build y trazas apagadas/activas/apagadas.

## Campaña automática

`csbench32.exe` reúne 20 casos de sincronización y cinco cargas D3D9: dibujos, uploads dinámicos, dos dispositivos independientes, creación repetida de texturas y cambios de viewport con consultas de evento/sincronización por lectura. Cada muestra gráfica verifica píxeles rojos/azules después de completar trabajo. Los tiempos gráficos son de encolado/finalización, no FPS presentados. Los percentiles CPU miden lotes de 256 operaciones, no cuadros.

Una repetición ejecuta 48 etapas de título nuevo tras una sola apertura manual: las 15 combinaciones no nulas PE/codec/caché/flush como control/candidato/control, y luego trazas CS apagadas/activas/apagadas con optimizaciones nuevas apagadas. Lanes y CS wake existentes siguen activos, máscara GPU 31 y límite/FG apagados. Las comparaciones de optimización mantienen trazas CS activas para verificar ejecución; el contraste final estima su perturbación. El perfilador GPU/por hilo permanece igual entre etapas. Se prepara una repetición por defecto para explorar; `--repeats 3` da 144 etapas para comprobar repetibilidad. Una sola repetición no es aceptación estadística.

```sh
python3 tools/cs-benchmark.py prepare --manifest /path/to/package-manifest.json --out reports/cs/new-session --repeats 1
# Solo después de instalar paquete/runtime coincidentes, comprobar escritorio y cerrar el título entero:
python3 tools/cs-benchmark.py arm --prepared reports/cs/new-session --host CURRENT_PS4_IP --title-closed
# Abrir OrbisDesk una vez; mantener encendida la consola hasta volver al escritorio.
# Después del aviso y de cerrar el título entero:
python3 tools/cs-benchmark.py collect --prepared reports/cs/new-session --host CURRENT_PS4_IP --out reports/cs/new-results
```

Al armar se verifican build/código instalados y hashes de benchmark/D3D9/WineVulkan/WoW64. El controlador guarda y restaura seis archivos byte a byte, incluida su ausencia original, y preserva ediciones externas. Una etapa fallida/interrumpida aborta y restaura al iniciar otra vez; no reintenta ni fabrica finalización. Otras campañas y arranques pendientes impiden armarla. Conservá fallos y prepará una sesión nueva.

La recolección exige finalización durable, identidad exacta de build/configuración/carga, evidencia nativa de PE/CS/caché/codec y muestras originales válidas. Intervalos CPU cortos se excluyen de todo su contraste control/candidato/control; deriva de controles mayor al 10% invalida la interpretación. Nunca se reparan archivos originales. Una ruta sin ejercitar se rechaza, no se presenta como resultado de optimización.

## Validación en juegos y aceptación pendiente

Usá la campaña para elegir candidatos y compará GTA IV en la misma build con flags nuevos apagados, candidatos individuales y combinación seleccionada. Conservá partida, duración jugable, recorrido, calentamiento/caché, renderer, resolución, Neo y presentación comparables. Repetí controles alrededor de candidatos. Compará FPS fuente, CPU por hilo identificado, evidencia de cuadros y eventos sobre 50/100 ms; resúmenes de cinco segundos no reconstruyen percentiles exactos de cuadros. Incluí una corrida equivalente sin diagnóstico para evaluar costo.

Comprobá escritorio/Inicio al salir, otro juego D3D9 PE32, rutas escritorio/Steam Big Picture/Home y procesos separados cuando corresponda. Cambios compartidos Wine también requieren PE64, wined3d/OpenGL y ciclos de cierre gráfico. Sanitizers host, píxeles de referencia Windows y módulos PS4 compilados son evidencias separadas; no demuestran aceptación PS4 ni más FPS. Esta implementación por sí sola no acepta un paquete completo nuevo ni una campaña física.

Para resumir scopes por hilo de una corrida completa: `python3 tools/analyse-cs-profile.py reports/run.log --out reports/cs-profile.json`. Conserva reinicios; no recorta el recorrido jugable ni convierte tiempos inclusivos en CPU exclusiva. Para CPU e intervalos de juego usá `tools/analyse-cpu-profile.py`; para FPS y tirones, `tools/perf-experiments.py`, con evidencia de presentación coincidente.
