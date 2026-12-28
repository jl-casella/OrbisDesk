# Modo con traductor de 32 bits y ajustes del reinicio

[English](WOW64_TRANSLATOR_MODE.md) | [Español](WOW64_TRANSLATOR_MODE-es.md)

Estado: compilado y probado en el host; todavía sin validar en una consola.

OrbisDesk corre los programas de 32 bits como invitados del mundo de 32 bits de explorer, con `wow64native.dll`. Ese mundo comparte un solo backend de WoW64, así que un programa que necesita el traductor x86 de prospero-win (`wowprospero.dll`) tiene que correr solo, después de un reinicio. El caso que motivó esto es MDK (`MDKD3D.EXE`): con `wow64native.dll` falló durante la inicialización como invitado (run-0093).

## Elegir el traductor

La pestaña **Aplicaciones** de winecfg tiene una lista **Execution mode** para cada programa. La opción nueva es **Exclusive, x86 translator (32-bit)**, guardada como `translator` junto a los otros modos (`Software\OrbisDesk\Execution\<hash>\Mode` para la ruta de un EXE agregado, o `AppDefaults\<exe>\OrbisExecutionMode`; [`pw_execution_mode.h`](../platform/ps4/pw_execution_mode.h)). Se comporta como **Exclusive**: el programa cierra los programas del escritorio y corre solo. Un programa de 64 bits en este modo solo corre solo; el traductor se aplica únicamente al código de 32 bits.

Las instalaciones nuevas traen MDK configurado: el `user.reg` del paquete siembra `AppDefaults\MDKD3D.EXE` con `OrbisExecutionMode=translator` y `DllOverrides` `dxgi=native,builtin` ([`build-wine-hardware.py`](../tools/build-wine-hardware.py)), los mismos valores que escribe winecfg, así que el usuario los puede cambiar ahí. Una consola instalada antes también los recibe: `AppDefaults` pertenece a la consola, así que instalar el paquete o subirlo con [`upload-hardware.py`](../tools/upload-hardware.py) agrega las claves de `AppDefaults` que la consola todavía no tiene y conserva las que tiene, incluida la configuración de MDK que haya puesto el usuario. Una clave que el usuario borró después de una entrega anterior sigue borrada (`/data/orbisdesk/user-reg-delivered.json`).

## Ajustes del reinicio

El launcher ([`wine_hardware.c`](../native/wine_hardware.c)) no lee el registro. Justo antes de un reinicio, kernelbase ([`build-guest-hw.py`](../tools/build-guest-hw.py)) escribe `/data/orbisdesk/next-profile.txt` con lo que el reinicio necesita de los ajustes del programa:

- `cpu=wowprospero.dll` para un programa de 32 bits en el modo con traductor. El launcher pasa `--wow64-cpu=wowprospero.dll` y no pone `PW_NATIVE_SIGNALS`, que es de `wow64native.dll`.
- `dxgi=<orden>` cuando el programa tiene su propio reemplazo de `dxgi` en **Bibliotecas** de winecfg (`AppDefaults\<exe>\DllOverrides`). Si no, un programa que corre solo recibe el dxgi integrado de Wine (W267). El dispositivo Direct3D 11 de MDK es de DXVK y necesita el dxgi de DXVK (run-0155), así que se configura en winecfg y no en el launcher.

El launcher lee el archivo una vez, solo para el reinicio para el que se escribió, y lo borra en cualquier caso. El registro tiene `PWOPEN relaunch_profile` (kernelbase), y después `relaunch_profile cpu=… dxgi=…` y `wow64_cpu backend=… source=winecfg|default` (launcher).

## Sin segunda confirmación después de Jugar

Un programa que tiene que correr solo pregunta antes del reinicio ("Se cerrarán los programas abiertos. ¿Continuar?"). Arrancado desde Steam Big Picture, ese cartel quedaba detrás de la ventana de Big Picture, donde nadie podía contestarlo, y Jugar se colgaba (run-0126). El pedido de lanzamiento de Big Picture (`title-launch`) ahora termina con una línea `play`. Explorer, y `steam-open` cuando atiende los lanzamientos de un tile, ponen el id del hilo que llama en `PW_PS4_PLAY_CONFIRMED_THREAD` alrededor de ese `CreateProcessW` ([`pw_shell_open.h`](../platform/ps4/pw_shell_open.h)). kernelbase se saltea el cartel solo para ese hilo, una vez, y borra el valor, así otro invitado que arranque un programa en el mismo momento sigue viendo el cartel. Los pedidos de launchers en el proceso separado no llevan la línea `play` y siguen preguntando. El registro tiene `PWOPEN … accepted=play` y `PWLAUNCH play=1`. Si falla el inicio PE32 dentro del traspaso al helper de Rockstar, vuelve a `steam-open` sin reiniciar OrbisDesk directamente en el juego; ese reinicio perdería el helper activo y abriría el juego sin él.

## MangoHud

`mdkd3d.exe` se suma a `seamonkey.exe` en la lista de programas que nunca muestran MangoHud; ver [MangoJuice](MANGOJUICE-es.md).
