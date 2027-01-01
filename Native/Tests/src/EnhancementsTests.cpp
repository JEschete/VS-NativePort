#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Items/GearShortcuts.hpp"
#include "Platform/Enhancements.hpp"

namespace {
namespace fs = std::filesystem;
namespace Platform = VS::Platform;
using Platform::EnhancementAvailability;
using Platform::EnhancementCategory;
using Platform::EnhancementChange;
using Platform::EnhancementFeature;
using Platform::EnhancementSettings;
using Platform::EnhancementSource;

constexpr EnhancementFeature kProbe{
    .id = "probe",
    .issue = 605,
    .category = EnhancementCategory::kFixture,
    .availability = EnhancementAvailability::kPreparation,
};
constexpr EnhancementFeature kOption{
    .id = "option",
    .issue = 605,
    .category = EnhancementCategory::kFixture,
    .availability = EnhancementAvailability::kApproved,
};
constexpr std::array kFixtures{kProbe, kOption};
constexpr std::string_view kSavedOption{
    "{\n  \"version\": 1,\n  \"features\": {\n    \"option\": \"on\"\n  }\n}\n",
};

// Records each switch its applier makes. Refuses the mode `refuse` and throws
// on "throw".
struct Consumer {
  std::vector<std::string> calls;
  std::string refuse;

  Platform::EnhancementApplier Applier() {
    return [this](std::string_view from,
                  std::string_view to) -> std::expected<void, std::string> {
      calls.push_back(std::format("{}>{}", from, to));
      if (to == "throw") throw std::runtime_error("consumer threw");
      if (to == refuse) return std::unexpected("refused");
      return {};
    };
  }
};

// Lists applied switches as "id from>to", adding " failed: <error>" where the
// previous mode stayed in force.
std::string Describe(const std::vector<EnhancementChange>& changes) {
  std::string text;
  for (const auto& change : changes) {
    if (!text.empty()) text += "; ";
    text += std::format("{} {}>{}", change.id, change.from, change.to);
    if (change.error) text += std::format(" failed: {}", *change.error);
  }
  return text;
}

// Requests one switch and applies it at once.
std::string Switch(EnhancementSettings& settings, std::string_view id,
                   std::string_view mode,
                   EnhancementSource source = EnhancementSource::kDevelopment) {
  const auto queued = settings.Request(id, mode, source);
  if (!queued) return std::format("refused: {}", queued.error());
  return Describe(settings.ApplyPending());
}

// A preferences path in a fresh folder that is removed afterwards.
class ScratchPreferences {
 public:
  ScratchPreferences()
      : folder_(
            fs::temp_directory_path() /
            std::format(
                "vs-native-enhancements-{}",
                std::chrono::steady_clock::now().time_since_epoch().count())) {}
  // NOLINTNEXTLINE(bugprone-exception-escape): error_code cleanup.
  ~ScratchPreferences() {
    std::error_code ignored;
    fs::remove_all(folder_, ignored);
  }
  ScratchPreferences(const ScratchPreferences&) = delete;
  ScratchPreferences& operator=(const ScratchPreferences&) = delete;

  [[nodiscard]] fs::path File() const {
    return folder_ / "config" / "enhancements.json";
  }

 private:
  fs::path folder_;
};

std::string ReadText(const fs::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

void WriteText(const fs::path& path, std::string_view text) {
  fs::create_directories(path.parent_path());
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << text;
}

}  // namespace

TEST_CASE("Gear v1 names migrate on edit and the eighth name survives restart",
          "[enhancements][gear]") {
  ScratchPreferences prefs;
  const auto file = prefs.File().parent_path() / "gear-shortcuts.json";
  WriteText(
      file,
      R"({"version":1,"weapons":[null,null,null,null],"shields":[null,null,null,null],"armor":[[null,null,null,null,null,null,null],null,null,null]})");
  VS::Items::GearBook gear;
  REQUIRE(gear.Open(file));
  REQUIRE(gear.HasSet(0));
  REQUIRE_FALSE(gear.HasSet(7));
  CHECK_FALSE(gear.Rename(7, "   "));
  REQUIRE(gear.Rename(7, "Frost Ward"));
  VS::Items::GearBook loaded;
  REQUIRE(loaded.Open(file));
  CHECK(loaded.Name(7) == "Frost Ward");
  CHECK(loaded.HasSet(0));
}

TEST_CASE("Gear options refuse broken sidecars and preserve the file",
          "[enhancements][gear]") {
  ScratchPreferences prefs;
  const auto file = prefs.File().parent_path() / "gear-shortcuts.json";
  WriteText(file, "{broken");
  VS::Items::GearShortcuts gear;
  CHECK_FALSE(gear.Configure(file, true, "off"));
  CHECK_FALSE(gear.Configure(file, false, "on"));
  CHECK_FALSE(gear.enabled);
  CHECK_FALSE(gear.armor);
  CHECK(ReadText(file) == "{broken");
}

TEST_CASE("Launcher display choices can be applied by Desktop on first launch",
          "[enhancements][display-preferences]") {
  ScratchPreferences prefs;
  auto rows = Platform::LoadDisplayPreferences(prefs.File());
  if (!rows) FAIL(rows.error());
  CHECK_FALSE(fs::exists(prefs.File()));
  EnhancementSettings desktop(false);
  Consumer display;
  for (auto& row : *rows) {
    REQUIRE(desktop.Attach(row.id, Platform::DisplayModes(row.id),
                           display.Applier()));
    row.selected = row.choices.size() - 1;
  }
  REQUIRE(Platform::SaveDisplayPreferences(prefs.File(), *rows));
  CHECK(Platform::LoadEnhancementPreferences(desktop, prefs.File()).empty());
  CHECK(desktop.ApplyPending().size() == rows->size());
  for (const auto& row : *rows) {
    CHECK(desktop.Mode(row.id) == row.choices.back().mode);
  }
}

TEST_CASE("Old card transfer profiles remain editable without a game command",
          "[enhancements][display-preferences]") {
  ScratchPreferences prefs;
  WriteText(
      prefs.File(),
      R"({"version":1,"features":{"card-import-export":"on","room-detail":"high","free-look":"on"}})");
  EnhancementSettings settings(false);
  Consumer consumer;
  REQUIRE(settings.Attach("room-detail", Platform::DisplayModes("room-detail"),
                          consumer.Applier()));
  REQUIRE(settings.Attach("free-look", {"off", "on"}, consumer.Applier()));
  REQUIRE(Platform::LoadEnhancementPreferences(settings, prefs.File()).empty());
  REQUIRE(settings.ApplyPending().size() == 2);
  CHECK(settings.Mode("room-detail") == "high");
  CHECK(settings.Mode("free-look") == "on");
  CHECK_FALSE(settings.FormatPreferences().contains("card-import-export"));
}

TEST_CASE("Launcher display saves preserve unrelated options",
          "[enhancements][display-preferences]") {
  ScratchPreferences prefs;
  WriteText(
      prefs.File(),
      R"({"version":1,"features":{"free-look":"on","window-mode":"fullscreen","hud-layout":"on","card-import-export":"off"}})");
  auto rows = Platform::LoadDisplayPreferences(prefs.File());
  if (!rows) FAIL(rows.error());
  const auto window =
      std::ranges::find(*rows, "window-mode", &Platform::DisplaySetting::id);
  if (window == rows->end()) FAIL("missing window mode");
  CHECK(window->choices[window->selected].mode == "fullscreen");
  window->selected = 0;
  REQUIRE(Platform::SaveDisplayPreferences(prefs.File(), *rows));
  const auto text = ReadText(prefs.File());
  CHECK(text.contains(R"("free-look": "on")"));
  CHECK(text.contains(R"("hud-layout": "on")"));
  CHECK(text.contains(R"("window-mode": "windowed")"));
  CHECK_FALSE(text.contains("card-import-export"));
}

TEST_CASE("Launcher refuses damage after opening the display dialog",
          "[enhancements][display-preferences]") {
  ScratchPreferences prefs;
  auto rows = Platform::LoadDisplayPreferences(prefs.File());
  if (!rows) FAIL(rows.error());
  WriteText(prefs.File(), "{broken");
  CHECK_FALSE(Platform::SaveDisplayPreferences(prefs.File(), *rows));
  CHECK(ReadText(prefs.File()) == "{broken");
}

TEST_CASE("An enhancement switches off, on, off and on without a restart",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  CHECK(settings.Mode("probe") == "off");
  CHECK(Switch(settings, "probe", "on") == "probe off>on");
  CHECK(settings.Mode("probe") == "on");
  CHECK(Switch(settings, "probe", "off") == "probe on>off");
  CHECK(Switch(settings, "probe", "on") == "probe off>on");
  CHECK(Switch(settings, "probe", "off") == "probe on>off");
  CHECK(settings.IsBase("probe"));
  CHECK(probe.calls ==
        std::vector<std::string>{"off>on", "on>off", "off>on", "on>off"});
}

TEST_CASE("Switches apply together and a refusal keeps only its own mode",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  Consumer option{.calls = {}, .refuse = "on"};
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  REQUIRE(settings.Request("probe", "on", EnhancementSource::kDevelopment));
  REQUIRE(settings.Request("option", "on", EnhancementSource::kPlayer));
  CHECK(Describe(settings.ApplyPending()) ==
        "probe off>on; option off>on failed: refused");
  CHECK(settings.Mode("probe") == "on");
  CHECK(settings.Mode("option") == "off");
  CHECK(Switch(settings, "probe", "off") == "probe on>off");
}

TEST_CASE("A throwing consumer keeps its previous mode", "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  REQUIRE(settings.Attach("probe", {"off", "on", "throw"}, probe.Applier()));
  CHECK(Switch(settings, "probe", "on") == "probe off>on");
  CHECK(Switch(settings, "probe", "throw") ==
        "probe on>throw failed: the consumer failed: consumer threw");
  CHECK(settings.Mode("probe") == "on");
  CHECK(Switch(settings, "probe", "off") == "probe on>off");
  CHECK(settings.IsBase("probe"));
}

TEST_CASE("A later request replaces a queued one before it applies",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Request("probe", "on", EnhancementSource::kDevelopment));
  CHECK(settings.Mode("probe") == "off");
  REQUIRE(settings.Request("probe", "off", EnhancementSource::kDevelopment));
  CHECK(settings.HasPending());
  CHECK(settings.ApplyPending().empty());
  CHECK_FALSE(settings.HasPending());
  CHECK(probe.calls.empty());
}

TEST_CASE("Attach refuses a consumer that could not switch", "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  CHECK_FALSE(settings.Attach("missing", {"off", "on"}, probe.Applier()));
  CHECK_FALSE(settings.Attach("probe", {"off"}, probe.Applier()));
  CHECK_FALSE(settings.Attach("probe", {"off", "off"}, probe.Applier()));
  CHECK_FALSE(settings.Attach("probe", {"off", ""}, probe.Applier()));
  CHECK_FALSE(settings.Attach("probe", {"off", "on"}, nullptr));
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  CHECK_FALSE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  CHECK(settings.Mode("probe") == "off");
}

TEST_CASE("A feature in preparation answers only development switches",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  Consumer option;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  CHECK(Switch(settings, "probe", "on", EnhancementSource::kPlayer)
            .contains("in preparation"));
  CHECK(Switch(settings, "probe", "on", EnhancementSource::kPreferences)
            .contains("in preparation"));
  CHECK(Switch(settings, "probe", "on") == "probe off>on");
  CHECK(Switch(settings, "option", "on", EnhancementSource::kPlayer) ==
        "option off>on");
  CHECK(Switch(settings, "option", "off", EnhancementSource::kPreferences) ==
        "option on>off");
  CHECK(Switch(settings, "missing", "on") ==
        R"(refused: unknown feature "missing")");
  CHECK(Switch(settings, "option", "sideways", EnhancementSource::kPlayer) ==
        R"(refused: "option" has no mode "sideways")");
}

TEST_CASE("The player package drops the fixtures and development switches",
          "[enhancements]") {
  EnhancementSettings player(false, kFixtures);
  Consumer probe;
  CHECK_FALSE(player.Development());
  CHECK_FALSE(player.Attach("probe", {"off", "on"}, probe.Applier()));
  CHECK(Switch(player, "probe", "on") == R"(refused: unknown feature "probe")");
  CHECK(Switch(player, "widescreen", "on") ==
        "refused: development switches are not part of this build");
  CHECK(player.Mode("probe").empty());
}

TEST_CASE("No source switches a planned feature", "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer consumer;
  for (const auto& feature : Platform::PhaseTwoEnhancements()) {
    if (feature.availability != EnhancementAvailability::kPlanned) continue;
    CAPTURE(feature.id);
    CHECK_FALSE(settings.Attach(feature.id, {"off", "on"}, consumer.Applier()));
    CHECK(Switch(settings, feature.id, "on", EnhancementSource::kPlayer)
              .contains("is planned"));
    CHECK(Switch(settings, feature.id, "on", EnhancementSource::kPreferences)
              .contains("is planned"));
    CHECK(Switch(settings, feature.id, "on").contains("is planned"));
    CHECK(settings.IsBase(feature.id));
  }
  CHECK(consumer.calls.empty());
}

TEST_CASE(
    "Display controls expose only attached player modes and keep failed "
    "choices out of saves",
    "[enhancements][pacing]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer consumer;
  CHECK(settings.PlayerModes("vsync").empty());
  REQUIRE(
      settings.Attach("vsync", {"on", "off", "broken"}, consumer.Applier()));
  REQUIRE(settings.Attach("probe", {"off", "on"}, consumer.Applier()));
  CHECK(settings.PlayerModes("probe").empty());
  CHECK(settings.PlayerModes("vsync").size() == 3);
  CHECK(Switch(settings, "vsync", "off", EnhancementSource::kPlayer) ==
        "vsync on>off");
  const auto saved = settings.FormatPreferences();
  consumer.refuse = "broken";
  CHECK(Switch(settings, "vsync", "broken", EnhancementSource::kPlayer)
            .contains("failed: refused"));
  CHECK(settings.FormatPreferences() == saved);
}

TEST_CASE("Stale saved options leave widescreen at its base",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  const auto problems = settings.RequestPreferences(
      R"({"version": 1, "features": {"widescreen": "on",
          "aspect-ratio": "16:9"}})");
  REQUIRE(problems.size() == 2);
  CHECK(problems[0].contains("widescreen"));
  CHECK(settings.ApplyPending().empty());
  CHECK(settings.IsBase("widescreen"));
  CHECK(settings.Mode("widescreen").empty());
  CHECK_FALSE(settings.FormatPreferences().contains("widescreen"));
}

TEST_CASE(
    "Only the shared aspect control can switch widescreen and restore 4:3",
    "[enhancements][aspect]") {
  EnhancementSettings settings(false);
  Consumer view;
  REQUIRE(settings.Attach(
      "aspect-ratio", Platform::DisplayModes("aspect-ratio"), view.Applier()));
  CHECK(settings.PlayerModes("widescreen").empty());
  CHECK_FALSE(settings.Request("widescreen", "on", EnhancementSource::kPlayer));
  CHECK(Switch(settings, "aspect-ratio", "16:9", EnhancementSource::kPlayer) ==
        "aspect-ratio off>16:9");
  const auto saved = settings.FormatPreferences();
  CHECK(Switch(settings, "aspect-ratio", "off", EnhancementSource::kPlayer) ==
        "aspect-ratio 16:9>off");
  CHECK(settings.RequestPreferences(saved).empty());
  REQUIRE(settings.ApplyPending().size() == 1);
  CHECK(settings.Mode("aspect-ratio") == "16:9");
}

TEST_CASE("Preferences switch approved features and ignore everything else",
          "[enhancements]") {
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  Consumer option;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  const auto problems = settings.RequestPreferences(R"({
      "version": 1,
      "features": {"option": "on", "probe": "on", "widescreen": "on",
                   "retired-feature": "on", "frame-pacing": 3},
      "colour": "blue"})");
  CHECK(problems.size() == 5);
  const auto changes = settings.ApplyPending();
  REQUIRE(changes.size() == 1);
  CHECK(changes[0].source == EnhancementSource::kPreferences);
  CHECK(Describe(changes) == "option off>on");
  CHECK(settings.IsBase("probe"));
  CHECK(settings.IsBase("widescreen"));
}

TEST_CASE("A malformed preferences file switches nothing", "[enhancements]") {
  for (const std::string_view text :
       {R"({)", R"([])", R"({"features": {"option": "on"}})",
        R"({"version": 2, "features": {"option": "on"}})",
        R"({"version": "1", "features": {"option": "on"}})",
        R"({"version": 1, "features": ["option"]})"}) {
    CAPTURE(text);
    EnhancementSettings settings(true, kFixtures);
    Consumer option;
    REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
    CHECK(settings.RequestPreferences(text).size() == 1);
    CHECK_FALSE(settings.HasPending());
  }
}

TEST_CASE("Saving writes only the approved features in force",
          "[enhancements]") {
  const ScratchPreferences scratch;
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  Consumer option;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  CHECK(Platform::LoadEnhancementPreferences(settings, scratch.File()).empty());
  CHECK(Switch(settings, "option", "on", EnhancementSource::kPlayer) ==
        "option off>on");
  CHECK(Switch(settings, "probe", "on") == "probe off>on");
  REQUIRE(Platform::SaveEnhancementPreferences(settings, scratch.File()));
  CHECK(ReadText(scratch.File()) == kSavedOption);
}

TEST_CASE("Saved preferences restore approved features after a restart",
          "[enhancements]") {
  const ScratchPreferences scratch;
  WriteText(scratch.File(), kSavedOption);
  EnhancementSettings settings(true, kFixtures);
  Consumer probe;
  Consumer option;
  REQUIRE(settings.Attach("probe", {"off", "on"}, probe.Applier()));
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  CHECK(Platform::LoadEnhancementPreferences(settings, scratch.File()).empty());
  CHECK(Describe(settings.ApplyPending()) == "option off>on");
  CHECK(settings.IsBase("probe"));
  CHECK(settings.FormatPreferences() == kSavedOption);
}

TEST_CASE("An oversized preferences file is ignored", "[enhancements]") {
  const ScratchPreferences scratch;
  constexpr std::size_t kOversizedBytes = std::size_t{65} * 1024;
  WriteText(scratch.File(), std::string(kOversizedBytes, ' '));
  EnhancementSettings settings(true, kFixtures);
  Consumer option;
  REQUIRE(settings.Attach("option", {"off", "on"}, option.Applier()));
  const auto problems =
      Platform::LoadEnhancementPreferences(settings, scratch.File());
  REQUIRE(problems.size() == 1);
  CHECK(problems.front().contains("larger than"));
  CHECK_FALSE(settings.HasPending());
}
