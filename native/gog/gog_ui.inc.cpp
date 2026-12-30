// SPDX-License-Identifier: GPL-3.0-or-later
// GOG in Big Picture (only with GOG_STORE: inside OrbisDesk). Included by native/steam/steam_bigpicture.inc.cpp, in
// steam_client.cpp's anonymous namespace, after the Epic screens, whose shape it follows
// (native/epic/epic_ui.inc.cpp).
//
// Accounts > GOG signs in from a phone: the TV shows a QR code for a page the console serves on the local
// network (native/gog/gog_signin.h), which leads to GOG's login and sends back the address GOG ends at. The account's
// games then join the library under Library > GOG, with their GOG covers. A game's page installs it into its own GOG
// Games folder on the chosen drive (native/gog/gog_install.h), as a download under Downloads; once installed, the page
// plays it: the program of the game's primary play task, after the registry values its install scripts set (applied
// once, through the registry seed Play already uses for imported games) and the redistributables its build names that
// the Wine prefix lacks (run once, by steam-open: native/gog/gog_redist.h). When GOG has another build, or the account
// owns other DLC, the page updates the game: only the files that changed are downloaded, beside it, and put in place
// once it isn't running.
//
// The account itself (native/gog/gog_account.cpp) works on its own thread; the shell only reads its View() between
// screens (TakeGog) and joins its games to the library there, where nothing holds a reference into the list.

#ifdef GOG_STORE

namespace og = orbisdesk::gog;

og::Account* gog_account = nullptr;  // made once and kept for the title's life: its thread may still be in a request
std::uint64_t gog_seen = 0;          // the account view merged into the library
std::vector<og::LibraryGame> gog_games;

// the covers: one thread at a time, joined when Big Picture closes
std::thread gog_cover_thread;
std::atomic<bool> gog_covers_done{true}, gog_covers_cancel{false};
bool gog_covers_pending = false;

// GOG's games take app IDs 0x20000000-0x3fffffff: above Steam's, below Epic's (0x40000000 up) and the local games'
// (0x80000000 up).
std::uint32_t GogAppId(std::uint64_t product_id) {
  std::uint32_t hash = 2166136261u;  // FNV-1a over the decimal ID
  for (const char c : std::to_string(product_id)) hash = (hash ^ static_cast<std::uint8_t>(c)) * 16777619u;
  return 0x20000000u | (hash & 0x1fffffffu);
}

bool IsGogAppId(std::uint32_t app) { return (app & 0xe0000000u) == 0x20000000u; }

bool GogAvailable() { return gog_account != nullptr; }

bool GogListShown() {
  if (!gog_account) return false;
  const auto view = gog_account->View();
  return view.state == og::AccountState::kSignedIn || !gog_games.empty();
}

void StartGog(Shell& shell) {
  if (!InOrbisDesk() || gog_account) return;
  og::Account::Options options;
  options.dir = GOG_DIR;
  options.transport = playden::gog::ClientTransport(shell.context.ca);
  options.log = [](const std::string& line) { note("%s", line.c_str()); };
  options.changed = [] { steam_ui_poke(); };
  gog_account = new og::Account(std::move(options));
  gog_account->Start();
  note("PWGOG start");
}

// GOG's games joined to the library (any already there are replaced), by name. Only where nothing holds a reference
// into the list.
void MergeGog(Library* library) {
  auto& games = library->games;
  games.erase(std::remove_if(games.begin(), games.end(), [](const Game& g) { return g.gog; }), games.end());
  for (const auto& gog : gog_games) {
    Game game;
    game.app = GogAppId(gog.product_id);
    game.name = gog.title;
    game.gog = true;
    game.gog_id = gog.product_id;
    game.gog_cover = gog.cover_url;
    games.push_back(std::move(game));
  }
  std::stable_sort(games.begin(), games.end(),
                   [](const Game& a, const Game& b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
}

// GOG's covers the art folder doesn't have yet, on a thread: each one asked at the size a cover is drawn at (GOG's
// image host has a 2x cover size), decoded and saved as <app>.cov, else marked <app>.nocover.
void StartGogCovers(Shell& shell) {
  if (!gog_covers_done.load()) {
    gog_covers_pending = true;  // TakeGog starts it again when this one ends
    return;
  }
  if (gog_cover_thread.joinable()) gog_cover_thread.join();
  gog_covers_pending = false;
  std::vector<std::pair<std::uint32_t, std::string>> wanted;
  for (const auto& game : gog_games) {
    if (game.cover_url.empty()) continue;
    const std::uint32_t app = GogAppId(game.product_id);
    const std::string base = std::string(kArtDir) + "/" + std::to_string(app);
    if (orbisdesk::PathExists(base + ".cov") || orbisdesk::PathExists(base + ".nocover")) continue;
    wanted.push_back({app, game.cover_url});
  }
  if (wanted.empty()) return;
  gog_covers_done = false;
  gog_covers_cancel = false;
  orbisdesk::Covers* covers = &shell.covers;
  const std::string ca = shell.context.ca;
  gog_cover_thread = std::thread([wanted, covers, ca] {
    mkdir(kArtDir, 0755);
    steam::HttpClient http(ca);
    int saved = 0, failed = 0;
    for (const auto& [app, url] : wanted) {
      if (gog_covers_cancel.load()) break;
      std::vector<std::uint8_t> body;
      const long status = FetchUrl(http, url, &body, 4 << 20);
      const std::string base = std::string(kArtDir) + "/" + std::to_string(app);
      std::vector<std::uint32_t> pixels;
      if (status == 200 && orbisdesk::Covers::Decode(body.data(), body.size(), &pixels) &&
          orbisdesk::Covers::Save(base + ".cov", pixels)) {
        ++saved;
        covers->Forget(app);
        steam_ui_poke();
      } else {
        ++failed;
        if (status == 404) WriteText(base + ".nocover", "", 0644);  // a network failure is asked again next time
      }
    }
    note("PWGOG covers asked=%zu saved=%d failed=%d", wanted.size(), saved, failed);
    gog_covers_done = true;
    steam_ui_poke();
  });
}

void StopGogCovers() {
  gog_covers_cancel = true;
  if (gog_cover_thread.joinable()) gog_cover_thread.join();
  gog_covers_done = true;
}

bool SameGogGames(const std::vector<og::LibraryGame>& a, const std::vector<og::LibraryGame>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].product_id != b[i].product_id || a[i].title != b[i].title || a[i].cover_url != b[i].cover_url) return false;
  return true;
}

// Between screens: the account's games joined to the library when they changed.
void TakeGog(Shell& shell) {
  if (!gog_account) return;
  if (gog_covers_pending && gog_covers_done.load()) StartGogCovers(shell);
  const auto view = gog_account->View();
  if (view.version == gog_seen) return;
  gog_seen = view.version;
  if (SameGogGames(view.games, gog_games)) return;
  gog_games = view.games;
  MergeGog(&shell.library);
  shell.info.clear();
  Refresh(shell);
  StartGogCovers(shell);
  trace_note("PWGOG library merged games=%zu", gog_games.size());
}

// Library's Triangle on the GOG view
void GogRefresh() {
  if (gog_account) gog_account->Refresh();
}

// The Library subtitle's part for GOG: its count, and whether it is being read
std::string GogSubtitle() {
  if (!gog_account) return "";
  const auto view = gog_account->View();
  std::string text;
  if (!gog_games.empty()) text = " \xc2\xb7 " + std::to_string(gog_games.size()) + " GOG";
  if (view.state == og::AccountState::kSignedIn && view.loading) text += " \xc2\xb7 ASKING GOG...";
  return text;
}

// The Accounts tab's row for GOG, and its explanation
bp::AccountRow GogAccountRow() {
  bp::AccountRow row;
  row.mark = "G", row.store = "GOG";
  if (!gog_account) {
    row.state = bp::AccountRow::kBusy, row.status = "NOT AVAILABLE";
    return row;
  }
  const auto view = gog_account->View();
  switch (view.state) {
    case og::AccountState::kStarting: row.state = bp::AccountRow::kBusy, row.status = "CHECKING..."; break;
    case og::AccountState::kSignedOut:
      row.status = "SIGN IN";
      row.who = view.message.empty() ? "Not signed in" : view.message;
      break;
    case og::AccountState::kWaiting:
    case og::AccountState::kExchanging:
      row.state = bp::AccountRow::kBusy, row.status = "SIGNING IN...";
      break;
    case og::AccountState::kSignedIn:
      row.state = bp::AccountRow::kSignedIn, row.status = "SIGNED IN";
      row.who = (view.username.empty() ? "" : view.username + " \xc2\xb7 ") +
                (view.loading ? std::string("Asking GOG for your games...")
                              : std::to_string(view.games.size()) + (view.games.size() == 1 ? " game" : " games"));
      break;
  }
  return row;
}

void GogAccountText(bp::AccountsView* view) {
  view->lead = "Your GOG library, next to your Steam games.";
  view->detail = "Sign in on your phone: scan the code, sign in to GOG there and send back the address GOG shows. "
                 "Your GOG games show under Library \xe2\x80\xba GOG. Install one from its page, then play it from there.";
  view->saved = "The sign-in is kept encrypted on the console in /data/orbisdesk/gog.";
}

// Accounts > GOG: sign in from the phone, or refresh and sign out
void GogAccountScreen(Shell& shell) {
  if (!gog_account) return;
  int focus = 0;
  og::SignInPage page(*gog_account, [](const std::string& line) { note("%s", line.c_str()); });
  std::string shown_url, shown_message;
  for (;;) {
    const auto view = gog_account->View();
    unsigned button = 0;
    switch (view.state) {
      case og::AccountState::kStarting:
        Splash("GOG: CHECKING THE SAVED SIGN-IN");
        button = steam_ui_wait_for(STEAM_UI_CIRCLE, 500);
        if (button == STEAM_UI_CIRCLE) return;
        continue;
      case og::AccountState::kWaiting:
      case og::AccountState::kExchanging: {
        if (!page.open()) {  // the sign-in started elsewhere (it can't): end it
          gog_account->CancelSignIn();
          continue;
        }
        if (page.Ended()) {
          page.Close();
          gog_account->CancelSignIn();
          shown_url.clear();
          StorageMessage("GOG\nTHE SIGN-IN CODE EXPIRED. SIGN IN AGAIN FOR A NEW ONE.");
          continue;
        }
        const std::string url = page.Url();
        const bool exchanging = view.state == og::AccountState::kExchanging || url.empty();
        const std::string key = exchanging ? std::string("exchanging") : url;
        if (key != shown_url || view.message != shown_message) {
          // the address holds the one-time token: on the screen only, never in a log
          if (exchanging)
            steam_ui_show("SIGN IN TO GOG\nSIGNING IN WITH THE ADDRESS FROM YOUR PHONE..." PAGE_FOOTER "O: CANCEL", nullptr);
          else
            steam_ui_show(("SIGN IN TO GOG\n" +
                           (view.message.empty() ? std::string() : std::string(WARN_LINE) + Upper(view.message) + "\n") +
                           "1. SCAN THIS CODE WITH YOUR PHONE. IT OPENS A PAGE ON THIS CONSOLE: THE PHONE HAS TO BE ON "
                           "THE SAME NETWORK.\n"
                           "2. OPEN GOG SIGN-IN THERE AND SIGN IN TO GOG.\n"
                           "3. COPY THE ADDRESS OF THE PAGE GOG OPENS AFTERWARDS, PASTE IT ON THE CONSOLE'S PAGE AND "
                           "SEND IT.\n"
                           "THIS SCREEN MOVES ON BY ITSELF. THE CODE WORKS FOR 10 MINUTES." PAGE_FOOTER "O: CANCEL")
                              .c_str(),
                          url.c_str());
          if (!exchanging) note("PWGOG sign-in code shown");
          shown_url = key;
          shown_message = view.message;
        }
        button = steam_ui_wait_for(STEAM_UI_CIRCLE, 1000);
        if (button == STEAM_UI_CIRCLE) {
          gog_account->CancelSignIn();
          page.Close();
          shown_url.clear();
        }
        continue;
      }
      case og::AccountState::kSignedOut: {
        page.Close();
        shown_url.clear();
        bp::MessageView message;
        message.label = "GOG";
        message.title = "Sign in to GOG";
        message.text = (view.message.empty() ? std::string() : view.message + "\n\n") +
                       "Your GOG games join the library under GOG. You sign in to GOG on your phone, through a page "
                       "this console serves on your network: OrbisDesk never sees your password. The sign-in is kept "
                       "encrypted on this console.";
        message.warn = !view.message.empty();
        message.buttons = {"SIGN IN", "BACK"};
        message.focus = focus;
        message.hints = {{bp::kCross, "", focus == 0 ? "SIGN IN" : "BACK"}, {bp::kNoButton, bp::kLeftRight, "CHOOSE"},
                         {bp::kCircle, "", "BACK"}};
        Present([&](bp::Painter& p) { bp::DrawMessage(p, message); });
        button = steam_ui_wait_for(STEAM_UI_CROSS | STEAM_UI_CIRCLE | STEAM_UI_LEFT | STEAM_UI_RIGHT, 1000);
        if (button == STEAM_UI_LEFT || button == STEAM_UI_RIGHT) focus = 1 - focus;
        else if (button == STEAM_UI_CIRCLE || (button == STEAM_UI_CROSS && focus == 1)) return;
        else if (button == STEAM_UI_CROSS) {
          std::string why;
          if (!page.Open(&why)) {
            StorageMessage("GOG\n" + Upper(why));
            continue;
          }
          gog_account->BeginSignIn();
        }
        continue;
      }
      case og::AccountState::kSignedIn: {
        if (page.open()) {
          page.Close();
          shown_url.clear();
        }
        bp::MessageView message;
        message.label = "GOG";
        message.title = view.username.empty() ? "Signed in" : "Signed in as " + view.username;
        message.text = std::to_string(view.games.size()) + (view.games.size() == 1 ? " game" : " games") +
                       " under Library \xe2\x80\xba GOG." + (view.loading ? " Asking GOG for your games..." : "") +
                       (view.message.empty() ? "" : "\n\n" + view.message);
        message.warn = !view.message.empty();
        message.buttons = {"REFRESH", "SIGN OUT", "BACK"};
        if (focus > 2) focus = 0;
        message.focus = focus;
        message.hints = {{bp::kCross, "", message.buttons[static_cast<std::size_t>(focus)]},
                         {bp::kNoButton, bp::kLeftRight, "CHOOSE"}, {bp::kCircle, "", "BACK"}};
        Present([&](bp::Painter& p) { bp::DrawMessage(p, message); });
        button = steam_ui_wait_for(STEAM_UI_CROSS | STEAM_UI_CIRCLE | STEAM_UI_LEFT | STEAM_UI_RIGHT, 1000);
        if (button == STEAM_UI_LEFT) focus = (focus + 2) % 3;
        else if (button == STEAM_UI_RIGHT) focus = (focus + 1) % 3;
        else if (button == STEAM_UI_CIRCLE || (button == STEAM_UI_CROSS && focus == 2)) return;
        else if (button == STEAM_UI_CROSS && focus == 0) gog_account->Refresh();
        else if (button == STEAM_UI_CROSS && focus == 1 &&
                 Confirm("GOG", "Sign out of GOG?",
                         "The saved GOG sign-in and the list of your GOG games are deleted from this console.",
                         "SIGN OUT", "CANCEL", true, 1)) {
          gog_account->SignOut();
          focus = 0;
          Splash("GOG: SIGNING OUT");
          for (int i = 0; i < 100 && gog_account->View().state == og::AccountState::kSignedIn; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        (void)shell;
        continue;
      }
    }
  }
}

// ---- installs: native/gog/gog_install.h ----

// A game's folder on `storage`: its GOG folder, beside the drive's Steam folder
std::string GogRootOn(const orbisdesk::GameStorage& storage, std::uint64_t product_id) {
  return og::GogGameRoot(storage.external ? storage.mount : std::string(), product_id);
}

// The drive picker shows each drive's GOG folder, not its Steam one
const StoreFolder kGogFolder{og::kExternalGogGames, [](const orbisdesk::GameStorage& storage) {
                               return og::GogGamesDir(storage.external ? storage.mount : std::string());
                             }};

// GOG's part of the shared game page and its flows (native/steam/steam_store_page.inc.cpp): its names, where its games
// live, what GOG answers about one and what its install record says, and how its install, update and Play start.
class GogStore final : public StorePage {
 public:
  const char* Label() const override { return "GOG"; }
  const char* Name() const override { return "GOG"; }
  const char* Title() const override { return "GOG"; }
  const char* GamesFolder() const override { return "GOG Games"; }
  const char* Trace() const override { return "PWGOG"; }
  const StoreFolder* Folder() const override { return &kGogFolder; }
  bool Started() const override { return gog_account != nullptr; }
  bool SignedIn() const override { return gog_account && gog_account->View().state == og::AccountState::kSignedIn; }
  std::string RootOn(const orbisdesk::GameStorage& storage, const Game& game) const override {
    return GogRootOn(storage, game.gog_id);
  }
  bool HasRecord(const std::string& root) const override { return og::ReadInstallRecord(root).has_value(); }
  std::uint64_t RecordBytes(const std::string& root) const override {
    const auto record = og::ReadInstallRecord(root);
    return record ? record->install_bytes : 0;
  }
  StoreOffer Offer(Shell& shell, const Game& game, bool again) override;
  bool Asking(const Game& game) override;
  StoreRecord Record(Shell& shell, const Game& game, const std::string& root, const StoreOffer& offer) override;
  void StartInstall(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                    const std::string& root) override;
  void StartUpdate(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                   const std::string& root) override;
  bool DiscardUpdate(const std::string& root, std::string* failure) override { return og::DiscardUpdate(root, failure); }
  bool Play(Shell& shell, const Game& game) override;
  void Executable(Shell& shell, const Game& game, const std::string& root) override;
};
GogStore gog_store;

std::string GogFindRoot(Shell& shell, const Game& game, bool installed, orbisdesk::GameStorage* where) {
  return StoreFindRoot(shell, gog_store, game, installed, where);
}
void GogGameInfo(Shell& shell, const Game& game, GameInfo* info) { StoreGameInfo(shell, gog_store, game, info); }
bool GogRunQueued(Shell& shell, const Game& game, const std::string& storage_id) {
  return StoreRunQueued(shell, gog_store, game, storage_id);
}
void GogResume(Shell& shell, const Game& game) { StoreResume(shell, gog_store, game); }

// Installs (or resumes) the game into `root` in the background, under Downloads; one download at a time (the caller
// checked none runs).
void GogStore::StartInstall(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                            const std::string& root) {
  Download* d = NewStoreDownload(game, storage, root);
  d->gog = true;
  og::InstallJob job;
  job.product_id = game.gog_id;
  job.title = game.name;
  job.root = root;
  // Settings > Steam language picks the language for GOG too: GOG's nearest to it (gog/languages.h), else English
  job.language = SteamLanguage();
  job.windows_root = StoreWindowsRoot(root);
  const std::string ca = shell.context.ca;
  d->work = [d, job, ca] {
    og::InstallHooks hooks;
    hooks.make_transport = [ca] { return playden::gog::ClientTransport(ca); };
    hooks.free_bytes = StoreFreeBytes;
    hooks.log = [](const std::string& line) { note("%s", line.c_str()); };
    hooks.parallel = StoreDownloadWorkers(og::InstallHooks{}.parallel);
    d->progress.phase = 0;
    const auto outcome = og::RunInstall(*gog_account, job, hooks, d->cancel, StoreProgress(d));
    using E = og::InstallOutcome::Error;
    d->result.ok = outcome.error == E::kNone;
    d->result.canceled = outcome.error == E::kCanceled;
    d->result.failure = og::InstallErrorText(outcome.error);
    // the scripts' registry values: applied through steam-open on the game's first start
    if (d->result.ok && outcome.record.registry_values)
      note("PWGOG install registry_seed armed=%d", orbisdesk::SetRegistrySeedState(job.root, "pending"));
    if (d->result.ok) d->page = StoreInstalledPage(job.title, d->drive, outcome.record.install_bytes);
    else if (!d->result.canceled) d->page = StoreNotInstalledPage(job.title, d->result.failure);
    d->done = true;
    steam_ui_poke();
  };
  StartStoreDownload(*this, d, "install", "external=" + std::to_string(storage.external));
}

bool GogDetailsFor(Shell& shell, const Game& game, bool again, og::GameDetails* out);  // below, with the page

// The queue's front is a GOG game the library doesn't hold yet because GOG's list is still being read at start: the
// queue waits for it rather than dropping it.
bool GogQueueWaiting(std::uint32_t app) {
  if (!gog_account || !IsGogAppId(app)) return false;
  const auto view = gog_account->View();
  return view.state == og::AccountState::kStarting || (view.state == og::AccountState::kSignedIn && gog_games.empty());
}

// The program Play starts. The one chosen with EXECUTABLE comes first (orbisdesk::LaunchOverride, kept in the game's
// folder); when that program is gone, or none was chosen, the primary play task's. Paths are game-relative with '/'
// separators; `folder` is "" for the game's folder itself. GOG writes a play task's path in any case: the file is found
// ignoring case.
struct GogProgram {
  std::string exe, folder, arguments;
  bool chosen = false, chosen_missing = false;
};
std::string GogRelative(std::string path) {
  std::replace(path.begin(), path.end(), '\\', '/');
  while (!path.empty() && path.front() == '/') path.erase(0, 1);
  while (path.rfind("./", 0) == 0) path.erase(0, 2);
  if (path == "." || path.find("..") != std::string::npos) path.clear();
  return path;
}
std::string GogFolderOf(const std::string& exe) {
  const auto slash = exe.rfind('/');
  return slash == std::string::npos ? "" : exe.substr(0, slash);
}
// `relative` as the drive spells it, each part matched ignoring case; empty when a part is missing.
std::string GogOnDisk(const std::string& root, const std::string& relative) {
  if (relative.empty()) return "";
  std::string spelled;
  std::size_t at = 0;
  while (at <= relative.size()) {
    const auto slash = relative.find('/', at);
    const std::string part = relative.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
    const std::string folder = root + (spelled.empty() ? "" : "/" + spelled);
    std::string found;
    if (orbisdesk::PathExists(folder + "/" + part)) {
      found = part;
    } else if (DIR* dir = opendir(folder.c_str())) {
      while (const dirent* entry = readdir(dir))
        if (strcasecmp(entry->d_name, part.c_str()) == 0) {
          found = entry->d_name;
          break;
        }
      closedir(dir);
    }
    if (found.empty()) return "";
    spelled += (spelled.empty() ? "" : "/") + found;
    if (slash == std::string::npos) break;
    at = slash + 1;
  }
  return spelled;
}
GogProgram GogLaunchProgram(const std::string& root, const og::InstallRecord& record) {
  GogProgram out;
  const auto chosen = orbisdesk::ReadLaunchOverride(root);
  if (chosen.set) {
    const std::string exe = GogRelative(chosen.program);
    if (!exe.empty() && orbisdesk::PathExists(root + "/" + exe)) {
      out.exe = exe;
      out.folder = chosen.folder.empty() ? GogFolderOf(exe) : GogRelative(chosen.folder);
      out.arguments = chosen.arguments;
      out.chosen = true;
      return out;
    }
    out.chosen_missing = true;
  }
  const std::string task = GogRelative(record.launch_exe);
  out.exe = GogOnDisk(root, task);
  if (out.exe.empty()) out.exe = task;
  const std::string folder = GogRelative(record.launch_working_dir);
  out.folder = folder.empty() ? "" : GogOnDisk(root, folder);
  if (!folder.empty() && out.folder.empty()) out.folder = folder;
  out.arguments = record.launch_arguments;
  return out;
}

// The GOG game PLAY runs now (0: none)
std::atomic<std::uint32_t> gog_playing_app{0};

// Starts the installed game's program and waits until it ends, as Play does for a Steam game. A game whose install
// scripts set registry values starts through steam-open the first time, which writes them into the prefix first
// (docs/STEAM_REGISTRY_SEEDS.md), as an imported game's seed is applied. So does a game with redistributables the
// prefix lacks (og::PlanRedists): steam-open runs them before the game, once, and writes what came of each beside it.
bool GogPlay(Shell& shell, const Game& game) {
  orbisdesk::GameStorage storage;
  const std::string root = GogFindRoot(shell, game, true, &storage);
  auto record = root.empty() ? std::nullopt : og::ReadInstallRecord(root);
  if (!record) {
    StorageMessage("PLAY\n" + game.name + "\nTHE GAME IS NOT ON A DRIVE THAT IS CONNECTED NOW.");
    return false;
  }
  if (og::PendingUpdate(root) == og::UpdateStep::kApplying) {  // its files are half the old build's, half the new's
    StorageMessage("PLAY\n" + game.name + "\nAN UPDATE IS BEING PUT IN PLACE. FINISH UPDATE ON THE GAME'S PAGE FIRST.");
    return false;
  }
  const GogProgram program = GogLaunchProgram(root, *record);
  if (program.exe.empty() || !orbisdesk::PathExists(root + "/" + program.exe)) {
    note("PWGOG play no_program record_exe=%d chosen_missing=%d", !record->launch_exe.empty(), program.chosen_missing);
    StorageMessage("PLAY\n" + game.name +
                   (record->launch_exe.empty()
                        ? "\nGOG NAMES NO PROGRAM FOR THIS GAME. CHOOSE ONE WITH EXECUTABLE ON ITS PAGE."
                        : "\nTHE GAME'S PROGRAM IS MISSING. UNINSTALL IT AND INSTALL IT AGAIN."));
    return false;
  }
  orbisdesk::LaunchEntry entry;
  entry.ok = true;
  entry.image = orbisdesk::StorageWindowsPath(root, program.exe);
  entry.directory = orbisdesk::StorageWindowsPath(root, program.folder);
  entry.arguments = program.arguments;
  entry.chosen = program.chosen;
  // the redistributables still to run in this prefix; a plan that can't be written leaves them for the next Play
  const auto steps = og::PlanRedists(*record);
  const std::string prefix_id = orbisdesk::RegistrySeedPrefixId();
  auto pending = og::PendingRedists(steps, og::ReadRedistDone(root), prefix_id);
  // each package's decision only when one is still to run: a game started often logs one line, not one per package
  if (pending.empty()) note("PWGOG play redist steps=%zu pending=0", steps.size());
  else
    for (const auto& step : steps)
      note("PWGOG play redist id=%s action=%s", step.id.c_str(), step.run ? "run" : ("skip reason=" + step.reason).c_str());
  const std::string windows_root = orbisdesk::StorageWindowsPath(root, "");
  if (!pending.empty() &&
      (windows_root.empty() || !og::WriteRedistPlan(root, og::RedistPlanText(pending, windows_root)))) {
    note("PWGOG play redist plan=failed errno=%d", errno);
    pending.clear();
  }
  // a game an older OrbisDesk installed gets the seed this one writes (Galaxy's key, HKLM/HKCU script values)
  if (og::RefreshRegistrySeed(root, windows_root, &*record))
    note("PWGOG play registry_seed refreshed values=%zu armed=%d", record->registry_values,
         orbisdesk::SetRegistrySeedState(root, "pending"));
  // an applied seed goes to steam-open too, which writes back any of its values the registry lost since
  // (RegistrySeedToApply)
  const bool armed = RegistrySeedArmed(root);
  const bool seed = RegistrySeedToApply(root);
  if (seed || !pending.empty()) {
    // the launch plan steam-open --play reads (PrepareNonSteamRegistrySeed's): the seed, the redistributables, then
    // the game
    const std::string plan_base = std::string(kLaunchPlanDir) + "/" + std::to_string(game.app);
    const std::string command = "\"" + entry.image + "\"" + (entry.arguments.empty() ? "" : " " + entry.arguments);
    std::string plan = "state=ok\nimage=" + entry.image + "\ncommand=" + command + "\ndirectory=" + entry.directory +
                       "\nini=0\nchosen=" + (entry.chosen ? "1" : "0") + "\n";
    bool written = true;
    if (seed) {
      const std::string seed_path = orbisdesk::UnixToWindows(orbisdesk::RegistrySeedPath(root));
      const std::string seed_state = orbisdesk::UnixToWindows(orbisdesk::RegistrySeedStatePath(root));
      written = !seed_path.empty() && !seed_state.empty();
      plan += "registry_seed=" + seed_path + "\nregistry_state=" + seed_state + "\n";
    }
    if (!pending.empty()) {
      const std::string redist_plan = orbisdesk::UnixToWindows(root + "/" + og::kRedistPlanName);
      const std::string redist_done = orbisdesk::UnixToWindows(root + "/" + og::kRedistDoneName);
      written = written && !redist_plan.empty() && !redist_done.empty();
      plan += "redist_plan=" + redist_plan + "\nredist_done=" + redist_done + "\n";
    }
    if (!written || (mkdir(kLaunchPlanDir, 0777) && errno != EEXIST) || !WriteText(plan_base + ".plan", plan, 0644)) {
      if (seed) {
        StorageMessage("PLAY\n" + game.name + "\nTHE GAME'S REGISTRY VALUES COULD NOT BE PREPARED.");
        return false;
      }
      // only redistributables: the game starts without them, and the next Play tries again
      note("PWGOG play redist launch_plan=failed errno=%d", errno);
      pending.clear();
    } else {
      entry.image = "C:\\orbis\\steam-open.exe";
      entry.arguments = "--play " + std::to_string(game.app);
      entry.directory = "C:\\orbis";
      note("PWGOG play registry_seed=%d armed=%d values=%zu redist_run=%zu", seed, armed,
           seed ? record->registry_values : 0, pending.size());
    }
  }
  note("PWGOG play start generation=%d chosen=%d", record->generation, program.chosen);
  gog_playing_app = game.app;
  const auto outcome = LaunchAndWait(shell, game, entry);
  gog_playing_app = 0;
  note("PWGOG play end started=%d ended=%d seconds=%lld state=%d value=%u", outcome.started, outcome.ended,
       static_cast<long long>(outcome.seconds), outcome.state, outcome.value);
  // what steam-open wrote for each redistributable it ran (Z:\orbisdesk\steam\gog-redist.txt has its own lines)
  if (!pending.empty()) {
    const auto done = og::ReadRedistDone(root);
    for (const auto& step : pending) {
      const og::RedistResult* result = nullptr;
      if (done)
        if (const auto found = done->results.find(step.id); found != done->results.end()) result = &found->second;
      if (result)
        note("PWGOG play redist id=%s result=%s code=%u", step.id.c_str(), result->result.c_str(), result->code);
      else
        note("PWGOG play redist id=%s result=none", step.id.c_str());
    }
  }
  return outcome.ended;
}

// ---- updates: native/gog/gog_install.h's RunUpdate ----

// Updates the installed game at `root` to GOG's live build, as a download: only the files that changed are downloaded
// beside the game, then put in place once it isn't running (PLAY marks the game it runs). Started again it carries on:
// a stopped staging keeps what it got, and files left half put in place are finished first, without the network.
void GogStore::StartUpdate(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                           const std::string& root) {
  Download* d = NewStoreDownload(game, storage, root);  // StoreStartUpdate checked none runs
  d->gog = true;
  d->gog_update = true;
  const std::string windows_root = StoreWindowsRoot(root);
  const std::string ca = shell.context.ca, title = game.name;
  const std::uint32_t app = game.app;
  d->work = [d, root, windows_root, title, ca, app] {
    og::InstallHooks hooks;
    hooks.make_transport = [ca] { return playden::gog::ClientTransport(ca); };
    hooks.free_bytes = StoreFreeBytes;
    hooks.log = [](const std::string& line) { note("%s", line.c_str()); };
    hooks.parallel = StoreDownloadWorkers(og::InstallHooks{}.parallel);
    d->progress.phase = 0;
    const auto outcome = og::RunUpdate(
        *gog_account, root, windows_root, hooks, d->cancel,
        StoreProgress(d),
        [app] { return gog_playing_app.load() != app; });
    using E = og::InstallOutcome::Error;
    d->result.ok = outcome.error == E::kNone;
    d->result.canceled = outcome.error == E::kCanceled && !outcome.waiting_for_game;
    d->result.failure = outcome.waiting_for_game ? "the game is running" : og::InstallErrorText(outcome.error);
    // the scripts ran again on the new files: their registry values are applied again on the next start
    if (d->result.ok && outcome.record.registry_values)
      note("PWGOG update registry_seed armed=%d", orbisdesk::SetRegistrySeedState(root, "pending"));
    if (d->result.ok)
      d->page = "UPDATED\n" + Upper(title) + "\nTHE GAME IS NOW AT BUILD " + outcome.record.build_id + " (" +
                std::to_string(outcome.staged_files) + " FILES DOWNLOADED, " + std::to_string(outcome.deleted) +
                " REMOVED).";
    else if (outcome.waiting_for_game)
      d->page = "UPDATE READY\n" + Upper(title) +
                "\nTHE GAME WAS RUNNING. FINISH UPDATE ON ITS PAGE PUTS THE NEW FILES IN PLACE, WITHOUT DOWNLOADING AGAIN.";
    else if (!d->result.canceled)
      d->page = "NOT UPDATED\n" + Upper(title) + "\n" + Upper(d->result.failure) +
                " THE GAME STAYS AS IT WAS; UPDATE GOES ON FROM WHAT WAS DOWNLOADED.";
    d->done = true;
    steam_ui_poke();
  };
  StartStoreDownload(*this, d, "update", std::string("step=") + og::UpdateStepName(og::PendingUpdate(root)));
}

// ---- a GOG game's details for its page ----
// What an install downloads and takes and the build, asked of GOG on a thread the first time a page opens
// (og::FetchGameDetails: the install planned into a scratch folder) and kept for the title's life. An answer that
// failed is asked again the next time the page opens. One worker, one game at a time, the page opened last first, as
// Epic's (a plan reads every depot manifest).
struct GogDetailsStore {
  std::mutex mutex;
  std::map<std::uint64_t, og::GameDetails> answers;  // by product ID
  std::set<std::uint64_t> asking;                    // waiting or being asked
  std::vector<std::uint64_t> waiting;                // the newest last: the worker takes it first
  bool worker = false;
};
constexpr std::size_t kGogDetailsWaiting = 3;
GogDetailsStore* gog_details = new GogDetailsStore;  // never freed: an asking thread may outlive every page

// Starts asking for `game` when it has no answer yet (or, `again`, a failed one); false while there is none to show.
bool GogDetailsFor(Shell& shell, const Game& game, bool again, og::GameDetails* out) {
  std::lock_guard<std::mutex> lock(gog_details->mutex);
  const auto found = gog_details->answers.find(game.gog_id);
  const bool have = found != gog_details->answers.end();
  const bool settled = have && (found->second.status == og::GameDetails::Status::kOk ||
                                found->second.status == og::GameDetails::Status::kNotInstallable);
  if (have) *out = found->second;
  if (settled || (have && !again) || !gog_account || gog_details->asking.count(game.gog_id)) return have;
  gog_details->asking.insert(game.gog_id);
  gog_details->waiting.push_back(game.gog_id);
  if (gog_details->waiting.size() > kGogDetailsWaiting) {  // paged past: asked again when its page opens
    gog_details->asking.erase(gog_details->waiting.front());
    gog_details->waiting.erase(gog_details->waiting.begin());
  }
  if (gog_details->worker) return have;
  gog_details->worker = true;
  const std::string ca = shell.context.ca, language = SteamLanguage();
  og::Account* account = gog_account;
  std::thread([account, ca, language] {
    static const std::atomic<bool> no_cancel{false};
    for (;;) {
      std::uint64_t id = 0;
      {
        std::lock_guard<std::mutex> next(gog_details->mutex);
        if (gog_details->waiting.empty()) {
          gog_details->worker = false;
          return;
        }
        id = gog_details->waiting.back();
        gog_details->waiting.pop_back();
      }
      og::GameDetails answer;
      try {
        answer = og::FetchGameDetails(*account, id, language, std::string(GOG_DIR) + "/measure",
                                      [ca] { return playden::gog::ClientTransport(ca); }, no_cancel,
                                      [](const std::string& line) { note("%s", line.c_str()); });
      } catch (const std::bad_alloc&) {  // the page says GOG did not answer; the title goes on
        answer = og::GameDetails{};
        answer.status = og::GameDetails::Status::kFailed;
        answer.why = "not enough memory";
        note("PWGOG details result=out_of_memory");
      }
      {
        std::lock_guard<std::mutex> done(gog_details->mutex);
        gog_details->answers[id] = std::move(answer);
        gog_details->asking.erase(id);
      }
      steam_ui_poke();
    }
  }).detach();
  return have;
}

bool GogDetailsAsking(const Game& game) {
  std::lock_guard<std::mutex> lock(gog_details->mutex);
  return gog_details->asking.count(game.gog_id) != 0;
}

std::string GogDeveloper(const Game& game) {
  for (const auto& known : gog_games)
    if (known.product_id == game.gog_id) return known.developer;
  return "";
}

// An installed game's Desktop and Start shortcuts (2026-12-17): steam-open --store <app>
// (orbisdesk::WriteStoreShortcuts), which the title's client starts as PLAY does, with PLAY's program as their icon.
orbisdesk::ShortcutResult GogShortcuts(std::uint32_t app, const std::string& name, const std::string& root) {
  const auto record = root.empty() ? std::nullopt : og::ReadInstallRecord(root);
  std::string icon;
  if (record) {
    const GogProgram program = GogLaunchProgram(root, *record);
    if (!program.exe.empty()) icon = orbisdesk::StorageWindowsPath(root, program.exe);
  }
  return orbisdesk::WriteStoreShortcuts(app, name, "GOG", icon);
}

// Create shortcuts in Settings: skipped "not installed" when the game is on no connected drive
orbisdesk::ShortcutResult GogShortcutsFor(Shell& shell, const Game& game) {
  const std::string root = GogFindRoot(shell, game, true, nullptr);
  if (root.empty()) {
    orbisdesk::ShortcutResult none;
    none.prefix = true;
    none.skipped = "not installed";
    return none;
  }
  return GogShortcuts(game.app, game.name, root);
}

// What the store answers about a game, for its page (StoreGameView, steam_store_page.inc.cpp: the page every store
// shares, Steam's too).
StoreOffer GogStore::Offer(Shell& shell, const Game& game, bool again) {
  og::GameDetails details;
  StoreOffer offer;
  offer.answered = GogDetailsFor(shell, game, again, &details);
  using S = og::GameDetails::Status;
  offer.ok = offer.answered && details.status == S::kOk;
  offer.sized = offer.ok;
  offer.signed_out = offer.answered && details.status == S::kSignedOut;
  offer.blocked = offer.answered && details.status == S::kNotInstallable;
  offer.why = details.why;
  offer.download_bytes = details.download_bytes;
  offer.install_bytes = details.install_bytes;
  offer.dlc = offer.sized && details.products > 1;
  offer.update_to = "Build " + details.build_id;
  if (offer.sized) {
    offer.facts.push_back({"VERSION", "Build " + details.build_id + (details.generation == 1 ? "  \xc2\xb7  older GOG build" : "")});
    if (details.products > 1) offer.facts.push_back({"DLC", std::to_string(details.products - 1) + " owned, installed with it"});
  }
  const std::string developer = GogDeveloper(game);
  if (!developer.empty()) offer.facts.push_back({"DEVELOPER", developer});
  return offer;
}

bool GogStore::Asking(const Game& game) { return GogDetailsAsking(game); }

StoreRecord GogStore::Record(Shell& shell, const Game& game, const std::string& root, const StoreOffer& offer) {
  StoreRecord out;
  const auto record = og::ReadInstallRecord(root);
  if (!record) return out;
  og::GameDetails details;
  GogDetailsFor(shell, game, false, &details);  // the answer Offer() already holds: not asked again
  const bool sized = offer.sized;
  out.readable = true;
  out.bytes = record->install_bytes;
  const auto pending = og::PendingUpdate(root);
  const bool newer = sized && og::UpdateAvailable(*record, details.build_id, details.generation, details.product_ids);
  out.update = pending == og::UpdateStep::kApplying ? StoreUpdate::kApplying
               : pending == og::UpdateStep::kReady  ? StoreUpdate::kReady
               : pending == og::UpdateStep::kStaging ? StoreUpdate::kStaging
               : newer                               ? StoreUpdate::kAvailable
                                                     : StoreUpdate::kNone;
  out.newer = details.build_id != record->build_id ? "GOG has a newer build" : "Your GOG DLC changed";
  const GogProgram program = GogLaunchProgram(root, *record);
  out.facts.push_back({"STARTS", program.exe.empty() ? std::string("GOG names no program")
                                                     : program.exe + (program.chosen ? "  \xc2\xb7  CHOSEN" : "")});
  out.facts.push_back({"VERSION", "Build " + record->build_id +
                                      (record->generation == 1 ? "  \xc2\xb7  older GOG build" : "") +
                                      (sized && details.build_id != record->build_id
                                           ? "  \xc2\xb7  GOG HAS " + details.build_id
                                           : std::string())});
  const std::size_t owned = sized && details.products ? details.products - 1 : 0;
  if (record->products.size() > 1 || owned)
    out.facts.push_back({"DLC", std::to_string(record->products.size() - 1) + " installed" +
                                    (sized && owned != record->products.size() - 1
                                         ? "  \xc2\xb7  " + std::to_string(owned) + " owned"
                                         : std::string())});
  if (record->registry_values)
    out.facts.push_back({"REGISTRY", std::to_string(record->registry_values) + " values  \xc2\xb7  " +
                                         (RegistrySeedArmed(root) ? "set at the next start" : "set")});
  // GOG's redistributables: run once on the first start, or not needed in OrbisDesk's Wine (og::ChooseRedist)
  const std::string redist = og::RedistSummary(og::PlanRedists(*record), og::ReadRedistDone(root),
                                               orbisdesk::RegistrySeedPrefixId());
  if (!redist.empty()) out.facts.push_back({"REDISTRIBUTABLES", redist});
  if (program.chosen_missing) {
    out.note = "The program chosen with EXECUTABLE is not in the game's folder any more, so Play starts GOG's, " +
               Basename(program.exe) + ". EXECUTABLE chooses another one.";
    out.note_warn = true;
  } else if (program.exe.empty()) {
    out.note = "GOG names no program to start for this game. EXECUTABLE chooses one in the game's folder.";
    out.note_warn = true;
  } else {
    out.note = "Play starts " + Basename(program.exe) + (program.chosen ? " (chosen with EXECUTABLE)" : "") +
               ". The game takes the screen; this page comes back when it closes.";
  }
  return out;
}

// ---- an installed GOG game's executable ----
// EXECUTABLE on a GOG game's page chooses what Play starts, as it does for an Epic game (EpicExecutableScreen).
void GogExecutableScreen(Shell& shell, const Game& game, const std::string& root, const og::InstallRecord& record) {
  auto edited = orbisdesk::ReadLaunchOverride(root);
  const bool had = edited.set;
  auto windows = [&](const std::string& relative) {
    return relative.empty() || relative == "." ? orbisdesk::StorageWindowsPath(root, "") : orbisdesk::StorageWindowsPath(root, relative);
  };
  const std::string task = GogRelative(record.launch_exe);
  const std::string gogs = task.empty() ? "GOG'S" : "GOG'S: " + Basename(task);
  trace_note("PWGOG launch_exe open chosen=%d", had);
  int selected = 0;
  for (;;) {
    bp::DetailsView view;
    view.label = "EXECUTABLE";
    view.cover = CoverFor(shell, game);
    view.title = game.name;
    view.rows = {{"Program", edited.set ? windows(edited.program) : gogs, false, !edited.set},
                 {"Start in", edited.set ? windows(edited.folder.empty() ? GogFolderOf(edited.program) : edited.folder) : "AS GOG SAYS", false, !edited.set},
                 {"Launch options", edited.set ? (edited.arguments.empty() ? "NONE" : edited.arguments) : "AS GOG SAYS", false, !edited.set}};
    view.buttons = {"SAVE", "USE GOG'S", "CANCEL"};
    view.selected = selected;
    view.note = "Play starts the program chosen here. It is kept in the game's folder: it stays after restarts. Only "
                "programs in the game's folder can be chosen.";
    view.hints = {{bp::kNoButton, bp::kUpDown, "CHOOSE"}, {bp::kCross, "", selected < 3 ? "CHANGE" : "SELECT"},
                  {bp::kNoButton, "OPTIONS", "SAVE"}, {bp::kCircle, "", "CANCEL"}};
    Present([&](bp::Painter& p) { bp::DrawDetails(p, view); });
    const unsigned button = steam_ui_wait(STEAM_UI_UP | STEAM_UI_DOWN | STEAM_UI_LEFT | STEAM_UI_RIGHT | STEAM_UI_CROSS |
                                          STEAM_UI_CIRCLE | STEAM_UI_OPTIONS);
    if (button == STEAM_UI_CIRCLE) return;
    if (button == STEAM_UI_UP && selected > 0) --selected;
    else if (button == STEAM_UI_DOWN && selected < 5) ++selected;
    else if ((button == STEAM_UI_LEFT || button == STEAM_UI_RIGHT) && selected >= 3)
      selected = 3 + (selected - 3 + (button == STEAM_UI_RIGHT ? 1 : 2)) % 3;
    else if (button == STEAM_UI_OPTIONS || (button == STEAM_UI_CROSS && (selected == 3 || selected == 4))) {
      if (button == STEAM_UI_CROSS && selected == 4) edited = orbisdesk::LaunchOverride{};
      if (!edited.set && !had) return;  // nothing to change
      const bool saved = orbisdesk::WriteLaunchOverride(root, edited);
      note("PWGOG launch_exe set chosen=%d saved=%d", edited.set, saved);
      if (!saved) StorageMessage("EXECUTABLE\n" + game.name + "\nTHE CHOICE COULD NOT BE SAVED IN THE GAME'S FOLDER.");
      return;
    } else if (button == STEAM_UI_CROSS && selected == 5) {
      return;
    } else if (button == STEAM_UI_CROSS && selected == 0) {
      const std::string program = BrowseFor("CHOOSE THE PROGRAM", {".exe"},
                                            "The game's folder is first. Only folders, .exe files and shortcuts are shown; "
                                            "the name on the right is the one the exe carries.",
                                            root);
      if (program.empty()) continue;
      const std::string unix_path = orbisdesk::WindowsToUnix(program);
      std::string relative;
      if (unix_path.empty() || !InGameFolder(root, unix_path, &relative) || relative.empty()) {
        StorageMessage("EXECUTABLE\nCHOOSE A PROGRAM IN THE GAME'S FOLDER (" + Upper(orbisdesk::StorageWindowsPath(root, "")) + ").");
        continue;
      }
      if (!orbisdesk::ReadExeInfo(unix_path).pe) {
        StorageMessage("EXECUTABLE\nTHIS FILE IS NOT A WINDOWS PROGRAM.");
        continue;
      }
      edited.set = true;
      edited.program = relative;
      edited.folder.clear();
      // GOG's own program brings its arguments
      edited.arguments = orbisdesk::LowerAscii(relative) == orbisdesk::LowerAscii(GogOnDisk(root, task))
                             ? record.launch_arguments
                             : std::string();
    } else if (button == STEAM_UI_CROSS && selected == 1) {
      if (!edited.set) {
        StorageMessage("EXECUTABLE\nCHOOSE THE PROGRAM FIRST. UNTIL THEN THE GAME STARTS AS GOG SAYS.");
        continue;
      }
      std::string folder = windows(edited.folder.empty() ? GogFolderOf(edited.program) : edited.folder);
      if (!Keyboard("START IN", view.cover, &folder, 240)) continue;
      std::string relative;
      const std::string unix_path = orbisdesk::WindowsToUnix(folder);
      if (unix_path.empty() || !orbisdesk::PathExists(unix_path) || !InGameFolder(root, unix_path, &relative)) {
        StorageMessage("EXECUTABLE\nTHE FOLDER HAS TO BE THE GAME'S FOLDER OR ONE INSIDE IT.");
        continue;
      }
      edited.folder = relative.empty() ? "." : relative;
    } else if (button == STEAM_UI_CROSS && selected == 2) {
      if (!edited.set) {
        StorageMessage("EXECUTABLE\nCHOOSE THE PROGRAM FIRST. UNTIL THEN THE GAME STARTS AS GOG SAYS.");
        continue;
      }
      std::string options = edited.arguments;
      if (Keyboard("LAUNCH OPTIONS", view.cover, &options, 240)) edited.arguments = options;
    }
  }
}

// A GOG game's page: play it, install it, follow or stop its download, go on with a stopped one, update it, or
// uninstall it.
bool GogStore::Play(Shell& shell, const Game& game) { return GogPlay(shell, game); }

void GogStore::Executable(Shell& shell, const Game& game, const std::string& root) {
  if (const auto record = og::ReadInstallRecord(root)) GogExecutableScreen(shell, game, root, *record);
}

void GogGameScreen(Shell& shell, const Game& game) { StoreGameScreen(shell, gog_store, game); }

#else  // no GOG in this build

bool GogAvailable() { return false; }
bool GogListShown() { return false; }
bp::AccountRow GogAccountRow() { return {}; }
void GogAccountText(bp::AccountsView*) {}
void StartGog(Shell&) {}
void MergeGog(Library*) {}
void TakeGog(Shell&) {}
void StopGogCovers() {}
void GogRefresh() {}
std::string GogSubtitle() { return ""; }
void GogAccountScreen(Shell&) {}
void GogGameScreen(Shell&, const Game&) {}
void GogGameInfo(Shell&, const Game&, GameInfo*) {}
void GogResume(Shell&, const Game&) {}
bool GogRunQueued(Shell&, const Game&, const std::string&) { return false; }
bool GogQueueWaiting(std::uint32_t) { return false; }
bool GogPlay(Shell&, const Game&) { return false; }
orbisdesk::ShortcutResult GogShortcuts(std::uint32_t, const std::string&, const std::string&) { return {}; }
orbisdesk::ShortcutResult GogShortcutsFor(Shell&, const Game&) {
  orbisdesk::ShortcutResult none;
  none.prefix = true;
  none.skipped = "not installed";
  return none;
}

#endif  // GOG_STORE
