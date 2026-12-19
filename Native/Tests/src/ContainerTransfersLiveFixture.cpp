#include "Items/ContainerTransfersLiveFixture.hpp"

#include <utility>

namespace container_transfers_tests {
LiveFixture::LiveFixture() {
  items::ReplaceLiveInventory(
      container_test_models::Model(items::kCarriedPolicy));
  VS::Menu::Framework::SessionContainer().storage = storage.get();
  VS::Menu::container::containerData = &storage->container;
  VS::Menu::container::otherStorage = &storage->gadget_bag;
  VS::Menu::Framework::SessionShownItems().Show(storage->container.items);
}

LiveFixture::~LiveFixture() {
  VS::Menu::Framework::SessionShownItems().Clear();
  items::LiveInventoryOwner() = std::move(saved_inventory);
  VS::Menu::container::transferredMiscCount = saved_count;
  VS::Menu::Framework::SessionContainer().storage = saved_storage;
  VS::Menu::container::containerData = saved_owner;
  VS::Menu::container::otherStorage = saved_other;
  VS::Menu::Framework::SessionShownItems() = saved_shown;
}
}  // namespace container_transfers_tests
