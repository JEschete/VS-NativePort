#pragma once

#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTestModels.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"

namespace container_indexing_tests {
namespace items = VS::Items;

struct LiveFixture {
  std::uint16_t saved_misc_count = VS::Menu::container::transferredMiscCount;
  items::ContainerStorage* saved_owner = VS::Menu::container::containerData;
  items::ContainerStorage owner = container_test_models::Storage();
  items::ContainerStorage replacement = container_test_models::Storage();

  ~LiveFixture() {
    VS::Menu::container::transferredMiscCount = saved_misc_count;
    VS::Menu::container::containerData = saved_owner;
  }
};
}  // namespace container_indexing_tests
