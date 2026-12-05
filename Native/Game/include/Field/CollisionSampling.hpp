#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Content/RoomNavigation.hpp"

// The room collision map's height samples. The runtime builds them from the
// room's typed collision records (Content::RoomCollision); the MPD collision
// section decoder (an 8-byte width/height/origin/cell-count header, a floor
// and a ceiling descriptor per tile, then 4x4 signed sample patterns) stays
// for the legacy readers and reads checked bytes, so a short or malformed map
// reports no height instead of reading past it.
namespace VS::Field {
struct CollisionMapHeader {
  std::int16_t width = 0;
  std::int16_t height = 0;
  std::int16_t height_origin = 0;
  std::int16_t cell_count = 0;
};

inline constexpr std::uint8_t kCollisionHeightInvalid = 0x80;
inline constexpr std::uint8_t kCollisionHeightValueMask = 0x7F;
inline constexpr int kCollisionFloorLayer = 0;
inline constexpr int kCollisionCeilingLayer = 1;
inline constexpr std::size_t kCollisionSamplesPerTile = 16;

// Returns a sample's height code (func_80099514): the low 7 bits hold the
// height and bit 7 the pattern's no-floor bit. A sample or layer outside the
// map returns kCollisionHeightInvalid.
[[nodiscard]] std::uint8_t SampleCollisionHeightCode(
    std::span<const std::byte> collision_map, std::uint32_t sample_x,
    int sample_z, int layer);

// Owned native samples; queries retain no source storage. A default map has
// no header: every height reads as off the grid.
class CollisionHeightMap {
 public:
  // The room's samples, refused when the grid, its tile count or the height
  // origin does not fit the 16-bit header or a layer does not hold 16 samples
  // per tile.
  [[nodiscard]] static std::expected<CollisionHeightMap, std::string>
  FromRecords(const Content::RoomCollision& collision);

  [[nodiscard]] const std::optional<CollisionMapHeader>& Header() const {
    return header_;
  }
  [[nodiscard]] std::uint8_t Sample(std::uint32_t sample_x, int sample_z,
                                    int layer) const;
  // Packed floor height at world coordinates; INT16_MIN off the map.
  [[nodiscard]] std::int16_t FloorHeight(std::int32_t world_x,
                                         std::int32_t world_z) const;
  [[nodiscard]] std::int16_t SmoothFloorHeight(std::int32_t world_x,
                                               std::int32_t world_z) const;
  [[nodiscard]] std::int16_t CeilingHeight(std::int32_t world_x,
                                           std::int32_t world_z) const;

 private:
  std::optional<CollisionMapHeader> header_;
  std::vector<std::array<std::uint8_t, kCollisionSamplesPerTile>> tiles_;
};
}  // namespace VS::Field
