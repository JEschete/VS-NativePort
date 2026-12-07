#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/JsonText.hpp"

namespace VS::Content {

inline constexpr std::string_view kZoneSchema = "vs.zone";
inline constexpr std::uint32_t kZoneSchemaVersion = 1;

struct ZoneDefinition {
  std::string id;
  std::vector<std::string> rooms;
  std::vector<std::string> enemies;
  std::vector<std::string> textures;
  std::vector<std::string> palettes;
  std::optional<std::string> music;
  std::optional<std::string> wave_bank;
  bool operator==(const ZoneDefinition&) const = default;
};

enum class ZoneReferenceKind : std::uint8_t {
  kRoom,
  kEnemy,
  kTexture,
  kPalette,
  kMusic,
  kWaveBank,
};

// The producer validates the referenced resource, not just its name. Music
// and wave banks are separate resources even when imported from one selector.
using ZoneReferenceResolver =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped callback alias.
    std::function<std::expected<void, std::string>(ZoneReferenceKind kind,
                                                   std::string_view id)>;

[[nodiscard]] std::expected<JsonDocument, std::string> ZoneJson(
    const ZoneDefinition& zone);

// Membership order is retained for stable authoring, never used as identity
// or an upload slot. No original file or legacy encoder is needed.
[[nodiscard]] std::expected<ZoneDefinition, std::string> ZoneOf(
    const JsonDocument& json, const ZoneReferenceResolver& resolve,
    std::string_view where);

}  // namespace VS::Content
