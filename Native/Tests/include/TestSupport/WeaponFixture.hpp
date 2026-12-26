#pragma once

#include <cstddef>
#include <cstdint>

#include "Content/WepFile.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace VS::test_support::weapon {
inline constexpr std::uint8_t kRootParent = 0x2F;
inline constexpr std::uint8_t kSampleWidthByte = 4;  // 8 pixels wide
inline constexpr std::int16_t kQuarterTurn = 1024;   // 4096ths of a turn

inline Content::ShpBone Bone(std::int32_t length, std::uint8_t parent) {
  Content::ShpBone bone;
  bone.length = length;
  bone.parent = parent;
  return bone;
}

inline Content::WepTexture SampleTexture() {
  Content::WepTexture texture;
  texture.width_byte = kSampleWidthByte;
  texture.palette_words = Content::kWepSinglePaletteWords;
  for (std::size_t word = 0; word < texture.HandleWords(); ++word) {
    texture.handle.push_back(static_cast<std::uint16_t>(0x8000U | word));
  }
  for (std::size_t material = 0; material < Content::kWepMaterialCount;
       ++material) {
    for (std::size_t word = 0; word < texture.MaterialWords(); ++word) {
      texture.materials.at(material).push_back(
          static_cast<std::uint16_t>(0x4000U | (material << 8U) | word));
    }
  }
  const std::size_t pixels =
      std::size_t{texture.Width()} * Content::kWepTextureRows;
  for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
    texture.pixels.push_back(
        static_cast<std::uint8_t>(pixel % texture.palette_words));
  }
  return texture;
}

// A weapon of three bones, two turned, with fields set to values the
// encoder must keep.
inline Content::WepFile SampleWep() {
  constexpr std::int16_t kReserved6 = 7;
  Content::WepFile wep;
  wep.limb_ranges.front() = 1;  // body part 0 holds the triangle
  wep.bones = {Bone(0, kRootParent), Bone(-100, 0), Bone(-50, 1)};
  wep.bones.at(1).tag = 2;
  wep.bones.at(2).reserved13 = {7, 8, 9};
  wep.groups = {{.bone = 1, .end = 3}, {.bone = 2, .end = 6}};
  wep.vertices = {{.x = 1, .y = -2, .z = 3},   {.x = -4, .y = 5, .z = -6},
                  {.x = 7, .y = 8, .z = 9},    {.x = -10, .y = 11, .z = 12},
                  {.x = 13, .y = 14, .z = 15}, {.x = 16, .y = 17, .z = -18}};
  constexpr std::uint8_t kFlags = 0x75;
  wep.parts.at(0) = {
      Polygon({.corners = 3, .flags = kFlags, .extra = 9, .first = 0})};
  wep.parts.at(1) = {
      Polygon({.corners = 4, .flags = 1, .extra = 2, .first = 1})};
  wep.parts.at(2) = {
      Polygon({.corners = 3, .flags = 0, .extra = 3, .first = 3})};
  wep.texture = SampleTexture();
  wep.rotations = {
      {.x = 0, .y = 0, .z = 0, .reserved6 = kReserved6},
      {.x = 0, .y = 0, .z = kQuarterTurn, .reserved6 = kReserved6},
      {.x = kQuarterTurn, .y = 0, .z = kQuarterTurn, .reserved6 = kReserved6}};
  return wep;
}
}  // namespace VS::test_support::weapon
