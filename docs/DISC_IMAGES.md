# Disc images and Add/Remove Programs

[English](DISC_IMAGES.md) | [Español](DISC_IMAGES-es.md)

Status: added on 2026-12-05. The reader is checked on the PC (`tests/test_disc_image_host.py`, and images made by other tools); `disc-image.exe` was run under the PC's Wine. Not yet run on the console.

## What the user gets

- **Add/Remove Programs → Install...** (Start → Control Panel) lists installers (`*instal*.exe`, `*setup*.exe`, `*.msi`) and disc images (`*.iso`). The chosen file opens as any file does: an installer runs, and an `.iso` is mounted.
- **Mounting an `.iso`** (from Install..., by opening it in File Manager, or with Start → System Tools → **Mount Disc Image**): its files become drive **M:**, a CD-ROM with the disc's own label. When the disc has a setup program (`autorun.inf`'s `open=`, or `setup.exe`, `install.exe`, `autorun.exe` at its root), OrbisDesk offers to start it.
- **Ejecting** (Start → System Tools → **Eject Disc Image**): M: goes away and its copied files are deleted. The `.iso` file itself is kept.
- One image at a time. Mounting another one asks before replacing the current one.
- **Big Picture** (2026-12-05): Settings → **Install a program or disc image** does what Install... does, from the controller UI, and **Eject disc image** is there while M: holds a disc. Games installed either way join Big Picture's library by themselves, from their Desktop and Start shortcuts ([Steam Big Picture](STEAM_BIG_PICTURE.md#non-steam-games)).

## How it works

The console gives a title no way to mount an image file (no loop device), and Wine's `mountmgr` does not run in OrbisDesk's single process. So "mounting" copies the image's files out, once, and drive M: points at the copy.

| Part | What it does |
| --- | --- |
| [`native/disc_image/disc_image.c`](../native/disc_image/disc_image.c) | Reads the image: UDF 1.02–2.60 (type 1, sparable and metadata partitions) when the disc has it, otherwise ISO 9660 through its Joliet tree when there is one. The label and serial number are the ones Windows reports for the same disc, computed as Wine's `mountmgr` does. Not read: Rock Ridge, ISO 9660 interleaved files, packet-written (VAT) UDF. |
| [`native/disc_image/orbis_disc_image.c`](../native/disc_image/orbis_disc_image.c) → `C:\orbis\disc-image.exe` | Copies the files to `Z:\orbisdesk\discs\extracting` with a progress window (Cancel stops and deletes the copy), checks the free space first when the console reports it, writes `Z:\orbisdesk\discs\mounted.txt` (label, serial, file system, image path) and renames the folder to `mounted`, so M: never shows a partial disc. `/eject` renames it away and deletes it. |
| [`platform/ps4/pw_wine_fs.c`](../platform/ps4/pw_wine_fs.c) | M: is always in the drive table, mapped to `/data/orbisdesk/discs/mounted`. It is listed while that folder exists (`GetLogicalDrives` tests each root, W105), so it appears and goes away with the copy; Explorer's drive watcher then sends `WM_DEVICECHANGE`. `pw_wine_fs_disc_image_fd` tells whether a descriptor is on M:. |
| [`tools/build-wine-directory-ps4.py`](../tools/build-wine-directory-ps4.py) (ntdll `file.c`) | For a file or folder on M:, ntdll answers as Windows does for a CD-ROM: `FileFsDeviceInformation` is `FILE_DEVICE_CD_ROM_FILE_SYSTEM` on removable read-only media (`GetDriveType` gives `DRIVE_CDROM`), and the `mountmgr` query answers with the disc's label, serial number and file system (`CDFS` or `UDF`) from `mounted.txt`. Installers that check for their disc by label find it. |
| [`tools/build-guest-hw.py`](../tools/build-guest-hw.py) | Builds `appwiz.cpl` (64-bit) with `*.iso` in Install...'s installer filter. |
| [`tools/build-wine-hardware.py`](../tools/build-wine-hardware.py), [`tools/make-start-menu.py`](../tools/make-start-menu.py) | Build `disc-image.exe` into `C:\orbis`, associate `.iso` with it (`OrbisDesk.DiscImage`, "Mount", the optical drive icon) and add Mount/Eject Disc Image to System Tools. |

The copy needs as much free space as the disc's files take, and some time: it goes through Wine's file calls. The log has one line per step, `PWDISCIMG open|mounted|eject|setup ...` (with OrbisDesk's traces on), and every step is also in `Z:\orbisdesk\discs\disc-image.txt`.

## Console test

1. Start → Control Panel → Add/Remove Programs → **Install...**. Choose an installer `.exe`: it starts.
2. Install... again and choose an `.iso` (switch the filter to "All files" if it is not listed): the progress window, then "… is now drive M:" and the offer to start its setup program.
3. File Manager shows M: with the disc's label; its files open.
4. Start → System Tools → **Eject Disc Image**: M: goes away; `Z:\orbisdesk\discs` has no `mounted` folder.
5. The run log has `PWDISCIMG open`, `PWDISCIMG mounted ... renamed=1` and `PWDISCIMG eject removed=1`.
