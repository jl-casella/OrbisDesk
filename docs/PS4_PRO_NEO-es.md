# Modo PS4 Pro (Neo)

[English](PS4_PRO_NEO.md) | [Español](PS4_PRO_NEO-es.md)

Estado: **apagado por defecto y en pausa: en modo Neo todo invitado con Vulkan cuelga la GPU** ([#354](https://github.com/jl-casella/OrbisDesk/issues/354)). El paquete publicado no lleva el bit Neo, así que una PS4 Pro sigue corriendo OrbisDesk en modo base, como antes. No se afirma ninguna mejora de rendimiento: la comparación de FPS no se hizo, porque antes el cuelgue de abajo deja inutilizable el modo Neo.

Los resultados son de una sola consola: PS4 Pro (Baikal), firmware 12.50, GoldHEN, builds de prueba 06.52–06.63 (locales, basados en `dev`).

## Qué cambió

- `tools/orbis_package.py` recibe un argumento `attribute` para el campo `ATTRIBUTE` de `param.sfo` y define `SFO_ATTRIBUTE_NEO = 0x00800000` (bit 23). El valor por defecto sigue siendo `0`.
- `tools/build-wine-hardware.py --neo` pone ese bit; sin la opción el paquete no cambia. El manifiesto registra `sfo_neo`.
- `native/wine_hardware.c` escribe una línea `PWNEO` por arranque en el log de la corrida, después de la prueba de Vulkan:

```text
W303 PWNEO model=pro authentic_neo=1 has_neo=1 neo_mode=1 soc=0x740f10 cpu_hz=2100000000 gpu_hz=911000000 dmem=5368709120 cu=unread radv_cu=18 radv_se=2
```

| Campo | Origen | Significado |
| --- | --- | --- |
| `model` / `authentic_neo` | `sceKernelIsAuthenticNeo()` | `pro` (1) en hardware PS4 Pro, `base` (0) en una PS4 base |
| `has_neo` | `sceKernelHasNeoMode()` | Valor crudo; se registra, no se interpreta |
| `neo_mode` | `sceKernelIsNeoMode()` | 1 cuando este proceso corre en modo Neo |
| `soc` | `sceKernelGetMainSocId()` | Id crudo del SoC |
| `cpu_hz` | `sceKernelGetCpuFrequency()` | Frecuencia de CPU informada |
| `gpu_hz` | `sceGnmGetGpuCoreClockFrequency()`, buscada en el módulo GNM que cargó RADV | Reloj de GPU; `-1` si no se encontró el módulo o el símbolo |
| `dmem` | `sceKernelGetDirectMemorySize()` | Memoria directa que recibe el título |
| `cu` | — | Una aplicación no puede leer cuántas CU están activas, así que vale `unread` |
| `radv_cu`, `radv_se` | constantes | Lo que se le dice a RADV (ver abajo) |

- `native/hw_sink_gpu/hw_sink_gpu.c` y `platform/ps4/pw_wine_sink_ps4.c`: solo en modo Neo, el escritorio se sigue componiendo a 1280x720 y la GPU escala cada cuadro terminado a un buffer de VideoOut del tamaño de la salida antes del flip (ver "Imagen").

## Medido en la Pro

| Build | Bit Neo | PWNEO | Resultado |
| --- | --- | --- | --- |
| 06.52 | sí | `model=pro neo_mode=1 gpu_hz=911000000 dmem=5368709120` | Pantalla negra: fallaba cada flip |
| 06.55 | sí | igual | Escritorio, Steam y overlay bien; **NFS Most Wanted desde Big Picture colgó la GPU** |
| 06.56 | no | `model=pro neo_mode=0 gpu_hz=800000000 dmem=4831838208` | El mismo arranque de NFS Most Wanted desde Big Picture anduvo |
| 06.61 | sí | `model=pro neo_mode=1` | Escritorio, WFM, un juego de DOS, Buscaminas y SeaMonkey reproduciendo un video de YouTube bien; **vkcube colgó la GPU** |

El bit solo pone a una Pro en modo Neo: reloj de GPU de 911 MHz en vez de 800 MHz y 512 MiB más de memoria directa.

### Imagen

En modo Neo la salida era de 1920x1080, y `sceVideoOutSubmitFlip` de un buffer de 1280x720 falló con `0x8029001C` en todos los formatos probados (`A8R8G8B8_SRGB`, `A8B8G8R8_SRGB`, `A2R10G10B10`). Los mismos formatos a 1920x1080 sí se mostraron. En modo base la consola escala sola un buffer de 720p; en modo Neo no. Por eso, en modo Neo, el sink registra dos buffers lineales de 1920x1080 y copia escalando (`vkCmdBlitImage`, filtro lineal) el cuadro de 720p terminado, con el cursor y el overlay incluidos, al buffer que muestra.

RADV arma sus shaders de copia en la primera copia. Armados en el hilo del sink que presenta los cuadros, su compilador desbordó el stack chico de ese hilo (SIGSEGV en `nir_opt_varyings`, 06.54), así que se hace una copia al crear los buffers, en el hilo que arma los otros pipelines del sink (`PWSINK neo scanout_warm rc=0`).

Límite conocido: si falla el camino por GPU (`PWSINK gpu_draw_failed: CPU copy from now on`), la copia por CPU dibuja solo en los buffers de 720p, así que en modo Neo la pantalla queda congelada en su último cuadro. Eso pasó después del cuelgue de abajo.

### El cuelgue de la GPU

Con el bit Neo, NFS Most Wanted (32 bits, DXVK) iniciado desde Big Picture colgó la GPU en sus primeros dibujos: `radv/ps4: GPU hang? waiting for 4, completed 3, submitted 5`, con un reporte de cuelgue cuyo último buffer indirecto tiene dibujos y un `WRITE_DATA` que nunca se ejecutó. Sin el bit, el mismo arranque anduvo. vkcube se cuelga igual (`waiting for 3, completed 2, submitted 4`), así que no es algo de un juego: en modo Neo todo dispositivo Vulkan que crea un invitado se cuelga en sus primeros dibujos, mientras el escritorio, cuyo sink compone en la GPU con su propio dispositivo Vulkan, sigue andando. La causa no se conoce.

Descartado en la Pro (cada build se siguió colgando en el mismo envío; los builds 06.58–06.63 son experimentos locales y ninguno está en este cambio):

| Build | Cambio, solo en modo Neo | Resultado |
| --- | --- | --- |
| 06.58 | `RADV_DEBUG=nohiz` | Cuelgue |
| 06.59 | Decirle a RADV 4 motores de shaders y 36 CU, con la configuración de rasterizado de ps4-linux para `CHIP_GLADIUS` (`0x2a00161a`/`0x2e`) | Cuelgue |
| 06.60 | Leer `GB_TILE_MODE`/`GB_ADDR_CONFIG` con `COPY_DATA` desde un command buffer de la aplicación | La consola cerró la app: una aplicación no puede leer esos registros |
| 06.61 | Como 06.59, más 16 render backends (shadPS4 le da al modo Neo 16 pares de contadores de profundidad en vez de 8) | Cuelgue; también con `RADV_DEBUG=nofastclears` |
| 06.62 | Como 06.61, pero RADV no escribe `PA_SC_RASTER_CONFIG` y deja el valor que carga el sistema | Cuelgue |
| 06.63 | Como 06.62, más todas las superficies de color lineales (el reporte muestra `TILE_MODE_INDEX = 8`) | Cuelgue |

Así que el cuelgue no viene de la cantidad de motores, CU o render backends que ve RADV, ni de la configuración de rasterizado, HiZ, los borrados rápidos o el tiling de color. Sin probar: si en modo Neo a un segundo dispositivo Vulkan (el del invitado, creado después del del sink) le falta algún estado por contexto que el sistema prepara para el primero. Esa prueba necesita un sink sin GPU, y en modo Neo el camino por CPU congela la pantalla (arriba). El trabajo queda en pausa ahí.

### No se puede pedir el modo base

`sceKernelSwitchToBaseMode` (exportada por el stub `libkernel` del SDK, sin documentar) devolvió `0x80020001` (EPERM) al arrancar, y el proceso siguió en modo Neo. Así que un paquete con el bit no puede ofrecer una opción "apagado"; el modo base necesita un paquete sin el bit, que es el valor por defecto.

## Fuentes

- La posición del bit sale de `PSFAttributes` de shadPS4 (`src/common/elf_info.h`: `BitField<23, 1, u32> support_neo_mode`). Su `sceKernelIsNeoMode` devuelve verdadero solo cuando la consola es una Pro **y** el bit está puesto (`src/core/libraries/kernel/process.cpp`). La corrida en hardware de arriba lo confirma.
- El SDK OpenOrbis (v0.5.4) declara `sceKernelIsNeoMode`, `sceKernelHasNeoMode` y `sceKernelIsAuthenticNeo` en `include/orbis/libkernel.h`, y su stub `libkernel` las exporta junto con `sceKernelGetMainSocId`, `sceKernelGetCpuFrequency` y `sceKernelSwitchToBaseMode`.
- Sin confirmar: las páginas de psdevwiki sobre `param.sfo` y la PS4 Pro rechazaron el acceso automatizado (HTTP 403), así que no se revisó ahí la descripción oficial del bit ni algún bit relacionado de `ATTRIBUTE2`.

## Gráficos: RADV describe la GPU base

RADV corre sobre la GPU de la consola a través del winsys de PS4 (`src/amd/common/ac_ps4_drm.c`, la copia de Crema, armada por `tools/vk-h0/build-mesa.sh`). Sus respuestas a las consultas de amdgpu son constantes de la GPU base: `CHIP_BONAIRE` (GFX7), 2 motores de shaders, 9 CU por motor (18 en total), 8 render backends, 800 MHz y tablas fijas de `GB_TILE_MODE`/`GB_ADDR_CONFIG`. Nada de eso cambia en modo Neo.

- **Tiling**: el modo Neo agrega un tiling alternativo que se aplica solo a recursos cuyo descriptor pone el bit `alt_tile_mode` (shadPS4 `image_info.cpp`). RADV nunca lo pone.
- **Sin usar**: la configuración de rasterizado de RADV y su cantidad de motores describen dos motores. Decirle a RADV la topología de la Pro (4 motores, 36 CU, 16 render backends) y dejar la configuración de rasterizado del sistema se probó en el hardware (06.59–06.62) y no arregló el cuelgue, así que este cambio deja RADV como está.

## Prueba en consola (solo con `--neo`)

1. Iniciar OrbisDesk. La línea `PWNEO` del log en una Pro: `model=pro neo_mode=1`; `PWSINK neo output rc=0 1920x1080 scanout=1920x1080` y `PWSINK neo scanout_warm rc=0`. En una PS4 base, `model=base neo_mode=0` y ninguna línea `PWSINK neo`.
2. Escritorio: menú Inicio, Explorer, WFM, cerrar y volver a abrir. Buscar `radv/ps4: GPU hang?`, `VK_ERROR_DEVICE_LOST` y mosaicos mal dibujados o faltantes.
3. NFS Most Wanted desde Big Picture (el cuelgue conocido), y después el mismo juego desde el escritorio y desde su tile de inicio.
4. Juegos, cada uno desde el escritorio, Big Picture y su tile: un juego DXVK de 64 bits, uno DXVK de 32 bits, uno wined3d de 32 bits, uno wined3d de 64 bits si hay alguno instalado, y un juego con dos mandos si se puede.
5. Cierre de gráficos, dos veces: vkcube, glxgears y vkspin, cerrando vkcube primero.
6. Comparación de FPS, cuando nada se cuelgue: la misma escena del mismo juego, misma configuración, MangoHud activo, un minuto cada una, con y sin `--neo`. Anotar FPS promedio, 1% low, ocupación de GPU y carga de CPU. Usar un juego limitado por GPU y uno limitado por CPU.

Sin `--neo` el paquete es el de antes de este cambio más la línea `PWNEO`; el código del sink de arriba corre solo en modo Neo.
