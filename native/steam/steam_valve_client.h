// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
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

// Installs Valve's current Windows client files from Valve's CDN beside OrbisDesk's host. Valve's
// steam.exe is deliberately not kept: the Playden host replaces it and loads the client's DLL.
ValveClientResult EnsureValveClient(playden::steam::HttpClient& http, const std::atomic<bool>& cancel,
                                    const std::string& client_folder, const std::string& host_exe);
bool ClearValveClientSignIn(const std::string& client_folder);

}  // namespace orbisdesk::steamclient
