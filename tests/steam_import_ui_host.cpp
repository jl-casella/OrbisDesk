// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam_import_copy.h"

#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace bp {
constexpr unsigned kNoButton = 0;
constexpr char kUpDown[] = "UPDOWN";
constexpr unsigned kCross = 2;
constexpr unsigned kCircle = 3;
struct Row {
  std::string title, detail, kind;
  bool shortcut = false, ticked = false;
};
struct Hint {
  int button;
  std::string key, label;
};
struct FoundView {
  std::string subtitle, empty, note;
  int selected = 0;
  std::vector<Row> rows;
  std::vector<Hint> hints;
};
std::vector<FoundView> rendered_found_views;
struct Painter {};
void DrawFound(Painter&, const FoundView& view) { rendered_found_views.push_back(view); }
}  // namespace bp

constexpr unsigned STEAM_UI_UP = 1u << 0;
constexpr unsigned STEAM_UI_DOWN = 1u << 1;
constexpr unsigned STEAM_UI_CROSS = 1u << 2;
constexpr unsigned STEAM_UI_CIRCLE = 1u << 3;

struct Shell {};
struct CoverPick {};
struct AddedGame {
  std::string name, program, folder;
};
struct ExeInfo {
  bool pe = false;
};

namespace orbisdesk {
struct NonSteamRoots {
  std::string z;
  std::vector<std::string> usb;
};
struct Candidate {
  std::string name, program, folder, options;
};
}  // namespace orbisdesk
using Candidate = orbisdesk::Candidate;

static orbisdesk::NonSteamRoots roots;
static std::vector<unsigned> buttons;
static std::vector<AddedGame> added;
static std::vector<std::string> messages;
static std::uint32_t next_id = 0x8000002a;
static std::string browse_selection, browse_label, browse_start;
static int browse_calls = 0;

namespace orbisdesk {
NonSteamRoots& Roots() { return ::roots; }
struct FolderEntry {
  std::string name;
  bool folder = false;
};
bool ListFolder(const std::string& path, const std::string&, std::vector<FolderEntry>* entries) {
  entries->clear();
  DIR* dir = opendir(path.c_str());
  if (!dir) return false;
  for (;;) {
    dirent* entry = readdir(dir);
    if (!entry) break;
    const std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    struct stat st {};
    if (lstat((path + "/" + name).c_str(), &st)) continue;
    entries->push_back({name, S_ISDIR(st.st_mode)});
  }
  closedir(dir);
  return true;
}
std::string LowerAscii(std::string text) {
  for (char& c : text)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return text;
}
bool ExcludedProgram(const std::string&) { return false; }
ExeInfo ReadExeInfo(const std::string& path) { return {path.size() >= 4 && LowerAscii(path.substr(path.size() - 4)) == ".exe"}; }
std::uint32_t NonSteamId(const std::string&) { return next_id; }
std::string UnixToWindows(const std::string& path) {
  const auto map = [&](const std::string& root, char drive) -> std::string {
    if (path.compare(0, root.size(), root) != 0 || (path.size() > root.size() && path[root.size()] != '/')) return {};
    std::string tail = path.substr(root.size());
    for (char& c : tail)
      if (c == '/') c = '\\';
    return std::string(1, drive) + ":" + (tail.empty() ? "\\" : tail);
  };
  if (auto result = map(roots.z, 'Z'); !result.empty()) return result;
  for (std::size_t i = 0; i < roots.usb.size(); ++i)
    if (auto result = map(roots.usb[i], static_cast<char>('D' + i)); !result.empty()) return result;
  return {};
}
std::string WindowsToUnix(const std::string& path) {
  if (path.size() < 2 || LowerAscii(path.substr(0, 2)) != "z:") return {};
  std::string tail = path.substr(2);
  for (char& c : tail)
    if (c == '\\') c = '/';
  return roots.z + tail;
}
std::string WindowsFolder(const std::string& path) {
  const auto slash = path.find_last_of("\\/");
  return slash == std::string::npos ? path : path.substr(0, slash);
}
}  // namespace orbisdesk

bool InGameFolder(const std::string& root, const std::string& path, std::string* relative) {
  const auto a = orbisdesk::LowerAscii(path), b = orbisdesk::LowerAscii(root);
  if (a == b) { relative->clear(); return true; }
  if (a.size() <= b.size() + 1 || a.compare(0, b.size(), b) != 0 || a[b.size()] != '/') return false;
  *relative = path.substr(root.size() + 1);
  return true;
}

std::string BrowseFor(const std::string& label, const std::vector<std::string>&,
                      const std::string&, const std::string& start) {
  ++browse_calls;
  browse_label = label;
  browse_start = start;
  return browse_selection;
}

template <typename Fn>
static void Present(Fn draw) {
  bp::Painter painter;
  draw(painter);
}
static unsigned steam_ui_wait(unsigned mask) {
  assert(!buttons.empty());
  const unsigned button = buttons.front();
  buttons.erase(buttons.begin());
  assert(button & mask);
  return button;
}
static void Splash(const std::string&) {}
static void StorageMessage(const std::string& message) { messages.push_back(message); }
static std::string Upper(std::string text) {
  for (char& c : text)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return text;
}
static void note(const char*, ...) {}
static Candidate NewGame(const Candidate& candidate) { return candidate; }
static bool AddGames(Shell&, std::vector<Candidate> games, std::vector<CoverPick>, std::vector<bool>) {
  for (const auto& game : games) added.push_back({game.name, game.program, game.folder});
  return true;
}

#include "../native/steam/steam_import.inc.cpp"

static void Write(const fs::path& path, const std::string& bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary);
  assert(file.write(bytes.data(), static_cast<std::streamsize>(bytes.size())));
}

int main(int argc, char** argv) {
  assert(argc == 2);
  const fs::path base = argv[1];
  fs::remove_all(base);
  roots.z = (base / "data").string();
  roots.usb = {(base / "usb0").string()};
  fs::create_directories(base / "data/orbisdesk/import/Internal Game/bin");
  fs::create_directories(base / "data/orbisdesk/import/Internal Game/one/two/three");
  fs::create_directories(base / "data/orbisdesk");
  fs::create_directories(base / "usb0/orbisdesk/import/USB Game/bin");
  fs::create_directories(base / "usb0/orbisdesk/import/USB Game/nested");
  fs::create_directories(base / "usb0/orbisdesk/import/USB Game/nested/deep");
  Write(base / "data/orbisdesk/import/Internal Game/bin/game.exe", "internal executable bytes");
  Write(base / "data/orbisdesk/import/Internal Game/root.exe", "root executable bytes");
  Write(base / "data/orbisdesk/import/Internal Game/one/two/three/deep.exe", "deep executable bytes");
  fs::create_directories(base / "data/orbisdesk/import/Internal Game/one/two/three/four");
  Write(base / "data/orbisdesk/import/Internal Game/one/two/three/four/too-deep.exe", "too deep executable bytes");
  Write(base / "usb0/orbisdesk/import/USB Game/bin/level1.exe", "level one executable bytes");
  Write(base / "usb0/orbisdesk/import/USB Game/nested/level2.exe", "level two executable bytes");
  Write(base / "usb0/orbisdesk/import/USB Game/nested/deep/level3.exe", "level three executable bytes");
  Write(base / "deep-only/a/b/c/d/too-deep.exe", "too deep executable bytes");
  Shell shell;

  buttons = {STEAM_UI_CROSS, STEAM_UI_CROSS, STEAM_UI_CROSS};
  ImportGames(shell);
  assert(buttons.empty() && messages.empty() && added.size() == 1);
  assert(added[0].name == "Internal Game");
  assert(added[0].program.find("Z:\\orbisdesk\\local-games\\") == 0);
  assert(added[0].program.size() >= 8 && added[0].program.substr(added[0].program.size() - 8) == "root.exe");
  assert(fs::exists(base / "data/orbisdesk/local-games" / std::to_string(next_id) / "bin/game.exe"));
  assert(fs::exists(base / "data/orbisdesk/local-games" / std::to_string(next_id) / "one/two/three/deep.exe"));
  assert(fs::exists(base / "data/orbisdesk/local-games" / std::to_string(next_id) / "one/two/three/four/too-deep.exe"));
  assert(fs::exists(base / "data/orbisdesk/import/Internal Game/bin/game.exe"));
  assert(fs::exists(base / "usb0/orbisdesk/import/USB Game/bin/level1.exe"));
  std::cout << "PASS install-to-console copies the selected game under managed internal storage and preserves staging\n";

  ++next_id;
  buttons = {STEAM_UI_DOWN, STEAM_UI_CROSS, STEAM_UI_CROSS, STEAM_UI_DOWN, STEAM_UI_CROSS};
  ImportGames(shell);
  assert(buttons.empty() && messages.empty() && added.size() == 2);
  assert(added[1].name == "USB Game");
  assert(added[1].program == "D:\\orbisdesk\\import\\USB Game\\bin\\level1.exe");
  assert(!fs::exists(base / "data/orbisdesk/local-games" / std::to_string(next_id)));
  assert(fs::exists(base / "usb0/orbisdesk/import/USB Game/nested/deep/level3.exe"));
  std::cout << "PASS launch-from-here adds USB path without copying the source\n";

  ImportFolder too_deep;
  too_deep.root = (base / "deep-only").string();
  assert(ScanImport(too_deep, "", 0) && too_deep.programs.empty());
  std::cout << "PASS excludes executables beyond three nested folders while scanning the full tree\n";

  // Alice has a shallow launcher and a deeper game executable. Keep the shallow launcher as the default,
  // expose both detected programs, and make SEARCH FOR EXE open a browser rooted at this game's folder.
  const fs::path alice_root = base / "alice-console";
  roots.z = alice_root.string();
  roots.usb.clear();
  fs::create_directories(alice_root / "orbisdesk/import/American McGee's Alice Madness Returns/Alice2/Binaries");
  Write(alice_root / "orbisdesk/import/American McGee's Alice Madness Returns/alice1.exe", "launcher executable bytes");
  Write(alice_root / "orbisdesk/import/American McGee's Alice Madness Returns/Alice2/Binaries/alice2.exe",
        "game executable bytes");
  const std::string game_root = (alice_root / "orbisdesk/import/American McGee's Alice Madness Returns").string();
  browse_selection = orbisdesk::UnixToWindows(game_root + "/Alice2/Binaries/alice2.exe");
  browse_label.clear();
  browse_start.clear();
  browse_calls = 0;
  bp::rendered_found_views.clear();
  added.clear();
  messages.clear();
  ++next_id;
  buttons = {STEAM_UI_CROSS, STEAM_UI_DOWN, STEAM_UI_DOWN, STEAM_UI_CROSS, STEAM_UI_CROSS, STEAM_UI_CROSS};
  ImportGames(shell);
  assert(buttons.empty() && messages.empty() && added.size() == 1);
  assert(browse_calls == 1 && browse_label == "SEARCH FOR EXE" && browse_start == game_root);
  assert(added[0].name == "American McGee's Alice Madness Returns");
  assert(added[0].program.find("Alice2\\Binaries\\alice2.exe") != std::string::npos);
  bool shallow_first = false, search_selectable = false;
  for (const auto& view : bp::rendered_found_views) {
    if (view.subtitle != "CHOOSE THE GAME EXECUTABLE") continue;
    if (view.rows.size() == 3 && view.rows[0].title == "alice1.exe" &&
        view.rows[1].title == "Alice2/Binaries/alice2.exe") shallow_first = true;
    if (view.rows.size() == 3 && view.rows[2].title == "SEARCH FOR EXE" && view.selected == 2)
      search_selectable = true;
  }
  assert(shallow_first && search_selectable);
  std::cout << "PASS Alice-style imports keep the shallow default and browse to a deeper executable\n";

  fs::remove_all(base);
}
