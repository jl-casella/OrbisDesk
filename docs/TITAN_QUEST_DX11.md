# Titan Quest DX11 launch investigation

[English](TITAN_QUEST_DX11.md) | [Español](TITAN_QUEST_DX11-es.md)

## Earlier finding

In console run 0227, OrbisDesk selected `TQ.exe` with `/dx11` and the `OrbisRunsAlone` registry setting. The log showed Wine loading `C:\windows\system32\dxgi.dll` as `builtin`. DXVK reported `Adapter is not a DXVK adapter`, followed by a failed D3D11 swap-chain creation. This was a DXGI implementation mismatch; the launch option did request DX11.

The desktop launch environment applies `WINEDLLOVERRIDES=opengl32=n,b;dxgi=b` so applications using Mesa OpenGL do not accidentally load DXVK's DXGI into Zink. Running a title alone does not remove that inherited override.

## Fresh DX11 run

Run 0259 was a new launch after reboot, with the `Videos` folder renamed to `Videos_old`. The installed 05.12 Alpha-4 build selected `TQ.exe` with `/dx11`; the log confirms `WINEDLLOVERRIDES=opengl32=n,b;dxgi=n`, loads native `dxgi.dll` and `d3d11.dll`, and reports DXVK 2.7.1. The game still reaches a black screen. `Videos` is absent in this run, so the intro-video change did not resolve the failure.

The log shows RADV submissions completing while the game stops presenting useful frames. This does not look like a GPU submission that is simply waiting forever. The focused next cause is DXVK's handling of TQ's initial fullscreen descriptor: upstream DXVK commit `67dba691` identifies Titan Quest Anniversary Edition and falls back to a windowed swapchain when its scanline-order or scaling values are invalid.

## Candidate implementation and validation

The candidate keeps the pinned DXVK 2.7.1 binaries and rebuilds only the 32-bit `dxgi.dll` from pinned source `c3dd74be6baec53786d4e064a572185b70347a17` with upstream change `67dba691`. The 64-bit DXVK set and all other 32-bit DLLs are unchanged. The source patch applies to the pinned source, and the build recipe stages the rebuilt module through the normal product pipeline.

The PS4 is offline for a drive replacement, so the candidate has not yet been packaged or tested on console. After the build, verify the package contains the rebuilt x86 DXGI using its manifest hash and source-patch metadata. Then launch TQ with `/dx11` and confirm it reaches rendered gameplay. If the black screen persists, preserve the new full run log and capture the first DXVK/DXGI swapchain diagnostics before changing another setting.
