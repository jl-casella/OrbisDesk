// SPDX-License-Identifier: GPL-3.0-or-later
// A store's game page and its install flows, once for every store besides Steam's own (Epic, GOG and the stores after
// them). Included by native/steam/steam_bigpicture.inc.cpp, in steam_client.cpp's anonymous namespace, before the
// stores' screens (native/epic/epic_ui.inc.cpp, native/gog/gog_ui.inc.cpp).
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
  std::uint64_t download_bytes = 0, install_bytes = 0;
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
};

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

// The download queue: every question asked now, its turn starts it without asking anything (StoreRunQueued).
void StoreQueue(Shell& shell, StorePage& store, const Game& game) {
  if (!store.Started()) return;
  if (IsInstallQueued(game.app) || DownloadingApp(game.app)) {
    StorageMessage("DOWNLOAD QUEUE\n" + game.name + " IS ALREADY DOWNLOADING OR QUEUED.");
    return;
  }
  orbisdesk::GameStorage storage;
  std::string root = StoreFindRoot(shell, store, game, false, &storage);
  const bool stopped = !root.empty();
  if (!stopped) {
    bool make_default = false;
    if (!DefaultInstallStorage(&storage) &&
        !ChooseStorage("ADD TO QUEUE\n" + game.name, "", &storage, 0, true, &make_default, store.Folder()))
      return;
    if (make_default) SaveDefaultStorageId(storage.id);
    root = store.RootOn(storage, game);
  }
  const StoreOffer offer = store.Offer(shell, game, false);
  const auto space = orbisdesk::MeasureFreeSpace(root);
  const bool short_of_space = space.ok && offer.sized && space.bytes < offer.install_bytes;
  const bool anyway = !space.ok || short_of_space;
  steam_ui_show(("ADD TO DOWNLOAD QUEUE\n" + game.name +
                 "\nDOWNLOAD SIZE: " + (offer.sized ? Size(offer.download_bytes) : std::string("NOT KNOWN YET")) +
                 "\nINSTALL SIZE: " + (offer.sized ? Size(offer.install_bytes) : std::string("NOT KNOWN YET")) +
                 "\nFREE ON SELECTED STORAGE: " + (space.ok ? Size(space.bytes) : std::string("COULD NOT BE MEASURED")) +
                 (short_of_space ? "\n" WARN_LINE "NOT ENOUGH SPACE FOR THE GAME ON THIS DRIVE." : "") +
                 "\nFOLDER: " + orbisdesk::StorageWindowsPath(root, "") +
                 (stopped ? "\nTHE STOPPED DOWNLOAD GOES ON THERE, DOWNLOADING ONLY WHAT IS MISSING." : "") +
                 "\nIT STARTS AFTER " + (DownloadRunning() ? Upper(download->name) : std::string("THE GAMES BEFORE IT")) +
                 ", WITHOUT ASKING ANYTHING." +
                 (anyway ? PAGE_FOOTER "X: QUEUE ANYWAY     O: BACK" : PAGE_FOOTER "X: ADD TO QUEUE     O: BACK"))
                    .c_str(),
                nullptr);
  if (steam_ui_wait(STEAM_UI_CROSS | STEAM_UI_CIRCLE) != STEAM_UI_CROSS) return;
  if (!QueueInstall(game.app, {storage.id, "", anyway})) {
    StorageMessage("DOWNLOAD QUEUE\nTHIS GAME IS ALREADY DOWNLOADING OR QUEUED, OR THE QUEUE IS FULL.");
    return;
  }
  note("%s queue added stopped=%d external=%d sized=%d anyway=%d", store.Trace(), stopped, storage.external,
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

// Install: the default drive when one is set and present, else the picker (the same choice as Steam's games).
void StoreInstall(Shell& shell, StorePage& store, const Game& game) {
  if (!StoreCanDownload(store, game)) return;
  orbisdesk::GameStorage storage;
  const bool preset = DefaultInstallStorage(&storage);
  bool make_default = false;
  if (!preset && !ChooseStorage("INSTALL\n" + game.name, "", &storage, 0, true, &make_default, store.Folder())) return;
  if (make_default) SaveDefaultStorageId(storage.id);
  note("%s install chosen default_used=%d external=%d", store.Trace(), preset, storage.external);
  store.StartInstall(shell, game, storage, store.RootOn(storage, game));
}

// Goes on with a stopped install, on the drive it was started on.
void StoreResume(Shell& shell, StorePage& store, const Game& game) {
  if (!StoreCanDownload(store, game)) return;
  orbisdesk::GameStorage storage;
  const std::string root = StoreFindRoot(shell, store, game, false, &storage);
  if (root.empty()) return StoreInstall(shell, store, game);
  store.StartInstall(shell, game, storage, root);
}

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

// Deletes the game's folder (or a stopped install's), after asking.
void StoreDelete(Shell& shell, const StorePage& store, const Game& game, const std::string& root, bool installed) {
  if (!Confirm(store.Label(), installed ? "Uninstall " + game.name + "?" : "Delete the download of " + game.name + "?",
               installed ? std::string("The game's files are deleted from this drive. It stays in your ") + store.Name() +
                               " library, so you can install it again."
                         : "What was downloaded so far is deleted. Installing the game later starts from the beginning.",
               installed ? "UNINSTALL" : "DELETE", "KEEP IT", true, 1))
    return;
  if (installed) {  // its shortcuts and PS4 tile go with it, as a Steam game's do
    const auto links = orbisdesk::RemoveStoreShortcuts(game.app, game.name, store.Title());
    note("%s uninstall shortcuts desktop=%s start=%s", store.Trace(), links.desktop.c_str(), links.start.c_str());
    if (HomeTileMade(game.app)) HomeTileRemove(game, false);
  }
  Splash(std::string(store.Label()) + (installed ? ": UNINSTALLING" : ": DELETING THE DOWNLOAD"));
  const auto removed = orbisdesk::RemoveGameFolder(root, note, nullptr);
  note("%s uninstall installed=%d ok=%d files=%llu failures=%llu", store.Trace(), installed, removed.ok,
       static_cast<unsigned long long>(removed.files), static_cast<unsigned long long>(removed.failures));
  if (!removed.ok)
    StorageMessage(std::string(store.Label()) + "\n" + game.name +
                   "\nSOME FILES COULD NOT BE DELETED. TRY AGAIN, OR CHECK THE DRIVE.");
  RefreshGame(shell, game);
}

// ---- the page ----

bp::GameView StoreGameView(Shell& shell, StorePage& store, const Game& game, bool asking_again,
                           std::vector<std::string>* actions) {
  bp::GameView view;
  view.frame = FrameFor(shell, bp::kLibrary);
  view.cover = CoverFor(shell, game);
  view.status_chip = store.Label();
  const auto& info = shell.info[game.app];
  actions->clear();
  auto add = [&](const std::string& label, bool disabled = false) {
    view.buttons.push_back(label);
    view.disabled.push_back(disabled);
    actions->push_back(label);
  };
  const StoreOffer offer = store.Offer(shell, game, asking_again);
  const std::string checking =
      store.Asking(game) ? std::string("Asking ") + store.Name() + "\xe2\x80\xa6" : std::string(store.Name()) + " did not answer";
  if (DownloadingApp(game.app)) {
    view.state = bp::kDownloading;
    download->Sample();
    const int permille = download->Permille();
    const bool update = StoreUpdating();
    view.progress = permille;
    view.status = download->cancel.load() ? "STOPPING..." : (update ? "UPDATING \xc2\xb7 " : "DOWNLOADING \xc2\xb7 ") + Percent(permille);
    add(update ? "STOP UPDATE" : "STOP DOWNLOAD", download->cancel.load());
    if (update) {
      view.facts = {{"UPDATE TO", offer.sized ? offer.update_to : checking},
                    {"LOCATION", orbisdesk::StorageWindowsPath(download->root, "")}};
      view.note = "Only the files that changed are downloaded, beside the game; it stays playable until they go in "
                  "place. Stopping keeps what was downloaded.";
      return view;
    }
    view.facts = {{"DOWNLOAD SIZE", offer.sized ? Size(offer.download_bytes) : checking},
                  {"INSTALL SIZE", offer.sized ? Size(offer.install_bytes) : checking},
                  {"INSTALL TO", orbisdesk::StorageWindowsPath(download->root, "")}};
    view.note = "The download goes on while you use the rest of OrbisDesk. Follow it under Downloads; stopping keeps "
                "what was downloaded.";
    return view;
  }
  if (info.installed) {
    orbisdesk::GameStorage storage;
    const std::string root = StoreFindRoot(shell, store, game, true, &storage);
    const StoreRecord record = root.empty() ? StoreRecord{} : store.Record(shell, game, root, offer);
    view.state = bp::kInstalled;
    view.status = "INSTALLED ON " + Upper(info.drive_name.empty() ? "this console" : info.drive_name);
    view.cross_hint = true;
    // an update runs in the one download slot: while another game downloads its buttons wait
    const bool other_download = DownloadRunning();
    switch (record.update) {
      case StoreUpdate::kApplying:
        view.status += "  \xc2\xb7  UPDATE HALF IN PLACE";
        add("FINISH UPDATE", other_download);
        add("PLAY", true);
        break;
      case StoreUpdate::kReady:
        view.status += "  \xc2\xb7  UPDATE READY";
        add("PLAY", !record.readable);
        add("FINISH UPDATE", other_download);
        add("DISCARD UPDATE");
        break;
      case StoreUpdate::kStaging:
        view.status += "  \xc2\xb7  UPDATE STOPPED";
        add("PLAY", !record.readable);
        add("GO ON UPDATING", other_download);
        add("DISCARD UPDATE");
        break;
      case StoreUpdate::kAvailable:
        view.status += "  \xc2\xb7  UPDATE AVAILABLE";
        add("PLAY", !record.readable);
        add("UPDATE", other_download);
        break;
      case StoreUpdate::kNone:
        add("PLAY", !record.readable);
        break;
    }
    if (record.readable && record.update != StoreUpdate::kApplying) add("EXECUTABLE");
    // as a Steam game's page (2026-12-17): its PS4 tile here, UNINSTALL under OPTIONS, Circle goes back
    if (HomeTilesAvailable()) {
      const bool tile = HomeTileMade(game.app);
      add(tile ? "REMOVE PS4 TILE" : "ADD TO PS4 HOME", !tile && !record.readable);
    }
    view.chip = info.drive_name.empty() ? "" : Upper(info.drive_name);
    view.facts.push_back({"SIZE", Size(record.bytes ? record.bytes : info.bytes)});
    view.facts.push_back({"LOCATION", orbisdesk::StorageWindowsPath(root, "")});
    if (!record.readable) {
      view.note = "The game's install record can't be read, so it can't be started. Uninstall it and install it again.";
      view.note_warn = true;
      return view;
    }
    view.facts.insert(view.facts.end(), record.facts.begin(), record.facts.end());
    switch (record.update) {
      case StoreUpdate::kApplying:
        view.note = "An update was stopped while its files were going in place. Finish update completes it from what "
                    "was downloaded, without the network; the game can't be played until then.";
        view.note_warn = true;
        break;
      case StoreUpdate::kReady:
        view.note = "The update is downloaded. Finish update puts its files in place, without downloading again; "
                    "discard update deletes it. The game stays as it is meanwhile.";
        break;
      case StoreUpdate::kStaging:
        view.note = "An update was stopped. Go on updating downloads only what is still missing; discard update deletes "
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
  // another game downloads: this one can join the queue (its questions asked now) instead
  const bool other_download = DownloadRunning();
  if (IsInstallQueued(game.app)) {
    view.status = "QUEUED \xc2\xb7 STARTS AFTER THE ACTIVE DOWNLOAD";
    add("REMOVE FROM QUEUE");
  } else if (info.paused) {
    view.status = "STOPPED  \xc2\xb7  GO ON DOWNLOADS ONLY WHAT IS MISSING";
    add("GO ON", other_download);
    if (other_download) add("ADD TO QUEUE");
    add("DELETE DOWNLOAD");
  } else {
    view.status = offer.sized    ? "NOT INSTALLED  \xc2\xb7  NEEDS " + Size(offer.install_bytes)
                  : offer.blocked ? "CAN'T BE INSTALLED HERE"
                                  : "NOT INSTALLED";
    add("INSTALL", offer.blocked || other_download);
    if (other_download && !offer.blocked) add("ADD TO QUEUE");
  }
  orbisdesk::GameStorage target;
  std::string to = "Asks every time  \xc2\xb7  SETTINGS CHANGES IT";
  bool short_of_space = false;
  if (DefaultInstallStorage(&target)) {
    to = DriveShort(target);
    if (target.free.ok) {
      to += "  \xc2\xb7  " + Size(target.free.bytes) + " free";
      short_of_space = offer.sized && target.free.bytes < offer.install_bytes;
    }
  }
  if (offer.blocked) {
    view.facts = {{Upper(store.Name()), offer.why}};
    view.note = offer.why;
    view.note_warn = true;
    return view;
  }
  view.facts = {{"DOWNLOAD SIZE", offer.sized ? Size(offer.download_bytes) : offer.ok ? offer.unsized_download : checking},
                {"INSTALL SIZE", offer.sized ? Size(offer.install_bytes) : offer.ok ? offer.unsized_install : checking},
                {"INSTALL TO", to},
                {"LANGUAGE", LanguageName(SteamLanguage()) + "  \xc2\xb7  SETTINGS CHANGES IT"}};
  view.facts.insert(view.facts.end(), offer.facts.begin(), offer.facts.end());
  if (short_of_space) {
    view.note = "Not enough space on " + DriveShort(target) + ": the game takes " + Size(offer.install_bytes) +
                ". Free some space, or choose another drive under Settings.";
    view.note_warn = true;
  } else if (offer.signed_out) {
    view.note = std::string("Sign in under Accounts \xe2\x80\xba ") + store.Title() + " to install this game.";
    view.note_warn = true;
  } else {
    view.note = std::string("Install downloads the game's Windows version from ") + store.Name() + " into its own " +
                store.GamesFolder() + " folder on the drive" +
                std::string(offer.dlc ? ", with the DLC you own (counted in the sizes)" : "") +
                ". You can keep using OrbisDesk while it downloads.";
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
  for (;;) {
    RefreshGame(shell, game);
    std::vector<std::string> actions;
    bp::GameView view = StoreGameView(shell, store, game, ask_again, &actions);
    ask_again = false;
    if (actions != shown || focus >= static_cast<int>(actions.size())) focus = 0;
    shown = actions;
    view.focus = focus;
    view.hints = {{bp::kCross, "", actions.empty() ? "" : actions[static_cast<std::size_t>(focus)]},
                  {bp::kNoButton, bp::kLeftRight, "ACTIONS"}};
    if (view.state == bp::kInstalled) view.hints.push_back({bp::kNoButton, "OPTIONS", "UNINSTALL"});
    view.hints.push_back({bp::kCircle, "", "BACK"});
    Present([&](bp::Painter& p) { bp::DrawGame(p, view); });
    const int count = static_cast<int>(actions.size());
    const unsigned keys = STEAM_UI_CROSS | STEAM_UI_CIRCLE | STEAM_UI_LEFT | STEAM_UI_RIGHT | STEAM_UI_OPTIONS;
    // drawn again every second while it downloads (its progress bar) or the store is asked (an answer pokes it sooner)
    const bool moving = view.state == bp::kDownloading || store.Asking(game);
    const unsigned button = moving ? steam_ui_wait_for(keys, 1000) : steam_ui_wait(keys);
    if (button == STEAM_UI_CIRCLE) return;
    if (button == STEAM_UI_OPTIONS) {  // UNINSTALL, as on a Steam game's page
      if (view.state != bp::kInstalled) continue;
      const std::string root = StoreFindRoot(shell, store, game, true, nullptr);
      if (!root.empty()) StoreDelete(shell, store, game, root, true);
      continue;
    }
    if (!count) continue;
    if (button == STEAM_UI_LEFT) focus = (focus + count - 1) % count;
    else if (button == STEAM_UI_RIGHT) focus = (focus + 1) % count;
    else if (button == STEAM_UI_CROSS) {
      if (view.disabled[static_cast<std::size_t>(focus)]) continue;
      const std::string& action = actions[static_cast<std::size_t>(focus)];
      if (action == "PLAY") {
        store.Play(shell, game);
      } else if (action == "INSTALL") {
        StoreInstall(shell, store, game);
        if (DownloadingApp(game.app)) return;  // under Downloads now
      } else if (action == "ADD TO QUEUE") {
        StoreQueue(shell, store, game);
      } else if (action == "REMOVE FROM QUEUE") {
        RemoveQueuedInstall(game.app);
      } else if (action == "GO ON") {
        StoreResume(shell, store, game);
        if (DownloadingApp(game.app)) return;
      } else if (action == "UPDATE" || action == "GO ON UPDATING" || action == "FINISH UPDATE") {
        StoreStartUpdate(shell, store, game);
        if (DownloadingApp(game.app)) return;  // under Downloads now
      } else if (action == "DISCARD UPDATE") {
        const std::string root = StoreFindRoot(shell, store, game, true, nullptr);
        std::string failure;
        if (!root.empty() &&
            Confirm(store.Label(), "Discard the update of " + game.name + "?",
                    "What the update downloaded is deleted. The game stays at the build it has.", "DISCARD", "KEEP IT",
                    true, 1) &&
            !store.DiscardUpdate(root, &failure))
          StorageMessage(std::string(store.Label()) + "\n" + game.name + "\n" + Upper(failure));
        note("%s update discard ok=%d", store.Trace(), failure.empty());
      } else if (action == "STOP DOWNLOAD" || action == "STOP UPDATE") {
        if (DownloadingApp(game.app)) download->cancel = true;
        return;
      } else if (action == "EXECUTABLE") {
        const std::string root = StoreFindRoot(shell, store, game, true, nullptr);
        if (!root.empty()) store.Executable(shell, game, root);
      } else if (action == "ADD TO PS4 HOME" || action == "REMOVE PS4 TILE") {
        StoreTile(shell, game);
      } else if (action == "DELETE DOWNLOAD") {
        const std::string root = StoreFindRoot(shell, store, game, false, nullptr);
        if (!root.empty()) StoreDelete(shell, store, game, root, false);
      }
    }
  }
}
