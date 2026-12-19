#pragma once

#include <utility>

#include "Items/ContainerTestModels.hpp"
#include "Items/ContainerTransfers.hpp"

namespace container_transfers_tests {
namespace items = VS::Items;

struct BagWorld final : items::GadgetBagWorld {
  items::InventoryModel inventory =
      container_test_models::Model(items::kCarriedPolicy);
  items::ContainerStorage storage{inventory};
  unsigned replacements = 0;

  items::ContainerStorage& Bag() override { return storage; }
  items::InventoryModel& Carried() override { return inventory; }
  void ReplaceCarried(items::InventoryModel next) override {
    ++replacements;
    inventory = std::move(next);
  }
};
}  // namespace container_transfers_tests
