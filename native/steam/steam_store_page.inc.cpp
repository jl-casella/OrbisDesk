// SPDX-License-Identifier: GPL-3.0-or-later
// A store's game page and its install flows, once for every store: Steam (SteamStore, steam_bigpicture.inc.cpp), Epic,
// GOG and the stores after them. Included by native/steam/steam_bigpicture.inc.cpp, in steam_client.cpp's anonymous
// namespace, before the stores' screens (native/epic/epic_ui.inc.cpp, native/gog/gog_ui.inc.cpp).
//
// A store says only what is its own (a StorePage): its names, where a game lives on a drive, what the store answers about
// a game it sells, what its install record says about one installed, and how its download, update and Play start.
// Everything a person sees and does around that is here: the page's states, buttons, facts and notes; install, the
// download queue, go on, stop, delete the download, uninstall, the update's steps, EXECUTABLE and the PS4 tile. So
// every store's page reads and works the same way, and a new store writes a StorePage, not pages.

// ---- what a store tells the page ----

// An installed game's update, as its store reads it
enum class StoreUpdate {
  kNone,
  kAvailable,  // the store has a newer build (or other DLC): UPDATE
  kStaging,    // an update was stopped while downloading: GO ON UPDATING, DISCARD UPDATE
  kReady,      // an update is downloaded and waits to go in place: FINISH UPDATE, DISCARD UPDATE
  kApplying,   // an update was stopped while its files went in place: FINISH UPDATE first, no PLAY
};

// What the store answered about a game: its build and sizes, for the page of a game not installed and an update's
using StoreFacts = std::vector<std::pair<std::string, std::string>>;
struct StoreOffer {
  bool answered = false;   // an answer came (any of the below)
  bool ok = false;         // the store gave the game's build
  bool sized = false;      // ok, with its sizes
  bool signed_out = false;  // the store needs its account signed in to say
  bool blocked = false;     // the game can't be installed here: `why`
  std::string why;
  std::uint64_t download_bytes = 0, install_bytes = 0;  // install_bytes may be known without `sized` (Steam's)
  std::string unsized_download, unsized_install;  // ok but not sized: what the sizes say instead
  bool dlc = false;          // the sizes count the DLC the account owns
  std::string update_to;     // the build an update brings (UPDATE TO, while it downloads)
  StoreFacts facts;          // the store's own rows, after LANGUAGE (VERSION, STARTS, DLC, DEVELOPER...)
};

// What an installed game's record says, for its page
struct StoreRecord {
  bool readable = false;   // the record reads: the game can be started
  std::uint64_t bytes = 0;  // its install size (0: the size GameInfo measured)
  StoreUpdate update = StoreUpdate::kNone;
  std::string newer;        // kAvailable: the note's first sentence ("Epic has a newer build")
  StoreFacts facts;         // the store's rows after SIZE and LOCATION (STARTS, VERSION, DLC...)
  std::string note;         // nothing pending: the note (what Play starts, or why it can't)
  bool note_warn = false;
  bool startable = true;    // readable, and a program to start was found (else PLAY and the PS4 tile wait)
  std::string chip;         // the page's chip instead of the store's (Steam: COLDCLIENT)
};

using StoreAdd = std::function<void(const std::string& label, bool disabled)>;

class StorePage {
 public:
  virtual ~StorePage() = default;
  // Its names: Label() on the page's chip and its dialogs ("EPIC GAMES"), Name() in sentences ("Epic"), Title() its
  // own ("Epic Games"), GamesFolder() the folder a game goes in ("Epic Games"), Trace() the log lines' prefix ("PWEPIC").
  virtual const char* Label() const = 0;
  virtual const char* Name() const = 0;
  virtual const char* GamesFolder() const = 0;
  virtual const char* Trace() const = 0;
  virtual const char* Title() const = 0;             // its own name: Accounts > <Title>, its shortcuts' store
  virtual const StoreFolder* Folder() const = 0;      // the drive picker's folder for it
  virtual bool Started() const = 0;                   // its account is made (the store is in this build and on)
  virtual bool SignedIn() const = 0;
  // Where the game lives on `storage`; whether a finished install's record is there
  virtual std::string RootOn(const orbisdesk::GameStorage& storage, const Game& game) const = 0;
  virtual bool HasRecord(const std::string& root) const = 0;
  virtual std::uint64_t RecordBytes(const std::string& root) const = 0;
  // The store's answer for `game` (asked when there is none, or `again` after a failed one); Asking() while it comes
  virtual StoreOffer Offer(Shell& shell, const Game& game, bool again) = 0;
  virtual bool Asking(const Game& game) = 0;
  virtual StoreRecord Record(Shell& shell, const Game& game, const std::string& root, const StoreOffer& offer) = 0;
  // The download (a Download with its work, started by StartStoreDownload) of an install into `root`, and an update's
  virtual void StartInstall(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                            const std::string& root) = 0;
  virtual void StartUpdate(Shell& shell, const Game& game, const orbisdesk::GameStorage& storage,
                           const std::string& root) = 0;
  virtual bool DiscardUpdate(const std::string& root, std::string* failure) = 0;
  virtual bool Play(Shell& shell, const Game& game) = 0;
  virtual void Executable(Shell& shell, const Game& game, const std::string& root) = 0;

  // ---- what a store may add; the defaults are Epic's and GOG's ----
  virtual std::string Chip(const Game&) const { return Label(); }
  // The installed game's folder (the default looks on each drive for its record)
  virtual std::string InstalledRoot(Shell& shell, const Game& game);
  // A step stopped halfway that comes before anything else on the page (Steam: a move): its status, button and note
  virtual bool Interrupted(const Game&, std::string* /*status*/, std::string* /*button*/, std::string* /*note*/) {
    return false;
  }
  // One of the game's programs runs (the default: the one PLAY started)
  virtual bool Running(Shell& shell, const Game& game, const std::string& /*root*/) {
    return shell.running_app == game.app;
  }
  // Its own buttons, after the page's for `state` (a bp::GameState), and what one does
  virtual void Buttons(Shell&, const Game&, int /*state*/, const StoreAdd&) {}
  virtual void Act(Shell&, const Game&, const std::string& /*action*/, const bp::GameView&) {}
  // Its own keys (besides Cross, Circle, Left, Right and OPTIONS), their hints for `state` and what one does
  virtual unsigned Keys() const { return 0; }
  virtual void KeyHints(Shell&, const Game&, int /*state*/, std::vector<bp::Hint>*) {}
  virtual void Key(Shell&, const Game&, unsigned /*button*/, const bp::GameView&) {}
  // The page's LANGUAGE row: Settings changes it, unless the store asks per game (Steam's LANGUAGE)
  virtual bool ChoosesLanguage() const { return false; }
  // Each turn of the page, before it is drawn
  virtual void Tick(Shell&, const Game&) {}
  // The flows: the shared ones below, unless the store has its own (Steam's install asks its depots' questions)
  virtual void Install(Shell& shell, const Game& game);
  virtual void Queue(Shell& shell, const Game& game);
  virtual void Resume(Shell& shell, const Game& game);
  virtual void Update(Shell& shell, const Game& game);
  virtual void Uninstall(Shell& shell, const Game& game, const std::string& root);
  virtual void Tile(Shell& shell, const Game& game, const std::string& root);
  virtual bool CanDeleteDownload() const { return true; }
};

// ---- a store's downloads ----

// Chunks a store's download fetches at once: Settings > Download connections (download-workers.txt), else `fallback`
int StoreDownloadWorkers(int fallback) {
  static const int kChoices[] = {2, 4, 6, 8, 12, 16};
  std::string text;
  int error = 0;
  if (!ReadAll(std::string(DATA_DIR) + "/download-workers.txt", &text, &error)) return fallback;
  const int value = std::atoi(text.c_str());
  for (const int choice : kChoices)
    if (choice == value) return value;
  return fallback;
}

// A store's download of `game` into `root`, made and set as the one download; the store sets its work, then
// StartStoreDownload runs it
Download* NewStoreDownload(const Game& game, const orbisdesk::GameStorage& storage, const std::string& root) {
  download = std::make_unique<Download>();
  Download* d = download.get();
  d->app = game.app;
  d->name = game.name;
  d->root = root;
  d->storage = storage;
  d->drive = DriveShort(storage);
  return d;
}

// The game's folder as Windows sees it, without its last backslash (a store's installer writes it in its files)
std::string StoreWindowsRoot(const std::string& root) {
  std::string windows = orbisdesk::StorageWindowsPath(root, "");
  while (!windows.empty() && windows.back() == '\\') windows.pop_back();
  return windows;
}

// Free space under `path` for an installer's check: unmeasured, no check (as Steam's)
std::uint64_t StoreFreeBytes(const std::string& path) {
  const auto free = orbisdesk::MeasureFreeSpace(path);
  return free.ok ? free.bytes : std::numeric_limits<std::uint64_t>::max();
}

// The page after an install, for every store
std::string StoreInstalledPage(const std::string& title, const std::string& drive, std::uint64_t bytes) {
  return "INSTALLED\n" + Upper(title) + "\nTHE GAME IS ON " + drive + " (" + Size(bytes) + ").\nPLAY IT FROM ITS PAGE.";
}
std::string StoreNotInstalledPage(const std::string& title, const std::string& failure) {
  return "NOT INSTALLED\n" + Upper(title) + "\n" + Upper(failure);
}

// Runs the download `d` (its work set) on its own thread, under Downloads
void StartStoreDownload(const StorePage& store, Download* d, const char* what, const std::string& detail) {
  pthread_attr_t attributes;
  pthread_attr_init(&attributes);
  pthread_attr_setstacksize(&attributes, 2 << 20);  // as StartDownload's
  d->threaded = pthread_create(&d->runner, &attributes, DownloadThread, d) == 0;
  pthread_attr_destroy(&attributes);
  note("%s %s queued threaded=%d %s", store.Trace(), what, d->threaded, detail.c_str());
  if (!d->threaded) {
    d->result.failure = "the download thread could not be started";
    d->done = true;
  }
}

// The progress callback of a store's installer, into the download's bar
std::function<void(std::uint64_t, std::uint64_t)> StoreProgress(Download* d) {
  return [d](std::uint64_t done, std::uint64_t total) {
    d->progress.total_bytes = total;
    d->progress.done_bytes = done;
    d->progress.fetched_bytes = done;
    d->progress.phase = 1;
  };
}

bool StoreUpdating() { return download && (download->epic_update || download->gog_update); }

// What an uninstall did with the game's shortcuts, for its result page
std::string StoreShortcutLines(const orbisdesk::ShortcutRemoval& links, const std::string& start) {
  if (!links.prefix) return "";
  const auto said = [](const std::string& where, const std::string& state) {
    if (state == "removed") return where + ": SHORTCUT DELETED.\n";
    if (state == "absent") return where + ": NO SHORTCUT.\n";
    if (state == "not_ours") return where + ": A SHORTCUT WITH THIS NAME POINTS ELSEWHERE AND WAS KEPT.\n";
    return std::string(WARN_LINE) + where + ": THE SHORTCUT COULD NOT BE DELETED.\n";
  };
  return said("DESKTOP", links.desktop) + said("START - PROGRAMS - " + Upper(start), links.start);
}

// UNINSTALL (OPTIONS on an installed game's page), the same for every store: what goes, its progress, what went.
// `gone` runs once the folder is deleted (the store's shortcuts and records) and gives the result page's lines about
// it: a deletion that stops halfway leaves the game installed with its shortcuts and tile, and OPTIONS tries again.
// True when the game is gone.
bool StoreUninstallPage(const StorePage& store, const Game& game, const std::string& root, std::uint64_t bytes,
                        const std::function<std::string()>& gone) {
  note("%s uninstall page app=%u", store.Trace(), game.app);
  steam_ui_show(("UNINSTALL\n" + game.name + "\nSIZE: " + Size(bytes) + "\nFOLDER: " +
                 orbisdesk::StorageWindowsPath(root, "") +
                 "\n" WARN_LINE "THIS DELETES THE WHOLE FOLDER, THE GAME'S SHORTCUTS ON THE DESKTOP AND IN START, AND ITS "
                 "PS4 TILE. IT CANNOT BE UNDONE: TO PLAY IT AGAIN IT HAS TO BE DOWNLOADED AGAIN. IT STAYS IN YOUR " +
                 Upper(store.Name()) +
                 " LIBRARY.\nSAVES THE GAME KEEPS IN ITS OWN FOLDER ARE DELETED TOO. SAVES IN THE DOCUMENTS OR APPDATA "
                 "OF THE ORBISDESK USER STAY." PAGE_FOOTER "X: UNINSTALL     O: KEEP IT")
                    .c_str(),
                nullptr);
  if (steam_ui_wait(STEAM_UI_CROSS | STEAM_UI_CIRCLE) != STEAM_UI_CROSS) {
    note("%s uninstall canceled", store.Trace());
    return false;
  }
  note("%s uninstall confirmed bytes=%llu", store.Trace(), static_cast<unsigned long long>(bytes));
  uninstall_name = game.name;
  UninstallProgress(0);
  const auto start = std::chrono::steady_clock::now();
  const auto removed = orbisdesk::RemoveGameFolder(root, note, UninstallProgress);
  const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  note("%s uninstall done ok=%d ms=%lld files=%llu failures=%llu", store.Trace(), removed.ok, static_cast<long long>(ms),
       static_cast<unsigned long long>(removed.files), static_cast<unsigned long long>(removed.failures));
  std::string page;
  if (removed.ok) {
    page = "UNINSTALLED\n" + game.name + "\nDELETED: " + std::to_string(removed.files) + " FILES IN " +
           std::to_string(removed.folders + 1) + " FOLDERS.\n" + gone();
    if (HomeTileMade(game.app))
      page += HomeTileRemove(game, false) ? "PS4 HOME: TILE REMOVED.\n"
                                          : WARN_LINE "PS4 HOME: THE TILE COULD NOT BE REMOVED. ITS GAME IS GONE.\n";
  } else {
    page = "NOT UNINSTALLED\n" + game.name + "\n" WARN_LINE + std::to_string(removed.failures) +
           (removed.failures == 1 ? " ITEM" : " ITEMS") + " COULD NOT BE DELETED. FIRST: " +
           (removed.first_failure.empty() ? std::string(".") : removed.first_failure) + " - ERROR " +
           std::to_string(removed.first_errno) + ".\n" + "DELETED BEFORE IT STOPPED: " + std::to_string(removed.files) +
           " FILES. THE GAME STAYS INSTALLED WITH ITS SHORTCUTS: OPTIONS ON ITS PAGE TRIES AGAIN.\n";
  }
  steam_ui_show((page + PAGE_FOOTER "O: BACK TO THE GAME").c_str(), nullptr);
  steam_ui_wait(STEAM_UI_CIRCLE);
  return removed.ok;
}

// ---- where a store's game is ----

// The drive holding the game's install (`installed`: a finished one with its record; else one started and stopped).
// Empty when there is none on the drives present.
std::string StoreFindRoot(Shell& shell, const StorePage& store, const Game& game, bool installed,
                          orbisdesk::GameStorage* where) {
  if (!shell.drives_loaded) LoadDrives(shell);
  for (const auto& storage : shell.drives) {
    const std::string root = store.RootOn(storage, game);
    const bool found = installed ? store.HasRecord(root) : orbisdesk::PathExists(root) && !store.HasRecord(root);
    if (!found) continue;
    if (where) *where = storage;
    return root;
  }
  return "";
}

void StoreGameInfo(Shell& shell, const StorePage& store, const Game& game, GameInfo* info) {
  orbisdesk::GameStorage storage;
  const std::string root = StoreFindRoot(shell, store, game, true, &storage);
  if (root.empty()) {
    info->paused = !DownloadingApp(game.app) && !StoreFindRoot(shell, store, game, false, nullptr).empty();
    return;
  }
  info->installed = true;
  info->external = storage.external;
  info->library = storage.library;
  info->drive_short = DriveShort(storage);
  info->drive_name = DriveName(storage);
  const std::string windows = orbisdesk::StorageWindowsPath(root, "");
  info->letter = windows.size() >= 2 ? windows.substr(0, 2) : "";
  info->bytes = store.RecordBytes(root);
}

// ---- install, the queue, go on, delete ----

// One download at a time: says so when another runs. True when the game's download can start.
bool StoreCanDownload(const StorePage& store, const Game& game) {
  if (!store.Started()) return false;
  if (!DownloadRunning()) return true;
  StorageMessage("DOWNLOADS\n" + game.name + "\n" + Upper(download->name) +
                 " IS DOWNLOADING NOW. ADD THIS GAME TO THE QUEUE, OR INSTALL IT ONCE THAT ONE HAS FINISHED.");
  return false;
}

// The summary of an Epic or GOG install (any store with an offer): its sizes from the store's answer, its folder
StoreSummary StoreSummaryFor(const StoreOffer& offer, const std::string& root, bool queue, bool paused) {
  StoreSummary summary;
  summary.queue = queue;
  summary.root = root;
  const bool install_known = offer.sized || offer.install_bytes;
  summary.download = offer.sized ? Size(offer.download_bytes) : offer.ok ? Upper(offer.unsized_download) : "NOT KNOWN YET";
  summary.install = install_known ? Size(offer.install_bytes) : offer.ok ? Upper(offer.unsized_install) : "NOT KNOWN YET";
  if (install_known) summary.install_bytes = offer.install_bytes;
  if (offer.dlc) summary.lines.push_back("THE SIZES COUNT THE DLC YOU OWN.");
  if (paused) summary.lines.push_back("THE PAUSED DOWNLOAD GOES ON THERE, DOWNLOADING ONLY WHAT IS MISSING.");
  return summary;
}

// The download queue: every question asked now, its turn starts it without asking anything (StoreRunQueued).
void StoreQueue(Shell& shell, StorePage& store, const Game& game) {
  if (!store.Started()) return;
  if (IsInstallQueued(game.app) || DownloadingApp(game.app)) {
    StorageMessage("DOWNLOAD QUEUE\n" + game.name + " IS ALREADY DOWNLOADING OR QUEUED.");
    return;
  }
  const StoreOffer offer = store.Offer(shell, game, false);
  orbisdesk::GameStorage storage;
  std::string root = StoreFindRoot(shell, store, game, false, &storage);
  const bool paused = !root.empty();
  if (!paused) {
    if (!StoreChooseDrive(store.Trace(), store.Folder(), "ADD TO QUEUE", game, offer.install_bytes, &storage)) return;
    root = store.RootOn(storage, game);
  }
  StoreSummary summary = StoreSummaryFor(offer, root, true, paused);
  Splash(std::string(store.Label()) + ": CHECKING THE GAME'S REQUIREMENTS");
  summary.wont_run = FitLines(GameFitWait(shell.context.ca, game, 6000));
  summary.lines.push_back("IT STARTS AFTER " +
                          (DownloadRunning() ? Upper(download->name) : std::string("THE GAMES BEFORE IT")) +
                          ", WITHOUT ASKING ANYTHING.");
  orbisdesk::FreeSpace space;
  if (!StoreConfirmInstall(store.Trace(), game, summary, &space)) return;
  const bool anyway = !space.ok || (summary.install_bytes && space.bytes < summary.install_bytes);
  if (!QueueInstall(game.app, {storage.id, "", anyway})) {
    StorageMessage("DOWNLOAD QUEUE\nTHIS GAME IS ALREADY DOWNLOADING OR QUEUED, OR THE QUEUE IS FULL.");
    return;
  }
  note("%s queue added stopped=%d external=%d sized=%d anyway=%d", store.Trace(), paused, storage.external,
       offer.sized, anyway);
  if (!DownloadRunning()) queued_install_auto_start = true;
  StorageMessage("DOWNLOAD QUEUE\n" + game.name + " ADDED. IT STARTS AFTER THE GAMES BEFORE IT.");
}

// A queued game's turn (RunQueuedInstall): its stopped download's folder, or the drive it was queued with; nothing is
// asked. False when it can't start (signed out, the drive gone, installed meanwhile): the queue skips it.
bool StoreRunQueued(Shell& shell, StorePage& store, const Game& game, const std::string& storage_id) {
  if (!store.Started() || DownloadRunning()) return false;
  // before the folder is made: signed out, the install can't start and would leave it, read as a stopped download
  if (!store.SignedIn()) {
    note("%s queue skipped reason=signed-out", store.Trace());
    return false;
  }
  if (!StoreFindRoot(shell, store, game, true, nullptr).empty()) {
    note("%s queue skipped reason=installed", store.Trace());
    return false;
  }
  orbisdesk::GameStorage storage;
  std::string root = StoreFindRoot(shell, store, game, false, &storage);
  if (root.empty()) {
    auto drives = orbisdesk::GameStorages();
    const auto selected = std::find_if(drives.begin(), drives.end(),
                                       [&](const orbisdesk::GameStorage& drive) { return drive.id == storage_id; });
    std::string storage_error;
    if (selected == drives.end() || !orbisdesk::PrepareGameStorage(&*selected, &storage_error)) {
      note("%s queue skipped reason=storage-unavailable", store.Trace());
      return false;
    }
    storage = *selected;
    root = store.RootOn(storage, game);
  }
  note("%s queue start external=%d", store.Trace(), storage.external);
  store.StartInstall(shell, game, storage, root);
  return DownloadingApp(game.app);
}

// Install, and RESUME DOWNLOAD: a paused download goes on in its own folder; a new one goes on the default drive when
// one is set and present, else the picker (the same choice as Steam's games). Then the summary, then the download.
void StoreInstall(Shell& shell, StorePage& store, const Game& game) {
  if (!StoreCanDownload(store, game)) return;
  const StoreOffer offer = store.Offer(shell, game, false);
  if (offer.blocked) {
    StorageMessage("CANNOT INSTALL\n" + game.name + "\n" + Upper(offer.why));
    return;
  }
  orbisdesk::GameStorage storage;
  std::string root = StoreFindRoot(shell, store, game, false, &storage);
  const bool paused = !root.empty();
  if (!paused) {
    if (!StoreChooseDrive(store.Trace(), store.Folder(), "INSTALL", game, offer.install_bytes, &storage)) return;
    root = store.RootOn(storage, game);
  }
  StoreSummary summary = StoreSummaryFor(offer, root, false, paused);
  Splash(std::string(store.Label()) + ": CHECKING THE GAME'S REQUIREMENTS");
  summary.wont_run = FitLines(GameFitWait(shell.context.ca, game, 6000));
  orbisdesk::FreeSpace space;
  if (!StoreConfirmInstall(store.Trace(), game, summary, &space)) return;
  note("%s install chosen paused=%d external=%d space=%d", store.Trace(), paused, storage.external, space.ok);
  store.StartInstall(shell, game, storage, root);
}

void StoreResume(Shell& shell, StorePage& store, const Game& game) { StoreInstall(shell, store, game); }

// An update, from the game's page: one download at a time, and an update can't be queued
void StoreStartUpdate(Shell& shell, StorePage& store, const Game& game) {
  if (!store.Started()) return;
  orbisdesk::GameStorage storage;
  const std::string root = StoreFindRoot(shell, store, game, true, &storage);
  if (root.empty()) return;
  if (DownloadRunning()) {
    StorageMessage("DOWNLOADS\n" + game.name + "\n" + Upper(download->name) +
                   " IS DOWNLOADING NOW. UPDATE THIS GAME ONCE IT HAS FINISHED.");
    return;
  }
  store.StartUpdate(shell, game, storage, root);
}

// DELETE DOWNLOAD: a paused download's folder, after asking
void StoreDeleteDownload(Shell& shell, const StorePage& store, const Game& game, const std::string& root) {
  if (!Confirm(store.Label(), "Delete the download of " + game.name + "?",
               "What was downloaded so far is deleted. Installing the game later starts from the beginning.", "DELETE",
               "KEEP IT", true, 1))
    return;
  Splash(std::string(store.Label()) + ": DELETING THE DOWNLOAD");
  const auto removed = orbisdesk::RemoveGameFolder(root, note, nullptr);
  note("%s delete_download ok=%d files=%llu failures=%llu", store.Trace(), removed.ok,
       static_cast<unsigned long long>(removed.files), static_cast<unsigned long long>(removed.failures));
  if (!removed.ok)
    StorageMessage(std::string(store.Label()) + "\n" + game.name +
                   "\nSOME FILES COULD NOT BE DELETED. TRY AGAIN, OR CHECK THE DRIVE.");
  RefreshGame(shell, game);
}

std::string StorePage::InstalledRoot(Shell& shell, const Game& game) {
  return StoreFindRoot(shell, *this, game, true, nullptr);
}
void StorePage::Install(Shell& shell, const Game& game) { StoreInstall(shell, *this, game); }
void StorePage::Queue(Shell& shell, const Game& game) { StoreQueue(shell, *this, game); }
void StorePage::Resume(Shell& shell, const Game& game) { StoreResume(shell, *this, game); }
void StorePage::Update(Shell& shell, const Game& game) { StoreStartUpdate(shell, *this, game); }
// An Epic or GOG game's uninstall: its steam-open shortcuts go once its folder is gone
void StorePage::Uninstall(Shell& shell, const Game& game, const std::string& root) {
  StoreUninstallPage(*this, game, root, RecordBytes(root), [&] {
    const auto links = orbisdesk::RemoveStoreShortcuts(game.app, game.name, Title());
    note("%s uninstall shortcuts desktop=%s start=%s", Trace(), links.desktop.c_str(), links.start.c_str());
    return StoreShortcutLines(links, Title());
  });
  RefreshGame(shell, game);
}
void StoreTile(Shell& shell, const Game& game);
void StorePage::Tile(Shell& shell, const Game& game, const std::string&) { StoreTile(shell, game); }

// ---- the page ----

bp::GameView StoreGameView(Shell& shell, StorePage& store, const Game& game, bool asking_again,
                           std::vector<std::string>* actions) {
  bp::GameView view;
  view.frame = FrameFor(shell, bp::kLibrary);
  view.cover = CoverFor(shell, game);
  view.status_chip = store.Chip(game);
  const auto& info = shell.info[game.app];
  actions->clear();
  auto add = [&](const std::string& label, bool disabled = false) {
    view.buttons.push_back(label);
    view.disabled.push_back(disabled);
    actions->push_back(label);
  };
  const StoreAdd own = [&](const std::string& label, bool disabled) { add(label, disabled); };
  // another game downloads: an install waits (or joins the queue), an update or a check waits
  const bool other_download = DownloadRunning() && !DownloadingApp(game.app);
  const std::string where = info.drive_name.empty() ? "THIS CONSOLE" : Upper(info.drive_name);
  std::string interrupted, button, note;
  if (store.Interrupted(game, &interrupted, &button, &note)) {
    view.state = bp::kMovePending;
    view.status = interrupted;
    add(button);
    view.note = note;
    return view;
  }
  const StoreOffer offer = store.Offer(shell, game, asking_again);
  const std::string checking =
      store.Asking(game) ? std::string("Asking ") + store.Name() + "\xe2\x80\xa6" : std::string(store.Name()) + " did not answer";
  const bool install_known = offer.sized || offer.install_bytes;
  if (DownloadingApp(game.app)) {
    view.state = bp::kDownloading;
    download->Sample();
    const int permille = download->Permille();
    const bool update = StoreUpdating();
    view.progress = permille;
    view.status = download->cancel.load()                    ? std::string("PAUSING...")
                  : download->progress.phase.load() == 0     ? std::string(update ? "UPDATING" : "DOWNLOADING") + " \xc2\xb7 PREPARING..."
                                                             : std::string(update ? "UPDATING" : "DOWNLOADING") + " \xc2\xb7 " +
                                                                   Percent(permille) +
                                                                   (download->fetching ? " \xc2\xb7 " +
                                                                        Size(static_cast<std::uint64_t>(download->rate)) + "/S"
                                                                                       : "");
    add(update ? "PAUSE UPDATE" : "PAUSE DOWNLOAD", download->cancel.load());
    if (update) {
      view.facts = {{"UPDATE TO", offer.sized ? offer.update_to : checking},
                    {"LOCATION", orbisdesk::StorageWindowsPath(download->root, "")}};
      view.note = "Only the files that changed are downloaded, beside the game; it stays playable until they go in "
                  "place. Pausing keeps what was downloaded.";
      return view;
    }
    view.facts = {{"DOWNLOAD SIZE", offer.sized ? Size(offer.download_bytes) : offer.ok ? offer.unsized_download : checking},
                  {"INSTALL SIZE", install_known ? Size(offer.install_bytes) : offer.ok ? offer.unsized_install : checking},
                  {"INSTALL TO", orbisdesk::StorageWindowsPath(download->root, "")}};
    view.facts.insert(view.facts.end(), offer.facts.begin(), offer.facts.end());
    view.note = "The download goes on while you use the rest of OrbisDesk. Follow it under Downloads; pausing keeps "
                "what was downloaded.";
    return view;
  }
  if (info.installed && info.offline) {
    view.state = bp::kOffline;
    view.cover.offline = true;
    view.status = "RECONNECT " + where + " TO PLAY, MOVE OR UPDATE THIS GAME";
    add("CHECK DRIVES AGAIN");
    view.note = "The game's files stay on the drive. Its shortcuts point to " + info.letter +
                ", so they work again once the drive is back.";
    view.note_warn = true;
    return view;
  }
  if (info.installed) {
    const std::string root = store.InstalledRoot(shell, game);
    const StoreRecord record = root.empty() ? StoreRecord{} : store.Record(shell, game, root, offer);
    if (!record.chip.empty()) view.status_chip = record.chip;
    view.chip = info.drive_name.empty() ? "" : Upper(info.drive_name);
    view.facts.push_back({"SIZE", Size(record.bytes ? record.bytes : info.bytes)});
    view.facts.push_back({"LOCATION", orbisdesk::StorageWindowsPath(root, "")});
    if (record.readable) view.facts.insert(view.facts.end(), record.facts.begin(), record.facts.end());
    if (!root.empty() && store.Running(shell, game, root)) {
      view.state = bp::kRunning;
      view.status = std::string("RUNNING \xc2\xb7 STARTED FROM ") + store.Label();
      add(shell.running_app == game.app ? "RESUME GAME" : "RUNNING", shell.running_app != game.app);
      store.Buttons(shell, game, bp::kRunning, own);
      view.note = "Close the game before changing or uninstalling it (OPTIONS). The overlay menu's Steam entry brings "
                  "this page back over a running game.";
      return view;
    }
    view.state = bp::kInstalled;
    view.status = "INSTALLED ON " + where;
    view.cross_hint = InOrbisDesk();  // #217: CROSS TO <the selected button>
    const bool playable = InOrbisDesk() && record.readable && record.startable;
    if (InOrbisDesk()) {
      switch (record.update) {
        case StoreUpdate::kApplying:
          view.status += "  \xc2\xb7  UPDATE HALF IN PLACE";
          add("FINISH UPDATE", other_download);
          add("PLAY", true);
          break;
        case StoreUpdate::kReady:
          view.status += "  \xc2\xb7  UPDATE READY";
          add("PLAY", !playable);
          add("FINISH UPDATE", other_download);
          add("DISCARD UPDATE");
          break;
        case StoreUpdate::kStaging:
          view.status += "  \xc2\xb7  UPDATE PAUSED";
          add("PLAY", !playable);
          add("RESUME UPDATE", other_download);
          add("DISCARD UPDATE");
          break;
        case StoreUpdate::kAvailable:
          view.status += "  \xc2\xb7  UPDATE AVAILABLE";
          add("PLAY", !playable);
          add("UPDATE", other_download);
          break;
        case StoreUpdate::kNone:
          add("PLAY", !playable);
          break;
      }
    }
    store.Buttons(shell, game, bp::kInstalled, own);
    if (InOrbisDesk() && record.readable && record.update != StoreUpdate::kApplying) add("EXECUTABLE");
    // its PS4 tile here, UNINSTALL under OPTIONS, Circle goes back (as on every store's page since 2026-12-17)
    if (InOrbisDesk() && HomeTilesAvailable()) {
      const bool tile = HomeTileMade(game.app);
      add(tile ? "REMOVE PS4 TILE" : "ADD TO PS4 HOME", !tile && !playable);
    }
    if (!record.readable) {
      view.note = "The game's install record can't be read, so it can't be started. Uninstall it and install it again.";
      view.note_warn = true;
      return view;
    }
    switch (record.update) {
      case StoreUpdate::kApplying:
        view.note = "An update was paused while its files were going in place. Finish update completes it from what "
                    "was downloaded, without the network; the game can't be played until then.";
        view.note_warn = true;
        break;
      case StoreUpdate::kReady:
        view.note = "The update is downloaded. Finish update puts its files in place, without downloading again; "
                    "discard update deletes it. The game stays as it is meanwhile.";
        break;
      case StoreUpdate::kStaging:
        view.note = "An update was paused. Resume update downloads only what is still missing; discard update deletes "
                    "what it downloaded. The game stays as it is meanwhile.";
        break;
      case StoreUpdate::kAvailable:
        view.note = record.newer + ". Update downloads only the files that changed, beside the game, and puts them in "
                                   "place once the game isn't running.";
        break;
      case StoreUpdate::kNone:
        view.note = record.note;
        view.note_warn = record.note_warn;
        break;
    }
    return view;
  }
  view.state = info.paused ? bp::kPaused : bp::kNotInstalled;
  view.cross_hint = true;
  if (IsInstallQueued(game.app)) {
    view.status = "QUEUED \xc2\xb7 STARTS AFTER THE ACTIVE DOWNLOAD";
    add("REMOVE FROM QUEUE");
  } else if (info.paused) {
    view.status = "PAUSED  \xc2\xb7  RESUME DOWNLOADS ONLY WHAT IS MISSING";
    add("RESUME DOWNLOAD", other_download);
    if (other_download) add("ADD TO QUEUE");
    if (store.CanDeleteDownload()) add("DELETE DOWNLOAD");
  } else {
    view.status = install_known  ? "NOT INSTALLED  \xc2\xb7  NEEDS " + Size(offer.install_bytes)
                  : offer.blocked ? "CAN'T BE INSTALLED HERE"
                                  : "NOT INSTALLED";
    add("INSTALL", offer.blocked || other_download);
    if (other_download && !offer.blocked) add("ADD TO QUEUE");
  }
  store.Buttons(shell, game, view.state, own);
  orbisdesk::GameStorage target;
  std::string to = "Asks every time  \xc2\xb7  SETTINGS CHANGES IT";
  bool short_of_space = false;
  if (DefaultInstallStorage(&target)) {
    to = DriveShort(target);
    if (target.free.ok) {
      to += "  \xc2\xb7  " + Size(target.free.bytes) + " free";
      short_of_space = install_known && target.free.bytes < offer.install_bytes;
    }
  }
  if (offer.blocked) {
    view.facts = {{Upper(store.Name()), offer.why}};
    view.note = offer.why;
    view.note_warn = true;
    return view;
  }
  view.facts = {{"DOWNLOAD SIZE", offer.sized ? Size(offer.download_bytes) : offer.ok ? offer.unsized_download : checking},
                {"INSTALL SIZE", install_known ? Size(offer.install_bytes) : offer.ok ? offer.unsized_install : checking},
                {"INSTALL TO", to},
                {"LANGUAGE", LanguageName(SteamLanguage()) + (store.ChoosesLanguage()
                                                                  ? "  \xc2\xb7  LANGUAGE CHANGES IT"
                                                                  : "  \xc2\xb7  SETTINGS CHANGES IT")}};
  view.facts.insert(view.facts.end(), offer.facts.begin(), offer.facts.end());
  // will it run on a PS4: asked in the background as the page opens (steam_fit.h); only a warning, INSTALL stays
  const auto fit = info.paused ? std::nullopt : GameFitFor(shell.context.ca, game);
  std::string wont_run;
  if (fit && fit->warn) {
    for (const auto& reason : fit->reasons) wont_run += (wont_run.empty() ? "" : "; ") + reason;
    view.facts.push_back({"PS4", "PROBABLY WON'T RUN"});
  }
  if (short_of_space) {
    view.note = "Not enough space on " + DriveShort(target) + ": the game takes " + Size(offer.install_bytes) +
                ". Free some space, or choose another drive under Settings.";
    view.note_warn = true;
  } else if (offer.signed_out) {
    view.note = std::string("Sign in under Accounts \xe2\x80\xba ") + store.Title() + " to install this game.";
    view.note_warn = true;
  } else if (!wont_run.empty()) {
    view.note = "This game probably won't run on a PS4: it " + wont_run +
                ". You can install it anyway; some games run below their store's minimum.";
    view.note_warn = true;
  } else if (other_download) {
    view.note = download->name + " is downloading. Add games to the queue; they install in order.";
  } else {
    view.note = std::string("Install downloads the game's Windows version from ") + store.Name() + " into its own " +
                store.GamesFolder() + " folder on the drive" +
                std::string(offer.dlc ? ", with the DLC you own (counted in the sizes)" : "") +
                ", with a shortcut on the desktop and in Start. You can keep using OrbisDesk while it downloads.";
  }
  return view;
}

// The PS4 tile of a store's game: it starts steam-open --store <app>, as the game's shortcuts do, so the game starts
// as PLAY starts it
void StoreTile(Shell& shell, const Game& game) {
  if (HomeTileMade(game.app)) {
    HomeTileRemove(game, true);
    return;
  }
  orbisdesk::LaunchEntry entry;
  entry.ok = true;
  entry.image = orbisdesk::kLauncherImage;
  entry.arguments = orbisdesk::StoreArguments(game.app);
  entry.directory = orbisdesk::kLauncherFolder;
  HomeTileAdd(shell, game, entry, {});
}

void StoreGameScreen(Shell& shell, StorePage& store, const Game& game) {
  int focus = 0;
  bool ask_again = true;  // a failed answer is asked again once, as the page opens
  std::vector<std::string> shown;  // the buttons last drawn: when they change, focus goes back to the first
  trace_note("%s bigpicture game_page open", store.Trace());
  struct Backdrop {  // the drive picker and the store's menus draw over the page
    ~Backdrop() { has_picker_backdrop = false; }
  } backdrop;
  for (;;) {
    store.Tick(shell, game);
    RefreshGame(shell, game);
    std::vector<std::string> actions;
    bp::GameView view = StoreGameView(shell, store, game, ask_again, &actions);
    ask_again = false;
    if (actions != shown || focus >= static_cast<int>(actions.size())) focus = 0;
    shown = actions;
    view.focus = focus;
    view.hints = {{bp::kCross, "", actions.empty() ? "" : actions[static_cast<std::size_t>(focus)]}};
    if (actions.size() > 1) view.hints.push_back({bp::kNoButton, bp::kLeftRight, "ACTIONS"});
    store.KeyHints(shell, game, view.state, &view.hints);
    if (view.state == bp::kInstalled) view.hints.push_back({bp::kNoButton, "OPTIONS", "UNINSTALL"});
    view.hints.push_back({bp::kCircle, "", "BACK"});
    picker_backdrop = view;
    has_picker_backdrop = true;
    Present([&](bp::Painter& p) { bp::DrawGame(p, view); });
    const int count = static_cast<int>(actions.size());
    const unsigned keys = STEAM_UI_CROSS | STEAM_UI_CIRCLE | STEAM_UI_LEFT | STEAM_UI_RIGHT | STEAM_UI_OPTIONS | store.Keys();
    // drawn again every second (its progress, a game started or closed meanwhile, the store's answer), twice while
    // it downloads
    const unsigned button = steam_ui_wait_for(keys, view.state == bp::kDownloading ? 500 : 1000);
    if (!button) continue;
    if (button == STEAM_UI_CIRCLE) return;
    const std::string root = view.state == bp::kInstalled ? store.InstalledRoot(shell, game) : "";
    if (button == STEAM_UI_OPTIONS) {  // UNINSTALL: not while the game runs
      if (view.state == bp::kInstalled && !root.empty()) store.Uninstall(shell, game, root);
      shell.drives_loaded = false;
      continue;
    }
    if (!(button & (STEAM_UI_CROSS | STEAM_UI_LEFT | STEAM_UI_RIGHT))) {
      store.Key(shell, game, button, view);
      shell.drives_loaded = false;
      continue;
    }
    if (!count) continue;
    if (button == STEAM_UI_LEFT) {
      focus = (focus + count - 1) % count;
      continue;
    }
    if (button == STEAM_UI_RIGHT) {
      focus = (focus + 1) % count;
      continue;
    }
    if (view.disabled[static_cast<std::size_t>(focus)]) continue;
    const std::string& action = actions[static_cast<std::size_t>(focus)];
    if (action == "PLAY") {
      store.Play(shell, game);
    } else if (action == "RESUME GAME") {
      WaitForGame(shell);
    } else if (action == "INSTALL") {
      store.Install(shell, game);
    } else if (action == "ADD TO QUEUE") {
      store.Queue(shell, game);
    } else if (action == "REMOVE FROM QUEUE") {
      RemoveQueuedInstall(game.app);
    } else if (action == "RESUME DOWNLOAD") {
      store.Resume(shell, game);
    } else if (action == "UPDATE" || action == "RESUME UPDATE" || action == "FINISH UPDATE") {
      store.Update(shell, game);
    } else if (action == "DISCARD UPDATE") {
      std::string failure;
      if (!root.empty() &&
          Confirm(store.Label(), "Discard the update of " + game.name + "?",
                  "What the update downloaded is deleted. The game stays at the build it has.", "DISCARD", "KEEP IT",
                  true, 1) &&
          !store.DiscardUpdate(root, &failure))
        StorageMessage(std::string(store.Label()) + "\n" + game.name + "\n" + Upper(failure));
      note("%s update discard ok=%d", store.Trace(), failure.empty());
    } else if (action == "PAUSE DOWNLOAD" || action == "PAUSE UPDATE") {
      if (DownloadingApp(game.app)) download->cancel = true;
    } else if (action == "EXECUTABLE") {
      if (!root.empty()) store.Executable(shell, game, root);
    } else if (action == "ADD TO PS4 HOME" || action == "REMOVE PS4 TILE") {
      store.Tile(shell, game, root);
    } else if (action == "DELETE DOWNLOAD") {
      const std::string stopped = StoreFindRoot(shell, store, game, false, nullptr);
      if (!stopped.empty()) StoreDeleteDownload(shell, store, game, stopped);
    } else if (action == "CHECK DRIVES AGAIN") {
      // the drives are read again below
    } else {
      store.Act(shell, game, action, view);
    }
    shell.drives_loaded = false;
  }
}
