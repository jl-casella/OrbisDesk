# Parche de 700 MB de RAM extra (experimental)

[English](MINIPOOL_MEMORY.md) | [Español](MINIPOOL_MEMORY-es.md)

Un interruptor opcional en los ajustes de Big Picture, desactivado por defecto, guardado como `/data/orbisdesk/minipool.on`. Permite que un juego use memoria que la PS4 reserva para sus mini-apps.

## Dos partes, ambas necesarias

1. **El préstamo** ([patch-crema-minipool.py](../tools/vk-h0/patch-crema-minipool.py)): los gráficos usan primero el pool de mini-apps (`/dev/dmem0`, 768 MB). En cuanto al pool del juego (`/dev/dmem1`, 4608 MB) le quedan menos de 4096 MB libres, poco después de arrancar un juego, los búferes de GPU de 1 MB o más salen del pool de mini-apps hasta que se llena, y después del pool del juego como antes. También se toma prestado un búfer que no cabe en el pool del juego. `reserve_mb=N` en el archivo del interruptor cambia el umbral.
2. **El límite** ([hw_dmem_budget.h](../native/hw_dmem_budget.h)): el kernel cuenta los dos pools juntos y detiene su total en unos 4607 MB. Se pueden tomar búferes prestados sin la parte siguiente, pero solo ocupan el lugar de memoria del pool del juego. En modo Root, el título escribe 5376 MB en `kern.dmem.game_budget_limit`, el sysctl que escribe `sceKernelSetGameDirectMemoryLimit` de libkernel. Lo hace una vez en cada arranque, mientras el jailbreak de GoldHEN tiene el proceso con uid 0, así que activar el interruptor requiere reiniciar OrbisDesk. El registro de la ejecución tiene una línea `PWDMEM budget` por intento.

El techo pasa a ser todo el presupuesto de memoria directa de la aplicación, 5248 MB: unos 640 MB más que antes, no los 768 MB completos.

## Cuando nada cabe

Esta parte no depende del interruptor y funciona en todas las consolas. Wine conserva la memoria de las páginas que un juego dejó de usar, para reutilizarla. Cuando un búfer de GPU no cabe en ningún lado, ni en un solo rango ni en pedazos, Wine ahora devuelve esa memoria y se intenta el búfer una vez más ([patch-crema-reclaim.py](../tools/vk-h0/patch-crema-reclaim.py)). Con el interruptor activado, los búferes de 2 MB o más intentan antes el préstamo en pedazos, y el último préstamo de un solo rango viene después. Una línea `radv/ps4: reclaim:` en el registro da cada intento y su resultado. Tiene una prueba en el host y todavía no se ejecutó en una consola.

## Evidencia

Medido con un plugin de diagnóstico dentro de un juego de Unity (Vulkan) en una PS4 base, firmware 9.00, GoldHEN 2.4b18.3:

| Ejecución | Memoria extra obtenida de `/dev/dmem0` a unos 4607 MB |
| --- | --- |
| Límite sin escribir | 0 MB |
| Límite escrito | 640 MB (el presupuesto marcaba 5247 de 5248 MB) |

En una ejecución posterior del juego el presupuesto marcaba 5248 de 5248 MB. Estas ejecuciones escribieron el valor desde el proceso del juego con las mismas llamadas al sistema. La escritura del propio OrbisDesk se ha confirmado después en la misma consola: tras reiniciar, y con la subida del plugin desactivada en todas las ejecuciones, PEAK (3527290) marcó 5087 de 5248 MB al cargar un nivel. Son 480 MB por encima del tope anterior, y nada más había escrito el límite en esa sesión de la consola.

## Límites y riesgos

- Solo se escribe en una PS4 base que informe de 4608 MB. Una PS4 Pro no se toca (`skipped` en el registro): allí no se probó nada.
- Solo se probó el firmware 9.00.
- **Desactivar el interruptor no baja el límite.** El sysctl no se puede leer, y volver a escribir 4608 MB fue rechazado (`EINVAL`). No se sabe si dura hasta que se reinicia la consola, así que reinicia la consola después de desactivar el interruptor.
- La memoria pertenece a las mini-apps del sistema. Cierra las aplicaciones en segundo plano y no abras ninguna durante un juego.
- Parte del pool puede estar ya en uso cuando arranca OrbisDesk. Con menos de 640 MB libres, el registro tiene una línea `PWMEM minipool low`. En una PS4 base (9.00), dos arranques seguidos tenían solo 576 de 768 MB libres. No se sabe qué ocupaba los otros 192 MB. Tras reiniciar la consola, los 768 MB estaban libres en tres arranques seguidos, el último después de abrir y cerrar Netflix. Cierra las demás aplicaciones, o reinicia la consola si no hay ninguna abierta. La línea `PWMEM minipool low` todavía no se ha ejecutado en una consola.
- Las lecturas de memoria muestran 640 MB más en total, y solo si el límite se subió en este arranque. La cifra de RAM de MangoHud dejaba fuera el pool cuando parte de él ya estaba en uso (`PWMEM minipool counted ... free=-1`). Está corregido, pero todavía no se ha ejecutado en una consola.
- La memoria prestada se libera cuando se libera un búfer. Nada se libera al salir ni después de un fallo: el kernel la recupera cuando termina el proceso. PEAK falló con 571 MB prestados, y el siguiente arranque encontró los mismos tramos libres que antes.
- Un juego que llene el nuevo techo se sigue quedando sin memoria.

## Prueba en consola

1. Activa el interruptor en los ajustes de Big Picture.
2. Reinicia OrbisDesk en modo Root. El registro debe mostrar `PWDMEM budget who=jailbreak raised limit_mb=5376`.
3. Juega a un juego que antes se quedaba sin memoria. Las líneas `radv/ps4: minipool:` indican cuánto se ha tomado prestado.
4. Desactiva el interruptor, reinicia la consola y comprueba que no aparece ninguna línea `PWDMEM`.

Con el parche activado, la cifra de RAM en pantalla cuenta también la memoria prestada, así que puede pasar de 4,5 GB.
