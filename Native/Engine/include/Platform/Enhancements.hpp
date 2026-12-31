#pragma once
// Phase 2 enhancements (#88, #605): one registry of the optional features, the
// gate that decides who may switch each one, and the queue that applies the
// switches at a host's safe point while the game runs. Every feature can go
// Off -> On -> Off -> On without a restart, and its base mode is the original
// game.
//
// A feature's consumer attaches its modes (the first is the base mode) and an
// applier. Request checks a switch at once and queues it; ApplyPending, called
// where the host can change state safely (Desktop: the start of a logical
// tick), runs the appliers in request order. A failed or throwing applier
// leaves the previous mode in force.
//
// Availability decides the sources that may switch a feature:
//   kPlanned      no consumer yet; nothing can switch it.
//   kPreparation  development and tests only: the development source of a
//                 development registry. Never saved.
//   kApproved     the player's controls and saved preferences as well.
// A feature becomes kApproved only by an owner decision on its ticket.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace VS::Input {
class BindingProfile;
class InputSystem;
}  // namespace VS::Input

namespace VS::Platform {

enum class EnhancementCategory : std::uint8_t {
  kImprovement,  // presentation or usability; the game itself is unchanged
  kMod,          // changes what the game does
  kFixture,      // development and test probes of the shared path
};

enum class EnhancementAvailability : std::uint8_t {
  kPlanned,
  kPreparation,
  kApproved,
};

enum class EnhancementSource : std::uint8_t {
  kPlayer,       // the in-game controls
  kPreferences,  // the saved preferences file
  kDevelopment,  // development routes and tests
};

struct EnhancementFeature {
  std::string_view id;
  std::uint16_t issue = 0;
  EnhancementCategory category = EnhancementCategory::kImprovement;
  EnhancementAvailability availability = EnhancementAvailability::kPlanned;
};

// The Phase 2 features of #88, one per independently switchable option.
std::span<const EnhancementFeature> PhaseTwoEnhancements();

std::string_view EnhancementSourceName(EnhancementSource source);
std::string_view EnhancementAvailabilityName(
    EnhancementAvailability availability);

// Moves a feature's consumer from one mode to another at the safe point.
using EnhancementApplier = std::function<std::expected<void, std::string>(
    std::string_view from, std::string_view to)>;

// One applied or failed switch. A failed switch keeps `from` in force.
struct EnhancementChange {
  std::string id;
  std::string from;
  std::string to;
  EnhancementSource source = EnhancementSource::kDevelopment;
  std::optional<std::string> error;
};

class EnhancementSettings {
 public:
  // `development` admits the development source and the fixtures, which are
  // dropped otherwise. A repeated id throws std::invalid_argument.
  explicit EnhancementSettings(
      bool development, std::span<const EnhancementFeature> fixtures = {});

  // Connects the feature's one consumer. Refuses an unknown or planned
  // feature, a second consumer, fewer than two modes and a repeated or empty
  // mode name.
  std::expected<void, std::string> Attach(std::string_view id,
                                          std::vector<std::string> modes,
                                          EnhancementApplier applier);

  // Checks a switch now and queues it for ApplyPending; a later request for
  // the same feature replaces the queued one.
  std::expected<void, std::string> Request(std::string_view id,
                                           std::string_view mode,
                                           EnhancementSource source);

  // Runs the queued switches in request order. A switch to the mode already
  // in force is dropped.
  std::vector<EnhancementChange> ApplyPending();

  [[nodiscard]] bool HasPending() const { return !pending_.empty(); }
  [[nodiscard]] bool Development() const { return development_; }

  // The mode in force; empty for an unknown feature or one with no consumer.
  [[nodiscard]] std::string_view Mode(std::string_view id) const;
  [[nodiscard]] std::span<const std::string> PlayerModes(
      std::string_view id) const;
  // False only while the feature's consumer holds a mode other than its base.
  [[nodiscard]] bool IsBase(std::string_view id) const;

  // Requests the modes a preferences file names through the preferences
  // source and returns its problems:
  //   {"version": 1, "features": {"<id>": "<mode>", ...}}
  // A malformed file is ignored as a whole and a refused entry alone, so a
  // stale or unavailable preference never switches anything.
  std::vector<std::string> RequestPreferences(std::string_view text);
  // The preferences file for the approved features that have consumers.
  [[nodiscard]] std::string FormatPreferences() const;

 private:
  struct Entry {
    EnhancementFeature feature;
    std::vector<std::string> modes;
    EnhancementApplier applier;
    std::size_t mode = 0;
  };
  struct Pending {
    std::size_t entry = 0;
    std::size_t mode = 0;
    EnhancementSource source = EnhancementSource::kDevelopment;
  };

  [[nodiscard]] std::optional<std::size_t> IndexOf(std::string_view id) const;
  [[nodiscard]] std::expected<void, std::string> Admits(
      const Entry& entry, EnhancementSource source) const;

  bool development_ = false;
  std::vector<Entry> entries_;
  std::vector<Pending> pending_;
};

struct EnhancementControls {
  EnhancementSettings& settings;
  std::string_view notice{};
  Input::BindingProfile* bindings = nullptr;
  const Input::InputSystem* input = nullptr;
};

struct DisplayChoice {
  std::string_view mode;
  std::string_view label;
};

struct DisplaySetting {
  std::string_view id;
  std::string_view label;
  std::span<const DisplayChoice> choices;
  std::size_t selected = 0;
};

// Desktop and the pre-launch editor share the same mode IDs and base values.
[[nodiscard]] std::vector<std::string> DisplayModes(std::string_view id);
[[nodiscard]] std::expected<std::vector<DisplaySetting>, std::string>
LoadDisplayPreferences(const std::filesystem::path& path);
[[nodiscard]] std::expected<void, std::string> SaveDisplayPreferences(
    const std::filesystem::path& path,
    std::span<const DisplaySetting> settings);

// Requests the preferences saved at `path`, logging its problems on the
// "enhancement" channel. A missing file leaves every feature at its base.
std::vector<std::string> LoadEnhancementPreferences(
    EnhancementSettings& settings, const std::filesystem::path& path);

// Replaces `path` with FormatPreferences() in one step.
std::expected<void, std::string> SaveEnhancementPreferences(
    const EnhancementSettings& settings, const std::filesystem::path& path);

}  // namespace VS::Platform
