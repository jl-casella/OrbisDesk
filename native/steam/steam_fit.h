// SPDX-License-Identifier: GPL-3.0-or-later
// Will a game probably not run on a PS4? Read from its store's minimum requirements (Steam's store, GOG's catalog) and
// Steam's Deck report (kernel anti-cheat), judged against what a PS4 gives a Windows game under OrbisDesk. Only a
// warning: the install page says it and INSTALL ANYWAY goes on (native/steam/steam_store_page.inc.cpp).
//
// The lines were checked against games known to run on the console (2026-12-30): Skyrim SE asks 8 GB and Deep Rock
// Galactic 6 GB of memory, DELTARUNE says DirectX 12, and all three run. So memory counts above 8 GB, DirectX 12 only
// beside a graphics card the list names, and a card only when every card named is above the PS4 Pro's (an RX 470).
// No check of 64-bit: OrbisDesk runs 64-bit games.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace orbisdesk {

// A store's minimum requirements, as text ("12 GB RAM"); empty when it doesn't say
struct MinimumRequirements {
  bool found = false;
  std::string processor, memory, graphics, directx, notes;
};

// Steam's store (store.steampowered.com/api/appdetails?appids=<app>): pc_requirements.minimum, an HTML list
std::string SteamRequirementsUrl(std::uint32_t app);
MinimumRequirements ParseSteamRequirements(const std::string& body, std::uint32_t app);
// Steam's Deck compatibility report: kernel anti-cheat shows as an UnsupportedAntiCheat test result
std::string SteamDeckReportUrl(std::uint32_t app);
bool ParseDeckAntiCheat(const std::string& body);
// GOG's catalog (api.gog.com/v2/games/<id>): the Windows minimum
std::string GogRequirementsUrl(std::uint64_t product);
MinimumRequirements ParseGogRequirements(const std::string& body);

// How a graphics card compares, a GeForce GTX 750 Ti being 100 (the PS4's class; the Pro's RX 470 is about 210).
// 0 when the name isn't one this knows.
int GraphicsScore(const std::string& name);

struct GameFit {
  bool judged = false;               // requirements (or a known game's entry) were found
  bool warn = false;                 // probably won't run
  std::vector<std::string> reasons;  // why, each a phrase to follow "it" ("needs 12 GB of memory")
};
// `anticheat`: the game uses kernel anti-cheat. `app`: its Steam app (0 when none), for the known games' entries,
// which decide either way.
GameFit JudgeFit(const MinimumRequirements& minimum, bool anticheat, std::uint32_t app);

}  // namespace orbisdesk
