// SPDX-License-Identifier: GPL-3.0-or-later
// Small OrbisDesk adapter over Playden's pinned, safety-checked Valve client installer.
#include "steam_valve_client.h"

#include "runtime/artifact_hash.h"
#include "runtime/steam_client_install.h"

namespace orbisdesk::steamclient {

ValveClientResult InstalledValveClient(const std::string& client_folder, const std::string& host_exe) {
  ValveClientResult current;
  const auto host_hash = playden::runtime::HashArtifactFile(host_exe);
  if (!host_hash) {
    current.error = "OrbisDesk's Steam host is missing or unreadable";
    return current;
  }
  if (const auto version = playden::runtime::SteamClientInstalled(client_folder, *host_hash)) {
    const auto client_hash = playden::runtime::HashArtifactFile(client_folder + "/steamclient64.dll");
    if (client_hash && playden::runtime::HashArtifactFile(client_folder + "/steamclient.dll")) {
      current.ok = true;
      current.version = *version;
      current.client_sha256 = *client_hash;
      return current;
    }
  }
  current.error = "Valve's Steam client is not downloaded yet";
  return current;
}

ValveClientResult EnsureValveClient(playden::steam::HttpClient& http, const std::atomic<bool>& cancel,
                                    const std::string& client_folder, const std::string& host_exe,
                                    const ValveClientProgress& progress) {
  ValveClientResult result;
  const auto host_hash = playden::runtime::HashArtifactFile(host_exe);
  if (!host_hash) {
    result.error = "OrbisDesk's Steam host is missing or unreadable";
    return result;
  }
  if (progress.phase) progress.phase->store(0);
  ValveClientResult current = InstalledValveClient(client_folder, host_exe);

  playden::steam::HttpRequest manifest_request;
  manifest_request.url = std::string(playden::runtime::kSteamClientCdn) + playden::runtime::kSteamClientManifest;
  manifest_request.timeout_ms = 20'000;
  manifest_request.max_response_bytes = 64 * 1024;
  manifest_request.headers.emplace_back("User-Agent", "OrbisDesk");
  const auto manifest_response = http.Perform(manifest_request, cancel);
  if (!manifest_response.ok() || manifest_response.status_code != 200) {
    if (current.ok) return current;
    result.error = "Valve's Steam client manifest could not be downloaded";
    return result;
  }
  const std::string manifest_text(manifest_response.body.begin(), manifest_response.body.end());
  const auto manifest = playden::runtime::ParseSteamClientManifest(manifest_text);
  if (!manifest) {
    if (current.ok) return current;
    result.error = "Valve's Steam client manifest could not be read";
    return result;
  }
  if (current.ok && current.version == manifest->version) return current;
  if (progress.total) progress.total->store(manifest->package.bytes);
  if (progress.phase) progress.phase->store(1);

  playden::runtime::RangeFetch fetch = [&](const std::string& url, std::uint64_t offset, std::uint64_t length,
                                           std::string* error) -> std::optional<std::string> {
    if (cancel.load(std::memory_order_relaxed)) {
      *error = "download canceled";
      return std::nullopt;
    }
    if (!length || length > 8 * 1024 * 1024) {
      *error = "invalid Valve client download range";
      return std::nullopt;
    }
    playden::steam::HttpRequest request;
    request.url = url;
    request.timeout_ms = 60'000;
    request.max_response_bytes = static_cast<std::size_t>(length);
    request.headers.emplace_back("User-Agent", "OrbisDesk");
    request.headers.emplace_back("Range", "bytes=" + std::to_string(offset) + "-" +
                                              std::to_string(offset + length - 1));
    const auto response = http.Perform(request, cancel);
    if (!response.ok() || response.status_code != 206 || response.body.size() != length) {
      *error = response.ok() ? "Valve's client CDN returned an incomplete range" : playden::steam::HttpFailureName(response);
      return std::nullopt;
    }
    // ranges come in order from where the kept part ends: what is in place is the end of this one
    const std::uint64_t placed = offset + length;
    if (progress.done) progress.done->store(placed);
    if (progress.fetched) progress.fetched->fetch_add(length);
    if (progress.phase && placed >= manifest->package.bytes) progress.phase->store(3);
    return std::string(reinterpret_cast<const char*>(response.body.data()), response.body.size());
  };

  const auto installed = playden::runtime::InstallSteamClient(client_folder, host_exe, fetch, *manifest,
                                                               /*replace=*/false, *host_hash);
  if (installed.result != "installed" && installed.result != "already") {
    result.error = installed.detail.empty() ? "Valve's Steam client could not be installed" : installed.detail;
    return result;
  }
  result.ok = true;
  result.installed_now = installed.result == "installed";
  result.version = installed.version;
  result.client_sha256 = installed.client_dll_sha256;
  if (result.client_sha256.empty()) {
    const auto digest = playden::runtime::HashArtifactFile(client_folder + "/steamclient64.dll");
    if (digest) result.client_sha256 = *digest;
  }
  if (result.client_sha256.empty()) {
    result.ok = false;
    result.error = "Valve's Steam client has no readable 64-bit client DLL";
  }
  return result;
}

bool ClearValveClientSignIn(const std::string& client_folder) {
  return playden::runtime::RemoveSteamClientSignIn(client_folder);
}

}  // namespace orbisdesk::steamclient
