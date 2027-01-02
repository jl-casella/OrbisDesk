# Playden runtime update audit — 2026-12-31

[English](PLAYDEN-RUNTIME-UPDATE-AUDIT-2026-12-31.md) | [Español](PLAYDEN-RUNTIME-UPDATE-AUDIT-2026-12-31-es.md)

## Baseline

The frozen source baseline is OrbisDesk `dev` at `a6fef7587e1b8d3f8b41b763baafb24230a1c0e5`. The preserved package is `/mnt/obd-scratch/packages/OrbisDesk-08.42.pkg`, SHA-256 `da5441a3746f502df025cf2c2061ec19ea00b811b5ba8ed6779ea9fd842849dd`. Its manifest is `/mnt/obd-scratch/repo/out/wine-hardware-w303/manifest.json` (SHA-256 `6bcd1ecab192b856b01a9fefe750c3cea54ab39cff77da01ed61f9485b67e8fd`); eboot SHA-256 is `48e681a2d5116c6f6fe7aec359ac1891bfed28d036ca83f26c103092372ad7f9`. The manifest pins Wine `490f6d5dcbb2a5047345b8af88d114bbcaad69a8` and reports `hardware_status: pending`, `Wine_booted: false`. No representative console results were present, so this is an artifact baseline, not a known-good console baseline.

## Source comparison

The former Playden PS5 pin was `fb74dbfd6bb96fc19a96afc1f48a4e40a885216b`; it is now advanced to `36ef88179bab5dbbb1bcc4119c7a85baba291e32` (`0.15.0-beta.2` merge), the remote head observed during this audit. The Playden PS4 repository is no longer an OrbisDesk build input. The host, installer, and PS4 support sources are now selected from the pinned PS5 tree and adapted by local patches. The PS5 head references `leolobato/prospero-win` as a submodule. The PS4 repository is archived and is not maintained by the OrbisDesk maintainer.

The Playden PS5 pin is updated in `dependencies.lock.json`, and its four Steam builders now enforce the same revision. The expected source directories and backend files used by those builders are present at the new pin. The PS5 line also contains extensive PS5-only game/store/UI changes and references a different Prospero source identity; OrbisDesk does not build that submodule as part of its native Steam host. The PS4 pin remains unchanged. Wine remains pinned at the manifest revision above; graphics pins were not changed. The first full package attempt compiled the graphics and Wine closures, then exposed patch-port failures in the hosted Steam builder. The PS4 adaptation series has now been audited against the pinned PS5 tree with zero-fuzz patch application: patches 0004, 0007, and 0011 were ported; patches 0005, 0012, 0013, 0015, and 0016 were removed because the selected PS5 source already contains those behaviors (0005 had duplicated the `low_violence` field and parser); patch 0014 now carries the remaining OrbisDesk socket-buffer adaptation against Playden’s newer shared callback. Compilation and console validation are still required.

## OrbisDesk adaptations and disposition

| Area | Current adaptation | Disposition |
| --- | --- | --- |
| Playden source staging | `tools/build-steam-s2.py`, `tools/build-steam-s3.py`, `tools/build-steam-s4.py`, and `tools/build-steam-hosted.py` copy selected source directories and apply `native/steam/patches` to a build copy | Retain. Pin and four revision guards advanced to PS5 head `36ef88179bab5dbbb1bcc4119c7a85baba291e32`; expected source paths exist. The first package attempt reached hosted Steam compilation and found porting misses; the remaining patch series now applies with `--fuzz=0` to the pinned source. |
| PS4 networking | `PLAYDEN_PLATFORM_PS5`, `native/steam/orbis/orbis_net_fix.h`, `storage_none.cpp`, console clock adapter, and import allowlists | Retain. These provide PS4 SDK and kernel behavior; PS5 updates cannot supersede them without PS4 build/import evidence. |
| Steam application | OrbisDesk UI, session storage, install integration, runtime DLL staging, and package builders | Retain. No replacement applied. |
| Prospero/Wine adaptations | Existing generated patch inputs, PS4 builders, export lists, and PS4 service/input/graphics/relocation/diagnostic layers | Retain unchanged. No Wine/Prospero revision was selected, so port dispositions are not applicable yet. |
| Graphics pins | Existing Mesa/Vulkan source and archive pins | Retain; no evidence showed that the Playden changes require graphics changes. |

## Gates still open

The existing checkout did not contain a console result set proving the baseline. No candidate runtime was built, so no staged binary markers, exports, package parity, host tests, or candidate manifest can be compared. No console smoke results exist for desktop/controller input, Steam sign-in and game launch, native and translated games, graphics/audio, return to launcher, or handoff. The first full build failed in the hosted Steam source patch phase. After porting the patch series, a second full package build and console smoke test remain open; the branch is unpromoted and not ready for a PR.

Next, run the full package build from this committed branch, inspect the package manifest and staged host artifacts, then upload and smoke-test the candidate on console. Keep the package above available for rollback.
