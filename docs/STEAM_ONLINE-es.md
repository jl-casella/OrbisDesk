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
7. Al terminar el juego, el host sigue con la sesión iniciada para el próximo juego Online ([abajo](#el-host-entre-juegos)). Un fallo de login, una salida temprana del host o un timeout limpian el handoff y solicitan el cierre del host.

## El host entre juegos

Solo el primer juego Online después de iniciar OrbisDesk espera el inicio de sesión. Después, el host sigue con la sesión iniciada y el siguiente juego Online arranca enseguida con él, sea el mismo juego otra vez u otro. Se saltan los pasos 2 a 5 de arriba, y una pantalla breve "Starting Steam Online" reemplaza la barra con tiempo. Vale para Jugar y para accesos directos, tiles y enlaces.

- **Tomar el siguiente juego.** Big Picture escribe `steam-host.next` (`app=<id>`, modo 0600) y el host responde en `steam-host.ready` como antes. El host cambia su AppID y espera hasta 10 s a que el cliente sepa que la cuenta tiene el juego. La cuenta no se vuelve a entregar: no se escribe un handoff nuevo.
- **¿Sigue ahí?** Mientras se queda, el host reescribe `steam-host.alive` cada segundo con "alive", si su cuenta tiene la sesión iniciada y el AppID. No tiene datos de la cuenta. Un host se reutiliza solo si ese archivo tiene menos de 5 s, dice que la sesión está iniciada y el host inició sesión con la misma cuenta. Si no, se detiene y arranca uno nuevo como antes. Si el host no responde el pedido del siguiente juego en 20 s, también se detiene y arranca uno nuevo. Nada espera a un host que dejó de funcionar.
- **Un juego a la vez.** Un host está "en uso" desde el inicio de su juego hasta que steam-open o Big Picture ven que ese juego terminó. Otro juego Online iniciado mientras tanto recibe un mensaje para cerrar el primero.
- **Cuándo se detiene.** Después de 15 minutos sin un juego Online: un hilo de control revisa cada 5 s, y también descarta un host cuyo archivo alive quedó viejo. También se detiene al cerrar sesión (en Settings de Big Picture o al cerrar sesión desde un error de la biblioteca), desde **Settings > Steam Online** (Cruz; se rechaza mientras un juego lo usa), y con el título, como antes. Sigue activo cuando Big Picture se cierra, así que un cliente abierto para un acceso directo y cerrado después de su juego lo deja para el siguiente.
- Esto es el parche 0003 del host ([native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/)) y [steam_valve_host.cpp](../native/steam/steam_valve_host.cpp) (`HostAlive`, `RequestNextGame`).

## Accesos directos, tiles de PS4 Home y steam://run

Un juego Online también se inicia desde sus accesos directos de Escritorio e Inicio, su tile de PS4 Home y los enlaces `steam://run`, no solo desde Jugar. Estos caminos ejecutan `C:\orbis\steam-open.exe` dentro de Wine. Ese programa no tiene sesión de cuenta, así que le pide al cliente Steam del título que prepare el juego y después inicia el juego él mismo:

1. Elegir Valve Steam (Online) en Launch Mode escribe el plan de inicio del juego como `state=online` (`Z:\orbisdesk\steam\launch\<app>.plan`), con el mismo ejecutable que inicia Jugar. Sus accesos directos se reescriben para iniciar `steam-open.exe --play <app>`. Un tile creado después de la elección inicia lo mismo. Un tile creado antes conserva lo que tenía al crearse, así que hay que quitarlo y agregarlo de nuevo. Para los juegos que ya estaban en Online antes de este cambio, **Create shortcuts** en Settings reescribe sus accesos directos una vez; los planes se reescriben al abrir el cliente.
2. steam-open envía `<steam-online> <app> <token>` al lado nativo por el canal existente de perfiles del mando ([hw_pad.c](../native/hw_pad.c)). El pedido lleva solo el ID de la app y un token aleatorio, sin datos de la cuenta. Si el cliente Steam no está abierto, se abre para el pedido. Si está detrás de un juego, vuelve sobre él.
3. Big Picture prepara el juego como lo hace Jugar, en su propia pantalla: la comprobación y la oferta de descarga del cliente, el handoff de la cuenta, el host y la pantalla de inicio. Responde en `Z:\orbisdesk\steam\online-reply.txt` con `<token> ready`, o `<token> failed <motivo>`. Un motivo vacío significa que Big Picture ya mostró la razón en su pantalla. El handoff sigue siendo el mismo archivo con modo 0600, que se borra cuando el host lo lee, y ningún token llega al acceso directo, al plan, a la respuesta ni a los logs.
4. Con `ready`, Big Picture se oculta y steam-open inicia el juego con `CreateProcessW`, con los argumentos de la URL en `steam://run`. Espera al juego y a lo que el juego haya iniciado. No espera a los programas que ya estaban abiertos antes del juego. Después envía `<steam-online-end> <token>` y el host se queda para el siguiente juego ([El host entre juegos](#el-host-entre-juegos)).
5. Si el cliente se abrió solo para este pedido, se cierra después del juego, salvo que haya una descarga en curso, y siguen el escritorio o el final del tile. Si ya estaba abierto, vuelve como después de Jugar.

Si no hay una cuenta iniciada, el cliente no muestra su pantalla de inicio de sesión para un pedido así. steam-open muestra: "Steam is not signed in on this console. Open Steam in OrbisDesk, sign in, then start the game again." A un segundo pedido mientras se prepara otro se le dice que Steam está ocupado. Un pedido de otro juego mientras corre uno iniciado desde Steam se rechaza con un mensaje. Un `steam://run` del propio launcher del juego en curso recibe `ready` enseguida, porque su host ya está activo.

Un tile de PS4 Home inicia OrbisDesk sin el escritorio, así que ningún Explorer responde los pedidos de inicio que Big Picture usa para iniciar el host. En el inicio desde un tile (`--wait`), steam-open los responde él mismo mientras se prepara el juego y mientras corre (`Z:\orbisdesk\process-p014\title-launch`, como hace [patch-explorer-open.py](../tools/patch-explorer-open.py) en el escritorio).

## Rutas y diagnóstico

- Archivos del cliente Valve: `/data/orbisdesk/steam-client/client/`
- Estado de descarga/reanudación: `/data/orbisdesk/steam-client/downloads/`
- Host incluido: `C:\orbis\steam\steam-host.exe` dentro del prefijo Wine; el instalador lo copia como `steam.exe` en la carpeta del cliente Valve. Se compila desde la fuente fijada de Playden PS4 con [native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/) aplicado sin fuzz: las rutas del handoff de OrbisDesk y el aviso de parada (0001), los plazos de 120 s para el inicio de sesión y 130 s para el entitlement (0002), y el host que se queda entre juegos (0003: `steam-host.alive`, `steam-host.next`).
- Handoff y marcadores stop/ready: `/data/orbisdesk/steam/` ([steam_valve_host.cpp](../native/steam/steam_valve_host.cpp)). El handoff se escribe en un archivo temporal con modo 0600 y se renombra; el host lo borra apenas lo lee (`keep=0`). Si el título termina antes de que el host lo lea, el cliente Steam lo borra la próxima vez que se abre (`PWSTEAM valve_host stale_handoff_removed=1`).
- Log del host: `/data/orbisdesk/steam/steam-host.log`; nunca debe contener el refresh token
- Eventos nativos: `PWSTEAM valve_client`, `PWSTEAM valve_host`, `PWSTEAM launch_mode`, `PWSTEAM play ended` y `PWSTEAM online` (pedidos de accesos directos, tiles y enlaces). steam-open escribe `PWSTEAM url run via=... plan=online` en `Z:\orbisdesk\steam\url-run.txt`.

## El host en un proceso separado

El cliente Valve corre como un proceso propio de la PS4 (native/pop_wine_child.c), cliente del wineserver del título. Lo que necesitó ahí, encontrado en hardware entre 05.42 y 05.56:

- Configuración de red: ese proceso no puede cargar libSceNetCtl, así que el título publica lo que lee en `/data/orbisdesk/process-p014/netctl-info.bin` antes de cada inicio separado ([pw_wine_netctl.c](../platform/ps4/pw_wine_netctl.c)); sin eso iphlpapi no listaba adaptadores y Steam nunca intentaba conectarse.
- Opciones de socket ([pw_wine_sockopt.c](../platform/ps4/pw_wine_sockopt.c), [prueba](../tests/test_wine_sockopt_host.py)): el IP_DONTFRAGMENT de Windows pasa a ser el IP_DONTFRAG del kernel; un SO_SNDBUF/SO_RCVBUF en cero y los tiempos de keep-alive que el kernel no tiene se aceptan y quedan los valores del sistema. Cada rechazo hacía que Steam descartara el socket ("Unable to set default socket options, error 10022").
- cryptnet ([build-guest-hw.py](../tools/build-guest-hw.py)): un pedido de lista de revocación abierto sin contexto falla como timeout en vez de esperar sobre un contexto NULL.
- Sin AudioOut en ese proceso: la prueba del driver de audio de Wine nunca volvía ahí, así que el driver informa que no hay dispositivo y el host sigue sin sonido.
- Datos de hilo: algunos de sus hilos encontraban por pthread_getspecific los datos Unix de otro hilo mientras su TEB y su pila eran propios, así que una espera del server iba al hilo equivocado y nunca despertaba. Una búsqueda cuya pila está dentro del bloque de datos del hilo del TEB devuelve los datos de ese hilo (`P036 thread_data_by_teb`, una vez por proceso).
- `C:\orbis\winedebug-separate.txt` agrega canales de debug de Wine solo a este proceso, como `C:\orbis\winedebug.txt` hace con el título.

## Validación pendiente

- Compilar el objeto hosted completo y el paquete de hardware OrbisDesk con las fuentes fijadas.
- Confirmar en el paquete el host adaptado, el perfil de proceso separado y la coincidencia de rutas Wine, cliente y handoff.
- En PS4, usar una cuenta con propiedad legítima y probar un título Steamworks online conocido; confirmar readiness, identidad de usuario visible para el juego y red funcional.
- Probar un título SteamStub que la cuenta posea y luego uno familiar/por suscripción si está disponible. El reporte de propiedad del host es diagnóstico; Valve decide el entitlement y este cambio no lo evita.
- Cerrar el juego normalmente y volviendo a Big Picture; verificar que el host cierre sesión/salga y que el próximo inicio empiece limpio.
- Con el cliente ausente, comprobar que Jugar no inicia el juego ni descarga nada sin confirmación, que la descarga aparece en Downloads con progreso (también en cola detrás de un juego) y que tras terminar el juego Online se inicia.
- Probar cuenta ausente, error de red, timeout del host, actualización del cliente y descarga interrumpida. Verificar que los fallos no dejen refresh token ni registro activo obsoleto.
- Jugar un juego Online, cerrarlo y volver a pulsar Jugar, y después iniciar otro juego Online: solo el primero espera el inicio de sesión, y el log muestra `PWSTEAM valve_host reused=1`. Dejar Big Picture sin uso 15 minutos y confirmar `stopped=1 why=idle`. Cerrar sesión y usar Settings > Steam Online, y confirmar que el host se detiene. Terminar el proceso del host y confirmar que el siguiente juego inicia uno nuevo.
- Iniciar un juego Online desde su acceso directo del Escritorio con el cliente cerrado y abierto, desde su tile de PS4 Home y desde un enlace `steam://run`. En cada caso, confirmar la pantalla de inicio, el juego, que el host se detenga después del juego y la vuelta al escritorio, a Big Picture o a PS4 Home. Repetir sin sesión iniciada y confirmar el mensaje.

Un host compilado o un marcador ready no prueban que el juego recibió Steam networking ni que pasó la comprobación de propiedad de Valve.
