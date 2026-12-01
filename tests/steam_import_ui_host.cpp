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
struct Painter {};
void DrawFound(Painter&, const FoundView&) {}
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
std::string WindowsFolder(const std::string& path) {
  const auto slash = path.find_last_of("\\/");
  return slash == std::string::npos ? path : path.substr(0, slash);
}
}  // namespace orbisdesk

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

  fs::remove_all(base);
}
