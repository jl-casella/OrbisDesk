// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "steam/backend/http_client.h"

namespace orbisdesk::steamclient {

struct ValveClientResult {
  bool ok = false;
  bool installed_now = false;
  std::string version;
  std::string client_sha256;
  std::string error;
};

// Where a download shows how far it is (Big Picture's Downloads entry): the package's bytes, the bytes in place
// (a resumed download starts at what was kept) and those fetched in this run. phase: 0 asking Valve which client is
// current, 1 downloading, 3 checking the package and unpacking it. Each pointer may be null.
struct ValveClientProgress {
  std::atomic<std::uint64_t>* total = nullptr;
  std::atomic<std::uint64_t>* done = nullptr;
  std::atomic<std::uint64_t>* fetched = nullptr;
  std::atomic<int>* phase = nullptr;
};

// Installs Valve's current Windows client files from Valve's CDN beside OrbisDesk's host. Valve's
// steam.exe is deliberately not kept: the Playden host replaces it and loads the client's DLL.
ValveClientResult EnsureValveClient(playden::steam::HttpClient& http, const std::atomic<bool>& cancel,
                                    const std::string& client_folder, const std::string& host_exe,
                                    const ValveClientProgress& progress = {});
// The client already installed and whole for this host, without the network: ok with its version and
// steamclient64.dll's SHA-256, or not ok when it has to be downloaded first (EnsureValveClient).
ValveClientResult InstalledValveClient(const std::string& client_folder, const std::string& host_exe);
bool ClearValveClientSignIn(const std::string& client_folder);

}  // namespace orbisdesk::steamclient
