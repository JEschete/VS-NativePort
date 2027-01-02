#include "Platform/Enhancements.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Platform/AtomicFile.hpp"
#include "Platform/Paths.hpp"
#include "nlohmann/json.hpp"

namespace VS::Platform {

namespace {

using Json = nlohmann::ordered_json;

constexpr std::string_view kChannel = "enhancement";
constexpr int kPreferencesVersion = 1;
constexpr int kJsonIndent = 2;
constexpr std::size_t kMaximumFileBytes = std::size_t{64} * 1024;
constexpr std::streamsize kReadChunkBytes = 4096;

constexpr DisplayChoice kWindow[]{
    {"windowed", "Windowed"},
    {"fullscreen", "Fullscreen"},
    {"borderless", "Borderless fullscreen"},
};
constexpr DisplayChoice kScale[]{
    {"off", "1x (original)"},
    {"2x", "2x"},
    {"3x", "3x"},
    {"4x", "4x"},
    {"6x", "6x"},
    {"9x", "9x (2160p)"},
};
constexpr DisplayChoice kRoomDetail[]{{"off", "Original"}, {"high", "High"}};
constexpr DisplayChoice kStability[]{{"off", "Original"}, {"on", "Stable"}};
constexpr DisplayChoice kSceneEdges[]{{"off", "Soft"}, {"sharp", "Sharp"}};
constexpr DisplayChoice kLoading[]{{"off", "Original"}, {"black", "Black"}};
constexpr DisplayChoice kSceneModes[]{
    {"off", "Authored (4:3)"},
    {"on", "Wide"},
};
constexpr DisplayChoice kFilter[]{
    {"off", "Nearest"},
    {"auto", "Auto"},
    {"linear", "Linear"},
};
constexpr DisplayChoice kInterface[]{
    {"off", "Original"},
    {"safe", "Safe"},
    {"compact", "Compact"},
};
constexpr DisplayChoice kSync[]{{"on", "On"}, {"off", "Off"}};
constexpr DisplayChoice kPacing[]{
    {"off", "No extra cap"}, {"60", "60 FPS"},   {"90", "90 FPS"},
    {"120", "120 FPS"},      {"144", "144 FPS"}, {"165", "165 FPS"},
    {"240", "240 FPS"},      {"vrr", "VRR cap"},
};
constexpr DisplayChoice kCadence[]{{"off", "Original"}, {"on", "Smooth"}};
constexpr DisplayChoice kAnisotropy[]{
    {"off", "Off"},
    {"2x", "2x"},
    {"4x", "4x"},
};
constexpr DisplayChoice kToggle[]{{"off", "Off"}, {"on", "On"}};
constexpr DisplayChoice kFieldFit[]{{"off", "Original"}, {"fill", "Fill"}};
constexpr DisplayChoice kAspect[]{
    {"off", "4:3 (original)"},
    {"16:9", "16:9"},
    {"16:10", "16:10"},
    {"21:9", "21:9"},
};
constexpr DisplaySetting kDisplay[]{
    {"window-mode", "Window", kWindow},
    {"aspect-ratio", "Aspect ratio", kAspect},
    {"field-fit", "16:9 field fit", kFieldFit},
    {"wide-scenes", "In-engine scenes", kSceneModes},
    {"scene-edges", "Scene edges", kSceneEdges},
    {"room-loading", "Room loading", kLoading},
    {"resolution-scale", "Resolution Scaling", kScale},
    {"room-detail", "Room detail", kRoomDetail},
    {"texture-stability", "Geometry Stability", kStability},
    {"image-filtering", "Filter", kFilter},
    {"edge-smoothing", "Antialiasing", kToggle},
    {"anisotropy", "Anisotropy", kAnisotropy},
    {"crt", "CRT display", kToggle},
    {"hd-text", "HD text", kToggle},
    {"interface-scale", "UI size", kInterface},
    {"vsync", "VSync", kSync},
    {"frame-pacing", "Frame limit", kPacing},
    {"frame-interpolation", "Frame rate", kCadence},
    {"frame-stats", "Frame stats", kToggle},
};

constexpr EnhancementFeature Improvement(
    std::string_view id, std::uint16_t issue,
    EnhancementAvailability availability = EnhancementAvailability::kPlanned) {
  return {.id = id,
          .issue = issue,
          .category = EnhancementCategory::kImprovement,
          .availability = availability};
}

constexpr EnhancementFeature Mod(
    std::string_view id, std::uint16_t issue,
    EnhancementAvailability availability = EnhancementAvailability::kPlanned) {
  return {.id = id,
          .issue = issue,
          .category = EnhancementCategory::kMod,
          .availability = availability};
}

// #95 (timing) and #106 (chain input) are baseline correctness with no switch.
// Each #97 effect treatment gets its own row once that ticket names it.
constexpr std::array kPhaseTwo{
    Improvement("window-mode", 757, EnhancementAvailability::kApproved),
    Improvement("frame-interpolation", 89, EnhancementAvailability::kApproved),
    Improvement("widescreen", 90, EnhancementAvailability::kApproved),
    Improvement("resolution-scale", 91, EnhancementAvailability::kApproved),
    Improvement("room-detail", 761, EnhancementAvailability::kApproved),
    Improvement("texture-stability", 768, EnhancementAvailability::kApproved),
    Improvement("aspect-ratio", 92, EnhancementAvailability::kApproved),
    Improvement("field-fit", 797, EnhancementAvailability::kApproved),
    Improvement("wide-scenes", 767, EnhancementAvailability::kApproved),
    Improvement("scene-edges", 795, EnhancementAvailability::kApproved),
    Improvement("image-filtering", 93, EnhancementAvailability::kApproved),
    Improvement("edge-smoothing", 798, EnhancementAvailability::kApproved),
    Improvement("anisotropy", 799, EnhancementAvailability::kApproved),
    Improvement("crt", 802, EnhancementAvailability::kApproved),
    Improvement("hd-text", 810, EnhancementAvailability::kApproved),
    Improvement("vsync", 94, EnhancementAvailability::kApproved),
    Improvement("frame-pacing", 94, EnhancementAvailability::kApproved),
    Improvement("frame-stats", 801, EnhancementAvailability::kApproved),
    Improvement("loading-prefetch", 96, EnhancementAvailability::kApproved),
    Improvement("room-loading", 803, EnhancementAvailability::kApproved),
    Mod("control-remapping", 98, EnhancementAvailability::kApproved),
    Improvement("control-help", 99, EnhancementAvailability::kApproved),
    Improvement("device-prompts", 100, EnhancementAvailability::kApproved),
    Mod("stick-dead-zone", 101, EnhancementAvailability::kApproved),
    Mod("free-look", 102, EnhancementAvailability::kApproved),
    Mod("camera-speed", 102, EnhancementAvailability::kApproved),
    Mod("camera-invert", 102, EnhancementAvailability::kApproved),
    Mod("mouse-controls", 103, EnhancementAvailability::kApproved),
    Mod("boss-intro-skip", 804, EnhancementAvailability::kApproved),
    Mod("data-shortcut", 805, EnhancementAvailability::kApproved),
    Mod("quick-files", 806, EnhancementAvailability::kApproved),
    Improvement("controller-notices", 104, EnhancementAvailability::kApproved),
    Mod("background-input", 105, EnhancementAvailability::kApproved),
    Improvement("combat-meters", 107),
    Improvement("limb-feedback", 108),
    Mod("weapon-shortcut", 110, EnhancementAvailability::kApproved),
    Mod("armor-shortcut", 110, EnhancementAvailability::kApproved),
    Improvement("interface-scale", 114, EnhancementAvailability::kApproved),
    Improvement("hud-layout", 756, EnhancementAvailability::kApproved),
};

constexpr bool Approved(std::string_view id) {
  return std::ranges::any_of(kPhaseTwo, [id](const EnhancementFeature& row) {
    return row.id == id &&
           row.availability == EnhancementAvailability::kApproved;
  });
}
static_assert(
    !Approved("aspect-ratio") || Approved("widescreen"),
    "the shared aspect control requires widescreen approval (#90, #92)");

std::expected<std::string, std::string> ReadPreferencesText(
    const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) return std::unexpected("cannot open");
  std::string text;
  std::array<char, static_cast<std::size_t>(kReadChunkBytes)> chunk{};
  while (stream.read(chunk.data(), kReadChunkBytes) || stream.gcount() > 0) {
    text.append(chunk.data(), static_cast<std::size_t>(stream.gcount()));
    if (text.size() > kMaximumFileBytes) {
      return std::unexpected(
          std::format("larger than {} bytes", kMaximumFileBytes));
    }
  }
  if (stream.bad()) return std::unexpected("cannot read");
  return text;
}

}  // namespace

std::span<const EnhancementFeature> PhaseTwoEnhancements() { return kPhaseTwo; }

std::string_view EnhancementSourceName(EnhancementSource source) {
  switch (source) {
    case EnhancementSource::kPlayer:
      return "player";
    case EnhancementSource::kPreferences:
      return "preferences";
    case EnhancementSource::kDevelopment:
      return "development";
  }
  return {};
}

std::string_view EnhancementAvailabilityName(
    EnhancementAvailability availability) {
  switch (availability) {
    case EnhancementAvailability::kPlanned:
      return "planned";
    case EnhancementAvailability::kPreparation:
      return "preparation";
    case EnhancementAvailability::kApproved:
      return "approved";
  }
  return {};
}

EnhancementSettings::EnhancementSettings(
    bool development, std::span<const EnhancementFeature> fixtures)
    : development_(development) {
  const auto add = [this](const EnhancementFeature& feature) {
    if (feature.id.empty() || IndexOf(feature.id)) {
      throw std::invalid_argument(std::format(
          "enhancement \"{}\" is unnamed or registered twice", feature.id));
    }
    entries_.push_back(
        {.feature = feature, .modes = {}, .applier = {}, .mode = 0});
  };
  std::ranges::for_each(PhaseTwoEnhancements(), add);
  if (development_) std::ranges::for_each(fixtures, add);
}

std::optional<std::size_t> EnhancementSettings::IndexOf(
    std::string_view id) const {
  const auto found = std::ranges::find(
      entries_, id, [](const Entry& entry) { return entry.feature.id; });
  if (found == entries_.end()) return std::nullopt;
  return static_cast<std::size_t>(found - entries_.begin());
}

std::expected<void, std::string> EnhancementSettings::Attach(
    std::string_view id, std::vector<std::string> modes,
    EnhancementApplier applier) {
  const auto index = IndexOf(id);
  if (!index) return std::unexpected(std::format("unknown feature \"{}\"", id));
  Entry& entry = entries_[*index];
  if (entry.feature.availability == EnhancementAvailability::kPlanned) {
    return std::unexpected(
        std::format("\"{}\" is planned (#{})", id, entry.feature.issue));
  }
  if (entry.applier) {
    return std::unexpected(std::format("\"{}\" already has a consumer", id));
  }
  if (!applier || modes.size() < 2) {
    return std::unexpected(
        std::format("\"{}\" needs an applier, a base mode and another", id));
  }
  std::vector<std::string_view> seen;
  for (const auto& mode : modes) {
    if (mode.empty() || std::ranges::find(seen, mode) != seen.end()) {
      return std::unexpected(
          std::format("\"{}\" has an empty or repeated mode", id));
    }
    seen.emplace_back(mode);
  }
  entry.modes = std::move(modes);
  entry.applier = std::move(applier);
  entry.mode = 0;
  return {};
}

std::expected<void, std::string> EnhancementSettings::Admits(
    const Entry& entry, EnhancementSource source) const {
  const auto& feature = entry.feature;
  if (source == EnhancementSource::kDevelopment && !development_) {
    return std::unexpected("development switches are not part of this build");
  }
  switch (feature.availability) {
    case EnhancementAvailability::kPlanned:
      return std::unexpected(
          std::format("\"{}\" is planned (#{}) and cannot be switched",
                      feature.id, feature.issue));
    case EnhancementAvailability::kPreparation:
      if (source != EnhancementSource::kDevelopment) {
        return std::unexpected(std::format(
            "\"{}\" is in preparation (#{}); only development switches "
            "reach it",
            feature.id, feature.issue));
      }
      break;
    case EnhancementAvailability::kApproved:
      break;
  }
  if (!entry.applier) {
    return std::unexpected(std::format("\"{}\" has no consumer", feature.id));
  }
  return {};
}

std::expected<void, std::string> EnhancementSettings::Request(
    std::string_view id, std::string_view mode, EnhancementSource source) {
  const auto index = IndexOf(id);
  if (!index) return std::unexpected(std::format("unknown feature \"{}\"", id));
  const Entry& entry = entries_[*index];
  const auto admitted = Admits(entry, source);
  if (!admitted) return admitted;
  const auto found = std::ranges::find(entry.modes, mode);
  if (found == entry.modes.end()) {
    return std::unexpected(std::format("\"{}\" has no mode \"{}\"", id, mode));
  }
  const Pending request{
      .entry = *index,
      .mode = static_cast<std::size_t>(found - entry.modes.begin()),
      .source = source};
  const auto queued = std::ranges::find(pending_, *index, &Pending::entry);
  if (queued == pending_.end()) {
    pending_.push_back(request);
  } else {
    *queued = request;
  }
  return {};
}

std::vector<EnhancementChange> EnhancementSettings::ApplyPending() {
  std::vector<EnhancementChange> changes;
  for (const auto& request : std::exchange(pending_, {})) {
    Entry& entry = entries_[request.entry];
    if (request.mode == entry.mode) continue;
    EnhancementChange change{.id = std::string(entry.feature.id),
                             .from = entry.modes[entry.mode],
                             .to = entry.modes[request.mode],
                             .source = request.source,
                             .error = std::nullopt};
    try {
      if (auto applied = entry.applier(change.from, change.to); applied) {
        entry.mode = request.mode;
      } else {
        change.error = std::move(applied.error());
      }
    } catch (const std::exception& failure) {
      change.error = std::format("the consumer failed: {}", failure.what());
    }
    changes.push_back(std::move(change));
  }
  return changes;
}

std::string_view EnhancementSettings::Mode(std::string_view id) const {
  const auto index = IndexOf(id);
  if (!index || !entries_[*index].applier) return {};
  const Entry& entry = entries_[*index];
  return entry.modes[entry.mode];
}

bool EnhancementSettings::IsBase(std::string_view id) const {
  const auto index = IndexOf(id);
  return !index || entries_[*index].mode == 0;
}

std::span<const std::string> EnhancementSettings::PlayerModes(
    std::string_view id) const {
  const auto index = IndexOf(id);
  if (!index || !Admits(entries_[*index], EnhancementSource::kPlayer)) {
    return {};
  }
  return entries_[*index].modes;
}

namespace {
std::expected<Json, std::string> ParsePreferences(std::string_view text) {
  Json root;
  try {
    root = Json::parse(text);
  } catch (const Json::exception& error) {
    return std::unexpected(std::format("not valid JSON: {}", error.what()));
  }
  if (!root.is_object()) {
    return std::unexpected("not a JSON object");
  }
  const auto version = root.find("version");
  if (version == root.end() || !version->is_number_integer() ||
      version->get<std::int64_t>() != kPreferencesVersion) {
    return std::unexpected(
        std::format("\"version\" must be {}", kPreferencesVersion));
  }
  const auto features = root.find("features");
  if (features == root.end() || !features->is_object()) {
    return std::unexpected("\"features\" must map feature names to modes");
  }
  // Older v1 profiles enabled the retired in-game copy command.
  const auto transfer = features->find("card-import-export");
  if (transfer != features->end() &&
      (*transfer == "on" || *transfer == "off")) {
    features->erase(transfer);
  }
  return root;
}

std::expected<Json, std::string> ReadDisplayProfile(
    const std::filesystem::path& path) {
  std::error_code error;
  if (!std::filesystem::exists(path, error)) {
    if (error) return std::unexpected(error.message());
    return Json{{"version", kPreferencesVersion}, {"features", Json::object()}};
  }
  auto text = ReadPreferencesText(path);
  if (!text) return std::unexpected(text.error());
  auto root = ParsePreferences(*text);
  if (!root) return root;
  for (const auto& [id, mode] : root->at("features").items()) {
    if (!mode.is_string()) {
      return std::unexpected(std::format("Invalid mode for {}", id));
    }
    const auto option = std::ranges::find(kDisplay, id, &DisplaySetting::id);
    if (option != std::end(kDisplay) &&
        !std::ranges::contains(option->choices,
                               mode.get_ref<const std::string&>(),
                               &DisplayChoice::mode)) {
      return std::unexpected(std::format("Invalid display mode for {}", id));
    }
  }
  return root;
}
}  // namespace

std::vector<std::string> DisplayModes(std::string_view id) {
  const auto option = std::ranges::find(kDisplay, id, &DisplaySetting::id);
  if (option == std::end(kDisplay)) {
    throw std::logic_error("Unknown display setting");
  }
  std::vector<std::string> modes;
  for (const auto& choice : option->choices) modes.emplace_back(choice.mode);
  return modes;
}

std::expected<std::vector<DisplaySetting>, std::string> LoadDisplayPreferences(
    const std::filesystem::path& path) {
  auto root = ReadDisplayProfile(path);
  if (!root) return std::unexpected(root.error());
  const auto& features = root->at("features");
  std::vector<DisplaySetting> settings(std::begin(kDisplay),
                                       std::end(kDisplay));
  for (auto& setting : settings) {
    const auto saved = features.find(setting.id);
    if (saved == features.end()) continue;
    const auto choice =
        std::ranges::find(setting.choices, saved->get_ref<const std::string&>(),
                          &DisplayChoice::mode);
    setting.selected =
        static_cast<std::size_t>(choice - setting.choices.begin());
  }
  return settings;
}

std::vector<std::string> EnhancementSettings::RequestPreferences(
    std::string_view text) {
  auto parsed = ParsePreferences(text);
  if (!parsed) return {parsed.error()};
  const auto& root = *parsed;
  const auto& features = root.at("features");
  std::vector<std::string> problems;
  for (const auto& item : root.items()) {
    if (item.key() != "version" && item.key() != "features") {
      problems.push_back(
          std::format("unknown setting \"{}\" ignored", item.key()));
    }
  }
  for (const auto& [id, mode] : features.items()) {
    if (!mode.is_string()) {
      problems.push_back(
          std::format("\"{}\" ignored: its mode is not text", id));
      continue;
    }
    const auto requested = Request(id, mode.get_ref<const std::string&>(),
                                   EnhancementSource::kPreferences);
    if (!requested) {
      problems.push_back(
          std::format("\"{}\" ignored: {}", id, requested.error()));
    }
  }
  return problems;
}

std::string EnhancementSettings::FormatPreferences() const {
  Json features = Json::object();
  for (const auto& entry : entries_) {
    if (entry.feature.availability == EnhancementAvailability::kApproved &&
        entry.applier) {
      features[std::string(entry.feature.id)] = entry.modes[entry.mode];
    }
  }
  Json root = Json::object();
  root["version"] = kPreferencesVersion;
  root["features"] = std::move(features);
  return root.dump(kJsonIndent) + "\n";
}

std::vector<std::string> LoadEnhancementPreferences(
    EnhancementSettings& settings, const std::filesystem::path& path) {
  const auto text_path = PathText(path);
  std::vector<std::string> problems;
  std::error_code error;
  const bool exists = std::filesystem::exists(path, error);
  if (error) {
    problems.push_back(std::format("cannot check for it: {}", error.message()));
  } else if (!exists) {
    Core::LogInfo(kChannel,
                  "preferences {}: none; every feature is at its base",
                  text_path);
    return problems;
  } else if (auto text = ReadPreferencesText(path); !text) {
    problems.push_back(text.error());
  } else {
    problems = settings.RequestPreferences(*text);
  }
  for (const auto& problem : problems) {
    Core::LogWarn(kChannel, "preferences {}: {}", text_path, problem);
  }
  Core::LogInfo(kChannel, "preferences {}: read with {} problem(s)", text_path,
                problems.size());
  return problems;
}

namespace {
std::expected<void, std::string> WritePreferences(
    const std::filesystem::path& path, const std::string& text) {
  if (text.size() > kMaximumFileBytes) {
    return std::unexpected("Preferences file too large");
  }
  if (path.has_parent_path()) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
      return std::unexpected(
          std::format("cannot create its folder: {}", error.message()));
    }
  }
  return WriteFileAtomically(path, text);
}
}  // namespace

std::expected<void, std::string> SaveEnhancementPreferences(
    const EnhancementSettings& settings, const std::filesystem::path& path) {
  return WritePreferences(path, settings.FormatPreferences());
}

std::expected<void, std::string> SaveDisplayPreferences(
    const std::filesystem::path& path,
    std::span<const DisplaySetting> settings) {
  auto root = ReadDisplayProfile(path);
  if (!root) return std::unexpected(root.error());
  for (const auto& setting : settings) {
    const auto option =
        std::ranges::find(kDisplay, setting.id, &DisplaySetting::id);
    if (option == std::end(kDisplay) ||
        setting.selected >= option->choices.size()) {
      return std::unexpected("Invalid display selection");
    }
    root->at("features")[std::string(option->id)] =
        option->choices[setting.selected].mode;
  }
  return WritePreferences(path, root->dump(kJsonIndent) + "\n");
}

}  // namespace VS::Platform
