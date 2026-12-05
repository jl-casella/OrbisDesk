# Native Steam online launch mode

[English](STEAM_ONLINE.md) | [Español](STEAM_ONLINE-es.md)

**Status:** implementation candidate; host compile and host launch-mode tests pass, but OrbisDesk's full PS4 build and console run are still required.

## Goal and boundary

OrbisDesk keeps its native Big Picture UI, Steam authentication, library and depot installer. It does not start Valve's desktop client or ask Steam to install games. For a selected game, it starts a small Windows helper beside the game. The helper loads Valve's current official `steamclient.dll` files, signs in with the account already authenticated in OrbisDesk, and stays alive while the game runs. The game uses the Steam DLLs already present in its install. This is intended to make Steam networking and legitimate Steam ownership/subscription checks work through Valve's own client.

This is the Playden PS4 architecture ported into OrbisDesk. The source for the host and Valve client installer is pinned in `dependencies.lock.json` as `playden-ps4-steam-host` at `6b21ed26f974c53afd9a333a9e3f9b885f59b157`. The existing Playden PS5 SteamKit code remains the reference for OrbisDesk's native account and HTTP layers. gbe_fork remains available as a separate compatibility choice; it is not used for Online mode.

## Launch sequence

1. The player selects **Valve Steam (Online)** for a Steam game in Big Picture. SteamStub games recommend this mode. In it, Play is available for a SteamStub game too: Valve's client is running beside the game, so the SteamStub block of the other modes does not apply.
2. At Play, OrbisDesk confirms it has a signed-in account and that Valve's client is already installed and whole for this host, without using the network. Play never downloads the client. If it is missing, the game does not start: a message says the Steam client must be downloaded first (about 60 MB, once) and offers **Download**, or **Queue download** when a game is downloading. The client then appears under **Downloads** as its own entry, with its progress, speed and a Square to stop it. One download runs at a time, so a queued client starts when the current download ends, and Square on the queued row removes it. While the client downloads or waits, Play on an Online game says so and points to Downloads. When the download ends, a result page says the client is ready, or why it failed.
   The download takes Valve's current `bins_win64` client package from Valve's CDN. The Playden installer verifies the manifest hash and the extracted client files. What was fetched stays in the download folder when it stops, and the next download resumes it. Valve's desktop `steam.exe` is not retained; the pinned Playden host executable is installed in its place. An installed client is used as it is: Play does not check Valve for a newer version. When a new OrbisDesk package brings a different host, a whole client installed with the earlier OrbisDesk host takes the new host as its `steam.exe` in place of downloading Valve's files again; any other client is downloaded again.
3. OrbisDesk removes saved client sign-in state so the helper uses the current OrbisDesk account, then writes a mode-0600 handoff under `/data/orbisdesk/steam/online-session.txt`. The handoff contains the game's AppID, SteamID, account name, refresh token and the expected client DLL hash. The helper reads and deletes it.
4. Before launching the helper, OrbisDesk sets the Wine `steam.exe` execution profile to `separate`. This uses OrbisDesk's existing GoldHEN helper-process path, so the client host does not share the game's address space and does not own a GPU surface.
5. The helper loads Valve's client DLL, logs in, publishes Steam's active-process registry values and waits for the app entitlement result. The sign-in may take up to 120 s from the helper's start and the entitlement wait ends by 130 s; Big Picture's splash waits up to 150 s for readiness. On the console, Steam's HTTPS `ISteamDirectory/GetCMListForConnect` was seen failing after about 35 s before Steam's UDP fallback signed in at about 42 s, past the earlier 45 s limit. It writes readiness and a token-free log under `/data/orbisdesk/steam/`.
6. After the host reports ready, OrbisDesk writes `steam_appid.txt` beside the chosen game executable and in its working directory, then launches the game's executable with the game's own Steam files. It does not run `ClaimSteamRegistration` during this launch; doing so would erase the active client registration.
7. When the game exits, the host stays signed in for the next Online game ([below](#the-host-between-games)). Sign-in failure, an early host exit or a timeout cleans up the handoff and requests host shutdown.

## The host between games

Only the first Online game after OrbisDesk starts waits for the sign-in. After that, the host stays signed in, and the next Online game starts through it at once, whether it is the same game again or another one. Steps 2 to 5 above are skipped, and a short "Starting Steam Online" screen replaces the timed bar. This holds for Play and for shortcuts, tiles and links.

- **Taking the next game.** Big Picture writes `steam-host.next` (`app=<id>`, mode 0600) and the host answers in `steam-host.ready` as before. The host switches its AppID and waits up to 10 s for the client to know that the account owns the game. The account is not handed over again: no new handoff is written.
- **Is it still there?** While the host stays, it rewrites `steam-host.alive` every second with "alive", whether its account is signed in, the AppID and a tick that changes each time. It holds no account data. Big Picture counts a host as alive when it sees that tick change within 2.5 s. It does not use the file's time: on 05.61 the console did not update it with the writes, so the watchdog stopped a live host as "not answering" about 5 s after its game ended (`why=not_answering`). A host is reused only when it is alive, says signed in, and was signed in with the same account. Otherwise it is stopped and a new one starts as before. If the host does not answer the next-game request within 20 s, it is also stopped and a new one starts. Nothing waits on a host that has died.
- **One game at a time.** A host is "in use" from the start of its game until steam-open or Big Picture sees that game end. Another Online game started meanwhile gets a message to close the first one.
- **When it stops.** After 15 minutes without an Online game: a watchdog thread checks every 5 s, and also stops a host whose tick has not moved in two checks in a row. It also stops at sign-out (Big Picture's Settings or the sign-out on a library error), from **Settings > Steam Online** (Cross; refused while a game uses it), and with the title, as before. It keeps running when Big Picture closes, so a client opened for a shortcut and closed after its game leaves it for the next one.
- These are host patch 0003 ([native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/)) and [steam_valve_host.cpp](../native/steam/steam_valve_host.cpp) (`HostAlive`, `RequestNextGame`).

## Shortcuts, PS4 Home tiles and steam://run

An Online game also starts from its Desktop and Start shortcuts, its PS4 Home tile and `steam://run` links, not only from Play. These paths run `C:\orbis\steam-open.exe` inside Wine. That program has no account session, so it hands the start to the title's Steam client, which starts the game as Play does:

1. Choosing Valve Steam (Online) in Launch Mode writes the game's launch plan as `state=online` (`Z:\orbisdesk\steam\launch\<app>.plan`). Its shortcuts are rewritten to start `steam-open.exe --play <app>`. A tile made after the choice starts the same thing. A tile made before it keeps what it was made with, so remove it and add it again. For games set to Online before this change, **Create shortcuts** in Settings rewrites their shortcuts once; the plans are rewritten when the client opens.
2. steam-open writes a `steam://run` link's arguments to `Z:\orbisdesk\steam\online-request.txt` with a random token; a shortcut or tile has none. Then it sends `<steam-online> <app> <token>` to the native side through the existing pad-profile channel ([hw_pad.c](../native/hw_pad.c)). Neither carries account data. If the Steam client is not open, it opens for the request. If it is behind a game, it comes back over it.
3. Big Picture starts the game as Play does, on its own screen: the client check and download offer, the account handoff (or the host that stayed, [below](#the-host-between-games)), the splash, then the game through the title's launch requests, with the link's arguments. It shows the reason on its screen when the game can't start. The handoff stays the same mode-0600 file, deleted when the host reads it, and no token reaches the shortcut, the plan, the request or the logs.
4. From the desktop, steam-open ends as soon as the client has taken the request, and Explorer answers the launch requests. It cannot stay: it runs as a guest, and only one guest of a program runs at a time. The next `steam-open.exe` the client starts, `--register` or `--prepare-steam-host`, would end it. On 05.61 (run-0194) that ended the waiting steam-open, so the game never started and the host stayed "in use".
5. From a PS4 Home tile, OrbisDesk starts without the desktop and steam-open is the title's main program, not a guest. No Explorer runs there, so steam-open answers the launch requests itself (`Z:\orbisdesk\process-p014\title-launch`, as [patch-explorer-open.py](../tools/patch-explorer-open.py) does on the desktop). It waits for `Z:\orbisdesk\steam\online-reply.txt`: `<token> ended` once the game has gone, or `<token> failed`. Then it ends, and the title with it. If the client ends while the game runs, it answers `failed`, so the tile never waits for ever.
6. The game ends as one started by Play: the host stays for the next game ([The host between games](#the-host-between-games)). If the client was opened only for this request, it closes after the game, unless a download is running. If it was already open, it comes back as after Play.

If no account is signed in, the client shows "STEAM IS NOT SIGNED IN ON THIS CONSOLE. OPEN STEAM IN ORBISDESK, SIGN IN, THEN START THE GAME AGAIN." instead of its sign-in screen, then closes. A second request while one is being prepared is told that Steam is busy. A request for another game while one started from Steam runs is refused with a message. A `steam://run` from the running game's own launcher starts the game beside it at once, because its host is already up.

## Paths and diagnostics

- Valve client files: `/data/orbisdesk/steam-client/client/`
- Download/resume state: `/data/orbisdesk/steam-client/downloads/`
- Packaged host executable: `C:\orbis\steam\steam-host.exe` in the Wine prefix; the client installer copies it to the Valve client folder as `steam.exe`. It is built from the pinned Playden PS4 source with [native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/) applied without fuzz: OrbisDesk's handoff paths and the stop handshake (0001), the 120 s sign-in and 130 s entitlement deadlines (0002), the host staying between games (0003: `steam-host.alive`, `steam-host.next`), and the alive file's tick with a log line for each way the host leaves (0004).
- Account handoff and stop/ready markers: `/data/orbisdesk/steam/` ([steam_valve_host.cpp](../native/steam/steam_valve_host.cpp)). The handoff is written to a temporary file with mode 0600 and renamed into place; the host deletes it as soon as it reads it (`keep=0`). If the title ends before the host reads it, the Steam client removes it the next time it opens (`PWSTEAM valve_host stale_handoff_removed=1`).
- Host log: `/data/orbisdesk/steam/steam-host.log`; it must never contain the refresh token
- Useful native log events: `PWSTEAM valve_client`, `PWSTEAM valve_host`, `PWSTEAM launch_mode`, `PWSTEAM play ended`, and `PWSTEAM online` (requests from shortcuts, tiles and links). steam-open writes `PWSTEAM url run via=... plan=online` to `Z:\orbisdesk\steam\url-run.txt`.

## The host in a separate process

The Valve client runs as its own PS4 process (native/pop_wine_child.c), a client of the title's wineserver. What it needed there, found on hardware from 05.42 to 05.56:

- Network settings: that process cannot load libSceNetCtl, so the title publishes what it reads to `/data/orbisdesk/process-p014/netctl-info.bin` before each separate start ([pw_wine_netctl.c](../platform/ps4/pw_wine_netctl.c)); without it iphlpapi listed no adapters and Steam never tried to connect.
- Socket options ([pw_wine_sockopt.c](../platform/ps4/pw_wine_sockopt.c), [test](../tests/test_wine_sockopt_host.py)): Windows' IP_DONTFRAGMENT becomes the kernel's IP_DONTFRAG; a zero SO_SNDBUF/SO_RCVBUF and the keep-alive timing the kernel lacks succeed and keep the system's values. Each refusal made Steam drop the socket ("Unable to set default socket options, error 10022").
- Root certificates: Wine reads CA bundles at fixed Unix paths the console lacks, so the Valve client could not verify `api.steampowered.com` and dropped each TLS connection after the handshake. crypt32 now reads the CA bundle OrbisDesk installs for its own Steam client (`C:\orbis\steam\cacert.pem`) first ([build-unixlibs-ps4.py](../tools/build-unixlibs-ps4.py)).
- cryptnet ([build-guest-hw.py](../tools/build-guest-hw.py)): a revocation-list request opened without a context fails as a timeout instead of waiting on a NULL context.
- No AudioOut in that process: Wine's audio driver test never returned there, so the driver reports no device and the host goes on silent.
- Thread data: some of its threads found another thread's Unix thread data through pthread_getspecific while their TEB and stack were their own, so a server wait went to the wrong thread and never woke up. A lookup whose stack lies inside the TEB thread's data block returns that thread's data (`P036 thread_data_by_teb`, once per process).
- `C:\orbis\winedebug-separate.txt` adds Wine debug channels to this process only, as `C:\orbis\winedebug.txt` does for the title.

## The game loading Valve's steamclient64.dll

In Online mode the game is a guest of the title, and its `steam_api64.dll` loads `steamclient64.dll`, `tier0_s64.dll` and `vstdlib_s64.dll` from the Valve client's folder (`Z:\orbisdesk\steam-client\client`). Up to 05.68 that load failed every time (W303 run-0277 and run-0279, Hollow Knight: Silksong: "Steam failed to initialize"):

- `steamclient64.dll` imports `Secur32.dll`, whose DllMain asks LSA for its security packages; with no lsass it calls `OpenSCManager` (`start_samss`). OrbisDesk's OpenSCManager started `services.exe` as a guest, but that guest's thread waits for the loader lock the game's thread holds, so the start timed out after 30 s (`PWSCM started wait=258`), twice.
- Launching that guest swept the "leftovers of ended guests": modules outside every live guest's folder, which included the Valve DLLs being loaded and the system modules only they used. The game's thread returned into unmapped code (`PWFAULT ... access=8`), `Initialization of "Secur32.dll" failed`, and `steamclient64.dll` did not load.

Since 05.69 OpenSCManager does not start the manager while the calling thread holds the loader lock (`PWSCM not started: the loader lock is held`; Secur32 continues without LSA packages, as before 04.78), and a module another live guest loaded is left at any guest's launch or exit wherever its file is (`PWGUEST kept ... outside its folder`). Whether the game then reaches the host through Steam's IPC across the two PS4 processes has not been observed yet.

## Validation still required

- Build the full hosted OrbisDesk object and hardware package with the pinned sources.
- Confirm the packaged host is the exact OrbisDesk-adapted host, the separate process profile is set, and all Wine/client/handoff paths agree.
- On the PS4, use a legitimately owned account and test a known online Steamworks title; confirm the client reaches ready, the game sees the real Steam user, and networking works.
- Test a SteamStub-protected game the account owns, then a family-shared or subscription-entitled game if available. The host's ownership report is diagnostic; Valve remains authoritative, and this change does not bypass ownership checks.
- Close the game normally and by returning to Big Picture; verify the host logs off and exits and the next launch starts cleanly.
- With the client missing, confirm Play neither starts the game nor downloads anything without a confirmation, the download appears under Downloads with its progress (also when queued behind a game), and the Online game starts once it has finished.
- Test no-account, network failure, host timeout, client update and interrupted download paths. Confirm every failure leaves no refresh token or stale active-process registration behind.
- Play an Online game, close it and press Play again, then start another Online game: only the first waits for the sign-in, and the log shows `PWSTEAM valve_host reused=1`. Leave Big Picture idle for 15 minutes and confirm `stopped=1 why=idle`. Sign out and use Settings > Steam Online, and confirm the host stops. End the host's process and confirm the next game starts a new one.
- Start an Online game from its Desktop shortcut with the client closed and with it open, from its PS4 Home tile, and from a `steam://run` link. Each time, confirm the splash, the game, the host stopping after the game, and the return to the desktop, Big Picture or PS4 Home. Repeat signed out and confirm the message.

Do not treat a successful host build or a ready marker as proof that the game received Steam networking or passed Valve's ownership check.
