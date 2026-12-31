// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "steam/backend/family_groups.h"

#include <cstdint>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace orbisdesk {

// CM's owned_apps is the union of personally owned and borrowed app licenses. shared_apps identifies
// apps that are reachable only through family loans, so remove those before deciding which family-list
// entries should remain labeled as personally owned. GetOwnedGames supplies another authoritative set
// of personally owned game IDs.
inline std::set<std::uint32_t> PersonallyOwnedApps(const std::set<std::uint32_t>& licensed_apps,
                                                   const std::set<std::uint32_t>& shared_licenses,
                                                   const std::vector<std::uint32_t>& owned_games) {
  std::set<std::uint32_t> apps = licensed_apps;
  for (const auto app : shared_licenses) apps.erase(app);
  apps.insert(owned_games.begin(), owned_games.end());
  return apps;
}

// Steam's family endpoint supplies names and types; the CM license list establishes which apps this
// account can actually install. Keep the two sources intersected, and leave owned titles in the owned
// list so they are not mislabeled as borrowed.
inline std::vector<std::uint32_t> FamilyGameApps(const std::set<std::uint32_t>& shared_licenses,
                                                const std::set<std::uint32_t>& owned_apps,
                                                const playden::steam::SharedLibrary* family) {
  std::vector<std::uint32_t> apps;
  if (!family) return apps;
  for (const auto& app : family->apps) {
    if (!shared_licenses.count(app.appid) || owned_apps.count(app.appid) || app.exclude_reason != 0) continue;
    if (app.app_type != playden::steam::kFamilyAppTypeGame && app.app_type != playden::steam::kFamilyAppTypeDemo)
      continue;
    apps.push_back(app.appid);
  }
  std::sort(apps.begin(), apps.end());
  apps.erase(std::unique(apps.begin(), apps.end()), apps.end());
  return apps;
}

// Issue 653: GetOwnedGames leaves out a free game the account added but never played (include_played_free_games
// lists only played ones) and every demo. Both are in the account's own licenses: the apps of each licensed
// package that the owned and family lists (`listed`) don't cover, much as Playden's EntitledLibraryBackend picks them.
// A package with a listed app is a bought game (and its DLC) already shown. A package borrowed from a family member is
// the family list's business. Package 0 is Steam's basic free package, which every account holds: Valve's free games
// (Dota 2, Team Fortress 2) are in it and get no license of their own when added to a library, so its apps are taken
// whatever else it holds (Playden leaves it out). What is left still holds DLC, tools, servers and SDKs: the library
// keeps only the ones PICS calls a game or a demo (LicensedAppShown) with Windows depots.
// Spacewar, the Steamworks SDK's sample game: in package 0 as a "game" with a Windows depot, but no store page and
// nothing to play.
constexpr std::uint32_t kSpacewarApp = 480;

inline std::vector<std::uint32_t> LicensedOnlyApps(
    const std::map<std::uint32_t, std::vector<std::uint32_t>>& package_apps,
    const std::set<std::uint32_t>& shared_licenses, const std::vector<std::uint32_t>& listed) {
  const std::set<std::uint32_t> shown(listed.begin(), listed.end());
  std::set<std::uint32_t> apps;
  for (const auto& entry : package_apps) {
    const auto& members = entry.second;
    const auto any = [&](const std::set<std::uint32_t>& in) {
      return std::any_of(members.begin(), members.end(), [&](std::uint32_t app) { return in.count(app) != 0; });
    };
    if (entry.first != 0 && (any(shared_licenses) || any(shown))) continue;
    for (const auto app : members)
      if (app && app != kSpacewarApp && !shown.count(app)) apps.insert(app);
  }
  return {apps.begin(), apps.end()};
}

// PICS's common/type for an app LicensedOnlyApps found: only games and demos go in the library.
inline bool LicensedAppShown(const std::string& type) {
  std::string t = type;
  for (auto& c : t) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  return t == "game" || t == "demo";
}

}  // namespace orbisdesk
