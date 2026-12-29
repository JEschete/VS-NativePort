#pragma once
// The globals a live text-box update reads and writes, restored when a test
// ends. Shared by the text-box update and scene-notification live tests.

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

#include "Battle/Hud.hpp"
#include "Content/ModuleData.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/TextBox.hpp"
#include "State/Timers.hpp"

namespace text_box_tests {
struct HeaderArt {
  equipment_detail_tests::ArrayRestore<std::int32_t,
                                       VS::Menu::kInformationHeaderCount>
      positions{VS::Menu::informationHeaderPositions};
  equipment_detail_tests::ArrayRestore<std::uint32_t,
                                       VS::Menu::kInformationHeaderCount>
      textures{VS::Menu::kInformationHeaderSpriteWords};

  HeaderArt() {
    std::ifstream stream(R"(Native\data\disc\BATTLE\BATTLE.PRG)",
                         std::ios::binary);
    if (!stream) throw std::runtime_error("Missing information header image");
    const std::vector<unsigned char> image{
        std::istreambuf_iterator<char>(stream), {}};
    const auto entries = VS::Content::ModuleDataEntries();
    for (void* owner :
         {static_cast<void*>(VS::Menu::informationHeaderPositions),
          static_cast<void*>(VS::Menu::kInformationHeaderSpriteWords)}) {
      const auto found = std::ranges::find(
          entries, owner, &VS::Content::ModuleDataEntry::target);
      if (found == entries.end() ||
          !VS::Content::CopyModuleDataEntry(*found, image)) {
        throw std::runtime_error("Missing information header table");
      }
    }
  }
};

struct LiveUpdateRestore {
  HeaderArt headers;
  equipment_detail_tests::ValueRestore<VS::Menu::TextBoxOrdering>
      saved_ordering{VS::Menu::SessionTextBoxOrdering()};
  equipment_detail_tests::ValueRestore<decltype(VS::State::tickSpeed)>
      saved_speed{VS::State::tickSpeed};
  equipment_detail_tests::ValueRestore<decltype(VS::Battle::lowerScreenUiState)>
      saved_ui{VS::Battle::lowerScreenUiState};
  equipment_detail_tests::ValueRestore<decltype(VS::Core::interfaceRandomState)>
      saved_random{VS::Core::interfaceRandomState};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Effects::screenEffectOverlay)>
      saved_overlay{VS::Effects::screenEffectOverlay};
  equipment_detail_tests::ValueRestore<
      decltype(VS::Effects::screenEffectDefaults)>
      saved_defaults{VS::Effects::screenEffectDefaults};
};
}  // namespace text_box_tests
