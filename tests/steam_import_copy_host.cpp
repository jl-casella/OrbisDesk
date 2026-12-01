// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam_import_copy.h"

#include <assert.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using orbisdesk::ImportCopyFailure;
using orbisdesk::ImportCopyPlan;

static int cases = 0;
static void Pass(const char* what) {
  ++cases;
  std::cout << "PASS " << what << std::endl;
}

static void Put(const fs::path& path, const std::string& bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  assert(file && file.write(bytes.data(), static_cast<std::streamsize>(bytes.size())));
}

static std::string Get(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  assert(file);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static ImportCopyPlan Plan(const fs::path& source, const std::string& exe, const std::string& data) {
  return {source.string(), {{"game.exe", exe.size()}, {"data/asset.bin", data.size()}, {"zero.dat", 0}},
          {"data", "empty"}};
}

static bool Copy(const ImportCopyPlan& plan, const fs::path& destination, ImportCopyFailure* failure,
                 const std::function<bool(std::uint64_t, std::uint64_t)>& progress = {}) {
  const bool ok = orbisdesk::CopyImportedGame(plan, destination.string(), failure, progress);
  if (!ok) std::cerr << "copy failed: " << failure->step << " path=" << failure->path << " errno=" << failure->error << std::endl;
  return ok;
}

int main(int argc, char** argv) {
  assert(argc == 2);
  const fs::path root = argv[1];
  fs::remove_all(root);
  fs::create_directories(root);
  fs::create_directories(root / "managed");
  const fs::path source = root / "source";
  const fs::path destination = root / "managed" / "game";
  const std::string exe = "MZ\x01\x02 test executable";
  const std::string data(900000, 'A');
  Put(source / "game.exe", exe);
  Put(source / "data/asset.bin", data);
  Put(source / "zero.dat", "");
  fs::create_directories(source / "empty");
  auto plan = Plan(source, exe, data);
  ImportCopyFailure failure;

  assert(Copy(plan, destination, &failure));
  assert(Get(destination / "game.exe") == exe && Get(destination / "data/asset.bin") == data);
  assert(fs::is_empty(destination / "empty") && fs::exists(source / "game.exe"));
  assert(!fs::exists(destination.string() + ".orbisdesk-import-state"));
  Pass("copies the complete tree, including empty folders, and preserves the staging source");

  assert(Copy(plan, destination, &failure));
  assert(Get(destination / "data/asset.bin") == data);
  Pass("re-importing an already complete destination succeeds instead of failing with EEXIST");

  const fs::path legacy = root / "managed" / "legacy";
  fs::create_directories(legacy / "data");
  Put(legacy / "game.exe", exe.substr(0, 5));
  Put(legacy / "data/asset.bin", data.substr(0, 12345));
  assert(Copy(plan, legacy, &failure));
  assert(Get(legacy / "game.exe") == exe && Get(legacy / "data/asset.bin") == data);
  Pass("resumes a byte-verified partial destination left by the earlier importer");

  const fs::path interrupted = root / "managed" / "interrupted";
  bool canceled = false;
  const auto stop_after_chunk = [&](std::uint64_t done, std::uint64_t) {
    if (done >= 256 * 1024) {
      canceled = true;
      return false;
    }
    return true;
  };
  assert(!Copy(plan, interrupted, &failure, stop_after_chunk));
  assert(canceled && failure.error == ECANCELED &&
         fs::exists(interrupted.string() + ".orbisdesk-import-state"));
  assert(Copy(plan, interrupted, &failure));
  assert(Get(interrupted / "data/asset.bin") == data);
  Pass("a cancelled copy keeps its marker and safely resumes on the next attempt");

  const fs::path corrupt = root / "managed" / "corrupt";
  Put(corrupt / "game.exe", "wrong");
  assert(!Copy(plan, corrupt, &failure) && failure.error == EILSEQ);
  assert(Get(corrupt / "game.exe") == "wrong" && fs::exists(source / "game.exe"));
  Pass("rejects mismatched partial bytes without overwriting the existing destination or source");

  const fs::path occupied = root / "managed" / "occupied";
  Put(occupied / "unrelated.txt", "keep");
  assert(!Copy(plan, occupied, &failure) && failure.error == EEXIST);
  assert(Get(occupied / "unrelated.txt") == "keep");
  Pass("rejects unrelated destination contents");

  const fs::path wrong_source = root / "managed" / "wrong-source";
  fs::create_directories(wrong_source);
  Put(wrong_source.string() + ".orbisdesk-import-state", "OrbisDesk import state v1\n1\nX\n");
  assert(!Copy(plan, wrong_source, &failure) && failure.error == EEXIST);
  Pass("rejects a resumable marker owned by a different source path");

  const fs::path unsafe = root / "managed" / "unsafe";
  auto unsafe_plan = plan;
  unsafe_plan.files.push_back({"../escape", 0});
  assert(!Copy(unsafe_plan, unsafe, &failure) && failure.error == EINVAL && !fs::exists(unsafe));
  Pass("rejects traversal paths before creating the destination");

  const fs::path changed = root / "managed" / "changed";
  auto changed_plan = plan;
  changed_plan.files[0].size += 1;
  assert(!Copy(changed_plan, changed, &failure));
  Pass("rejects source files changed after the scan");

  const fs::path linked_source = root / "linked-source";
  fs::create_directories(linked_source);
  fs::create_symlink(source / "game.exe", linked_source / "game.exe");
  ImportCopyPlan linked_plan{linked_source.string(), {{"game.exe", exe.size()}}, {}};
  assert(!Copy(linked_plan, root / "managed" / "linked", &failure));
  Pass("does not follow source symlinks");

  fs::remove_all(root);
  std::cout << "Import copy cases passed: " << cases << std::endl;
}
