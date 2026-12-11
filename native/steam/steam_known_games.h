// SPDX-License-Identifier: GPL-3.0-or-later
// Per-game defaults that a game's own Steam data does not say, validated on the console. A game in a list gets
// the value when nobody chose otherwise; the user's own choice (Triangle's launch mode, EXECUTABLE) always wins.
// Add a game with the run that showed the value is needed.
#ifndef ORBISDESK_STEAM_KNOWN_GAMES_H
#define ORBISDESK_STEAM_KNOWN_GAMES_H

#include <cstdint>
#include <cstring>

namespace orbisdesk {

// The launch mode a game is recommended and starts in when nobody chose one, in place of the one its install
// record suggests (steam_bigpicture.inc.cpp RecommendedLaunchMode and DefaultLaunchMode). The mode is one of
// kModeNames: "direct", "api", "coldclient", "compat" or "online".
struct KnownLaunchMode {
  std::uint32_t app;
  const char* mode;
};
inline constexpr KnownLaunchMode kKnownLaunchModes[] = {
    // The Elder Scrolls V: Skyrim Special Edition. SkyrimSE.exe has SteamStub and asks Steam for Valve's signed
    // ownership ticket: ColdClient's steamclient was refused (exit 51, W303 run-0228/run-0244); Online ran (run-0248).
    {489830, "online"},
};

// The program Play starts when nobody chose one with EXECUTABLE, in place of Steam's first entry: written as the
// game's chosen executable (steam_shortcut.h kLaunchOverrideFile) by a new install, so EXECUTABLE shows it and
// USE STEAM'S goes back to Steam's entry for good. Game-relative, '/' separators.
struct KnownExecutable {
  std::uint32_t app;
  const char* program;
};
inline constexpr KnownExecutable kKnownExecutables[] = {
    // Skyrim SE: Steam's entry is SkyrimSELauncher.exe, which has no relocations, so it runs alone (base_taken64):
    // the title restarts and Online's Valve client host goes with it (SkyrimSE.exe then exited 53, run-0246). The
    // launcher writes SkyrimPrefs.ini from its quality presets (Low.ini...), which the game reads.
    {489830, "SkyrimSE.exe"},
};

// A settings file a new install writes in the Wine user's Documents when it is not there yet, from a preset the game
// ships in its folder, with lines put first in one of its sections: what the game's own launcher would write. It goes
// in before installscript.vdf's Copy Folders, which never replaces a file.
struct KnownSettings {
  std::uint32_t app;
  const char* preset;   // game-relative
  const char* target;   // below Documents, '/' separators
  const char* section;  // where `lines` go ("[Display]"); added at the end when the preset has none
  const char* lines;    // "key=value\n" lines
};
inline constexpr KnownSettings kKnownSettings[] = {
    // Skyrim SE: its launcher's Low preset at 1280x720, borderless full screen, as its launcher wrote it on the console
    // (run-0237); the game ran with it, with sound, in run-0248. The game's own SkyrimPrefs.ini (Copy Folders) is 1920x1080,
    // windowed, high shadows.
    {489830, "Low.ini", "My Games/Skyrim Special Edition/SkyrimPrefs.ini", "[Display]",
     "bFull Screen=1\nbBorderless=1\niSize W=1280\niSize H=720\n"},
};

inline const KnownSettings* KnownSettingsFor(std::uint32_t app) {
  for (const auto& known : kKnownSettings)
    if (known.app == app) return &known;
  return nullptr;
}

inline const char* KnownLaunchModeName(std::uint32_t app) {
  for (const auto& known : kKnownLaunchModes)
    if (known.app == app) return known.mode;
  return nullptr;
}

inline const char* KnownExecutableProgram(std::uint32_t app) {
  for (const auto& known : kKnownExecutables)
    if (known.app == app) return known.program;
  return nullptr;
}

}  // namespace orbisdesk

#endif
