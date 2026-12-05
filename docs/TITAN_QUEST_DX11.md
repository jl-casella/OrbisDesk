# Titan Quest DX11 launch investigation

[English](TITAN_QUEST_DX11.md) | [Español](TITAN_QUEST_DX11-es.md)

## Finding

In console run 0227, OrbisDesk selected `TQ.exe` with `/dx11` and the `OrbisRunsAlone` registry setting. The log then shows Wine loading `C:\windows\system32\dxgi.dll` as `builtin`. DXVK reports `Adapter is not a DXVK adapter`, followed by a failed D3D11 swap-chain creation. This is a DXGI implementation mismatch; the launch option did request DX11.

The desktop launch environment applies `WINEDLLOVERRIDES=opengl32=n,b;dxgi=b` so applications using Mesa OpenGL do not accidentally load DXVK's DXGI into Zink. Running a title alone does not remove that inherited override.

## Controlled test change

The default remains unchanged. A temporary file at `C:\orbis\dxginative.txt` selects `dxgi=n` while retaining the existing native OpenGL selection. The marker affects every Windows program started by that OrbisDesk app launch, not just Titan Quest; use it only for the controlled run and remove it afterward to restore the known default.

The candidate is not validated until a console log for Titan Quest confirms all of the following:

- The game still launches with `/dx11` and runs alone.
- `WINEDLLOVERRIDES` selects `dxgi=n`.
- DXVK loads its native `dxgi.dll`, recognizes its own adapter and creates the swap chain.
- Titan Quest reaches rendered gameplay without the DirectX 11 initialization error.

If it still fails, preserve the full run log and identify the first DXVK/DXGI error before changing another setting.
