// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit staging roots. Never remove source data or overwrite an existing install.
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#ifndef STEAM_HOST
#include <orbis/libkernel.h>
#endif

using ImportFile = orbisdesk::ImportFile;
struct ImportFolder {
  std::string name, root;
  std::vector<ImportFile> files;
  std::vector<std::string> dirs, programs;
};

struct ImportEntryInfo { unsigned mode = 0; std::uint64_t size = 0; };
bool ImportInfo(const std::string& path, ImportEntryInfo* info) {
  // Open without following links, then ask the kernel for its stat layout. The PS4 SDK libc's
  // struct stat is not the kernel's wire struct; the non-Steam scanner uses the same SCE path.
  const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return false;
#ifdef STEAM_HOST
  struct stat st {};
  const bool ok = fstat(fd, &st) == 0;
  if (ok) { info->mode = static_cast<unsigned>(st.st_mode); info->size = st.st_size < 0 ? 0 : st.st_size; }
#else
  alignas(8) unsigned char wire[256] = {};
  const bool ok = sceKernelFstat(fd, reinterpret_cast<OrbisKernelStat*>(wire)) == 0;
  if (!ok) errno = EIO;
  if (ok) {
    std::uint16_t mode = 0;
    std::int64_t size = 0;
    memcpy(&mode, wire + 8, sizeof(mode));
    memcpy(&size, wire + 72, sizeof(size));
    info->mode = mode;
    info->size = size < 0 ? 0 : static_cast<std::uint64_t>(size);
  }
#endif
  const int saved_errno = errno;
  close(fd);
  errno = saved_errno;
  return ok;
}

#ifndef STEAM_HOST
// PS4 titles cannot see /mnt from their normal sandbox. GoldHEN's ROOT transition makes USB mounts
// visible; restore the title's original credentials after the import screen closes. This follows
// the proven W228 transition in native/wine_hardware.c, but keeps the privileged window limited to
// staged-folder discovery, scanning, copying and registration.
struct ImportJailbreakBackup {
  std::uint32_t cr_uid, cr_ruid, cr_rgid, cr_groups;
  std::uint64_t cr_paid, cr_caps[2];
  void* cr_prison;
  void* fd_cdir;
  void* fd_jdir;
  void* fd_rdir;
};

long ImportGoldHENCommand(std::uint64_t command, void* data, int* error) {
  struct sigaction ignore {}, previous {};
  ignore.sa_handler = SIG_IGN;
  sigemptyset(&ignore.sa_mask);
  if (sigaction(SIGSYS, &ignore, &previous) != 0) {
    *error = errno;
    return -1;
  }
  long result;
  unsigned char failed;
  __asm__ volatile("syscall\n\tsetc %1"
                   : "=a"(result), "=q"(failed)
                   : "a"(0L), "D"(500L), "S"(command), "d"(data)
                   : "rcx", "r8", "r9", "r10", "r11", "memory", "cc");
  sigaction(SIGSYS, &previous, nullptr);
  *error = failed ? static_cast<int>(result) : 0;
  return failed ? -1 : result;
}

bool ImportUsbVisible() {
  struct stat status {};
  for (unsigned slot = 0; slot < 8; ++slot) {
    const auto mount = "/mnt/usb" + std::to_string(slot);
    if (stat(mount.c_str(), &status) == 0) return true;
  }
  return false;
}

class ImportUsbAccess {
 public:
  ImportUsbAccess() {
    if (ImportUsbVisible()) return;
    int error = 0;
    const long result = ImportGoldHENCommand(2, &backup_, &error);
    if (result != 0 || error != 0) {
      note("PWSTEAM import usb_root=unavailable command=2 result=%ld error=%d uid=%d", result, error, getuid());
      return;
    }
    active_ = true;
    const int original_uid = static_cast<int>(backup_.cr_uid);
    errno = 0;
    const int setuid_result = setuid(static_cast<uid_t>(original_uid));
    const int setuid_error = setuid_result ? errno : 0;
    const bool visible = ImportUsbVisible();
    note("PWSTEAM import usb_root=enabled setuid=%d setuid_error=%d uid=%d visible=%d", setuid_result,
         setuid_error, getuid(), visible);
    if (setuid_result != 0) Restore();
  }

  ~ImportUsbAccess() { Restore(); }

 private:
  void Restore() {
    if (!active_) return;
    int error = 0;
    const long result = ImportGoldHENCommand(3, &backup_, &error);
    note("PWSTEAM import usb_root=restored result=%ld error=%d uid=%d", result, error, getuid());
    active_ = false;
  }

  ImportJailbreakBackup backup_{};
  bool active_ = false;
};
#endif

bool ScanImport(ImportFolder& game, const std::string& rel, unsigned depth) {
  if (depth > 32 || game.files.size() + game.dirs.size() > 100000) return false;
  const auto path = game.root + (rel.empty() ? "" : "/" + rel);
  ImportEntryInfo folder_status{};
  if (!ImportInfo(path, &folder_status) || !S_ISDIR(folder_status.mode)) return false;
  // ListFolder filters extensions; enumerate directly to include every game asset.
  DIR* dir = opendir(path.c_str()); if (!dir) return false;
  bool ok = true;
  for (;;) {
    errno = 0; auto e = readdir(dir); if (!e) { if (errno) ok = false; break; }
    const std::string name = e->d_name; if (name == "." || name == "..") continue;
    if (name.find('\\') != std::string::npos || name.find(':') != std::string::npos) { ok = false; break; }
    const auto child = rel.empty() ? name : rel + "/" + name;
    if (e->d_type == DT_LNK) { ok = false; break; }
    ImportEntryInfo st{};
    if (!ImportInfo(game.root + "/" + child, &st)) { ok = false; break; }
    if (S_ISDIR(st.mode)) { game.dirs.push_back(child); if (!ScanImport(game, child, depth + 1)) { ok = false; break; } }
    else if (S_ISREG(st.mode)) {
      game.files.push_back({child, st.size});
      const auto lower = orbisdesk::LowerAscii(name);
      if (lower.size() > 4 && lower.substr(lower.size()-4) == ".exe" && !orbisdesk::ExcludedProgram(name) &&
          depth <= 3 && orbisdesk::ReadExeInfo(game.root + "/" + child).pe) game.programs.push_back(child);
    } else { ok = false; break; }
    if (game.files.size() + game.dirs.size() > 100000) { ok = false; break; }
  }
  closedir(dir); return ok;
}
void ImportGames(Shell& shell) {
#ifndef STEAM_HOST
  if (!InOrbisDesk()) {
    StorageMessage("IMPORT\nOPEN STEAM CLIENT INSIDE ORBISDESK TO INSTALL AND PLAY WINDOWS GAMES.");
    return;
  }
#endif
#ifndef STEAM_HOST
  ImportUsbAccess usb_access;
#endif
  std::vector<ImportFolder> games;
  std::vector<std::string> roots{orbisdesk::Roots().z + "/orbisdesk/import",
                                 orbisdesk::Roots().z + "/orbisdesk/Import"};
  for (const auto& usb : orbisdesk::Roots().usb) {
    roots.push_back(usb + "/orbisdesk/import");
    roots.push_back(usb + "/orbisdesk/Import");
  }
  for (const auto& root : roots) {
    std::vector<orbisdesk::FolderEntry> entries;
    errno = 0;
    DIR* probe = opendir(root.c_str());
    const int open_error = errno;
    int seen = 0, dirs = 0, unknown = 0;
    if (probe) {
      errno = 0;
      while (dirent* item = readdir(probe)) {
        if (item->d_name[0] == '.' && (!item->d_name[1] ||
            (item->d_name[1] == '.' && !item->d_name[2]))) continue;
        ++seen;
        if (item->d_type == DT_DIR) ++dirs;
        else if (item->d_type == DT_UNKNOWN) ++unknown;
      }
      closedir(probe);
    }
    const bool listed = orbisdesk::ListFolder(root, {}, &entries);
    note("PWSTEAM import root=%s open=%d open_errno=%d entries=%d dirs=%d unknown=%d listed=%d folders=%d",
         root.c_str(), probe != nullptr, open_error, seen, dirs, unknown, listed, static_cast<int>(entries.size()));
    if (!listed) continue;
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
    if(!ScanImport(game,"",0)){StorageMessage("IMPORT\nCOULD NOT SCAN THE FOLDER.");continue;}
    std::sort(game.programs.begin(), game.programs.end(), [](const std::string& a, const std::string& b) {
      const auto a_depth = std::count(a.begin(), a.end(), '/');
      const auto b_depth = std::count(b.begin(), b.end(), '/');
      return a_depth != b_depth ? a_depth < b_depth : orbisdesk::LowerAscii(a) < orbisdesk::LowerAscii(b);
    });
    int exe=0;
    for (;;) {
      bp::FoundView choice; choice.subtitle="CHOOSE THE GAME EXECUTABLE"; choice.selected=exe;
      for(const auto& program:game.programs)choice.rows.push_back({program,"","",false,false});
      choice.rows.push_back({"SEARCH FOR EXE","Browse this game folder for another executable","",false,false});
      choice.hints={{bp::kNoButton,bp::kUpDown,"CHOOSE"},{bp::kCross,"","CONTINUE"},{bp::kCircle,"","CANCEL"}};
      Present([&](bp::Painter& p){bp::DrawFound(p,choice);});
      b=steam_ui_wait(STEAM_UI_UP|STEAM_UI_DOWN|STEAM_UI_CROSS|STEAM_UI_CIRCLE);
      if(b==STEAM_UI_UP&&exe>0)--exe;
      if(b==STEAM_UI_DOWN&&exe<static_cast<int>(game.programs.size()))++exe;
      if(b==STEAM_UI_CIRCLE)break;
      if(b==STEAM_UI_CROSS&&exe==static_cast<int>(game.programs.size())) {
        const auto program=BrowseFor("SEARCH FOR EXE",{".exe"},
            "The game folder opens first. Choose a Windows executable in this game folder or a subfolder.",game.root);
        if(program.empty())continue;
        const auto unix_path=orbisdesk::WindowsToUnix(program);
        std::string relative;
        if(unix_path.empty()||!InGameFolder(game.root,unix_path,&relative)||relative.empty()||
           std::count(relative.begin(),relative.end(),'/')>3) {
          StorageMessage("IMPORT\nCHOOSE AN EXECUTABLE IN THIS GAME FOLDER, WITHIN THREE FOLDERS.");
          continue;
        }
        if(!orbisdesk::ReadExeInfo(unix_path).pe) {
          StorageMessage("IMPORT\nTHE SELECTED FILE IS NOT A WINDOWS EXECUTABLE.");
          continue;
        }
        auto found=std::find(game.programs.begin(),game.programs.end(),relative);
        if(found==game.programs.end()) {
          game.programs.push_back(relative);
          found=game.programs.end()-1;
        }
        exe=static_cast<int>(std::distance(game.programs.begin(),found));
        continue;
      }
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
