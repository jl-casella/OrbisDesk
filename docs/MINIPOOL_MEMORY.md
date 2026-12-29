# Extra 700 MB of RAM patch (experimental)

[English](MINIPOOL_MEMORY.md) | [Español](MINIPOOL_MEMORY-es.md)

An opt-in switch in Big Picture's settings, off by default, saved as `/data/orbisdesk/minipool.on`. It lets a game use memory the PS4 keeps for its mini-apps.

## Two parts, both needed

1. **Borrowing** ([patch-crema-minipool.py](../tools/vk-h0/patch-crema-minipool.py)): graphics use the mini-app pool (`/dev/dmem0`, 768 MB) first. Once the game's pool (`/dev/dmem1`, 4608 MB) has under 4096 MB free, which is soon after a game starts, GPU buffers of 1 MB or more come from the mini-app pool until it is full, then from the game's pool as before. A buffer the game's pool cannot fit is borrowed too. `reserve_mb=N` in the switch file changes the threshold.
2. **The limit** ([hw_dmem_budget.h](../native/hw_dmem_budget.h)): the kernel counts both pools together and stops their total at about 4607 MB. Buffers can be borrowed without the next part, but they only take the place of game-pool memory. In Root mode, the title writes 5376 MB to `kern.dmem.game_budget_limit`, the sysctl libkernel's `sceKernelSetGameDirectMemoryLimit` writes. It does so once at each start, while GoldHEN's jailbreak has the process at uid 0, so turning the switch on needs an OrbisDesk restart. The run log has one `PWDMEM budget` line per attempt.

The app's whole direct memory budget, 5248 MB, is then the ceiling: about 640 MB more than before, not the full 768 MB.

## When nothing fits

This part does not depend on the switch and works on every console. Wine keeps the memory of pages a game gave up, to reuse it. When a GPU buffer fits nowhere, neither as one range nor in pieces, Wine now gives that memory back and the buffer is tried once more ([patch-crema-reclaim.py](../tools/vk-h0/patch-crema-reclaim.py)). With the switch on, buffers of 2 MB or more try to borrow in pieces before this, and the last single borrow comes after it. A `radv/ps4: reclaim:` line in the log gives each try and its result. It has a host test and has not been run on a console yet.

## Evidence

Measured with a diagnostic plugin inside a Unity game (Vulkan) on a base PS4, firmware 9.00, GoldHEN 2.4b18.3:

| Run | Extra memory obtained from `/dev/dmem0` at about 4607 MB |
| --- | --- |
| Limit not written | 0 MB |
| Limit written | 640 MB (budget read 5247 of 5248 MB) |

In a later game run the budget read 5248 of 5248 MB. These runs wrote the value from the game's process with the same system calls. OrbisDesk's own write has since been confirmed on the same console: after a restart, with the plugin's raise off in every run, PEAK (3527290) read 5087 of 5248 MB while loading a level. That is 480 MB past the old stop, and nothing else had written the limit in that console session.

## Limits and risks

- Only a base PS4 that reports 4608 MB is written to. A PS4 Pro is left alone (`skipped` in the log): nothing was tested there.
- Only firmware 9.00 was tested.
- **Turning the switch off does not lower the limit.** The sysctl cannot be read, and writing 4608 MB back was refused (`EINVAL`). Whether it lasts until the console restarts is not known, so restart the console after turning the switch off.
- The memory belongs to the system's mini-apps. Close background apps and don't open one during a game.
- Part of the pool can already be in use when OrbisDesk starts. With less than 640 MB free, the run log has one `PWMEM minipool low` line. On a base PS4 (9.00), two starts in a row had only 576 of 768 MB free. What held the other 192 MB is not known. After a console restart, all 768 MB was free at three starts in a row, the last one after Netflix had been opened and closed. Close other apps, or restart the console if none is open. The `PWMEM minipool low` line itself has not been run on a console yet.
- Memory readouts show 640 MB more in total, and only when the limit was raised at this start. MangoHud's RAM figure left the pool out whenever part of it was already in use (`PWMEM minipool counted ... free=-1`). That is fixed but not yet run on a console.
- Borrowed memory is released when a buffer is freed. Nothing is released at exit or after a crash: the kernel takes it back when the process ends. PEAK crashed with 571 MB borrowed, and the next start found the same free ranges as before.
- A game that fills the new ceiling still runs out of memory.

## Console test

1. Turn the switch on in Big Picture's settings.
2. Restart OrbisDesk in Root mode. The run log should show `PWDMEM budget who=jailbreak raised limit_mb=5376`.
3. Play a game that used to run out of memory. `radv/ps4: minipool:` lines report what is borrowed.
4. Turn the switch off, restart the console, and check that no `PWDMEM` line appears.

With the patch on, the on-screen RAM figure counts the borrowed memory too, so it can read above 4.5 GB.
