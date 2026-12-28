# 32-bit translator mode and relaunch settings

[English](WOW64_TRANSLATOR_MODE.md) | [Español](WOW64_TRANSLATOR_MODE-es.md)

Status: built, host-tested; not yet validated on a console.

OrbisDesk runs 32-bit programs as guests of explorer's 32-bit world with `wow64native.dll`. That world shares one WoW64 backend, so a program that needs the prospero-win x86 translator (`wowprospero.dll`) has to run alone, after a relaunch. MDK (`MDKD3D.EXE`) is the case that motivated this: with `wow64native.dll` it faulted during guest initialization (run-0093).

## Choosing the translator

winecfg's **Applications** tab has an **Execution mode** list for each program. The new choice is **Exclusive, x86 translator (32-bit)**, stored as `translator` beside the other modes (`Software\OrbisDesk\Execution\<hash>\Mode` for an added EXE path, or `AppDefaults\<exe>\OrbisExecutionMode`; [`pw_execution_mode.h`](../platform/ps4/pw_execution_mode.h)). It behaves as **Exclusive**: the program closes the desktop's programs and runs alone. A 64-bit program in this mode simply runs alone; the translator only applies to 32-bit code.

New installs come with MDK set up: the package's `user.reg` seeds `AppDefaults\MDKD3D.EXE` with `OrbisExecutionMode=translator` and `DllOverrides` `dxgi=native,builtin` ([`build-wine-hardware.py`](../tools/build-wine-hardware.py)), the same values winecfg writes, so a user can change them there. A console set up before gets them too: `AppDefaults` belongs to the console, so installing the package or uploading it with [`upload-hardware.py`](../tools/upload-hardware.py) adds an `AppDefaults` key the console doesn't have yet and keeps the ones it has, including the user's own MDK settings. A key the user deleted after an earlier delivery stays deleted (`/data/orbisdesk/user-reg-delivered.json`).

## Relaunch settings

The launcher ([`wine_hardware.c`](../native/wine_hardware.c)) reads no registry. Right before a relaunch, kernelbase ([`build-guest-hw.py`](../tools/build-guest-hw.py)) writes `/data/orbisdesk/next-profile.txt` with what the relaunch needs from the program's own settings:

- `cpu=wowprospero.dll` for a 32-bit program in the translator mode. The launcher passes `--wow64-cpu=wowprospero.dll` and leaves out `PW_NATIVE_SIGNALS`, which belongs to `wow64native.dll`.
- `dxgi=<order>` when the program has its own winecfg **Libraries** override of `dxgi` (`AppDefaults\<exe>\DllOverrides`). A program that runs alone otherwise gets Wine's builtin dxgi (W267). MDK's Direct3D 11 device is DXVK's and needs DXVK's dxgi (run-0155), so it is set in winecfg rather than in the launcher.

The launcher reads the file once, only for the relaunch it was written for, and removes it in any case. The log has `PWOPEN relaunch_profile` (kernelbase), then `relaunch_profile cpu=… dxgi=…` and `wow64_cpu backend=… source=winecfg|default` (launcher).

## No second confirmation after Play

A program that must run alone asks before the relaunch ("Open programs will be closed. Continue?"). Started from Steam Big Picture, that dialog sat behind Big Picture's window, where nobody could answer it, and Play hung (run-0126). Big Picture's launch request (`title-launch`) now ends with a `play` line. Explorer, and `steam-open` when it serves a tile's launches, put the calling thread's id in `PW_PS4_PLAY_CONFIRMED_THREAD` around that `CreateProcessW` ([`pw_shell_open.h`](../platform/ps4/pw_shell_open.h)). kernelbase skips the dialog only for that thread, once, and clears the value, so another guest that starts a program at the same moment still gets the dialog. Requests from launchers in the separate process carry no `play` line and still ask. The log has `PWOPEN … accepted=play` and `PWLAUNCH play=1`. A failed PE32 start in the Rockstar helper handoff returns to `steam-open` without restarting OrbisDesk directly into the game; that restart would discard the live helper and launch the game without it.

## MangoHud

`mdkd3d.exe` joins `seamonkey.exe` on the list of programs that never show MangoHud; see [MangoJuice](MANGOJUICE.md).
