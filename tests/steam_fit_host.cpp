// SPDX-License-Identifier: GPL-3.0-or-later
// The install page's "probably won't run on a PS4" (native/steam/steam_fit.cpp): requirements read from Steam's and
// GOG's answers (shaped as theirs were on 2026-12-30), the Deck report's anti-cheat, and the verdicts, with the games
// known to run on the console kept off the warning.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "steam_fit.h"

using namespace orbisdesk;

#define CHECK(x)                                                    \
  do {                                                              \
    if (!(x)) {                                                     \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
      std::exit(1);                                                 \
    }                                                               \
  } while (0)

namespace {
std::string SteamBody(std::uint32_t app, const std::string& minimum_html) {
  std::string escaped;
  for (const char c : minimum_html) escaped += c == '"' ? std::string("\\\"") : std::string(1, c);
  return "{\"" + std::to_string(app) + "\":{\"success\":true,\"data\":{\"name\":\"x\",\"pc_requirements\":{\"minimum\":\"" +
         escaped + "\",\"recommended\":\"<strong>Recommended:</strong>\"}}}}";
}
std::string Steam(const char* processor, const char* memory, const char* graphics, const char* directx) {
  return std::string("<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li>Requires a 64-bit processor and operating "
                     "system<br></li><li><strong>OS:</strong> 64-bit Windows 10<br></li><li><strong>Processor:</strong> ") +
         processor + "<br></li><li><strong>Memory:</strong> " + memory + "<br></li><li><strong>Graphics:</strong> " +
         graphics + "<br></li>" + (directx ? std::string("<li><strong>DirectX:</strong> ") + directx + "<br></li>" : "") +
         "<li><strong>Storage:</strong> 70 GB available space</li></ul>";
}
GameFit Judge(std::uint32_t app, const char* processor, const char* memory, const char* graphics, const char* directx,
              bool anticheat = false) {
  const auto minimum = ParseSteamRequirements(SteamBody(app, Steam(processor, memory, graphics, directx)), app);
  CHECK(minimum.found);
  return JudgeFit(minimum, anticheat, app);
}
}  // namespace

int main() {
  // the cards, a GTX 750 Ti being 100
  CHECK(GraphicsScore("GeForce GTX 750 Ti") == 100);
  CHECK(GraphicsScore("NVIDIA GeForce® GTX 1060 6GB") == 230);
  CHECK(GraphicsScore("Radeon RX 580 8GB") == 250);
  CHECK(GraphicsScore("AMD Radeon HD 7870 2GB") == 150);
  CHECK(GraphicsScore("Intel HD 4000") == 40);
  CHECK(GraphicsScore("Arc A380") == 170);
  CHECK(GraphicsScore("RTX 2060") == 320);
  CHECK(GraphicsScore("R9 280X") == 0 || GraphicsScore("R9 280") == 180);
  CHECK(GraphicsScore("NVIDIA 9800 GT 1GB") == 30);
  CHECK(GraphicsScore("128 MB") == 0);

  // Cyberpunk 2077: memory, DirectX 12 beside a named card; the Arc A380 keeps the card itself under the line
  auto fit = Judge(1091500, "Core i7-6700 or Ryzen 5 1600", "12 GB RAM",
                   "GeForce GTX 1060 6GB or Radeon RX 580 8GB or Arc A380", "Version 12");
  CHECK(fit.judged && fit.warn && fit.reasons.size() == 2);
  CHECK(fit.reasons[0] == "needs DirectX 12" && fit.reasons[1].find("12 GB of memory") != std::string::npos);
  // Blue Prince: 16 GB and a GTX 1060 / RX 580
  fit = Judge(1569580, "i5-2300/Ryzen 3 1200", "16 GB RAM", "NVIDIA GeForce GTX 1060/AMD RX580", "Version 11");
  CHECK(fit.warn && fit.reasons.size() == 2 && fit.reasons[0].find("GTX 1060") != std::string::npos);
  // runs on the console: Deep Rock Galactic (6 GB), Hollow Knight, Skyrim SE (8 GB, a known game too)
  CHECK(!Judge(548430, "Intel i5, 3rd gen", "6 GB RAM", "NVIDIA GeForce GTX 660 or AMD Radeon HD 7870", "Version 11").warn);
  CHECK(!Judge(367520, "Intel Core i3-3240, AMD FX-4300", "4 GB RAM",
               "GeForce GTX 560 Ti (1GB), Radeon HD 7750 (1GB)", "Version 10").warn);
  CHECK(!Judge(489830, "Intel i5-750", "8 GB RAM", "NVIDIA GTX 470 1GB /AMD HD 7870 2GB", nullptr).warn);
  // DELTARUNE says DirectX 12 with no card named: no warning (and it is a known game that runs)
  CHECK(!Judge(1671210, "-", "2 GB RAM", "128 MB", "Version 12").warn);
  CHECK(!Judge(1, "-", "2 GB RAM", "128 MB", "Version 12").warn);
  // a known game decides over its requirements
  fit = Judge(489830, "x", "32 GB RAM", "RTX 4090", "Version 12", true);
  CHECK(fit.judged && !fit.warn);
  // AVX2, MB, the larger of two memories, and anti-cheat
  CHECK(Judge(2, "Intel Core i5 with AVX2 support", "4 GB RAM", "GTX 660", "Version 11").warn);
  CHECK(!Judge(3, "Pentium 4", "512 MB", "GeForce 2", "9.0c").warn);
  CHECK(!Judge(4, "x", "1 GB (XP)/ 2 GB (Vista)", "x", nullptr).warn);
  fit = Judge(1172470, "Intel Core i3 6300", "6 GB RAM", "AMD Radeon HD 7790 (2 GB), NVIDIA GeForce GTX 950", "Version 12", true);
  CHECK(fit.warn && fit.reasons.size() == 1 && fit.reasons[0].find("anti-cheat") != std::string::npos);

  // no requirements: not judged, no warning
  CHECK(!ParseSteamRequirements("{\"5\":{\"success\":true,\"data\":{\"pc_requirements\":[]}}}", 5).found);
  CHECK(!ParseSteamRequirements("not json", 5).found);
  CHECK(!JudgeFit({}, false, 5).judged);

  // the Deck report
  CHECK(ParseDeckAntiCheat("{\"success\":1,\"results\":{\"resolved_items\":[{\"display_type\":2,\"loc_token\":"
                           "\"#SteamDeckVerified_TestResult_UnsupportedAntiCheat_Other\"}]}}"));
  CHECK(!ParseDeckAntiCheat("{\"success\":1,\"results\":{\"resolved_items\":[{\"display_type\":4,\"loc_token\":"
                            "\"#SteamDeckVerified_TestResult_DefaultConfigurationIsPerformant\"}]}}"));

  // GOG: the Windows minimum, not the recommended nor another system's
  const std::string gog =
      "{\"_embedded\":{\"supportedOperatingSystems\":[{\"operatingSystem\":{\"name\":\"osx\"},\"systemRequirements\":"
      "[{\"type\":\"minimum\",\"requirements\":[{\"id\":\"memory\",\"description\":\"32 GB RAM\"}]}]},"
      "{\"operatingSystem\":{\"name\":\"windows\"},\"systemRequirements\":[{\"type\":\"minimum\",\"requirements\":["
      "{\"id\":\"system\",\"description\":\"64-bit Windows 10/11\"},{\"id\":\"memory\",\"description\":\"6 GB RAM\"},"
      "{\"id\":\"graphics\",\"description\":\"Nvidia GPU GeForce GTX 660 / AMD GPU Radeon HD 7870\"},"
      "{\"id\":\"directx\",\"description\":\"11\"}]},{\"type\":\"recommended\",\"requirements\":["
      "{\"id\":\"memory\",\"description\":\"16 GB RAM\"},{\"id\":\"directx\",\"description\":\"12\"}]}]}]}}";
  const auto minimum = ParseGogRequirements(gog);
  CHECK(minimum.found && minimum.memory == "6 GB RAM" && minimum.directx == "11");
  CHECK(!JudgeFit(minimum, false, 0).warn);
  std::puts("game fit: ok");
  return 0;
}
