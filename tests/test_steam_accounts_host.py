#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Big Picture without a Steam session (docs/STEAM_BIG_PICTURE.md): the client's actual welcome, Steam sign-in and
sign-out and install-queue code, cut from native/steam/steam_bigpicture.inc.cpp and run against stand-ins for the
stores, the pad and the drives. No Steam, no console."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ui = (ROOT / 'native/steam/steam_bigpicture.inc.cpp').read_text()


def section(begin, end):
    start = ui.index(begin)
    return ui[start:ui.index(end, start)]


code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>
enum { STEAM_UI_CROSS = 1, STEAM_UI_CIRCLE = 2, STEAM_UI_UP = 4, STEAM_UI_DOWN = 8, STEAM_UI_LEFT = 16, STEAM_UI_RIGHT = 32 };
#define LIBRARY_CACHE "cache"
std::set<std::string> files;
std::deque<unsigned> pad;          // the buttons to come; running out ends a test that should have ended by itself
std::uint64_t now_ms;
unsigned steam_ui_wait_for(unsigned mask, int ms) {
  now_ms += ms;
  if (pad.empty()) return 0;
  const unsigned b = pad.front();
  pad.pop_front();
  return b & mask;
}
void note(const char*, ...) {}
std::uint64_t NowMs() { return now_ms; }
bool WriteText(const std::string& path, const std::string&, int) { return files.insert(path).second; }
std::string Clock() { return ""; }
void Splash(const std::string&, int = -1) {}
std::vector<std::string> messages;
void StorageMessage(const std::string& text) { messages.push_back(text); }
bool confirm_answer;
bool Confirm(const std::string&, const std::string&, const std::string&, const std::string&, const std::string&, bool, int focus) {
  assert(focus == 1);  // CANCEL
  return confirm_answer;
}
namespace playden { struct StoredSession { std::uint64_t steam_id = 0; std::string account_name, refresh_token, access_token; }; }
namespace steam { void ZeroizeSecret(std::string& s) { s.clear(); } }
namespace bp {
enum { kCross, kCircle, kNoButton = -1 };
const char* const kLeftRight = "";
struct Hint { int button; std::string key, label; };
struct Painter {};
struct AccountRow { enum State { kSignedOut, kSignedIn, kExpired, kBusy, kOffline }; std::string mark, store, who, status; int state = 0; };
struct WelcomeView { std::string clock; std::vector<AccountRow> rows; int selected = 0; bool signed_in = false; };
struct MessageView { std::string label, title, text; std::vector<std::string> buttons; int focus = 0; std::vector<Hint> hints; };
int welcomes;
WelcomeView last;
void DrawWelcome(Painter&, const WelcomeView& v) { ++welcomes; last = v; }
void DrawMessage(Painter&, const MessageView&) {}
}
void Present(const std::function<void(bp::Painter&)>& draw) { bp::Painter p; draw(p); }
struct Game { std::uint32_t app = 0; bool non_steam = false, epic = false, gog = false; };
struct Library { std::size_t owned = 0, described = 0; std::vector<Game> games; std::vector<int> licenses; };
struct Context { std::string data = "data"; };
enum { kViewAll = 0 };
struct Shell {
  Context& context;
  playden::StoredSession& session;
  Library& library;
  bool steam_kept = false, library_refresh_asked = false;
  std::string library_refresh_note;
  int lib_view = 3, lib_index = 0, store_filter = 2, home_shelf = 0, home_index[2] = {0, 0}, dl_selected = 0, st_game = 0;
  std::map<std::uint32_t, int> info;
};
struct LibraryRefresh {};
std::unique_ptr<LibraryRefresh> library_refresh;
std::vector<std::string> calls;
bool JoinLibraryRefresh(bool cancel) { assert(cancel); calls.push_back("join"); return false; }
void StopSteamHostNow(const char*) { calls.push_back("host"); }
void DeleteLibraryCache(const std::string&) { calls.push_back("cache"); }
void Refresh(Shell&) {}
void AskLibraryRefresh(Shell&) { calls.push_back("refresh"); }
bool downloading, host_in_use;
bool DownloadRunning() { return downloading; }
bool SteamHostInUse() { return host_in_use; }
void Secret(const std::string&) {}
namespace orbisdesk {
enum class SessionFileError { kNone };
const char* SessionFileErrorName(SessionFileError) { return ""; }
struct SessionFile {
  explicit SessionFile(const std::string&) {}
  SessionFileError Save(const playden::StoredSession&) const { calls.push_back("save"); return {}; }
  void Clear() const { calls.push_back("clear"); }
};
bool PathExists(const std::string& path) { return files.count(path) != 0; }
}
bool notice = true, restore_ok, restore_kept, sign_in_ok = true;
bool AcceptNotice(const Context&) { calls.push_back("notice"); return notice; }
const playden::StoredSession kUser = {7, "user", "refresh", "access"};
std::optional<playden::StoredSession> Restore(Context&, const orbisdesk::SessionFile&, bool* kept) {
  calls.push_back("restore");
  *kept = restore_kept;
  return restore_ok ? std::optional<playden::StoredSession>(kUser) : std::nullopt;
}
std::optional<playden::StoredSession> SignIn(Context&) {
  calls.push_back("signin");
  return sign_in_ok ? std::optional<playden::StoredSession>(kUser) : std::nullopt;
}
int epic_state = bp::AccountRow::kSignedOut;
void EpicAccountScreen(Shell&) { epic_state = bp::AccountRow::kSignedIn; }
void GogAccountScreen(Shell&) {}
void RockstarAccountScreen(Shell&) {}
void TakeLibraryRefresh(Shell&) {}
void TakeEpic(Shell&) {}
void TakeGog(Shell&) {}
bool online_opened_client;
std::mutex online_lock;
struct { unsigned token = 0; } online_pending;
bool queued_install_auto_start;
std::vector<std::uint32_t> queued_installs, ran;
void* steam_client_queued;
bool EpicQueueWaiting(std::uint32_t) { return false; }
bool GogQueueWaiting(std::uint32_t) { return false; }
bool RemoveQueuedInstall(std::uint32_t app) {
  queued_installs.erase(std::remove(queued_installs.begin(), queued_installs.end(), app), queued_installs.end());
  return true;
}
void RunQueuedInstall(Shell&, const Game& game) { ran.push_back(game.app); RemoveQueuedInstall(game.app); }
''' + section('bool SteamSignedIn(const Shell& shell)', 'bool Confirm(') \
    + section('void StartNextQueuedInstall(Shell& shell) {', "// the page's view and the action behind each button") \
    + section('enum StoreAccount {', '\n// The Accounts tab') + r'''
std::vector<StoreAccount> StoreAccounts() { return {kAccountSteam, kAccountEpic, kAccountGog, kAccountRockstar}; }
bp::AccountRow AccountRowFor(Shell& shell, StoreAccount account) {
  bp::AccountRow row;
  if (account == kAccountSteam)
    row.state = SteamSignedIn(shell) ? bp::AccountRow::kSignedIn : shell.steam_kept ? bp::AccountRow::kOffline : bp::AccountRow::kSignedOut;
  if (account == kAccountEpic) row.state = epic_state;
  return row;
}
''' + section("// Steam's sign-in, from Accounts or the welcome", '// ---- the tabs ----') \
    + section('// The first start with no account', "// The client's screens, with or without") + r'''
int main() {
  Context context;
  playden::StoredSession session;
  Library library;
  Shell shell{context, session, library};
  const std::string done = "data/welcome-done";
  auto reset = [&] { files.clear(); pad.clear(); calls.clear(); messages.clear(); bp::welcomes = 0; epic_state = bp::AccountRow::kSignedOut;
                     session = {}; shell.steam_kept = false; };

  // no account: shown, Steam focused; Circle opens without one, and it doesn't come back
  reset();
  pad = {0, STEAM_UI_CIRCLE};
  Welcome(shell);
  assert(bp::welcomes == 2 && files.count(done) && !SteamSignedIn(shell) && calls.empty());
  Welcome(shell);
  assert(bp::welcomes == 2);
  // the button under the stores does the same
  reset();
  pad = {STEAM_UI_DOWN, STEAM_UI_DOWN, STEAM_UI_DOWN, STEAM_UI_DOWN, STEAM_UI_DOWN, STEAM_UI_CROSS};
  Welcome(shell);
  assert(files.count(done) && bp::last.selected == 4 && !bp::last.signed_in && calls.empty());
  // a store signed in: the focus goes to the button, which now opens Big Picture
  reset();
  pad = {STEAM_UI_DOWN, STEAM_UI_CROSS, STEAM_UI_CROSS};
  Welcome(shell);
  assert(files.count(done) && bp::last.selected == 4 && bp::last.signed_in);
  // Steam from the welcome; a sign-in given up stays on Steam's row
  reset();
  sign_in_ok = false;
  pad = {STEAM_UI_CROSS, 0, STEAM_UI_CIRCLE};
  Welcome(shell);
  assert(bp::last.selected == 0 && !SteamSignedIn(shell));
  sign_in_ok = true;
  // someone already signed in, or a saved Steam session that couldn't be asked: no welcome, now or later
  for (int kept : {0, 1}) {
    reset();
    if (kept) shell.steam_kept = true;
    else session = kUser;
    Welcome(shell);
    assert(!bp::welcomes && files.count(done));
  }
  // a store that never stops checking has a saved sign-in: no welcome, and nothing is remembered
  reset();
  epic_state = bp::AccountRow::kBusy;
  Welcome(shell);
  assert(!bp::welcomes && files.empty());
  // opened for a shortcut's game, or one asked for meanwhile
  reset();
  online_opened_client = true;
  Welcome(shell);
  online_opened_client = false;
  online_pending.token = 1;
  Welcome(shell);
  online_pending.token = 0;
  assert(!bp::welcomes && files.empty());

  // sign in: the notice, the sign-in, saved, then Steam's games asked for; a declined notice stops it
  reset();
  notice = false;
  SignInToSteam(shell);
  assert(!SteamSignedIn(shell) && calls == std::vector<std::string>{"notice"});
  notice = true;
  calls.clear();
  SignInToSteam(shell);
  assert(SteamSignedIn(shell) && (calls == std::vector<std::string>{"notice", "signin", "save", "refresh"}));
  // a kept session is tried first: still no answer keeps it, an answer needs no new sign-in, a revoked one does
  reset();
  shell.steam_kept = restore_kept = true;
  SignInToSteam(shell);
  assert(!SteamSignedIn(shell) && shell.steam_kept && calls == std::vector<std::string>{"restore"});
  restore_kept = false;
  restore_ok = true;
  calls.clear();
  SignInToSteam(shell);
  assert(SteamSignedIn(shell) && !shell.steam_kept && (calls == std::vector<std::string>{"restore", "refresh"}));
  reset();
  shell.steam_kept = true;
  restore_ok = false;
  SignInToSteam(shell);
  assert(SteamSignedIn(shell) && (calls == std::vector<std::string>{"restore", "notice", "signin", "save", "refresh"}));

  // sign out: refused during a download or an Online game, kept when canceled; then only Steam's games leave the list
  library.games = {{10}, {20, true}, {0x20000001u, false, true}, {0x30000001u, false, false, true}};
  library.owned = 1;
  const std::deque<unsigned> ask = {STEAM_UI_RIGHT, STEAM_UI_CROSS, STEAM_UI_CIRCLE};
  calls.clear();
  confirm_answer = true;
  downloading = true, pad = ask;
  SteamAccountScreen(shell);
  downloading = false, host_in_use = true, pad = ask;
  SteamAccountScreen(shell);
  host_in_use = false, confirm_answer = false, pad = ask;
  SteamAccountScreen(shell);
  assert(SteamSignedIn(shell) && messages.size() == 2 && calls.empty() && library.games.size() == 4);
  confirm_answer = true, pad = ask;
  library_refresh = std::make_unique<LibraryRefresh>();
  SteamAccountScreen(shell);
  assert(!SteamSignedIn(shell) && session.steam_id == 0 && session.account_name.empty() && !library_refresh);
  assert(calls == (std::vector<std::string>{"join", "host", "clear", "cache"}));
  assert(library.games.size() == 3 && SteamGames(shell) == 0 && library.owned == 0 && shell.lib_view == kViewAll && shell.store_filter == -1);

  // the queue without Steam's list: its games wait, the other stores' go on; with the list, one gone from it leaves
  queued_installs = {10, 0x20000001u};
  queued_install_auto_start = true;
  StartNextQueuedInstall(shell);
  assert(ran == std::vector<std::uint32_t>{0x20000001u} && queued_installs == std::vector<std::uint32_t>{10});
  StartNextQueuedInstall(shell);
  assert(queued_installs.size() == 1 && queued_install_auto_start);
  library.games.push_back({10});
  StartNextQueuedInstall(shell);
  assert(ran.back() == 10 && queued_installs.empty());
  queued_installs = {11};
  queued_install_auto_start = true;
  StartNextQueuedInstall(shell);
  assert(queued_installs.empty() && ran.back() == 10);
  puts("PASS Big Picture accounts: welcome, Steam sign-in and sign-out in place, queue without Steam");
}
'''
with tempfile.TemporaryDirectory(prefix='orbisdesk-accounts-') as temp:
    source = Path(temp) / 'accounts.cpp'
    source.write_text(code)
    subprocess.run(['clang++-19', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers',
                    '-fsanitize=address,undefined', str(source), '-o', str(Path(temp) / 'accounts')], check=True)
    subprocess.run([str(Path(temp) / 'accounts')], check=True, timeout=20)
