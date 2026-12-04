// SPDX-License-Identifier: GPL-3.0-or-later
// The Valve-client host's handshake files (steam_valve_host.h).
#include "steam_valve_host.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace orbisdesk::steamhost {
namespace {

std::string Handoff(const std::string& dir) { return dir + "/online-session.txt"; }
std::string ReadyFile(const std::string& dir) { return dir + "/steam-host.ready"; }
std::string StopFile(const std::string& dir) { return dir + "/steam-host.stop"; }
std::string StoppedFile(const std::string& dir) { return dir + "/steam-host.stopped"; }
std::string AliveFile(const std::string& dir) { return dir + "/steam-host.alive"; }
std::string NextFile(const std::string& dir) { return dir + "/steam-host.next"; }

bool Exists(const std::string& path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0;
}

bool ReadSmall(const std::string& path, std::string* out) {
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0) return false;
  char buffer[512];
  out->clear();
  ssize_t got;
  while ((got = read(fd, buffer, sizeof(buffer))) > 0 && out->size() < 4096) out->append(buffer, static_cast<size_t>(got));
  close(fd);
  return got >= 0;
}

// a temporary file with `mode`, renamed into place: the reader never sees half of it
bool WriteFile(const std::string& path, const std::string& text, mode_t mode) {
  const std::string temporary = path + ".tmp";
  unlink(temporary.c_str());
  const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, mode);
  if (fd < 0) return false;
  const bool written = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) && fsync(fd) == 0;
  close(fd);
  if (!written || rename(temporary.c_str(), path.c_str())) {
    unlink(temporary.c_str());
    return false;
  }
  return true;
}

}  // namespace

bool PrepareStateDir(const std::string& dir) {
  if (mkdir(dir.c_str(), 0700) && errno != EEXIST) return false;
  struct stat st {};
  return stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && chmod(dir.c_str(), 0700) == 0;
}

bool WriteSessionHandoff(const std::string& dir, std::uint32_t app, std::uint64_t steam_id,
                         const std::string& account_name, const std::string& refresh_token,
                         const std::string& client_sha256) {
  const std::string text = "app_id=" + std::to_string(app) + "\nsteam_id=" + std::to_string(steam_id) +
                           "\naccount_name=" + account_name + "\nrefresh_token=" + refresh_token +
                           "\nclient_sha256=" + client_sha256 + "\nkeep=0\n";
  return WriteFile(Handoff(dir), text, 0600);
}

void ClearFiles(const std::string& dir) {
  for (const auto& path : {Handoff(dir), ReadyFile(dir), StopFile(dir), StoppedFile(dir), AliveFile(dir), NextFile(dir)})
    unlink(path.c_str());
  unlink((Handoff(dir) + ".tmp").c_str());
}

namespace {
// the alive file's signed-in flag and tick; false when it is absent or not whole
bool ReadAlive(const std::string& dir, int* logged_on, unsigned long long* tick) {
  std::string text;
  unsigned app = 0;
  return ReadSmall(AliveFile(dir), &text) && sscanf(text.c_str(), "alive %d %u %llu", logged_on, &app, tick) == 3;
}
}  // namespace

bool HostAlive(const std::string& dir, int wait_ms, bool* signed_in) {
  *signed_in = false;
  int logged_on = 0;
  unsigned long long first = 0, tick = 0;
  // A read that finds no whole line (no file yet, or one being rewritten) is not an answer: the first whole one
  // within wait_ms is the reference the tick must move from.
  bool have = ReadAlive(dir, &logged_on, &first);
  for (int waited = 0; waited < wait_ms; waited += 100) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (!ReadAlive(dir, &logged_on, &tick)) continue;
    if (!have) {
      first = tick;
      have = true;
      continue;
    }
    if (tick != first) {
      *signed_in = logged_on == 1;
      return true;
    }
  }
  return false;
}

bool RequestNextGame(const std::string& dir, std::uint32_t app) {
  unlink(ReadyFile(dir).c_str());
  return app != 0 && WriteFile(NextFile(dir), "app=" + std::to_string(app) + "\n", 0600);
}

bool RemoveStaleHandoff(const std::string& dir) {
  const bool there = Exists(Handoff(dir)) || Exists(Handoff(dir) + ".tmp");
  unlink(Handoff(dir).c_str());
  unlink((Handoff(dir) + ".tmp").c_str());
  return there;
}

Ready WaitForReady(const std::string& dir, int timeout_ms, const std::function<bool()>& host_exited,
                   std::string* failure) {
  for (int waited = 0; waited < timeout_ms; waited += 100) {
    std::string ready;
    if (ReadSmall(ReadyFile(dir), &ready)) {
      if (ready.rfind("ok", 0) == 0) return Ready::kOk;
      if (ready.rfind("failed", 0) == 0) {
        while (!ready.empty() && (ready.back() == '\n' || ready.back() == '\r')) ready.pop_back();
        if (failure) *failure = ready;
        return Ready::kFailed;
      }
    }
    if (host_exited && host_exited()) return Ready::kExited;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return Ready::kTimeout;
}

bool Stop(const std::string& dir, int timeout_ms) {
  bool stopped = false;
  if (WriteFile(StopFile(dir), "stop\n", 0600)) {
    for (int waited = 0; waited < timeout_ms; waited += 100) {
      if (Exists(StoppedFile(dir))) {
        stopped = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
  ClearFiles(dir);
  return stopped;
}

}  // namespace orbisdesk::steamhost
