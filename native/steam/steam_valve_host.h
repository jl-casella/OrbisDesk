// SPDX-License-Identifier: GPL-3.0-or-later
// The headless Valve-client host's handshake with OrbisDesk (docs/STEAM_ONLINE.md): plain files in one folder,
// /data/orbisdesk/steam on the console, which the host sees as Z:\orbisdesk\steam.
//   online-session.txt   the account handoff (mode 0600); the host reads it once and deletes it (keep=0)
//   steam-host.ready     the host's answer: "ok", or "failed <reason>"
//   steam-host.stop      OrbisDesk asks the host to log off and exit
//   steam-host.stopped   the host's confirmation
// No Playden code here: the host tests build the Big Picture client with this file and without Playden PS4.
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

// All four files (the handoff included).
void ClearFiles(const std::string& dir);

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
