// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "runtime/publisher_account.h"
#include "runtime/publisher_manifest.h"
#include "runtime/publisher_pack.h"

#include <cstdint>
#include <string>

namespace orbisdesk::rockstar {

inline constexpr char kPackRoot[] = "/data/orbisdesk/steam/publisher";
inline constexpr char kPackCache[] = "/data/orbisdesk/steam/publisher-cache";
inline constexpr char kAccountRoot[] = "/data/orbisdesk/steam/publisher-account";

bool EnsurePack(const std::string& ca_bundle, std::string* pack_dir, std::string* reason);
bool LoadManifest(const std::string& pack_dir, playden::runtime::PublisherStageManifest* manifest,
                  std::string* reason);
bool AcceptSignIn(const std::string& ca_bundle, const std::string& pack_dir, std::string credential,
                  std::string* display, std::string* reason);
playden::runtime::PublisherAccount Account();
bool RefreshAccount(const std::string& ca_bundle, const std::string& pack_dir, std::string* reason);
bool SignOut(std::string* reason);
// The game's title folder, below install_root, where Playden's pack paths are rooted: the root when it holds
// title.rgl, else the first direct child that does (case-insensitive order), as Playden's DetectPublisher finds
// Rockstar's games. GTA IV's is GTAIV\, beside GTAIV.exe. "" when none holds it.
std::string TitleRoot(const std::string& install_root);
bool CredentialPath(const std::string& title_root, std::string* path, std::string* reason);
// Also used when the Explorer launch request fails before steam-open can take ownership.
bool RemoveTitleCredential(const std::string& title_root, std::string* reason);
// title_root: TitleRoot(install_root). The Social Club runtime comes from the game's installer below install_root.
bool PrepareTitle(const std::string& ca_bundle, const std::string& pack_dir,
                  const playden::runtime::PublisherStageManifest& manifest, const std::string& install_root,
                  const std::string& title_root, std::string* reason);

}  // namespace orbisdesk::rockstar
