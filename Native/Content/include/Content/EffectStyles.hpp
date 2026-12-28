#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace VS::Content {
class DataStore;
inline constexpr std::string_view kEffectStylesId = "effects.styles";
inline constexpr auto kEffectStylesPath = "effects/templates/styles.json";
inline constexpr std::string_view kEffectStylesSchemaPath{
    "effects/templates/styles.schema.json",
};
inline constexpr auto kEffectStylesSource = "BATTLE/BATTLE.PRG";

struct TrailColor {
  std::uint8_t r{};
  std::uint8_t g{};
  std::uint8_t b{};
  bool operator==(const TrailColor&) const = default;
};

// Live curve selectors are biased by one: zero leaves the channel unkeyed.
struct ParticleColorCurves {
  std::uint8_t red{};
  std::uint8_t green{};
  std::uint8_t blue{};
  bool operator==(const ParticleColorCurves&) const = default;
};

struct ColorPresetEntry {
  ParticleColorCurves curves;
  std::uint32_t definition{};
  bool operator==(const ColorPresetEntry&) const = default;
};

inline constexpr std::size_t kTrailColors = 8;
inline constexpr std::size_t kDistortionColors = 7;
inline constexpr std::size_t kVariantCount = 4;
inline constexpr std::size_t kPresetCount = 7;
inline constexpr std::size_t kTableEntries = 5;
using PairedColorPreset = std::array<ParticleColorCurves, 2>;
using ColorPresetTable = std::array<ColorPresetEntry, kTableEntries>;

struct EffectStyles {
  std::array<TrailColor, kTrailColors> additive{};
  std::array<TrailColor, kDistortionColors> distortion{};
  std::array<std::uint8_t, kVariantCount> variants{};
  std::array<PairedColorPreset, kPresetCount> paired{};
  std::array<ColorPresetTable, kPresetCount> tables{};
  bool operator==(const EffectStyles&) const = default;
};

[[nodiscard]] std::expected<EffectStyles, std::string> ParseEffectStyles(
    std::span<const std::byte> text, std::string_view where);
[[nodiscard]] std::string FormatEffectStyles(const EffectStyles& styles);
[[nodiscard]] std::string FormatEffectStylesSchema();
[[nodiscard]] std::expected<EffectStyles, std::string> LoadEffectStyles(
    const DataStore& store);
}  // namespace VS::Content
