# Configuración de Rockstar Games

[English](ROCKSTAR_GAMES.md) | [Español](ROCKSTAR_GAMES-es.md)

Esta guía cubre la integración inicial de Rockstar Games en OrbisDesk beta-3. La ruta compatible actual es la versión de Steam de Grand Theft Auto IV (AppID 12210).

## Antes de empezar

- Inicia sesión en OrbisDesk con la cuenta de Steam propietaria de GTA IV.
- Configura el modo de inicio de GTA IV como **Valve Steam (Online)**. La comprobación de propiedad de Rockstar para la versión de Steam necesita que el cliente de Valve esté conectado junto al juego. Los otros modos de inicio de Steam no cumplen este requisito. OrbisDesk pone este modo en GTA IV cuando no elegiste uno; un modo que elegiste se mantiene hasta que lo cambies.
- Vincula esa misma cuenta de Steam con la cuenta de Rockstar Games que usarás. Rockstar permite vincular una sola cuenta de Rockstar Games a una cuenta de Steam a la vez. Si ya están vinculadas, conserva el vínculo y usa esas cuentas en OrbisDesk.
- Si la copia de Steam nunca se activó con Rockstar, inicia el juego una vez desde Steam en una PC con Windows y completa el inicio de sesión de Rockstar, la verificación del correo y el paso **Play on Steam**. Es posible que Rockstar rechace el token de acceso al título hasta completar esta activación inicial.

La guía de Rockstar describe el proceso de vinculación con Steam: [Vincular una cuenta de Steam a una cuenta de Rockstar Games](https://support.rockstargames.com/articles/5WMfPm1EskH6ZSz9I5rF3Jq/linking-a-steam-account-to-a-rockstar-games-account). Puedes revisar las cuentas vinculadas en [Conexiones de cuentas de Rockstar Games](https://www.rockstargames.com/account/connections). Rockstar indica que las solicitudes para desvincular cuentas de Steam para PC se tramitan mediante su soporte. No desvincules una cuenta como paso de diagnóstico sin entender las consecuencias para el acceso y el progreso.

## Inicia sesión en OrbisDesk

1. Abre **Accounts → Rockstar Games**.
2. Elige **Sign in**. OrbisDesk muestra un código QR y una dirección de inicio de sesión.
3. Abre la dirección en un teléfono o navegador, inicia sesión en la cuenta vinculada de Rockstar Games y completa cualquier solicitud de verificación por correo o en dos pasos.
4. Vuelve a OrbisDesk y espera a que la cuenta aparezca como conectada. Usa **Refresh** si hace falta.

La interfaz de OrbisDesk no pide la contraseña de Rockstar. El inicio de sesión se guarda de forma privada en la consola. La pantalla de la cuenta Rockstar tiene una acción **Sign out** para eliminarlo.

## Inicia el juego de Steam

1. En Big Picture, selecciona GTA IV y elige **Triangle → Launch mode → Valve Steam (Online)**.
2. Confirma que OrbisDesk muestre la sesión iniciada de Steam y la sesión iniciada de Rockstar.
3. Elige **Play**. OrbisDesk prepara los archivos del editor e inicia GTA IV con el helper de Rockstar a su lado.

Steam y Rockstar siguen comprobando las cuentas y la propiedad del juego. OrbisDesk no evita esas comprobaciones. En este flujo no se ejecuta el programa real de Rockstar Games Launcher; OrbisDesk usa el helper de Playden para proporcionar la sesión del editor que espera el juego. Esta integración es experimental y, por ahora, se limita a la versión de Steam de GTA IV; esta beta no confirma otros juegos de Rockstar.

## Si no inicia

- Si OrbisDesk indica que debes elegir Valve Steam (Online), cambia el modo de inicio de GTA IV y vuelve a intentarlo.
- Si la cuenta aparece desconectada o vencida, inicia sesión o actualízala en **Accounts → Rockstar Games**.
- Si Rockstar dice que la cuenta de Steam está vinculada a otra cuenta de Rockstar, usa la cuenta de Rockstar vinculada a la cuenta de Steam propietaria de GTA IV. OrbisDesk no puede cambiar esa vinculación.
- Si Rockstar rechaza el token de acceso al título, verifica la vinculación Steam/Rockstar y completa el primer inicio desde Steam en Windows descrito arriba.
- Si la preparación o el inicio siguen fallando, conserva el registro de OrbisDesk y reporta la pantalla o el mensaje exactos. Iniciar sesión en Rockstar correctamente no demuestra que el juego haya arrancado ni que Steam haya aceptado la propiedad.

## Relación con Playden

Las [notas de la versión 0.12 de Playden](https://github.com/leolobato/playden-ps5/releases/tag/v0.12.0) describen el inicio de sesión en Rockstar desde un teléfono/navegador y un helper ejecutándose junto a los juegos compatibles. Su [incidencia #160 sobre programas helper](https://github.com/leolobato/playden-ps5/issues/160) documenta el trabajo de procesos auxiliares. OrbisDesk adapta ese enfoque a su propio Big Picture de Steam, almacenamiento de cuentas e inicio de juegos; la implementación inicial se sigue en el [PR #391 de OrbisDesk](https://github.com/jl-casella/OrbisDesk/pull/391).
