#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Items/ContainerGemCountsLive.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTransfersLiveFixture.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerCapacityLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/ContainerCapacityWorld.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"

namespace container_capacity_live_tests {
namespace items = VS::Items;
namespace capacity = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace equipment = equipment_detail_tests;
namespace samples = container_test_models;
inline constexpr int kLastWeapon = 31;
inline constexpr int kLastPart = 63;
inline constexpr int kLastGem = 191;
inline constexpr std::size_t kRealCategories = 7;

struct LiveFixture : equipment::LiveFixture {
  container_transfers_tests::LiveFixture containers;
  equipment::ValueRestore<std::uint8_t> saved_direction{
      VS::Menu::container::browsingGadgetBag};

  LiveFixture() {
    VS::Menu::container::containerData = &containers.storage->container;
    VS::Menu::container::otherStorage = &containers.storage->gadget_bag;
    VS::Menu::container::browsingGadgetBag = 0;
  }
  static void Fill(items::InventoryModel& owner, items::ItemCategory category,
                   std::size_t count) {
    container_capacity_tests::Fill(owner, category, count);
  }
  static items::ItemHandle AddWeapon(items::InventoryModel& owner) {
    auto storage = samples::Storage();
    const auto item = container_capacity_tests::ArmedWeapon(storage);
    owner = std::move(storage.items);
    return item;
  }
  std::string Line(int y) const {
    std::vector<std::pair<std::int16_t, char>> glyphs;
    for (const auto& sprite : Sprites()) {
      if (sprite.compact &&
          static_cast<std::int16_t>(sprite.position >>
                                    framework::kHalfwordShift) == y) {
        glyphs.emplace_back(static_cast<std::int16_t>(sprite.position),
                            CompactCharacter(sprite));
      }
    }
    std::ranges::sort(glyphs);
    std::string text;
    for (const auto& [x, letter] : glyphs) {
      static_cast<void>(x);
      text += letter;
    }
    return text;
  }
};
}  // namespace container_capacity_live_tests
