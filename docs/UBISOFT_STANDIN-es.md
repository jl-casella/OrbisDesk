# Launcher de Ubisoft: reemplazos sin conexión

[English](UBISOFT_STANDIN.md) | [Español](UBISOFT_STANDIN-es.md)

**Estado:** candidato de implementación. La compilación y las pruebas con Wine en la PC pasan. Todavía no se corrió en la consola.

## Por qué, y el límite

Algunos juegos de Steam también necesitan el launcher de Ubisoft (Uplay, hoy Ubisoft Connect). En OrbisDesk el launcher no corre: su versión vieja rechazó la forma del stub de llamadas al sistema de Wine, y su pantalla de inicio de sesión necesita un proceso de navegador con GPU que el proceso separado no tiene (consola, 2026-11-25: "Error at hooking API NtProtectVirtualMemory", y después el launcher sale con 0xdeadc0de). Las DLLs de la API de Ubisoft solas tampoco sirven: sin el canal del launcher nunca confirman el inicio de sesión.

El 2026-12-03 el usuario aprobó una excepción a la regla del proyecto de "no saltear DRM" para esto, con este alcance:

- **Solo estos juegos de Steam:** Assassin's Creed II (33230), Far Cry 3 (220240) y Far Cry 3 Blood Dragon (233270). Steam sigue verificando la propiedad: AC2 corre en modo Valve Steam (Online) ([STEAM_ONLINE-es.md](STEAM_ONLINE-es.md)), que usa el cliente propio de Valve.
- **Código propio de OrbisDesk:** las dos DLLs están escritas a partir del comportamiento documentado de las DLLs del launcher de Ubisoft. No se copia ni se descarga código de Ubisoft ni binarios de terceros. Los reemplazos le contestan al juego como lo haría el launcher después de un inicio de sesión sin conexión.
- **Ningún otro juego los ve:** cualquier otro juego no encuentra ningún launcher, como antes.

Playden para PS5 (0.13.0-beta.2) hace lo mismo con Far Cry 3 usando un paquete cerrado. OrbisDesk no usa ese paquete.

## Qué se instala

`tools/build-steam-hosted.py` compila dos DLLs de 32 bits con `i686-w64-mingw32-gcc` en `C:\orbis\ubisoft`:

| Archivo | Fuente | Lo usa |
| --- | --- | --- |
| `ubiorbitapi_r2.dll` | [native/ubisoft/orbit_r2.c](../native/ubisoft/orbit_r2.c) | AC2, que busca por nombre las exportaciones en C `MgOrbitdll*` en `<InstallDir>\ubiorbitapi_r2.dll` |
| `uplay_r1.dll` | [native/ubisoft/uplay_r1.c](../native/ubisoft/uplay_r1.c) | Far Cry 3 y Blood Dragon: las 113 exportaciones `UPLAY_*`, con los mismos nombres que la DLL del launcher |

Las dos comparten [native/ubisoft/ubi_common.c](../native/ubisoft/ubi_common.c): el log, los nombres de la cuenta y los archivos de partida.

## Cómo los encuentra un juego

Un juego busca el launcher en `HKLM\SOFTWARE\Ubisoft\Launcher` `InstallDir`; un juego de 32 bits lo lee desde `Wow6432Node`. `C:\orbis\steam-open.exe` escribe ese valor justo antes de cada Play ([orbis_steam_open.c](../native/steam/orbis_steam_open.c), `register_ubisoft`):

- **Un juego de la lista:** `InstallDir` = `C:\orbis\ubisoft\` en las dos vistas del registro.
- **Cualquier otro juego, o ningún juego:** el valor se borra si apunta a `C:\orbis\ubisoft\`. El valor de un Ubisoft Connect real queda como está.
- **Si faltan las DLLs:** no se escribe nada, y el resultado dice `missing`.

`--register <app>` (los otros modos, que corre antes de cada Play y al abrir el cliente) lo hace junto con el resto del registro de Steam. Los juegos en Valve Steam (Online) conservan el registro de Steam que escribe el host de Valve, así que para ellos Big Picture corre `--ubisoft <app>` (`ClaimSteamRegistration(app, true, true)` en [steam_bigpicture.inc.cpp](../native/steam/steam_bigpicture.inc.cpp)). La línea del log del cliente `PWSTEAM registry ...` termina con `ubisoft=standin|cleared|none|missing|failed`.

## Qué contestan los reemplazos

**Orbit API r2 (AC2):**

- Todas las exportaciones son `__cdecl`. Un listener es un objeto del juego cuyo slot 0 de la vtable es su único callback (`__thiscall`, el llamado saca los argumentos).
- `StartLauncher` devuelve false, que significa conectado, seguí corriendo. Toma el id de Uplay del juego para la carpeta de partidas.
- `GetLoginDetails` contesta en el `Update` siguiente con el nombre del usuario de Windows, contraseña vacía y sin clave de producto.
- `GetOrbitServer` contesta enseguida que no hay servidor (`INVALID_HANDLE_VALUE`). `GetNetworkTraffic` nunca contesta, como la DLL del launcher. `GetLocText` devuelve una cadena vacía.
- Las partidas funcionan como en el launcher: los éxitos se entregan desde `Update`, los fallos enseguida con error 3. El array `SavegameInfo` de la lista tiene elementos de 4 bytes y se libera justo después del callback.

**Uplay API r1 (Far Cry 3):**

- `UPLAY_Start` y `UPLAY_Startup` devuelven 0 (iniciado), y `UPLAY_Init` devuelve 1.
- `UPLAY_USER_IsOwned` devuelve 1 e `IsInOfflineMode` devuelve 1. `IsConnected` devuelve 0.
- El usuario es el de Windows. El id de cuenta es un valor fijo de relleno, y el e-mail, la contraseña, el ticket y las claves de producto están vacíos.
- Las partidas se completan enseguida (la DLL del launcher también las hace localmente). Se escribe el resultado del overlapped y después la marca de completado.
- **Lo que necesita los servidores de Ubisoft** (amigos, grupo, overlay, lista de logros, avatares, chat, tienda, partes del instalador): se contesta como la DLL del launcher cuando no llega al launcher. El overlapped termina con 2 y la llamada devuelve 0.
- **Lo que no espera respuesta** (ganar un logro, metadatos, presencia): sale bien y queda en el log.

## Partidas

Las partidas están en `%APPDATA%\OrbisDesk\Ubisoft\savegames\<id de uplay>\<slot>.save`, en el formato de archivo del launcher:

1. un `uint32` con el largo del encabezado (se escribe 0x224; se leen 0x204 y 0x404);
2. un `uint32` en 0;
3. 32 bytes opacos, que se conservan al reescribir;
4. el nombre, como 256 caracteres UTF-16;
5. los bytes del juego desde el offset 0x228.

Una escritura va a `<slot>.save.tmp`, que reemplaza a `<slot>.save` cuando el juego lo cierra. No hay sincronización en la nube: las partidas quedan en la consola.

## Diagnóstico

Los reemplazos agregan una línea por cada llamada de interés a `Z:\orbisdesk\ubisoft-standin.log` (`/data/orbisdesk/ubisoft-standin.log` en la consola), hasta 1 MiB: `PWUBI orbit_r2 StartLauncher uplay_id=... -> attached (offline)`, `PWUBI uplay_r1 Start ...`, `save open ...`, y cada llamada que solo funciona con conexión, por nombre. Nunca se escriben datos de la cuenta.

## Pruebas

`python3 tools/test-ubisoft-standin.py` (en WSL; `--wine` indica el Wine de la PC cuando el `.deps` del checkout no lo tiene):

1. compila las dos DLLs como lo hace el builder del paquete;
2. comprueba que sus exportaciones coincidan con los `.def` (24 nombres de Orbit y 113 de Uplay, los de las DLLs del launcher);
3. corre [tests/ubisoft_orbit_test.c](../tests/ubisoft_orbit_test.c) y [tests/ubisoft_uplay_test.c](../tests/ubisoft_uplay_test.c) bajo Wine.

Las pruebas cubren el momento de los callbacks, el inicio de sesión, la ida y vuelta de una partida con offset, el encabezado del archivo, la lista, el borrado, las reglas de slots y una llamada que solo funciona con conexión.

El comportamiento del registro con `--ubisoft` / `--register` se probó a mano con Wine en la PC: se escribe para 33230, se borra para otro juego, se conserva el valor de un launcher real y no se escribe nada sin las DLLs.

## Falta verificar

- En la consola: AC2 en modo Valve Steam (Online) llegando a su menú y guardando, y el log de arriba. Es la primera prueba.
- El id de Uplay de AC2, y si chequea los valores del inicio de sesión (su código está cifrado por SteamStub).
- Far Cry 3 y Blood Dragon no están instalados en la consola de prueba. Qué DLL importan (se espera un `uplay_r1_loader.dll` del juego que carga `<InstallDir>\uplay_r1.dll`) no está confirmado.
- Un arranque Online desde un tile de PS4 corre un `steam-open.exe` más (`--ubisoft`) por los pedidos de lanzamiento del título, como ya hace `--prepare-steam-host`.
