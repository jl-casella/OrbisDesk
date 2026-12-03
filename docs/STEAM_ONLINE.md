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
7. When the game exits, OrbisDesk asks the host to log off and stop. Sign-in failure, an early host exit, timeout or game launch failure also cleans up the handoff and requests host shutdown.

## Shortcuts, PS4 Home tiles and steam://run

An Online game also starts from its Desktop and Start shortcuts, its PS4 Home tile and `steam://run` links, not only from Play. These paths run `C:\orbis\steam-open.exe` inside Wine. That program has no account session, so it asks the title's Steam client to prepare the game and then starts the game itself:

1. Choosing Valve Steam (Online) in Launch Mode writes the game's launch plan as `state=online` (`Z:\orbisdesk\steam\launch\<app>.plan`), with the same executable Play starts. Its shortcuts are rewritten to start `steam-open.exe --play <app>`. A tile made after the choice starts the same thing. A tile made before it keeps what it was made with, so remove it and add it again. For games set to Online before this change, **Create shortcuts** in Settings rewrites their shortcuts once; the plans are rewritten when the client opens.
2. steam-open sends `<steam-online> <app> <token>` to the native side through the existing pad-profile channel ([hw_pad.c](../native/hw_pad.c)). The request carries only the app ID and a random token, no account data. If the Steam client is not open, it opens for the request. If it is behind a game, it comes back over it.
3. Big Picture prepares the game as Play does, on its own screen: the client check and download offer, the account handoff, the host and the splash. It answers in `Z:\orbisdesk\steam\online-reply.txt` with `<token> ready`, or `<token> failed <why>`. An empty why means Big Picture already showed the reason on its screen. The handoff stays the same mode-0600 file, deleted when the host reads it, and no token reaches the shortcut, the plan, the reply or the logs.
4. On `ready`, Big Picture hides and steam-open starts the game with `CreateProcessW`, with the URL's arguments for `steam://run`. It waits for the game and for whatever the game started. Programs that were already running before the game are not waited for. Then it sends `<steam-online-end> <token>`, and Big Picture stops the host.
5. If the client was opened only for this request, it closes after the game, unless a download is running, and the desktop or the tile's end follows. If it was already open, it comes back as after Play.

If no account is signed in, the client does not show its sign-in screen for such a request. steam-open shows: "Steam is not signed in on this console. Open Steam in OrbisDesk, sign in, then start the game again." A second request while one is being prepared is told that Steam is busy. A request for another game while one started from Steam runs is refused with a message. A `steam://run` from the running game's own launcher is answered `ready` at once, because its host is already up.

A PS4 Home tile starts OrbisDesk without the desktop, so no Explorer answers the launch requests Big Picture uses to start the host. For a tile's start (`--wait`), steam-open answers them itself while the game is being prepared and while it runs (`Z:\orbisdesk\process-p014\title-launch`, as [patch-explorer-open.py](../tools/patch-explorer-open.py) does on the desktop).

## Paths and diagnostics

- Valve client files: `/data/orbisdesk/steam-client/client/`
- Download/resume state: `/data/orbisdesk/steam-client/downloads/`
- Packaged host executable: `C:\orbis\steam\steam-host.exe` in the Wine prefix; the client installer copies it to the Valve client folder as `steam.exe`. It is built from the pinned Playden PS4 source with [native/steam/patches-playden-ps4](../native/steam/patches-playden-ps4/) applied without fuzz: OrbisDesk's handoff paths and the stop handshake (0001), and the 120 s sign-in and 130 s entitlement deadlines (0002).
- Account handoff and stop/ready markers: `/data/orbisdesk/steam/` ([steam_valve_host.cpp](../native/steam/steam_valve_host.cpp)). The handoff is written to a temporary file with mode 0600 and renamed into place; the host deletes it as soon as it reads it (`keep=0`). If the title ends before the host reads it, the Steam client removes it the next time it opens (`PWSTEAM valve_host stale_handoff_removed=1`).
- Host log: `/data/orbisdesk/steam/steam-host.log`; it must never contain the refresh token
- Useful native log events: `PWSTEAM valve_client`, `PWSTEAM valve_host`, `PWSTEAM launch_mode`, `PWSTEAM play ended`, and `PWSTEAM online` (requests from shortcuts, tiles and links). steam-open writes `PWSTEAM url run via=... plan=online` to `Z:\orbisdesk\steam\url-run.txt`.

## The host in a separate process

The Valve client runs as its own PS4 process (native/pop_wine_child.c), a client of the title's wineserver. What it needed there, found on hardware from 05.42 to 05.56:

- Network settings: that process cannot load libSceNetCtl, so the title publishes what it reads to `/data/orbisdesk/process-p014/netctl-info.bin` before each separate start ([pw_wine_netctl.c](../platform/ps4/pw_wine_netctl.c)); without it iphlpapi listed no adapters and Steam never tried to connect.
- Socket options ([pw_wine_sockopt.c](../platform/ps4/pw_wine_sockopt.c), [test](../tests/test_wine_sockopt_host.py)): Windows' IP_DONTFRAGMENT becomes the kernel's IP_DONTFRAG; a zero SO_SNDBUF/SO_RCVBUF and the keep-alive timing the kernel lacks succeed and keep the system's values. Each refusal made Steam drop the socket ("Unable to set default socket options, error 10022").
- cryptnet ([build-guest-hw.py](../tools/build-guest-hw.py)): a revocation-list request opened without a context fails as a timeout instead of waiting on a NULL context.
- No AudioOut in that process: Wine's audio driver test never returned there, so the driver reports no device and the host goes on silent.
- Thread data: some of its threads found another thread's Unix thread data through pthread_getspecific while their TEB and stack were their own, so a server wait went to the wrong thread and never woke up. A lookup whose stack lies inside the TEB thread's data block returns that thread's data (`P036 thread_data_by_teb`, once per process).
- `C:\orbis\winedebug-separate.txt` adds Wine debug channels to this process only, as `C:\orbis\winedebug.txt` does for the title.

## Validation still required

- Build the full hosted OrbisDesk object and hardware package with the pinned sources.
- Confirm the packaged host is the exact OrbisDesk-adapted host, the separate process profile is set, and all Wine/client/handoff paths agree.
- On the PS4, use a legitimately owned account and test a known online Steamworks title; confirm the client reaches ready, the game sees the real Steam user, and networking works.
- Test a SteamStub-protected game the account owns, then a family-shared or subscription-entitled game if available. The host's ownership report is diagnostic; Valve remains authoritative, and this change does not bypass ownership checks.
- Close the game normally and by returning to Big Picture; verify the host logs off and exits and the next launch starts cleanly.
- With the client missing, confirm Play neither starts the game nor downloads anything without a confirmation, the download appears under Downloads with its progress (also when queued behind a game), and the Online game starts once it has finished.
- Test no-account, network failure, host timeout, client update and interrupted download paths. Confirm every failure leaves no refresh token or stale active-process registration behind.
- Start an Online game from its Desktop shortcut with the client closed and with it open, from its PS4 Home tile, and from a `steam://run` link. Each time, confirm the splash, the game, the host stopping after the game, and the return to the desktop, Big Picture or PS4 Home. Repeat signed out and confirm the message.

Do not treat a successful host build or a ready marker as proof that the game received Steam networking or passed Valve's ownership check.
