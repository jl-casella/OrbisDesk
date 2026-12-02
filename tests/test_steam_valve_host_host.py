#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""native/steam/steam_valve_host.cpp, the Valve-client host's handshake files (docs/STEAM_ONLINE.md): the account
handoff is written whole with mode 0600 and keep=0; a stale one is removed when the client opens; the ready file's
"ok", "failed ...", the host's early exit and a timeout are told apart; Stop waits for the host's confirmation and
clears every file either way."""
import pathlib, subprocess, tempfile

root = pathlib.Path(__file__).resolve().parents[1]
check = r'''
#include "steam_valve_host.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
using namespace orbisdesk::steamhost;
static std::string Read(const std::string& path) {
  FILE* f = fopen(path.c_str(), "rb"); if (!f) return "";
  char b[1024]; size_t n = fread(b, 1, sizeof(b), f); fclose(f); return std::string(b, n);
}
static bool Exists(const std::string& path) { struct stat st {}; return stat(path.c_str(), &st) == 0; }
static void Put(const std::string& path, const char* text) { FILE* f = fopen(path.c_str(), "wb"); fputs(text, f); fclose(f); }
int main(int argc, char** argv) {
  assert(argc == 2);
  const std::string dir = std::string(argv[1]) + "/steam";
  assert(PrepareStateDir(dir));
  struct stat st {};
  assert(stat(dir.c_str(), &st) == 0 && (st.st_mode & 0777) == 0700);
  // the handoff: whole, 0600, keep=0, no temporary left
  assert(WriteSessionHandoff(dir, 17330, 76561190000000001ull, "account", "TOKEN", "abc"));
  const std::string handoff = dir + "/online-session.txt";
  assert(stat(handoff.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
  assert(Read(handoff) == "app_id=17330\nsteam_id=76561190000000001\naccount_name=account\nrefresh_token=TOKEN\n"
                          "client_sha256=abc\nkeep=0\n");
  assert(!Exists(handoff + ".tmp"));
  // a stale handoff goes when the client opens; none: false
  assert(RemoveStaleHandoff(dir) && !Exists(handoff) && !RemoveStaleHandoff(dir));
  // ready: ok, failed (its line), the host's exit, a timeout
  Put(dir + "/steam-host.ready", "ok\n");
  assert(WaitForReady(dir, 1000, nullptr, nullptr) == Ready::kOk);
  Put(dir + "/steam-host.ready", "failed sign-in refused\n");
  std::string failure;
  assert(WaitForReady(dir, 1000, nullptr, &failure) == Ready::kFailed && failure == "failed sign-in refused");
  unlink((dir + "/steam-host.ready").c_str());
  assert(WaitForReady(dir, 1000, [] { return true; }, nullptr) == Ready::kExited);
  assert(WaitForReady(dir, 300, [] { return false; }, nullptr) == Ready::kTimeout);
  // stop: the host confirms (a thread plays it), then every file is gone
  WriteSessionHandoff(dir, 1, 2, "a", "T", "s");
  Put(dir + "/steam-host.ready", "ok\n");
  std::thread host([&] {
    for (int i = 0; i < 50 && !Exists(dir + "/steam-host.stop"); ++i) usleep(20000);
    Put(dir + "/steam-host.stopped", "ok\n");
  });
  assert(Stop(dir, 3000));
  host.join();
  for (const char* name : {"online-session.txt", "steam-host.ready", "steam-host.stop", "steam-host.stopped"})
    assert(!Exists(dir + "/" + name));
  // no answer: false, and the files are cleared all the same
  WriteSessionHandoff(dir, 1, 2, "a", "T", "s");
  assert(!Stop(dir, 300) && !Exists(handoff) && !Exists(dir + "/steam-host.stop"));
  puts("PASS: handoff 0600 and whole, stale handoff removed, ready/failed/exited/timeout, stop confirmed or not, files cleared");
  return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='orbisdesk-valve-host-') as temp:
    work = pathlib.Path(temp)
    (work/'check.cpp').write_text(check)
    # LLVM 19's sanitizer runtime: clang 14's crashes at random on kernels with more mmap randomization
    subprocess.run(['clang++-19', '-std=c++17', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-pthread', '-I' + str(root/'native/steam'), str(work/'check.cpp'),
                    str(root/'native/steam/steam_valve_host.cpp'), '-o', str(work/'check')], check=True)
    subprocess.run([str(work/'check'), str(work)], check=True, timeout=60)
