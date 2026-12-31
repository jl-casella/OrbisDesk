// SPDX-License-Identifier: GPL-3.0-or-later
// Will a game probably not run on a PS4? (steam_fit.h)
#include "steam_fit.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "steam/backend/json.h"
#include "steam_known_games.h"

namespace orbisdesk {
namespace {

namespace json = playden::steam::json;

std::string Lower(std::string text) {
  for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

std::string Trim(const std::string& text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return "";
  return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

// An HTML list as lines of text: <br>, <li> and </li> end a line, other tags go, the few entities stores use are read
std::vector<std::string> HtmlLines(const std::string& html) {
  std::string text;
  for (std::size_t i = 0; i < html.size();) {
    if (html[i] == '<') {
      const auto end = html.find('>', i);
      if (end == std::string::npos) break;
      const std::string tag = Lower(html.substr(i + 1, end - i - 1));
      if (tag.rfind("br", 0) == 0 || tag.rfind("li", 0) == 0 || tag == "/li" || tag == "/ul" || tag == "/p")
        text += '\n';
      i = end + 1;
      continue;
    }
    if (html[i] == '&') {
      static const std::pair<const char*, const char*> kEntities[] = {
          {"&nbsp;", " "}, {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&lt;", "<"}, {"&gt;", ">"},
          {"&reg;", ""},   {"&trade;", ""}, {"&copy;", ""}};
      bool read = false;
      for (const auto& [entity, value] : kEntities)
        if (html.compare(i, std::char_traits<char>::length(entity), entity) == 0) {
          text += value;
          i += std::char_traits<char>::length(entity);
          read = true;
          break;
        }
      if (read) continue;
    }
    text += html[i++];
  }
  std::vector<std::string> lines;
  std::size_t from = 0;
  while (from <= text.size()) {
    const auto end = text.find('\n', from);
    const std::string line = Trim(text.substr(from, end == std::string::npos ? std::string::npos : end - from));
    if (!line.empty()) lines.push_back(line);
    if (end == std::string::npos) break;
    from = end + 1;
  }
  return lines;
}

// One "Label: value" of a requirements list into its field
void Take(const std::string& label_text, const std::string& value, MinimumRequirements* minimum) {
  std::string label;
  for (const char c : Lower(label_text))
    if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ') label += c;
  label = Trim(label);
  std::string* field = nullptr;
  if (label == "processor" || label == "cpu") field = &minimum->processor;
  else if (label == "memory" || label == "ram" || label == "system memory") field = &minimum->memory;
  else if (label == "graphics" || label == "video card" || label == "video" || label == "gpu") field = &minimum->graphics;
  else if (label.rfind("directx", 0) == 0) field = &minimum->directx;
  else if (label == "additional notes" || label == "notes" || label == "other") field = &minimum->notes;
  if (!field) return;
  *field = Trim(value);
  minimum->found = true;
}

int NvidiaScore(int number, const std::string& suffix) {
  const bool ti = suffix == "ti", super = suffix == "super";
  if (number >= 8000) return 30;  // GeForce 8800, 9800
  switch (number) {
    case 460: return 90;
    case 465: return 100;
    case 470: return 120;
    case 480: return 140;
    case 550: return 70;
    case 560: return ti ? 120 : 110;
    case 570: return 150;
    case 580: return 170;
    case 650: return ti ? 80 : 60;
    case 660: return ti ? 150 : 130;
    case 670: return 170;
    case 680: return 190;
    case 690: return 250;
    case 750: return ti ? 100 : 85;
    case 760: return 150;
    case 770: return 190;
    case 780: return ti ? 260 : 230;
    case 950: return 125;
    case 960: return 150;
    case 970: return 230;
    case 980: return ti ? 330 : 270;
    case 1030: return 55;
    case 1050: return ti ? 135 : 115;
    case 1060: return 230;
    case 1070: return 300;
    case 1080: return 360;
    case 1630: return 90;
    case 1650: return super ? 200 : 160;
    case 1660: return 230;
    default: break;
  }
  if (number < 460) return 40;  // the GeForce 2xx..4xx and 6xx..7xx entry cards
  if (number < 1000) return number % 100 < 50 ? 40 : 0;
  return 0;
}

int AmdHdScore(int number) {
  switch (number) {
    case 7750: return 70;
    case 7770: return 85;
    case 7790: return 100;
    case 7850: return 120;
    case 7870: return 150;
    case 7950: return 180;
    case 7970: return 200;
    default: break;
  }
  if (number >= 7000) return 60;
  return number % 1000 >= 850 ? 90 : 50;  // HD 2000..6000: a 5870 or 6970 at best
}

int R7R9Score(bool r9, const std::string& model) {
  if (r9 && (model == "fury" || model == "nano")) return 350;
  const int number = std::atoi(model.c_str());
  if (r9) {
    switch (number) {
      case 270: return 145;
      case 280: return 180;
      case 285: return 190;
      case 290: return 260;
      case 295: return 350;
      case 370: return 150;
      case 380: return 200;
      case 390: return 280;
      default: return 0;
    }
  }
  switch (number) {
    case 240: return 30;
    case 250: return 45;
    case 260: return 100;
    case 265: return 125;
    case 350: return 40;
    case 360: return 90;
    case 370: return 150;
    default: return 0;
  }
}

int RxScore(int number) {
  switch (number) {
    case 460: return 110;
    case 470: return 210;
    case 480: return 240;
    case 550: return 70;
    case 560: return 110;
    case 570: return 220;
    case 580: return 250;
    case 590: return 270;
    case 5300: return 200;
    case 5500: return 230;
    case 5600: return 330;
    case 5700: return 380;
    case 6400: return 160;
    case 6500: return 180;
    default: break;
  }
  return number >= 6600 ? 350 : 0;
}

// A text as words: runs of letters and runs of digits apart ("gtx1060 6gb" is gtx, 1060, 6, gb), lowercased
std::vector<std::string> Words(const std::string& text) {
  std::vector<std::string> words;
  std::string word;
  int kind = 0;  // 1 letters, 2 digits
  for (const char raw : text) {
    const unsigned char c = static_cast<unsigned char>(raw);
    const int now = std::isalpha(c) ? 1 : std::isdigit(c) ? 2 : 0;
    if (now != kind && !word.empty()) words.push_back(word), word.clear();
    kind = now;
    if (now) word += static_cast<char>(std::tolower(c));
  }
  if (!word.empty()) words.push_back(word);
  return words;
}

bool Number(const std::string& word) { return !word.empty() && std::isdigit(static_cast<unsigned char>(word[0])); }

// One card's name, lowercased, its marks and dashes gone
int SegmentScore(const std::string& segment) {
  const auto w = Words(segment);
  const auto has = [&](const char* word) { return std::find(w.begin(), w.end(), word) != w.end(); };
  const auto at = [&](std::size_t i) { return i < w.size() ? w[i] : std::string(); };
  if (has("intel") && (has("hd") || has("uhd") || has("iris") || has("gma"))) return 40;
  for (std::size_t i = 0; i < w.size(); ++i) {
    const std::string& word = w[i];
    const std::string next = at(i + 1), after = at(i + 2);
    if (word == "arc" && next == "a" && after.size() == 3 && Number(after)) {
      const int tier = after[0] - '0';
      return tier <= 3 ? 170 : tier == 5 ? 270 : 330;
    }
    if (word == "rtx" && next.size() == 4 && Number(next)) {
      const int number = std::atoi(next.c_str());
      return number == 2050 ? 150 : number == 3050 ? 250 : 320;
    }
    if ((word == "gtx" || word == "gts" || word == "gt" || word == "geforce") && (next.size() == 3 || next.size() == 4) &&
        Number(next))
      return NvidiaScore(std::atoi(next.c_str()), after);
    if (Number(word) && word.size() == 4 && (next == "gt" || next == "gtx"))  // "9800 GT"
      return NvidiaScore(std::atoi(word.c_str()), "");
    if (word == "vega") return 350;
    if (word == "rx" && (next.size() == 3 || next.size() == 4) && Number(next)) return RxScore(std::atoi(next.c_str()));
    if (word == "r" && (next == "7" || next == "9") && (after == "fury" || after == "nano" || (after.size() == 3 && Number(after))))
      return R7R9Score(next == "9", after);
    if (word == "hd" && next.size() == 4 && Number(next)) return AmdHdScore(std::atoi(next.c_str()));
  }
  return 0;
}

// `first` then `second` among the words ("directx 12", "avx 2")
bool Follows(const std::vector<std::string>& words, const char* first, const char* second) {
  for (std::size_t i = 0; i + 1 < words.size(); ++i)
    if (words[i] == first && words[i + 1] == second) return true;
  return false;
}

std::string Clean(const std::string& text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == 0xc2 && i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) == 0xae ||
                                             static_cast<unsigned char>(text[i + 1]) == 0xa9)) {
      ++i;  // ® ©
      continue;
    }
    if (c == 0xe2 && i + 2 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0x84 &&
        static_cast<unsigned char>(text[i + 2]) == 0xa2) {
      i += 2;  // ™
      continue;
    }
    out += c == '-' ? ' ' : static_cast<char>(std::tolower(c));
  }
  return out;
}

// The cards a graphics line names, each with its score (0: not known); split on "/", ",", ";", "|" and " or "
std::vector<std::pair<std::string, int>> Cards(const std::string& graphics) {
  std::vector<std::pair<std::string, int>> cards;
  std::string text = graphics;
  for (const char* joint : {" or ", " Or ", " OR ", " and ", " And "})
    for (auto found = text.find(joint); found != std::string::npos; found = text.find(joint))
      text.replace(found, std::char_traits<char>::length(joint), "/");
  std::size_t from = 0;
  while (from <= text.size()) {
    const auto end = text.find_first_of("/,;|", from);
    const std::string segment = Trim(text.substr(from, end == std::string::npos ? std::string::npos : end - from));
    if (!segment.empty()) cards.push_back({segment, SegmentScore(Clean(segment))});
    if (end == std::string::npos) break;
    from = end + 1;
  }
  return cards;
}

// The most memory a line asks, in GB ("1 GB (XP)/ 2 GB (Vista)": 2); 0 when it names none
double MemoryGb(const std::string& memory) {
  double most = 0;
  const std::string text = Lower(memory);
  for (std::size_t i = 0; i < text.size();) {
    if (!std::isdigit(static_cast<unsigned char>(text[i]))) {
      ++i;
      continue;
    }
    std::size_t end = i;
    while (end < text.size() && (std::isdigit(static_cast<unsigned char>(text[end])) || text[end] == '.' || text[end] == ','))
      ++end;
    std::string number = text.substr(i, end - i);
    std::replace(number.begin(), number.end(), ',', '.');
    std::size_t unit = end;
    while (unit < text.size() && text[unit] == ' ') ++unit;
    const bool gb = unit < text.size() && text[unit] == 'g';
    const bool mb = unit < text.size() && text[unit] == 'm';
    // the unit's letter alone or as GB / MB (not "GHz")
    const char after = unit + 1 < text.size() ? text[unit + 1] : ' ';
    if ((gb || mb) && (after == 'b' || !std::isalpha(static_cast<unsigned char>(after)))) {
      double value = std::atof(number.c_str());
      if (mb) value /= 1024;
      most = std::max(most, value);
    }
    i = end;
  }
  return most;
}


}  // namespace

std::string SteamRequirementsUrl(std::uint32_t app) {
  return "https://store.steampowered.com/api/appdetails?appids=" + std::to_string(app) + "&l=english";
}

MinimumRequirements ParseSteamRequirements(const std::string& body, std::uint32_t app) {
  MinimumRequirements minimum;
  const auto root = json::Parse(body);
  const auto* entry = root && root->is_object() ? root->Find(std::to_string(app)) : nullptr;
  const auto* data = entry && entry->is_object() ? entry->Find("data") : nullptr;
  const auto* pc = data && data->is_object() ? data->Find("pc_requirements") : nullptr;
  const auto* html = pc && pc->is_object() ? pc->Find("minimum") : nullptr;
  if (!html || !html->is_string()) return minimum;
  for (const auto& line : HtmlLines(html->text())) {
    const auto colon = line.find(':');
    if (colon != std::string::npos) Take(line.substr(0, colon), line.substr(colon + 1), &minimum);
  }
  return minimum;
}

std::string SteamDeckReportUrl(std::uint32_t app) {
  return "https://store.steampowered.com/saleaction/ajaxgetdeckappcompatibilityreport?nAppID=" + std::to_string(app) +
         "&l=english";
}

bool ParseDeckAntiCheat(const std::string& body) {
  const auto root = json::Parse(body);
  const auto* results = root && root->is_object() ? root->Find("results") : nullptr;
  if (!results || !results->is_object()) return false;
  for (const char* key : {"resolved_items", "steamos_resolved_items"}) {
    const auto* items = results->Find(key);
    if (!items || !items->is_array()) continue;
    for (const auto& item : items->array()) {
      const auto* token = item.is_object() ? item.Find("loc_token") : nullptr;
      if (token && token->is_string() && token->text().find("UnsupportedAntiCheat") != std::string::npos) return true;
    }
  }
  return false;
}

std::string GogRequirementsUrl(std::uint64_t product) {
  return "https://api.gog.com/v2/games/" + std::to_string(product) + "?locale=en-US";
}

MinimumRequirements ParseGogRequirements(const std::string& body) {
  MinimumRequirements minimum;
  const auto root = json::Parse(body);
  const auto* embedded = root && root->is_object() ? root->Find("_embedded") : nullptr;
  const auto* systems = embedded && embedded->is_object() ? embedded->Find("supportedOperatingSystems") : nullptr;
  if (!systems || !systems->is_array()) return minimum;
  for (const auto& system : systems->array()) {
    const auto* os = system.is_object() ? system.Find("operatingSystem") : nullptr;
    const auto* name = os && os->is_object() ? os->Find("name") : nullptr;
    if (!name || !name->is_string() || name->text() != "windows") continue;
    const auto* requirements = system.Find("systemRequirements");
    if (!requirements || !requirements->is_array()) continue;
    for (const auto& set : requirements->array()) {
      const auto* type = set.is_object() ? set.Find("type") : nullptr;
      if (!type || !type->is_string() || type->text() != "minimum") continue;
      const auto* items = set.Find("requirements");
      if (!items || !items->is_array()) continue;
      for (const auto& item : items->array()) {
        const auto* id = item.is_object() ? item.Find("id") : nullptr;
        const auto* description = item.is_object() ? item.Find("description") : nullptr;
        if (id && id->is_string() && description && description->is_string())
          Take(id->text() == "other" ? "notes" : id->text(), description->text(), &minimum);
      }
    }
  }
  return minimum;
}

int GraphicsScore(const std::string& name) { return SegmentScore(Clean(name)); }

GameFit JudgeFit(const MinimumRequirements& minimum, bool anticheat, std::uint32_t app) {
  GameFit fit;
  if (const auto* known = app ? KnownFitFor(app) : nullptr) {
    fit.judged = true;
    fit.warn = !known->runs;
    if (fit.warn) fit.reasons.push_back(known->why ? known->why : "was seen not to run on the console");
    return fit;
  }
  fit.judged = minimum.found || anticheat;
  if (anticheat) fit.reasons.push_back("uses kernel anti-cheat, which runs only on Windows itself");
  // the lowest card named: a game whose list allows a smaller card runs on that one
  int lowest = 0;
  std::string lowest_name;
  for (const auto& [card, score] : Cards(minimum.graphics))
    if (score && (!lowest || score < lowest)) lowest = score, lowest_name = card;
  if (lowest >= 220) fit.reasons.push_back("needs graphics like the " + lowest_name + " (a PS4 Pro is about an RX 470)");
  const auto directx = Words(minimum.directx), graphics = Words(minimum.graphics);
  const bool dx12 = std::find(directx.begin(), directx.end(), "12") != directx.end() || Follows(graphics, "dx", "12") ||
                    Follows(graphics, "directx", "12");
  if (dx12 && lowest >= 120) fit.reasons.push_back("needs DirectX 12");
  const double memory = MemoryGb(minimum.memory);
  if (memory > 8.01) {
    char gb[32];
    std::snprintf(gb, sizeof gb, "%g", memory);
    fit.reasons.push_back(std::string("needs ") + gb + " GB of memory (a PS4 gives a game about 5 GB)");
  }
  if (Follows(Words(minimum.processor + " " + minimum.notes), "avx", "2")) fit.reasons.push_back("needs a processor with AVX2");
  fit.warn = !fit.reasons.empty();
  return fit;
}

}  // namespace orbisdesk
