// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit staging roots. Never remove source data or overwrite an existing install.
#include "steam_import_copy.h"
#include <string.h>

using ImportFile = orbisdesk::ImportFile;
struct ImportFolder { std::string name, root; std::vector<ImportFile> files; std::vector<std::string> dirs, programs; };
bool ScanImport(ImportFolder& game, const std::string& rel, unsigned depth) {
  if (depth > 32 || game.files.size() + game.dirs.size() > 100000) return false;
  const auto path = game.root + (rel.empty() ? "" : "/" + rel);
  struct stat folder_status {};
  if (lstat(path.c_str(), &folder_status) || !S_ISDIR(folder_status.st_mode)) return false;
  // ListFolder filters extensions; enumerate directly to include every game asset.
  DIR* dir = opendir(path.c_str()); if (!dir) return false;
  bool ok = true;
  for (;;) {
    errno = 0; auto e = readdir(dir); if (!e) { if (errno) ok = false; break; }
    const std::string name = e->d_name; if (name == "." || name == "..") continue;
    if (name.find('\\') != std::string::npos || name.find(':') != std::string::npos) { ok = false; break; }
    const auto child = rel.empty() ? name : rel + "/" + name;
    struct stat st{};
    if (lstat((game.root + "/" + child).c_str(), &st)) { ok = false; break; }
    if (S_ISDIR(st.st_mode)) { game.dirs.push_back(child); if (!ScanImport(game, child, depth + 1)) { ok = false; break; } }
    else if (S_ISREG(st.st_mode) && st.st_size >= 0) {
      game.files.push_back({child, static_cast<std::uint64_t>(st.st_size)});
      const auto lower = orbisdesk::LowerAscii(name);
      if (lower.size() > 4 && lower.substr(lower.size()-4) == ".exe" && !orbisdesk::ExcludedProgram(name) &&
          orbisdesk::ReadExeInfo(game.root + "/" + child).pe) game.programs.push_back(child);
    } else { ok = false; break; }
    if (game.files.size() + game.dirs.size() > 100000) { ok = false; break; }
  }
  closedir(dir); return ok;
}
void ImportGames(Shell& shell) {
  std::vector<ImportFolder> games;
  std::vector<std::string> roots{orbisdesk::Roots().z + "/orbisdesk/import"};
  for (const auto& usb : orbisdesk::Roots().usb) roots.push_back(usb + "/orbisdesk/import");
  for (const auto& root : roots) {
    std::vector<orbisdesk::FolderEntry> entries;
    if (!orbisdesk::ListFolder(root, {}, &entries)) continue;
    for (const auto& e : entries) if (e.folder) games.push_back({e.name, root + "/" + e.name, {}, {}, {}});
  }
  int selected=0;
  for (;;) {
    bp::FoundView view; view.subtitle="IMPORT GAME FOLDERS FROM INTERNAL STORAGE OR USB"; view.selected=selected;
    view.empty="PLACE GAME FOLDERS IN /data/orbisdesk/import OR /mnt/usb0/orbisdesk/import";
    view.note="Choose a game and executable, then install to console or launch from its current folder. USB games require the drive to stay connected.";
    for (const auto& g : games) view.rows.push_back({g.name,g.root,"",false,false});
    view.hints={{bp::kNoButton,bp::kUpDown,"CHOOSE"},{bp::kCross,"","IMPORT"},{bp::kCircle,"","BACK"}};
    Present([&](bp::Painter& p){bp::DrawFound(p,view);});
    unsigned b=steam_ui_wait(STEAM_UI_UP|STEAM_UI_DOWN|STEAM_UI_CROSS|STEAM_UI_CIRCLE);
    if(b==STEAM_UI_CIRCLE)return;
    if(b==STEAM_UI_UP&&selected>0)--selected;
    if(b==STEAM_UI_DOWN&&selected+1<static_cast<int>(games.size()))++selected;
    if(b!=STEAM_UI_CROSS||games.empty())continue;
    auto game=games[selected]; Splash("SCANNING GAME FILES");
    if(!ScanImport(game,"",0)||game.programs.empty()){StorageMessage("IMPORT\nCOULD NOT SCAN THE FOLDER OR FIND A GAME EXECUTABLE.");continue;}
    int exe=0;
    for (;;) {
      bp::FoundView choice; choice.subtitle="CHOOSE THE GAME EXECUTABLE"; choice.selected=exe;
      for(const auto& program:game.programs)choice.rows.push_back({program,"","",false,false});
      choice.hints={{bp::kNoButton,bp::kUpDown,"CHOOSE"},{bp::kCross,"","CONTINUE"},{bp::kCircle,"","CANCEL"}};
      Present([&](bp::Painter& p){bp::DrawFound(p,choice);});
      b=steam_ui_wait(STEAM_UI_UP|STEAM_UI_DOWN|STEAM_UI_CROSS|STEAM_UI_CIRCLE);
      if(b==STEAM_UI_UP&&exe>0)--exe;
      if(b==STEAM_UI_DOWN&&exe+1<static_cast<int>(game.programs.size()))++exe;
      if(b==STEAM_UI_CIRCLE)break;
      if(b!=STEAM_UI_CROSS)continue;
      int mode=0; bool canceled=false;
      for (;;) {
        bp::FoundView action; action.subtitle="HOW DO YOU WANT TO PLAY?"; action.selected=mode;
        action.rows.push_back({"INSTALL TO CONSOLE","Copy the game into internal managed storage.","",false,false});
        action.rows.push_back({"LAUNCH FROM HERE","Use the current folder without copying files.","",false,false});
        action.note="Installing keeps the source folder. Launching from USB requires the drive to remain connected. Both options add the game to the library.";
        action.hints={{bp::kNoButton,bp::kUpDown,"CHOOSE"},{bp::kCross,"","CONFIRM"},{bp::kCircle,"","BACK"}};
        Present([&](bp::Painter& p){bp::DrawFound(p,action);});
        b=steam_ui_wait(STEAM_UI_UP|STEAM_UI_DOWN|STEAM_UI_CROSS|STEAM_UI_CIRCLE);
        if(b==STEAM_UI_UP)mode=0;
        if(b==STEAM_UI_DOWN)mode=1;
        if(b==STEAM_UI_CIRCLE){canceled=true;break;}
        if(b==STEAM_UI_CROSS)break;
      }
      if(canceled)continue;
      std::string destination=game.root;
      if(mode==0){
        const auto base=orbisdesk::Roots().z+"/orbisdesk/local-games";
        if(mkdir(base.c_str(),0777)&&errno!=EEXIST){StorageMessage("IMPORT\nCOULD NOT CREATE GAME STORAGE.");break;}
        destination=base+"/"+std::to_string(orbisdesk::NonSteamId(orbisdesk::UnixToWindows(game.root)));
        Splash("COPYING GAME FILES - PLEASE WAIT");
        orbisdesk::ImportCopyPlan plan{game.root, game.files, game.dirs};
        orbisdesk::ImportCopyFailure failure;
        auto last_update = std::chrono::steady_clock::now();
        const auto progress = [&](std::uint64_t done, std::uint64_t total) {
          const auto now = std::chrono::steady_clock::now();
          if (now - last_update >= std::chrono::seconds(1) || done == total) {
            constexpr std::uint64_t mb = 1024u * 1024u;
            const auto amount = [](std::uint64_t bytes) {
              return std::to_string(bytes / mb) + "." + std::to_string((bytes % mb) * 10 / mb);
            };
            Splash("COPYING: " + amount(done) + " / " + amount(total) + " MB");
            last_update = now;
          }
          return true;
        };
        if (!orbisdesk::CopyImportedGame(plan, destination, &failure, progress)) {
          note("PWSTEAM import copy failed step=%s errno=%d", failure.step.c_str(), failure.error);
          StorageMessage("IMPORT\nCOPY FAILED AT " + Upper(failure.step) + "\nERROR " +
                         std::to_string(failure.error) + " " + strerror(failure.error) +
                         "\nSOURCE KEPT. SAFE TO RETRY.");
          break;
        }
      }
      orbisdesk::Candidate candidate; candidate.name=game.name; candidate.program=orbisdesk::UnixToWindows(destination+"/"+game.programs[exe]); candidate.folder=orbisdesk::WindowsFolder(candidate.program);
      if(AddGames(shell,{NewGame(candidate)},std::vector<CoverPick>(1),std::vector<bool>(1,false)))return;
      break;
    }
  }
}
