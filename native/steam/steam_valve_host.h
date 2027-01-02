// SPDX-License-Identifier: GPL-3.0-or-later
// The headless Valve-client host's handshake with OrbisDesk (docs/STEAM_ONLINE.md): plain files in one folder,
// /data/orbisdesk/steam on the console, which the host sees as Z:\orbisdesk\steam.
//   online-session.txt   the account handoff (mode 0600); the host reads it once and deletes it (keep=0)
//   steam-host.ready     the host's answer: "ok", or "failed <reason>"
//   steam-host.stop      OrbisDesk asks the host to log off and exit
//   steam-host.stopped   the host's confirmation
//   steam-host.alive     while the host stays between games: "alive <signed in: 0|1> <app> <tick>", rewritten every
//                        second with a new tick (patch 0004)
//   steam-host.next      OrbisDesk asks a staying host to take the next game: "app=<id>"; it answers in steam-host.ready
//   (native/steam/patches-playden-host/0003)
// No Playden code here: the host tests build the Big Picture client with this file and without the pinned Playden Steam host source.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace orbisdesk::steamhost {

// The folder, private to the title (0700).
bool PrepareStateDir(const std::string& dir);

// The account for one Play, written to a temporary file (0600) and renamed into place.
bool WriteSessionHandoff(const std::string& dir, std::uint32_t app, std::uint64_t steam_id,
                         const std::string& account_name, const std::string& refresh_token,
                         const std::string& client_sha256);

// All the files (the handoff included).
void ClearFiles(const std::string& dir);

// A host that stays between games and is still running: the tick in its alive file moves within `wait_ms` (read every
// 100 ms; the host writes a new one every second). Not the file's time: 05.61 on the console took a live host for a
// dead one by it. *signed_in: whether its account is still signed in to Steam.
bool HostAlive(const std::string& dir, int wait_ms, bool* signed_in);

// The next game for a host that stays: its last answer goes, then "app=<id>" (0600). WaitForReady takes its answer.
bool RequestNextGame(const std::string& dir, std::uint32_t app);

// A handoff a title left behind when it ended before the host read it (the title crashed while the host was
// starting): the client removes it when it opens. True when one was there.
bool RemoveStaleHandoff(const std::string& dir);

enum class Ready { kOk, kFailed, kExited, kTimeout };

// Polls the ready file every 100 ms for up to `timeout_ms`. `host_exited` says the host's process ended before
// it answered. `failure` gets the host's "failed ..." line.
Ready WaitForReady(const std::string& dir, int timeout_ms, const std::function<bool()>& host_exited,
                   std::string* failure);

// Asks the host to log off and exit and waits up to `timeout_ms` for its confirmation (true when it came). The
// handshake files are cleared either way.
bool Stop(const std::string& dir, int timeout_ms);

}  // namespace orbisdesk::steamhost
