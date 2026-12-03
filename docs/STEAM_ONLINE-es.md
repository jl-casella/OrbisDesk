# Modo de lanzamiento de Steam Online nativo

[English](STEAM_ONLINE.md) | [Español](STEAM_ONLINE-es.md)

**Estado:** implementación candidata; compilan el host y el adaptador, y pasan las pruebas locales del menú de modos. Falta compilar el paquete PS4 completo y probarlo en la consola.

## Objetivo y límites

OrbisDesk conserva su interfaz Big Picture, autenticación, biblioteca e instalador de depots nativos. No ejecuta el cliente de escritorio de Valve ni le pide a Steam instalar juegos. Para iniciar un juego elegido, ejecuta un pequeño helper Windows junto al juego. El helper carga los archivos `steamclient.dll` oficiales actuales de Valve, inicia sesión con la cuenta ya autenticada en OrbisDesk y permanece activo mientras corre el juego. El juego usa los DLL de Steam que ya tiene instalados. El objetivo es habilitar la red de Steam y las comprobaciones legítimas de propiedad/suscripción mediante el cliente real de Valve.

Esta es la arquitectura de Playden PS4 portada a OrbisDesk. El host y el instalador de los archivos del cliente Valve están fijados en `dependencies.lock.json` como `playden-ps4-steam-host`, revisión `6b21ed26f974c53afd9a333a9e3f9b885f59b157`. El código SteamKit de Playden PS5 sigue siendo referencia para la cuenta nativa y la capa HTTP de OrbisDesk. gbe_fork continúa como opción de compatibilidad independiente; Online no lo usa.

## Secuencia de lanzamiento

1. En Big Picture, se elige **Valve Steam (Online)** para un juego de Steam. Los juegos SteamStub recomiendan este modo. En él, Jugar también está disponible para un juego SteamStub: el cliente de Valve corre junto al juego, así que el bloqueo SteamStub de los otros modos no se aplica.
2. Al elegir Jugar, OrbisDesk confirma que hay una cuenta iniciada y que el cliente de Valve ya está instalado y completo para este host, sin usar la red. Jugar nunca descarga el cliente. Si falta, el juego no se inicia: un mensaje indica que primero hay que descargar el cliente de Steam (unos 60 MB, una sola vez) y ofrece **Download**, o **Queue download** si hay un juego descargándose. El cliente aparece entonces en **Downloads** como una entrada propia, con su progreso, su velocidad y Cuadrado para detenerlo. Solo corre una descarga a la vez: un cliente en cola empieza cuando termina la descarga actual, y Cuadrado en la fila en cola la quita. Mientras el cliente se descarga o espera, Jugar en un juego Online lo indica y remite a Downloads. Al terminar la descarga, una página de resultado dice que el cliente está listo, o por qué falló.
   La descarga toma el paquete `bins_win64` actual de Valve desde su CDN. El instalador de Playden verifica el hash del manifiesto y los archivos extraídos. Lo descargado queda en la carpeta de descargas si se detiene, y la siguiente descarga lo reanuda. No se conserva el `steam.exe` de escritorio de Valve: se coloca en su lugar el host fijado de Playden. Un cliente instalado se usa tal cual: Jugar no consulta a Valve si hay una versión más nueva. Cuando un paquete nuevo de OrbisDesk trae otro host, un cliente completo instalado con el host anterior de OrbisDesk toma el host nuevo como su `steam.exe` en lugar de volver a descargar los archivos de Valve; cualquier otro cliente se descarga de nuevo.
3. OrbisDesk elimina el estado de login guardado del cliente para que el helper use la cuenta actual y escribe un handoff con permisos 0600 en `/data/orbisdesk/steam/online-session.txt`. Contiene AppID, SteamID, nombre de cuenta, refresh token y el hash esperado del DLL. El helper lo lee y lo elimina.
4. Antes de iniciar el helper, OrbisDesk pone el perfil de ejecución Wine de `steam.exe` en `separate`. Así reutiliza el camino existente de procesos helper con GoldHEN, sin compartir espacio de direcciones ni superficie GPU con el juego.
5. El helper carga el DLL de Valve, inicia sesión, publica los valores reales del registro de proceso activo de Steam y espera el resultado de entitlement de la aplicación. El inicio de sesión puede tardar hasta 120 s desde que arranca el helper y la espera de entitlement termina a los 130 s; la pantalla de inicio de Big Picture espera hasta 150 s. En la consola se vio fallar el HTTPS `ISteamDirectory/GetCMListForConnect` de Steam a los 35 s aproximadamente, antes de que el respaldo UDP de Steam iniciara sesión a los 42 s, pasado el límite anterior de 45 s. Escribe el estado de readiness y un log sin tokens en `/data/orbisdesk/steam/`.
6. Cuando el host indica readiness, OrbisDesk escribe `steam_appid.txt` junto al exe elegido y en su directorio de trabajo, y luego inicia el exe del juego con sus propios archivos Steam. No ejecuta `ClaimSteamRegistration` durante este inicio porque borraría el registro activo del cliente.
7. Al terminar el juego, OrbisDesk pide al host que cierre sesión y salga. Un fallo de login, salida temprana del host, timeout o fallo al iniciar el juego también limpia el handoff y solicita el cierre del host.

Los planes de accesos directos de Escritorio/Inicio y `steam://run` quedan bloqueados para Online. No tienen la sesión activa disponible para crear un handoff seguro. Los juegos Online se inician desde Big Picture.

## Rutas y diagnóstico

- Archivos del cliente Valve: `/data/orbisdesk/steam-client/client/`
- Estado de descarga/reanudación: `/data/orbisdesk/steam-client/downloads/`
- Host incluido: `C:\orbis\steam\steam-host.exe` dentro del prefijo Wine; el instalador lo copia como `steam.exe` en la carpeta del cliente Valve. Se compila desde la fuente fijada de Playden PS4 con [native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/) aplicado sin fuzz: las rutas del handoff de OrbisDesk y el aviso de parada (0001), y los plazos de 120 s para el inicio de sesión y 130 s para el entitlement (0002).
- Handoff y marcadores stop/ready: `/data/orbisdesk/steam/` ([steam_valve_host.cpp](../native/steam/steam_valve_host.cpp)). El handoff se escribe en un archivo temporal con modo 0600 y se renombra; el host lo borra apenas lo lee (`keep=0`). Si el título termina antes de que el host lo lea, el cliente Steam lo borra la próxima vez que se abre (`PWSTEAM valve_host stale_handoff_removed=1`).
- Log del host: `/data/orbisdesk/steam/steam-host.log`; nunca debe contener el refresh token
- Eventos nativos: `PWSTEAM valve_client`, `PWSTEAM valve_host`, `PWSTEAM launch_mode` y `PWSTEAM play ended`

## Validación pendiente

- Compilar el objeto hosted completo y el paquete de hardware OrbisDesk con las fuentes fijadas.
- Confirmar en el paquete el host adaptado, el perfil de proceso separado y la coincidencia de rutas Wine, cliente y handoff.
- En PS4, usar una cuenta con propiedad legítima y probar un título Steamworks online conocido; confirmar readiness, identidad de usuario visible para el juego y red funcional.
- Probar un título SteamStub que la cuenta posea y luego uno familiar/por suscripción si está disponible. El reporte de propiedad del host es diagnóstico; Valve decide el entitlement y este cambio no lo evita.
- Cerrar el juego normalmente y volviendo a Big Picture; verificar que el host cierre sesión/salga y que el próximo inicio empiece limpio.
- Con el cliente ausente, comprobar que Jugar no inicia el juego ni descarga nada sin confirmación, que la descarga aparece en Downloads con progreso (también en cola detrás de un juego) y que tras terminar el juego Online se inicia.
- Probar cuenta ausente, error de red, timeout del host, actualización del cliente y descarga interrumpida. Verificar que los fallos no dejen refresh token ni registro activo obsoleto.

Un host compilado o un marcador ready no prueban que el juego recibió Steam networking ni que pasó la comprobación de propiedad de Valve.
