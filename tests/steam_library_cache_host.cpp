// SPDX-License-Identifier: GPL-3.0-or-later
// The Steam client's library cache (native/steam/steam_library_cache.inc.cpp): what it writes
// comes back whole, only for the account that wrote it, and a damaged file is never used.
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "steam/backend/cm_client.h"
#include "steam_family_library.h"

namespace {
#include "steam_library_cache.inc.cpp"

int failures = 0;
#define CHECK(x)                                                    \
  do {                                                              \
    if (!(x)) {                                                     \
      fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
      ++failures;                                                   \
    }                                                               \
  } while (0)

LibraryCache Sample() {
  LibraryCache cache;
  cache.owned = 3;
  cache.apps = {10, 70, 400};
  cache.family_apps = {500};
  cache.buffers[10] = std::string("\"10\"\n{\n\t\"common\"\n\t{\n\t\t\"name\"\t\"A\"\n\t}\n}\n");
  cache.buffers[70] = std::string("binary\0with nul", 15);
  cache.buffers[500] = std::string("family-game-info");
  cache.buffers[570] = std::string("free-game-info");  // issue 653: in neither list, only a license
  // 400: Steam gave no buffer
  auto& l = cache.licenses;
  l.acquired_at = {{10, 1000}, {70, 2000}};
  l.owned_apps = {10, 70, 400, 570};
  l.owned_depots = {11, 71, 228988};
  l.package_apps = {{7, {10, 70}}, {8, {570}}, {9, {}}};
  l.package_depots = {{7, {11, 71}}};
  l.shared_apps = {400, 500};
  l.skipped_packages = 2;
  return cache;
}

bool Same(const LibraryCache& a, const LibraryCache& b) {
  return a.owned == b.owned && a.apps == b.apps && a.family_apps == b.family_apps && a.buffers == b.buffers &&
         a.licenses.acquired_at == b.licenses.acquired_at && a.licenses.owned_apps == b.licenses.owned_apps &&
         a.licenses.owned_depots == b.licenses.owned_depots && a.licenses.package_apps == b.licenses.package_apps &&
         a.licenses.package_depots == b.licenses.package_depots && a.licenses.shared_apps == b.licenses.shared_apps &&
         a.licenses.skipped_packages == b.licenses.skipped_packages && b.licenses.ok();
}
}  // namespace

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "library-cache-sandbox";
  mkdir(dir.c_str(), 0700);
  const std::string path = dir + "/library-cache.bin";
  const std::uint64_t account = 76561197960287930ull, other = 76561197960287931ull;
  const LibraryCache sample = Sample();

  // round trip, in memory and through the file
  const std::string encoded = EncodeLibraryCache(sample, account);
  auto decoded = DecodeLibraryCache(encoded, account);
  CHECK(decoded && Same(sample, *decoded));
  CHECK(encoded.find("76561197960287930") == std::string::npos);
  CHECK(WriteLibraryCache(path, sample, account));
  struct stat st {};
  CHECK(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
  CHECK(access((path + ".tmp").c_str(), F_OK) != 0);
  auto read = ReadLibraryCache(path, account);
  CHECK(read && Same(sample, *read));

  // A pre-family cache still loads as an owned-only library and refreshes in the background.
  LibraryCache previous = sample;
  previous.family_apps.clear();
  previous.buffers.erase(500);
  previous.buffers.erase(570);
  std::string v1 = EncodeLibraryCache(previous, account);
  v1.resize(v1.size() - 8);  // the v2 family-app and v3 licensed-only counts, which v1 did not store
  v1[6] = '1';
  auto previous_read = DecodeLibraryCache(v1, account);
  CHECK(previous_read && previous_read->apps == previous.apps && previous_read->family_apps.empty());

  // So does one from before the licensed-only games (issue 653): family games kept, none of those yet.
  LibraryCache second = sample;
  second.buffers.erase(570);
  std::string v2 = EncodeLibraryCache(second, account);
  v2.resize(v2.size() - 4);  // the v3 licensed-only count
  v2[6] = '2';
  auto second_read = DecodeLibraryCache(v2, account);
  CHECK(second_read && Same(second, *second_read));

  // A free game never played comes back with its app info, and not as an owned app: the start's list, a tile and the
  // install queue find it before Steam answers.
  CHECK(read && read->buffers.count(570) == 1 && read->apps == sample.apps);
  if (read) {
    std::vector<std::uint32_t> lists = read->apps;
    lists.insert(lists.end(), read->family_apps.begin(), read->family_apps.end());
    CHECK((orbisdesk::LicensedOnlyApps(read->licenses.package_apps, read->licenses.shared_apps, lists) ==
           std::vector<std::uint32_t>{570}));
  }

  // another account (or none) never sees it
  CHECK(!ReadLibraryCache(path, other));
  CHECK(!ReadLibraryCache(path, 0));
  CHECK(!WriteLibraryCache(dir + "/none.bin", sample, 0));

  // every cut-short or extended file is refused, as is a changed magic
  for (std::size_t cut = 0; cut < encoded.size(); ++cut) CHECK(!DecodeLibraryCache(encoded.substr(0, cut), account));
  CHECK(!DecodeLibraryCache(encoded + "x", account));
  std::string magic = encoded;
  magic[6] = '4';
  CHECK(!DecodeLibraryCache(magic, account));

  // an empty library is a library
  LibraryCache empty;
  auto empty_back = DecodeLibraryCache(EncodeLibraryCache(empty, account), account);
  CHECK(empty_back && empty_back->apps.empty() && empty_back->owned == 0);

  // only entitled, non-owned, non-excluded games and demos are shown as family shares
  playden::steam::SharedLibrary family;
  family.apps = {{500, {}, 0, "Borrowed Game", playden::steam::kFamilyAppTypeGame, 1},
                 {501, {}, 0, "Borrowed Demo", playden::steam::kFamilyAppTypeDemo, 2},
                 {502, {}, 0, "DLC", 2, 3},
                 {503, {}, 1, "Excluded", playden::steam::kFamilyAppTypeGame, 4},
                 {504, {}, 0, "Not Licensed", playden::steam::kFamilyAppTypeGame, 5},
                 {10, {}, 0, "Already Owned", playden::steam::kFamilyAppTypeGame, 6}};
  // CM's license `owned_apps` includes family-shared apps; subtract `shared_apps` first or the family
  // filter mistakes every borrowed game for a personally owned title.
  const auto personally_owned = orbisdesk::PersonallyOwnedApps({10, 500, 501, 503, 504}, {500, 501, 503}, {10});
  CHECK((personally_owned == std::set<std::uint32_t>{10, 504}));
  const auto family_apps = orbisdesk::FamilyGameApps({500, 501, 503}, personally_owned, &family);
  CHECK((family_apps == std::vector<std::uint32_t>{500, 501}));
  CHECK(orbisdesk::FamilyGameApps({500}, {10}, nullptr).empty());

  // issue 653: free games never played and demos come from the account's own licensed packages
  const std::map<std::uint32_t, std::vector<std::uint32_t>> packages = {
      {0, {700, 10, 701, 480}}, // Steam's basic free package: its apps, a listed one (10) and Spacewar (480) aside
      {1, {10, 11}},           // a bought game and its DLC: already listed
      {2, {570}},              // a free game added but never played
      {3, {600, 601}},         // a demo package (demo app and a tool)
      {4, {500, 800}},         // borrowed from the family: the family list's business
      {5, {570}}};             // the same app twice
  const auto licensed = orbisdesk::LicensedOnlyApps(packages, {500, 800}, {10, 500});
  CHECK((licensed == std::vector<std::uint32_t>{570, 600, 601, 700, 701}));
  CHECK(orbisdesk::LicensedOnlyApps({}, {}, {10}).empty());
  CHECK(orbisdesk::LicensedAppShown("game") && orbisdesk::LicensedAppShown("Demo") &&
        orbisdesk::LicensedAppShown("GAME"));
  CHECK(!orbisdesk::LicensedAppShown("DLC") && !orbisdesk::LicensedAppShown("Tool") &&
        !orbisdesk::LicensedAppShown("music") && !orbisdesk::LicensedAppShown(""));

  // sign-out: gone, temporary file too
  CHECK(WriteLibraryCache(path, sample, account));
  const int fd = open((path + ".tmp").c_str(), O_WRONLY | O_CREAT, 0600);
  if (fd >= 0) close(fd);
  DeleteLibraryCache(path);
  CHECK(access(path.c_str(), F_OK) != 0 && access((path + ".tmp").c_str(), F_OK) != 0);
  CHECK(!ReadLibraryCache(path, account));

  printf("library cache: %s\n", failures ? "FAILED" : "ok");
  return failures ? 1 : 0;
}
