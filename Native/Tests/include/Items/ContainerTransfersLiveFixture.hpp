#pragma once

#include <memory>
#include <optional>
#include <utility>

#include "Items/ContainerTestModels.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"

namespace container_transfers_tests {
namespace items = VS::Items;

struct LiveFixture {
  std::optional<items::InventoryModel> saved_inventory =
      std::move(items::LiveInventoryOwner());
  VS::Menu::Framework::ShownItems saved_shown =
      VS::Menu::Framework::SessionShownItems();
  std::uint16_t saved_count = VS::Menu::container::transferredMiscCount;
  VS::Menu::container::InventoryStorage* saved_storage =
      VS::Menu::Framework::SessionContainer().storage;
  items::ContainerStorage* saved_owner = VS::Menu::container::containerData;
  items::ContainerStorage* saved_other = VS::Menu::container::otherStorage;
  std::unique_ptr<VS::Menu::container::InventoryStorage> storage =
      std::make_unique<VS::Menu::container::InventoryStorage>(
          container_test_models::Model(items::kCarriedPolicy),
          container_test_models::Model());
  std::unique_ptr<VS::Menu::container::InventoryStorage> replacement =
      std::make_unique<VS::Menu::container::InventoryStorage>(
          container_test_models::Model(items::kCarriedPolicy),
          container_test_models::Model());

  LiveFixture();
  ~LiveFixture();
  LiveFixture(const LiveFixture&) = delete;
  LiveFixture& operator=(const LiveFixture&) = delete;
  LiveFixture(LiveFixture&&) = delete;
  LiveFixture& operator=(LiveFixture&&) = delete;
};
}  // namespace container_transfers_tests
