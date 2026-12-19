#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "Items/ContainerTestModels.hpp"

namespace container_detail_helpers_tests::samples {
inline constexpr std::uint8_t kTitle = 7;
inline constexpr std::uint8_t kIcons = 8;
inline constexpr std::uint8_t kControls = 9;
inline constexpr std::uint8_t kOldPhase = 99;
inline constexpr int kOldTriangle = 0x12345678;
inline constexpr std::uint8_t kOldWeaponIndex = 91;
inline constexpr std::uint8_t kOldShieldIndex = 87;
inline constexpr std::uint8_t kReservedByte = 0xA5;
inline constexpr int kReservedHeader = 98;
inline constexpr int kReservedHeaderTail = 71;
inline constexpr std::int16_t kRetainedClassTotal = 1901;
inline constexpr std::uint8_t kUpdatedIcons = 77;
inline constexpr std::uint8_t kFlagOnlyGem = 128;
inline constexpr std::uint8_t kByteMax = 255;
inline constexpr std::uint16_t kHalfwordToken = 65535;
inline constexpr std::uint16_t kHighToken = 0x8001;
inline constexpr std::uint16_t kByteOverflowToken = 256;
inline constexpr std::size_t kMaxOrderRows = 256;
inline constexpr std::size_t kFlaggedGemIndex = 126;
inline constexpr std::uint8_t kInvalidGrip = 65;
inline constexpr std::size_t kMiscCategory = 6;
inline constexpr std::size_t kCursorBase = 0xA2;
inline constexpr int kClassAffinityPages = 3;
inline constexpr int kTypePage = 4;
inline constexpr int kBarsOut = 4;
inline constexpr std::uint8_t kHeaderWidth = 164;
inline constexpr int kOtherActiveRow = 3;
inline constexpr std::uint32_t kVariableDrawMode = 0xE100002D;
inline constexpr std::uint32_t kVariableColor = 0x66808080;
inline constexpr std::uint32_t kVariableSize = 12 | (12 << 16);
inline constexpr std::uint32_t kGlyphCell = 12;
inline constexpr std::uint32_t kClutBase = 0x3780;
inline constexpr std::uint32_t kClutBias = 0x34;
inline constexpr std::uint32_t kClutMask = 0x3F;
inline constexpr int kTabX = 0x22;
inline constexpr int kTabY = 0x30;
inline constexpr std::uint8_t kFinalSlideStep = 9;
inline constexpr std::size_t kCompleteClassPageSprites = 59;
inline constexpr auto kTabGlyphs = [] {
  constexpr std::array<std::uint8_t, 19> kGlyphs{12,  21, 10, 28, 28, 161, 10,
                                                 15,  15, 18, 23, 18, 29,  34,
                                                 161, 29, 34, 25, 14};
  return kGlyphs;
}();
inline constexpr auto kTabPalettes = [] {
  constexpr std::array<std::uint8_t, kTabGlyphs.size()> kPalettes{
      5, 5, 5, 5, 5, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 7, 7, 7, 7};
  return kPalettes;
}();
inline VS::Items::InventoryState WeaponState() {
  namespace model = container_test_models;
  auto state = model::SparseWeapon();
  auto& blade = state.blades.front().item;
  blade.definition = "blade.item-41";
  blade.attributes = {.strength = -8, .intelligence = 12};
  blade.damage_type = 0;
  blade.material = "material.iron";
  auto& grip = state.grips.front().item;
  grip.definition = "grip.item-100";
  grip.attributes = {.strength = 5};
  grip.types = {-7, 0, 0, 0};
  auto gem = model::Gem();
  gem.attributes = {.strength = 11};
  auto second = gem;
  second.definition = "gem.item-262";
  state.gems = {{190, second}, {191, gem}};
  auto& weapon = state.weapons.front().item;
  weapon.gems = {191, std::nullopt, 190};
  for (std::size_t i = 0; i < weapon.name.size(); ++i) {
    weapon.name[i] = static_cast<char>(i + 1);
  }
  return state;
}

inline VS::Items::InventoryState ShieldState() {
  namespace model = container_test_models;
  auto base = model::Shield().base;
  base.attributes = {.strength = 12};
  base.types = {-1, 2, -3, 4};
  base.material = "material.iron";
  auto gem = model::Gem();
  gem.attributes = {.strength = -9};
  auto second = gem;
  second.definition = "gem.item-262";
  VS::Items::InventoryState state;
  state.gems = {{126, gem}, {127, second}};
  state.shields.push_back(
      {31, {.base = base, .gems = {126, std::nullopt, 127}}});
  return state;
}
}  // namespace container_detail_helpers_tests::samples
