#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Ai/ActorSettings.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace VS::test_support {

// The AI settings tables of a BATTLE.PRG image, at the offsets the enemy AI
// importer reads.
[[nodiscard]] inline Battle::Ai::ActorAiSettingsTables SourceSettingsTables(
    std::span<const std::byte> bytes) {
  if (bytes.size() < 0x88FDC) FAIL("missing source AI tables");
  Battle::Ai::ActorAiSettingsTables tables;
  for (std::size_t index = 0; index < tables.wander_presets.size(); ++index) {
    const auto periods = LittleWord(bytes, 0x143C + index * 6);
    tables.wander_presets[index] = {
        .move_period = static_cast<std::uint16_t>(periods),
        .rest_period = static_cast<std::uint16_t>(periods >> 16U),
        .rate = std::to_integer<std::uint8_t>(bytes[0x1440 + index * 6])};
    tables.perception_ranges_squared[index] =
        LittleWord(bytes, 0x141C + index * 4);
  }
  for (std::size_t index = 0; index < tables.view_angles.size(); ++index) {
    tables.view_angles[index] =
        static_cast<std::uint16_t>(LittleWord(bytes, 0x88FB8 + index * 4));
    tables.step_heights[index] =
        static_cast<std::uint16_t>(LittleWord(bytes, 0x88FC8 + index * 4));
    tables.facing_delay_scales[index] =
        std::to_integer<std::uint8_t>(bytes[0x88FD8 + index]);
    tables.terrain_reject_masks[index] =
        std::to_integer<std::uint8_t>(bytes[0x1418 + index]);
  }
  return tables;
}

}  // namespace VS::test_support
