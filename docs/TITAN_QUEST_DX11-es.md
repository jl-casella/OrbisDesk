# Investigación del inicio de Titan Quest con DX11

[English](TITAN_QUEST_DX11.md) | [Español](TITAN_QUEST_DX11-es.md)

## Hallazgo anterior

En la ejecución 0227 en la consola, OrbisDesk seleccionó `TQ.exe` con `/dx11` y el valor de registro `OrbisRunsAlone`. El registro mostró que Wine cargó `C:\windows\system32\dxgi.dll` como `builtin`. DXVK informó `Adapter is not a DXVK adapter` y luego falló al crear la cadena de presentación de D3D11. Fue una incompatibilidad entre las implementaciones de DXGI; la opción de inicio sí solicitó DX11.

El entorno de inicio del escritorio aplica `WINEDLLOVERRIDES=opengl32=n,b;dxgi=b` para que las aplicaciones que usan OpenGL de Mesa no carguen accidentalmente DXGI de DXVK en Zink. Ejecutar el juego solo no elimina esa variable heredada.

## Ejecución DX11 reciente

La ejecución 0259 fue un inicio nuevo después del reinicio, con la carpeta `Videos` renombrada a `Videos_old`. La versión 05.12 Alpha-4 seleccionó `TQ.exe` con `/dx11`; el registro confirma `WINEDLLOVERRIDES=opengl32=n,b;dxgi=n`, carga `dxgi.dll` y `d3d11.dll` nativos e informa DXVK 2.7.1. El juego sigue mostrando una pantalla negra. `Videos` no existe en esta ejecución, así que el cambio de los vídeos de introducción no resolvió el fallo.

El registro muestra que RADV completa los envíos mientras el juego deja de presentar fotogramas útiles. No parece que un envío de GPU se haya quedado esperando para siempre. La siguiente causa concreta es cómo DXVK trata el descriptor inicial de pantalla completa de TQ: el commit upstream `67dba691` identifica Titan Quest Anniversary Edition y cambia a una cadena de presentación en ventana cuando los valores de orden de exploración o escalado no son válidos.

## Implementación candidata y validación

El candidato conserva los binarios DXVK 2.7.1 fijados y recompila únicamente `dxgi.dll` de 32 bits desde el código fuente fijado `c3dd74be6baec53786d4e064a572185b70347a17` con el cambio upstream `67dba691`. El conjunto DXVK de 64 bits y los demás DLL de 32 bits no cambian. El parche se aplica al código fuente fijado y la receta integra el módulo recompilado en el flujo normal del producto.

La PS4 está desconectada mientras se reemplaza su unidad, por lo que el candidato aún no se ha empaquetado ni probado en la consola. Después de la compilación, verifica que el paquete incluya DXGI x86 recompilado mediante el hash del manifiesto y los metadatos del parche. Luego inicia TQ con `/dx11` y confirma que llegue a una escena renderizada. Si persiste la pantalla negra, conserva el registro completo nuevo e identifica el primer diagnóstico de DXVK/DXGI de la cadena de presentación antes de cambiar otra opción.
