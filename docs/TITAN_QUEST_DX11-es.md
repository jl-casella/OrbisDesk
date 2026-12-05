# Investigación del inicio de Titan Quest con DX11

[English](TITAN_QUEST_DX11.md) | [Español](TITAN_QUEST_DX11-es.md)

## Hallazgo

En la ejecución 0227 en la consola, OrbisDesk seleccionó `TQ.exe` con `/dx11` y el valor de registro `OrbisRunsAlone`. Después, el registro muestra que Wine carga `C:\windows\system32\dxgi.dll` como `builtin`. DXVK informa `Adapter is not a DXVK adapter` y luego falla al crear la cadena de presentación de D3D11. Esto indica una incompatibilidad entre las implementaciones de DXGI; la opción de inicio sí solicitó DX11.

El entorno del escritorio aplica `WINEDLLOVERRIDES=opengl32=n,b;dxgi=b` para evitar que las aplicaciones que usan OpenGL de Mesa carguen accidentalmente el DXGI de DXVK dentro de Zink. Ejecutar el juego solo no elimina esa variable heredada.

## Cambio para la prueba controlada

El valor predeterminado no cambia. Un archivo temporal en `C:\orbis\dxginative.txt` selecciona `dxgi=n` y conserva la selección actual de OpenGL nativo. El marcador afecta a todos los programas Windows que inicie esa sesión de OrbisDesk, no solo a Titan Quest; úsalo únicamente para la prueba controlada y elimínalo después para restaurar el valor predeterminado conocido.

La versión candidata no se considera validada hasta que el registro de Titan Quest en la consola confirme todo lo siguiente:

- El juego sigue iniciándose con `/dx11` y se ejecuta solo.
- `WINEDLLOVERRIDES` selecciona `dxgi=n`.
- DXVK carga su `dxgi.dll` nativo, reconoce su adaptador y crea la cadena de presentación.
- Titan Quest llega a una escena jugable renderizada sin el error de inicialización de DirectX 11.

Si sigue fallando, conserva el registro completo de la ejecución e identifica el primer error de DXVK/DXGI antes de cambiar otra opción.
