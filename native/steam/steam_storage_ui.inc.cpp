// SPDX-License-Identifier: GPL-3.0-or-later
// Included inside steam_client.cpp's namespace; uses its page, game and size helpers. The install location
// picker and the move between drives, drawn as Big Picture's modals (steam_bp.h, docs/STEAM_BIG_PICTURE.md).

// Big Picture's covers while it is open: the covers a frame was given are freed only once it is drawn
orbisdesk::Covers* frame_covers = nullptr;

// A Big Picture frame: the caller draws with a bp::Painter, the frame is published (steam_ui.h)
template <typename F>
void Present(F draw) {
  sd_canvas canvas;
  steam_ui_begin(&canvas);
  bp::Painter painter(&canvas);
  draw(painter);
  steam_ui_end(painter.summary().c_str());
  if (frame_covers) frame_covers->EndFrame();
}

// the game page the pickers draw behind them (set by Big Picture's game page)
bp::GameView picker_backdrop;
bool has_picker_backdrop = false;
// the default install drive's id, for its chip (Big Picture sets it; empty: none)
std::string (*picker_default_id)() = nullptr;

// A drive as the screens name it: "Internal storage" / "USB 1", its letter, and "Z: Internal" / "E: USB 1"
std::string DriveLetter(const orbisdesk::GameStorage& s) { return s.external ? s.name.substr(0, 2) : "Z:"; }
std::string DriveName(const orbisdesk::GameStorage& s) {
  return s.external ? (s.name.size() > 3 ? s.name.substr(3) : s.name) : "Internal storage";  // "E: USB 1"
}
std::string DriveShort(const orbisdesk::GameStorage& s) { return s.external ? s.name : "Z: Internal"; }

bp::Drive DriveView(const orbisdesk::GameStorage& v, std::uint64_t needed, const char* after, bool current,
                    const std::string& default_id) {
  bp::Drive d;
  d.letter = DriveLetter(v);
  d.name = DriveName(v);
  d.path = orbisdesk::StorageWindowsPath(v.library, "");
  if (d.path.empty()) d.path = v.library;
  d.side_big = v.free.ok ? Size(v.free.bytes) + " free" : "FREE SPACE UNKNOWN";
  if (v.free.ok && needed && v.free.bytes >= needed) d.side_small = Size(v.free.bytes - needed) + " " + after;
  else if (v.free.ok && needed) d.side_small = "CROSS GOES AHEAD ANYWAY", d.side_warn = true;
  else if (v.free.total_bytes) d.side_small = "OF " + Size(v.free.total_bytes) + " TOTAL";
  if (v.free.ok && v.free.total_bytes)
    d.used_permille = static_cast<int>((v.free.total_bytes - std::min(v.free.bytes, v.free.total_bytes)) * 1000 / v.free.total_bytes);
  if (current) d.chip = "CURRENT LOCATION", d.disabled = true;
  else if (v.free.ok && needed && v.free.bytes < needed) d.chip = "NOT ENOUGH SPACE", d.chip_warn = true;
  else if (!default_id.empty() && v.id == default_id) d.chip = "DEFAULT";
  return d;
}

// Another store's games folder for the picker (GOG's): its name on a USB drive and the folder shown for each drive.
struct StoreFolder {
  const char* name;
  std::function<std::string(const orbisdesk::GameStorage&)> root;
};

// The drives, up and down, X picks one (prepared: a USB drive gets its "Steam Games" folder). `heading`: the
// label and the game's name; `exclude`: the library the game is on now (a move); `needed`: the bytes the game
// takes. With `install` the user can make the drive the default (*make_default). `store`: the folders of another
// store's games, shown instead of Steam's.
bool ChooseStorage(const std::string& heading,const std::string& exclude,orbisdesk::GameStorage* chosen,
                   std::uint64_t needed=0,bool install=false,bool* make_default=nullptr,const StoreFolder* store=nullptr) {
  trace_note("PWSTEAM storage menu phase=enumerate_begin");
  auto volumes=orbisdesk::GameStorages();std::size_t selected=0;bool make=false;
  trace_note("PWSTEAM storage menu phase=enumerate_done drives=%zu",volumes.size());
  const auto newline=heading.find('\n');
  const std::string label=heading.substr(0,newline),title=newline==std::string::npos?"":heading.substr(newline+1);
  const std::string default_id=picker_default_id?picker_default_id():"";
  for(;;){
    Present([&](bp::Painter& p){
      bp::PickerView view;
      view.has_backdrop=has_picker_backdrop;view.backdrop=picker_backdrop;
      view.label=label;view.title=title;
      view.subtitle=(needed?"NEEDS "+Size(needed)+" \xc2\xb7 ":std::string())+(install?"CHOOSE WHERE THE GAME LIVES":"CHOOSE THE NEW DRIVE");
      for(const auto& v:volumes){
        view.drives.push_back(DriveView(v,needed,install?"AFTER INSTALL":"AFTER MOVE",!exclude.empty()&&v.library==exclude,default_id));
        if(store)view.drives.back().path=orbisdesk::StorageWindowsPath(store->root(v),"");
      }
      view.selected=static_cast<int>(selected);
      view.show_default=install;view.make_default=make;
      view.note=store?std::string("A USB drive gets a \"")+store->name+"\" folder the first time a game is installed there."
                 :"A USB drive gets a \"Steam Games\" folder the first time it is chosen. Shortcuts point to the drive letter shown here.";
      view.hints={{bp::kNoButton,bp::kUpDown,"CHOOSE"},{bp::kCross,"",install?"INSTALL HERE":"NEXT"}};
      if(install)view.hints.push_back({bp::kSquare,"","DEFAULT ON / OFF"});
      view.hints.push_back({bp::kTriangle,"","REFRESH DRIVES"});view.hints.push_back({bp::kCircle,"","BACK"});
      bp::DrawPicker(p,view);
    });
    unsigned key=steam_ui_wait(STEAM_UI_UP|STEAM_UI_DOWN|STEAM_UI_CROSS|STEAM_UI_CIRCLE|STEAM_UI_TRIANGLE|(install?STEAM_UI_SQUARE:0u));
    if(key==STEAM_UI_CIRCLE)return false;
    if(key==STEAM_UI_UP&&selected)--selected;
    if(key==STEAM_UI_DOWN&&selected+1<volumes.size())++selected;
    if(key==STEAM_UI_SQUARE)make=!make;
    if(key==STEAM_UI_TRIANGLE){volumes=orbisdesk::GameStorages();if(selected>=volumes.size())selected=0;}
    if(key==STEAM_UI_CROSS&&!volumes.empty()){
      if(!exclude.empty()&&volumes[selected].library==exclude)continue;
      trace_note("PWSTEAM storage menu phase=select index=%zu external=%d default=%d",selected,volumes[selected].external,make);
      *chosen=volumes[selected];std::string error;trace_note("PWSTEAM storage menu phase=prepare_begin");
      const bool prepared=orbisdesk::PrepareGameStorage(chosen,&error);trace_note("PWSTEAM storage menu phase=prepare_done ok=%d",prepared);
      if(prepared){if(make_default)*make_default=make;return true;}
      steam_ui_show(("STORAGE\n"+error+PAGE_FOOTER "O: BACK").c_str(),nullptr);steam_ui_wait(STEAM_UI_CIRCLE);volumes=orbisdesk::GameStorages();selected=0;
    }
  }
}
extern "C" int pw_hw_steam_exe_running(const char*) __attribute__((weak));
bool GameRunning(const orbisdesk::InstalledRecord& record) {
#ifndef STEAM_HOST
  if(!pw_hw_steam_exe_running)return true;
#endif
  if(!pw_hw_steam_exe_running)return false;
  for(const auto& launch:record.launches){auto slash=launch.executable.find_last_of("/\\");auto name=launch.executable.substr(slash==std::string::npos?0:slash+1);if(pw_hw_steam_exe_running(name.c_str()))return true;}
  return false;
}
void StorageMessage(const std::string& text){steam_ui_show((text+PAGE_FOOTER "O: BACK").c_str(),nullptr);steam_ui_wait(STEAM_UI_CIRCLE);}

// the source and destination as the move's modal shows them
bp::Drive MoveEnd(const std::string& root,const char* chip){
  bp::Drive d;orbisdesk::GameStorage s;
  if(orbisdesk::StorageForGame(root,&s))d.letter=DriveLetter(s),d.name=DriveName(s);
  else{auto w=orbisdesk::StorageWindowsPath(root,"");d.letter=w.size()>=2?w.substr(0,2):"?";d.name="Drive";}
  d.path=orbisdesk::StorageWindowsPath(root,"");d.chip=chip;return d;
}

// Moves an installed game to another drive. True when it moved and the user asked to play it.
bool MoveGame(const Game& game) {
  trace_note("PWSTEAM storage menu phase=move_requested");
  std::string source=GameRoot(game.app),error;orbisdesk::GameStorage target;orbisdesk::MoveProgress progress;
  const bool pending=orbisdesk::PendingGameMove(game.app);
  orbisdesk::InstalledRecord running_record;
  if(orbisdesk::ReadInstallRecord(source,&running_record)&&GameRunning(running_record)){StorageMessage("MOVE GAME\nCLOSE THIS GAME BEFORE MOVING ITS FILES.");return false;}
  if(pending){
    if(orbisdesk::FinishGameMove(game.app,&progress,&error,note)){StorageMessage("MOVE COMPLETE\n"+game.name);return false;}
    if(!orbisdesk::PendingMoveRoute(game.app,&source,&target)){StorageMessage("MOVE PENDING\nRECONNECT THE ORIGINAL AND DESTINATION DRIVES.\n"+error);return false;}
  }
  orbisdesk::InstalledRecord record;
  if(!orbisdesk::ReadInstallRecord(source,&record)||record.app!=game.app||record.format<2){StorageMessage("MOVE GAME\nVERIFY THE GAME WITH X FIRST, THEN RETRY THE MOVE.");return false;}
  if(GameRunning(record)){StorageMessage("MOVE GAME\nCLOSE THIS GAME BEFORE MOVING ITS FILES.");return false;}
  trace_note("PWSTEAM storage menu phase=source_ready pending=%d",pending);
  if(!pending&&!ChooseStorage("MOVE GAME\n"+game.name,source.substr(0,source.rfind('/')),&target,record.bytes,false))return false;
  trace_note("PWSTEAM storage menu phase=target_ready");
  trace_note("PWSTEAM storage menu phase=measure_begin");
  target.free=orbisdesk::MeasureFreeSpace(target.external?target.mount:target.library);
  trace_note("PWSTEAM storage menu phase=measure_done ok=%d",target.free.ok);
  const std::string destination=orbisdesk::StorageGameRoot(target,game.app);
  bp::MoveView move;
  move.has_backdrop=has_picker_backdrop;move.backdrop=picker_backdrop;move.title=game.name;
  move.from=MoveEnd(source,"FROM");
  move.to.letter=DriveLetter(target);move.to.name=DriveName(target);move.to.chip="TO";
  move.to.path=orbisdesk::StorageWindowsPath(destination,"");
  move.facts={{"GAME SIZE",Size(record.bytes)},
              {"FREE ON "+move.to.letter+" AFTER THE MOVE",target.free.ok?(target.free.bytes>=record.bytes?Size(target.free.bytes-record.bytes):"NOT ENOUGH SPACE"):"UNKNOWN"}};
  move.note="Files are copied, then checked, before the original is removed. The Desktop and Start shortcuts are updated to the new place. Close the game first.";
  move.buttons={target.free.ok?"MOVE GAME":"MOVE ANYWAY","CANCEL"};
  move.hints={{bp::kCross,"","MOVE"},{bp::kNoButton,bp::kLeftRight,"CHOOSE"},{bp::kCircle,"","BACK"}};
  trace_note("PWSTEAM storage menu phase=confirm_begin");
  for(;;){
    Present([&](bp::Painter& p){bp::DrawMove(p,move);});
    if(move.focus==0)trace_note("PWSTEAM storage menu phase=confirm_shown");
    const unsigned key=steam_ui_wait(STEAM_UI_CROSS|STEAM_UI_CIRCLE|STEAM_UI_LEFT|STEAM_UI_RIGHT);
    if(key==STEAM_UI_LEFT||key==STEAM_UI_RIGHT){move.focus=1-move.focus;continue;}
    if(key==STEAM_UI_CIRCLE||move.focus==1)return false;
    break;
  }
  trace_note("PWSTEAM storage menu phase=confirmed");
  std::atomic<bool> cancel{false},done{false};orbisdesk::MoveResult result;
  std::thread runner([&]{result=orbisdesk::MoveInstalledGame(game.app,source,target,cancel,!target.free.ok,&progress,[&](const std::string& dest){
    if(GameRunning(record))return false;
    orbisdesk::InstallResult installed;installed.ok=true;installed.launches=record.launches;installed.checks=record.checks;
    auto links=orbisdesk::WriteGameShortcuts(game.app,game.name,installed,dest,record.language,source,ShortcutThroughLauncher(game.app, dest));return links.prefix&&!links.failed;
  },note);done=true;});
  steam_ui_take();const auto began=std::chrono::steady_clock::now();
  move.step=1;move.route=Upper(move.from.letter+" "+move.from.name)+"  \xc2\xbb  "+Upper(move.to.letter+" "+move.to.name);
  while(!done.load()){
    int phase=progress.phase.load();if((steam_ui_take()&STEAM_UI_CIRCLE)&&phase<3)cancel=true;
    auto total=progress.total.load(),copied=progress.copied.load(),verified=progress.verified.load();
    auto count=phase==2?verified:copied;auto permille=total?static_cast<int>(std::min(count,total)*1000/total):0;
    move.stage=phase;move.permille=phase>=3?1000:permille;move.percent=std::to_string(move.permille/10)+"%";
    move.detail=Size(count)+" OF "+Size(total);
    auto seconds=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now()-began).count();
    if(phase==1&&seconds>0)move.detail+="  \xc2\xb7  "+Size(copied/static_cast<std::uint64_t>(seconds))+"/S AVERAGE";
    if(phase==1||phase==2)move.detail+="  \xc2\xb7  "+Size(total>count?total-count:0)+" LEFT";
    if(phase==2)move.detail+="  \xc2\xb7  FILES "+std::to_string(progress.files_done.load())+" OF "+std::to_string(progress.files.load());
    if(phase>=3)move.detail=phase==3?"UPDATING THE GAME LOCATION...":"REMOVING THE OLD COPY...";
    move.note=cancel.load()?"Stopping. The original files are kept.":"Circle stops the move. The original stays where it was, and the game page offers to resume.";
    move.hints=phase<3?std::vector<bp::Hint>{{bp::kCircle,"","STOP MOVE"}}:std::vector<bp::Hint>{};
    Present([&](bp::Painter& p){bp::DrawMove(p,move);});std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }
  runner.join();
  move.step=2;move.ok=result.ok;move.focus=0;
  if(result.ok){
    RefreshLaunchPlan(game.app);  // a SteamStub game's plan names the program in its new folder
    move.headline=result.cleanup_pending?"Game moved - cleanup pending":"Game moved";
    move.headline_sub="NOW ON "+Upper(move.to.letter+" "+move.to.name)+" \xc2\xb7 "+Size(record.bytes)+" CHECKED";
    move.facts={{"LOCATION",orbisdesk::StorageWindowsPath(result.destination,"")},{"SHORTCUTS","Desktop and Start updated"},
                {"OLD COPY",result.cleanup_pending?"Still on "+move.from.letter+": the game page finishes the cleanup":"Removed from "+move.from.letter+" "+move.from.name}};
    move.buttons={"BACK TO GAME"};
#ifdef STEAM_UI_HOSTED
    move.buttons={"PLAY","BACK TO GAME"};
#endif
  }else{
    move.headline="Move not finished";move.headline_sub=Upper(result.failure);
    move.facts={{"LOCATION",orbisdesk::StorageWindowsPath(source,"")}};
    move.buttons={"BACK TO GAME"};
  }
  move.note=result.ok?"":"The original files were kept. Move on the game page resumes it.";
  move.hints={{bp::kCross,"",move.buttons[0]},{bp::kCircle,"","BACK TO GAME"}};
  for(;;){
    Present([&](bp::Painter& p){bp::DrawMove(p,move);});
    const unsigned key=steam_ui_wait(STEAM_UI_CROSS|STEAM_UI_CIRCLE|STEAM_UI_LEFT|STEAM_UI_RIGHT);
    if(key==STEAM_UI_LEFT||key==STEAM_UI_RIGHT){const int n=static_cast<int>(move.buttons.size());move.focus=(move.focus+1)%n;
      move.hints[0].label=move.buttons[static_cast<std::size_t>(move.focus)];continue;}
    return key==STEAM_UI_CROSS&&move.buttons[static_cast<std::size_t>(move.focus)]=="PLAY";
  }
}

// ---- will it run on a PS4? (steam_fit.h) ----
// A game's requirements, asked once a session on a thread of its own: Steam's store and Deck report for a Steam game,
// GOG's catalog for a GOG game, and for an Epic game the Steam page of the same name (Epic gives no requirements).

std::uint32_t StoreAppByName(const std::string& ca, const std::string& name, const std::string& program, bool named);

struct GameFits {
  std::mutex mutex;
  std::map<std::uint32_t, orbisdesk::GameFit> judged;  // by the library's app id
  std::set<std::uint32_t> asked;
  std::vector<std::pair<std::uint32_t, std::function<orbisdesk::GameFit()>>> waiting;
  std::condition_variable done;
  bool worker = false;
};
GameFits* game_fits = new GameFits;  // never freed: its thread may outlive Big Picture

std::string FitFetch(steam::HttpClient& http, const std::string& url) {
  steam::HttpRequest request;
  request.url = url;
  request.timeout_ms = 12'000;
  request.max_response_bytes = 2 << 20;
  const std::atomic<bool> cancel{false};
  auto response = http.Perform(request, cancel);
  if (!response.ok() || response.status_code != 200) return "";
  return std::string(response.body.begin(), response.body.end());
}

orbisdesk::GameFit SteamFit(steam::HttpClient& http, std::uint32_t app) {
  const auto minimum = orbisdesk::ParseSteamRequirements(FitFetch(http, orbisdesk::SteamRequirementsUrl(app)), app);
  const bool anticheat = orbisdesk::ParseDeckAntiCheat(FitFetch(http, orbisdesk::SteamDeckReportUrl(app)));
  return orbisdesk::JudgeFit(minimum, anticheat, app);
}

// The game's verdict; nothing while it is asked (started now when it wasn't), or for a local game
std::optional<orbisdesk::GameFit> GameFitFor(const std::string& ca, const Game& game) {
  if (game.non_steam) return std::nullopt;
  std::lock_guard<std::mutex> lock(game_fits->mutex);
  const auto found = game_fits->judged.find(game.app);
  if (found != game_fits->judged.end()) return found->second;
  if (!game_fits->asked.insert(game.app).second) return std::nullopt;
  std::function<orbisdesk::GameFit()> ask;
  if (game.gog) {
    const std::uint64_t product = game.gog_id;
    ask = [ca, product] {
      steam::HttpClient http(ca);
      return orbisdesk::JudgeFit(orbisdesk::ParseGogRequirements(FitFetch(http, orbisdesk::GogRequirementsUrl(product))),
                                 false, 0);
    };
  } else if (game.epic) {
    const std::string name = game.name;
    ask = [ca, name] {
      const std::uint32_t app = StoreAppByName(ca, name, "", true);
      if (!app) return orbisdesk::GameFit{};
      steam::HttpClient http(ca);
      return SteamFit(http, app);
    };
  } else {
    const std::uint32_t app = game.app;
    ask = [ca, app] {
      steam::HttpClient http(ca);
      return SteamFit(http, app);
    };
  }
  game_fits->waiting.push_back({game.app, std::move(ask)});
  if (game_fits->worker) return std::nullopt;
  game_fits->worker = true;
  std::thread([] {
    for (;;) {
      std::pair<std::uint32_t, std::function<orbisdesk::GameFit()>> next;
      {
        std::lock_guard<std::mutex> take(game_fits->mutex);
        if (game_fits->waiting.empty()) {
          game_fits->worker = false;
          return;
        }
        next = std::move(game_fits->waiting.front());
        game_fits->waiting.erase(game_fits->waiting.begin());
      }
      const orbisdesk::GameFit fit = next.second();
      note("PWSTEAM fit app=%u judged=%d warn=%d reasons=%zu", next.first, fit.judged, fit.warn, fit.reasons.size());
      {
        std::lock_guard<std::mutex> done(game_fits->mutex);
        game_fits->judged[next.first] = fit;
      }
      game_fits->done.notify_all();
      steam_ui_poke();
    }
  }).detach();
  return std::nullopt;
}

// The verdict for the page before an install: waits up to `ms` for an answer still on its way (nothing after that)
std::optional<orbisdesk::GameFit> GameFitWait(const std::string& ca, const Game& game, int ms) {
  if (auto fit = GameFitFor(ca, game)) return fit;
  if (game.non_steam) return std::nullopt;
  std::unique_lock<std::mutex> lock(game_fits->mutex);
  game_fits->done.wait_for(lock, std::chrono::milliseconds(ms),
                           [&] { return game_fits->judged.count(game.app) != 0; });
  const auto found = game_fits->judged.find(game.app);
  if (found == game_fits->judged.end()) return std::nullopt;
  return found->second;
}

// The summary's warning lines and whether INSTALL becomes INSTALL ANYWAY
std::vector<std::string> FitLines(const std::optional<orbisdesk::GameFit>& fit) {
  std::vector<std::string> lines;
  if (!fit || !fit->warn) return lines;
  lines.push_back(WARN_LINE "PROBABLY WON'T RUN ON A PS4:");
  for (const auto& reason : fit->reasons) lines.push_back(WARN_LINE "- IT " + Upper(reason) + ".");
  lines.push_back("YOU CAN INSTALL IT ANYWAY: SOME GAMES RUN BELOW THEIR STORE'S MINIMUM.");
  return lines;
}

// ---- the install's pages, the same for every store (Steam's InstallGame, steam_store_page.inc.cpp) ----

// Where a new install goes: the default drive when one is set and present, else the picker (with "make it the
// default"). `bytes`: the install's size for the picker's "free after" (0: not known yet).
// `trace`: the store's log prefix ("PWSTEAM"), `folder`: its games' folder in the picker (nullptr: Steam's).
bool StoreChooseDrive(const char* trace, const StoreFolder* folder, const std::string& heading, const Game& game,
                      std::uint64_t bytes, orbisdesk::GameStorage* storage) {
  const bool preset = DefaultInstallStorage(storage);
  trace_note("%s storage install default_used=%d", trace, preset);
  if (preset) return true;
  bool make_default = false;
  if (!ChooseStorage(heading + "\n" + game.name, "", storage, bytes, true, &make_default, folder)) return false;
  if (make_default) SaveDefaultStorageId(storage->id);
  return true;
}

// What the page before an install says
struct StoreSummary {
  bool queue = false;                // ADD TO DOWNLOAD QUEUE, else INSTALL
  std::string download, install;     // the sizes, as the page says them
  std::uint64_t install_bytes = 0;   // when known: checked against the drive's free space
  std::string root;                  // the game's folder
  std::vector<std::string> lines;    // the store's own: the language, already installed, what resumes...
  std::vector<std::string> wont_run;  // FitLines: the game probably won't run on a PS4 (INSTALL ANYWAY)
};

// The page before every install and every game added to the queue: the sizes, the drive's free space, the folder and
// the store's lines. True on Cross. *space: the free space measured; INSTALL ANYWAY when it couldn't be, or is short.
bool StoreConfirmInstall(const char* trace, const Game& game, const StoreSummary& summary, orbisdesk::FreeSpace* space) {
  *space = orbisdesk::MeasureFreeSpace(summary.root);
  note("%s plan space ok=%d free=%llu", trace, space->ok, static_cast<unsigned long long>(space->bytes));
  const bool short_of_space = space->ok && summary.install_bytes && space->bytes < summary.install_bytes;
  std::string page = (summary.queue ? "ADD TO DOWNLOAD QUEUE\n" : "INSTALL\n") + game.name +
                     "\nDOWNLOAD SIZE: " + summary.download + "\nINSTALL SIZE: " + summary.install +
                     "\nFREE ON THIS DRIVE: " + (space->ok ? Size(space->bytes) : std::string("COULD NOT BE MEASURED")) +
                     "\n";
  if (short_of_space) page += WARN_LINE "NOT ENOUGH SPACE FOR THE GAME ON THIS DRIVE.\n";
  if (!space->ok)
    page += WARN_LINE "CHECK THE FREE SPACE UNDER STORAGE. IF THE DRIVE FILLS UP THE INSTALL STOPS WITH A MESSAGE "
            "AND WHAT WAS DOWNLOADED STAYS.\n";
  page += "FOLDER: " + orbisdesk::StorageWindowsPath(summary.root, "") + "\n";
  for (const auto& line : summary.lines) page += line + "\n";
  for (const auto& line : summary.wont_run) page += line + "\n";
  const bool anyway = !space->ok || short_of_space || !summary.wont_run.empty();
  page += summary.queue ? (anyway ? PAGE_FOOTER "X: QUEUE ANYWAY     O: BACK" : PAGE_FOOTER "X: ADD TO QUEUE     O: BACK")
                        : (anyway ? PAGE_FOOTER "X: INSTALL ANYWAY     O: BACK" : PAGE_FOOTER "X: INSTALL     O: BACK");
  steam_ui_show(page.c_str(), nullptr);
  return steam_ui_wait(STEAM_UI_CROSS | STEAM_UI_CIRCLE) == STEAM_UI_CROSS;
}

