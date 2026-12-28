#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"

namespace VS::Content {
class DataStore;

inline constexpr ConverterVersion kEffectTemplatesConverter{
    .name = "effect-templates-json",
    .version = 1,
};
inline constexpr std::string_view kEffectTemplatesId = "effects.templates";
inline constexpr auto kEffectTemplatesPath = "effects/templates/library.json";
inline constexpr std::string_view kEffectTemplatesSchemaPath{
    "effects/templates/library.schema.json",
};

inline constexpr std::size_t kIntensityRows = 3;
inline constexpr std::size_t kTransparencyModes = 8;
// The ring template multiplies each row's intensity by all three channels.
struct RingIntensities {
  std::array<std::uint8_t, kIntensityRows> rows{};
  bool operator==(const RingIntensities&) const = default;
};
using RingPalette = std::array<RingIntensities, kTransparencyModes>;

struct EffectPoint {
  std::int16_t x{};
  std::int16_t y{};
  std::int16_t z{};
  bool operator==(const EffectPoint&) const = default;
};
inline constexpr std::size_t kProfileRows = 5;
inline constexpr std::size_t kProfileColumns = 16;
using EffectProfile = std::array<EffectPoint, kProfileRows * kProfileColumns>;

struct EffectMeshVertex {
  EffectPoint point{};
  std::uint16_t color{};
  bool operator==(const EffectMeshVertex&) const = default;
};

inline constexpr std::size_t kEffectMeshCorners = 3;
inline constexpr std::size_t kEffectMeshVertices = 10;
// Each UV selects a coordinate pair on the animated sprite, not a byte.
struct EffectMeshFace {
  std::array<std::uint8_t, kEffectMeshCorners> vertices{};
  std::array<std::uint8_t, kEffectMeshCorners> uvs{};
  bool operator==(const EffectMeshFace&) const = default;
};

struct EffectMesh {
  std::array<EffectMeshVertex, kEffectMeshVertices> vertices{};
  std::vector<EffectMeshFace> faces;
  bool operator==(const EffectMesh&) const = default;
};

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct EffectTemplates {
  std::map<std::string, RingPalette, std::less<>> palettes;
  std::map<std::string, EffectProfile, std::less<>> profiles;
  std::map<std::string, EffectMesh, std::less<>> meshes;
  bool operator==(const EffectTemplates&) const = default;
};

[[nodiscard]] std::expected<EffectTemplates, std::string> ParseEffectTemplates(
    std::span<const std::byte> text, std::string_view where);
[[nodiscard]] std::string FormatEffectTemplates(const EffectTemplates& library);
[[nodiscard]] std::string FormatEffectTemplatesSchema();
[[nodiscard]] std::expected<EffectTemplates, std::string> LoadEffectTemplates(
    const DataStore& store);
}  // namespace VS::Content
