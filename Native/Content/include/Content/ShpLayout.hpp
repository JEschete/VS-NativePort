#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

namespace VS::Content {

inline constexpr std::size_t kShpLayoutBlockBytes = 0xE8;
inline constexpr std::size_t kShpTextureOverlayCount = 8;
inline constexpr std::size_t kShpTextureScrollCount = 4;
inline constexpr std::size_t kShpBattleSequenceCount = 12;
inline constexpr std::size_t kShpSpecialSequenceCount = 4;
inline constexpr std::size_t kShpReserved6bcCount = 4;
using ShpLayoutBlock = std::array<std::byte, kShpLayoutBlockBytes>;

struct ShpTextureOverlay {
  std::uint8_t x = 0;
  std::uint8_t y = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  bool operator==(const ShpTextureOverlay&) const = default;
};

struct ShpTextureCellOrigin {
  std::uint8_t x = 0;
  std::uint8_t y = 0;
  std::uint8_t columns = 0;
  std::uint8_t reserved3 = 0;
  bool operator==(const ShpTextureCellOrigin&) const = default;
};

struct ShpTextureScrollBounds {
  std::uint8_t x = 0;
  std::uint8_t y = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  std::uint8_t initial_step_x = 0;
  std::uint8_t initial_step_y = 0;
  bool bounces = false;
  std::uint8_t reserved_bits1 = 0;
  std::uint8_t interval = 0;
  bool operator==(const ShpTextureScrollBounds&) const = default;
};

struct ShpLayout {
  std::array<ShpTextureOverlay, kShpTextureOverlayCount> texture_overlays{};
  std::array<ShpTextureCellOrigin, 2> texture_cell_origins{};
  std::array<ShpTextureScrollBounds, kShpTextureScrollCount>
      texture_scroll_bounds{};
  std::uint16_t collision_radius = 0;
  std::uint16_t collision_height = 0;
  std::uint16_t occupancy_radius = 0;
  std::uint16_t occupancy_height = 0;
  std::uint16_t reserved644 = 0;
  std::uint16_t target_point_height = 0;
  std::uint16_t reserved648 = 0;
  bool floor_lit = false;
  std::uint16_t reserved648_bits17 = 0;
  std::uint16_t shadow_radius = 0;
  // The shadow's resting scale along z and x, 8192 for full size
  // (ModelGeometry.cpp ShadowColumnScale).
  std::uint16_t shadow_scale_z = 0;
  std::uint16_t shadow_scale_x = 0;
  std::uint16_t reserved652 = 0;
  std::uint16_t reserved654 = 0;
  std::uint16_t menu_camera_distance = 0;
  std::uint16_t reserved658 = 0;
  std::int16_t anchor_height = 0;
  std::int32_t reserved65c = 0;
  std::int32_t reserved660 = 0;
  // Import provenance only; native bank selection uses sequence_bank_ids.
  // Index = the battle slot (kShpBattleSlotKeys: the weapon category held)
  // or the special slot (the action's special number - 1).
  std::array<std::uint32_t, kShpBattleSequenceCount> battle_sequence_lbas{};
  std::array<std::uint16_t, kShpBattleSequenceCount> battle_sequence_sizes{};
  std::array<std::uint32_t, kShpSpecialSequenceCount> special_sequence_lbas{};
  std::array<std::int32_t, kShpReserved6bcCount> reserved6bc{};
  std::array<std::uint16_t, kShpSpecialSequenceCount> special_sequence_sizes{};
  std::array<std::int32_t, 2> reserved6d4{};
  bool operator==(const ShpLayout&) const = default;
};

[[nodiscard]] std::expected<void, std::string> ValidateShpLayout(
    const ShpLayout& layout);

// Offline source import/reconstruction, not the native JSON reader.
[[nodiscard]] std::expected<ShpLayout, std::string> DecodeShpLayout(
    std::span<const std::byte> bytes);
[[nodiscard]] std::expected<ShpLayoutBlock, std::string> EncodeShpLayout(
    const ShpLayout& layout);

}  // namespace VS::Content
