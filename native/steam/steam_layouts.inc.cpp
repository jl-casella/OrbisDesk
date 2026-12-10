// SPDX-License-Identifier: GPL-3.0-or-later
// Included by steam_bigpicture.inc.cpp before PlayGame. Issue 278: a game's Steam Input community layout, fetched
// once at Play for KEY MAPPING's READ FROM STEAM (R1, native/hw_overlay.c map_steam).
//
// Steam keeps community controller layouts as Workshop files of its "Steam Controller Configs" app (241100),
// each tagged with the game it is for (a key-value tag app=<game's app id>). Steam's own client lists them with
// PublishedFile.QueryFiles over its signed-in CM session, as here: matching file type 15 (controller bindings),
// ranked by vote. QueryFiles answers with the files' ids only (06.05 on the console: result and id); their
// details come from the Web API's public ISteamRemoteStorage/GetPublishedFileDetails (no key). Each file_url is the layout itself, a text KeyValues file. The first of the top
// kLayoutCandidates that gives keyboard keys (steam_input_padmap.h, the overlay's converter) is saved as
// C:\orbis\steam-layouts\<exe name, lower case>.vdf; a layout made of gamepad bindings only gives none. A game with
// no such layout gets <exe>.none and is asked again after kLayoutRetryDays.
#include "steam_input_padmap.h"
// steam/backend/json.h: included by steam_client.cpp at its top (this file is inside its namespace)

namespace {

constexpr char kLayoutDir[] = "/data/wine-prefix/drive_c/orbis/steam-layouts";
constexpr std::uint32_t kControllerConfigsApp = 241100;
constexpr std::uint32_t kMatchingControllerBindings = 15;  // k_PFI_MatchingFileType_ControllerBindings
constexpr int kLayoutCandidates = 5;
constexpr int kLayoutRetryDays = 3;
constexpr std::uint32_t kLayoutQueryMs = 8000;

struct LayoutFile {
  std::uint64_t id = 0;
  std::uint64_t size = 0;
  std::string url, title;
};

std::string LayoutName(const std::string& exe_windows) {
  std::string base = orbisdesk::WindowsBasename(exe_windows);
  for (auto& c : base) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  return base;
}

// Printable ASCII only, for a log line (titles are written by Steam users)
std::string LogSafe(const std::string& text) {
  std::string out;
  for (const unsigned char c : text)
    if (out.size() < 80) out += c >= 0x20 && c < 0x7f && c != '"' ? static_cast<char>(c) : '?';
  return out;
}

// CPublishedFile_QueryFiles_Request (steammessages_publishedfile.steamclient.proto)
std::vector<std::uint8_t> LayoutQuery(std::uint32_t app) {
  steam::proto::Writer kv;
  kv.AddString(1, "app");
  kv.AddString(2, std::to_string(app));
  steam::proto::Writer query;
  query.AddVarint(1, 0);  // query_type: k_PublishedFileQueryType_RankedByVote
  query.AddVarint(2, 1);  // page
  query.AddVarint(3, kLayoutCandidates);  // numperpage
  query.AddVarint(5, kControllerConfigsApp);  // appid: the consumer app
  query.AddVarint(12, kMatchingControllerBindings);  // filetype
  query.AddMessage(34, kv);  // required_kv_tags
  return query.ok() ? query.bytes() : std::vector<std::uint8_t>();
}

// CPublishedFile_QueryFiles_Response: total (1), publishedfiledetails (2): publishedfileid (2, a varint on the
// console's 06.05 run; fixed64 taken too), file_size (8), file_url (10), title (16) when Steam includes them
std::vector<LayoutFile> LayoutResults(const std::vector<std::uint8_t>& reply, std::uint32_t* total) {
  std::vector<LayoutFile> files;
  steam::proto::Reader reader(reply);
  steam::proto::Field field;
  while (reader.Next(&field)) {
    if (field.number == 1 && field.wire_type == steam::proto::WireType::kVarint) *total = static_cast<std::uint32_t>(field.value);
    if (field.number != 2 || field.wire_type != steam::proto::WireType::kLengthDelimited) continue;
    steam::proto::Reader details;
    if (!reader.Submessage(field, &details)) break;
    LayoutFile file;
    steam::proto::Field item;
    while (details.Next(&item)) {
      if (item.number == 2 && (item.wire_type == steam::proto::WireType::kFixed64 ||
                                item.wire_type == steam::proto::WireType::kVarint)) file.id = item.value;
      else if (item.number == 8 && item.wire_type == steam::proto::WireType::kVarint) file.size = item.value;
      else if (item.number == 10 && item.wire_type == steam::proto::WireType::kLengthDelimited) file.url = item.AsString();
      else if (item.number == 16 && item.wire_type == steam::proto::WireType::kLengthDelimited) file.title = item.AsString();
    }
    files.push_back(std::move(file));
  }
  return files;
}

std::uint64_t JsonNumber(const steam::json::Value* value) {
  if (!value) return 0;
  if (value->is_number()) return value->AsUint64().value_or(0);
  return value->is_string() ? std::strtoull(value->text().c_str(), nullptr, 10) : 0;
}

// GetPublishedFileDetails' form body for `files`' ids, and its reply's url, size and title by id
std::string LayoutDetailsForm(const std::vector<LayoutFile>& files) {
  std::string form = "itemcount=" + std::to_string(files.size());
  for (std::size_t i = 0; i < files.size(); ++i)
    form += "&publishedfileids%5B" + std::to_string(i) + "%5D=" + std::to_string(files[i].id);
  return form;
}
int LayoutDetails(const std::string& body, std::vector<LayoutFile>* files) {
  const auto root = steam::json::Parse(body);
  const auto* response = root ? root->Find("response") : nullptr;
  const auto* list = response ? response->Find("publishedfiledetails") : nullptr;
  if (!list || !list->is_array()) return -1;
  int filled = 0;
  for (const auto& item : list->array()) {
    const std::uint64_t id = JsonNumber(item.Find("publishedfileid"));
    const auto* url = item.Find("file_url");
    if (!id || JsonNumber(item.Find("result")) != 1 || !url || !url->is_string()) continue;
    for (auto& file : *files) {
      if (file.id != id) continue;
      file.url = url->text();
      file.size = JsonNumber(item.Find("file_size"));
      if (const auto* title = item.Find("title"); title && title->is_string()) file.title = title->text();
      ++filled;
    }
  }
  return filled;
}

bool LayoutRecentlyMissing(const std::string& marker) {
  struct stat st;
  return stat(marker.c_str(), &st) == 0 && time(nullptr) - st.st_mtime < kLayoutRetryDays * 86400;
}

std::string LayoutPath(const std::string& name, const char* suffix) { return std::string(kLayoutDir) + "/" + name + suffix; }

}  // namespace

// Whether Play should look for the program's layout: none saved, none beside the EXE, none missed lately.
bool SteamLayoutWanted(const std::string& exe_windows) {
  const std::string name = LayoutName(exe_windows);
  if (name.empty()) return false;
  const std::string folder = orbisdesk::WindowsToUnix(orbisdesk::WindowsFolder(exe_windows));
  return !orbisdesk::PathExists(LayoutPath(name, ".vdf")) &&
         (folder.empty() || !orbisdesk::PathExists(folder + "/steam_input.vdf")) &&
         !LayoutRecentlyMissing(LayoutPath(name, ".none"));
}

// At Play, before the game starts: Big Picture's thread, its CM client and HTTP client, bounded by
// kLayoutQueryMs for the query and the HTTP client's own timeout per file. Nothing here stops a launch.
// `app` 0: no store app was found for it (a non-Steam game); marked missing, so Play doesn't search each time.
void FetchSteamLayout(Shell& shell, std::uint32_t app, const std::string& exe_windows) {
  if ((app & 0x80000000u) || !shell.context.cm || !shell.context.http || !SteamLayoutWanted(exe_windows)) return;
  const std::string name = LayoutName(exe_windows);
  const std::string path = LayoutPath(name, ".vdf"), marker = LayoutPath(name, ".none");
  mkdir(kLayoutDir, 0755);
  if (!app) {
    note("PWSTEAM layout end app=0 exe=%s saved=0 reason=no-store-app", name.c_str());
    WriteText(marker, std::to_string(time(nullptr)) + "\n", 0644);
    return;
  }
  Splash("LOOKING FOR A CONTROLLER LAYOUT");
  const auto started = std::chrono::steady_clock::now();
  const auto body = LayoutQuery(app);
  std::vector<std::uint8_t> reply;
  int eresult = 0;
  const std::atomic<bool> cancel{false};
  const steam::CmError error = body.empty() ? steam::CmError::kProtocol
      : shell.context.cm->WithServiceSession(shell.session, kLayoutQueryMs, cancel,
          [&](const steam::CmClient::ServiceCall& call, std::uint64_t) {
            return call("PublishedFile.QueryFiles#1", body, &reply, &eresult);
          });
  std::uint32_t total = 0;
  auto files = error == steam::CmError::kNone ? LayoutResults(reply, &total) : std::vector<LayoutFile>();
  note("PWSTEAM layout query app=%u exe=%s cm=%s eresult=%d reply=%zu total=%u results=%zu", app, name.c_str(),
       steam::CmErrorName(error), eresult, reply.size(), total, files.size());
  files.erase(std::remove_if(files.begin(), files.end(), [](const LayoutFile& f) { return !f.id; }), files.end());
  if (!files.empty() && std::any_of(files.begin(), files.end(), [](const LayoutFile& f) { return f.url.empty(); })) {
    const std::string form = LayoutDetailsForm(files);
    steam::HttpRequest request;
    request.method = steam::HttpMethod::kPost;
    request.url = "https://api.steampowered.com/ISteamRemoteStorage/GetPublishedFileDetails/v1/";
    request.headers = {{"Content-Type", "application/x-www-form-urlencoded"}};
    request.body.assign(form.begin(), form.end());
    const std::atomic<bool> stop{false};
    const auto response = shell.context.http->Perform(request, stop);
    const int filled = response.ok() && response.status_code == 200
        ? LayoutDetails(std::string(response.body.begin(), response.body.end()), &files) : -1;
    note("PWSTEAM layout details app=%u ids=%zu http=%ld error=%s filled=%d", app, files.size(), response.status_code,
         steam::HttpErrorName(response.error), filled);
  }
  bool saved = false;
  for (std::size_t i = 0; i < files.size() && !saved; ++i) {
    const auto& file = files[i];
    if (file.url.empty() || file.size > SIP_MAX_BYTES) {
      note("PWSTEAM layout skip app=%u file=%llu size=%llu url=%d", app, static_cast<unsigned long long>(file.id),
           static_cast<unsigned long long>(file.size), !file.url.empty());
      continue;
    }
    steam::HttpRequest request;
    request.url = file.url;
    request.max_response_bytes = SIP_MAX_BYTES;
    request.allow_plain_http = true;  // older Workshop URLs are http://; the converter bounds what it reads
    const std::atomic<bool> stop{false};
    const auto response = shell.context.http->Perform(request, stop);
    const std::string text(response.body.begin(), response.body.end());
    char padmap[4096];
    struct sip_result result;
    std::memset(&result, 0, sizeof(result));
    const int mapped = response.ok() && response.status_code == 200
        ? sip_convert(text.data(), text.size(), padmap, sizeof(padmap), &result) : 0;
    if (mapped > 0) {
      const std::string temporary = path + ".tmp";
      saved = WriteText(temporary, text, 0644) && rename(temporary.c_str(), path.c_str()) == 0;
      if (!saved) unlink(temporary.c_str());
    }
    note("PWSTEAM layout file app=%u rank=%zu file=%llu http=%ld error=%s bytes=%zu mapped=%d skipped=%d saved=%d "
         "title=\"%s\"", app, i + 1, static_cast<unsigned long long>(file.id), response.status_code,
         steam::HttpErrorName(response.error), text.size(), mapped, result.skipped, saved, LogSafe(file.title).c_str());
  }
  if (saved) unlink(marker.c_str());
  else WriteText(marker, std::to_string(time(nullptr)) + "\n", 0644);
  note("PWSTEAM layout end app=%u exe=%s saved=%d ms=%lld", app, name.c_str(), saved,
       static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
           std::chrono::steady_clock::now() - started).count()));
}
