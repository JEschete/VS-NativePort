#pragma once

#include <array>
#include <vector>

#include "Items/ContainerIndexing.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"

namespace VS::Menu::container {
inline constexpr auto kItemRowCount{
    Items::kStoragePolicy
        .capacities[static_cast<std::size_t>(Items::InventoryTable::kMisc)],
};

struct ItemRowsWorkspace {
  explicit ItemRowsWorkspace(std::size_t count = kItemRowCount)
      : names(count),
        descriptions(count * Framework::kRowDescriptionBufferBytes),
        types(count),
        texts(count * 2) {}
  std::vector<std::array<char, Framework::kItemNameBytes>> names;
  std::vector<char> descriptions;
  std::vector<int> types;
  std::vector<char*> texts;
};

[[nodiscard]] int FindLivePendingTransfer(Items::ItemHandle item);
void AppendLivePendingTransfer(Items::ItemHandle item);
void RebuildLivePendingTransfers();
[[nodiscard]] int BuildLiveItemRows(int category, ItemRowsWorkspace& rows);
}  // namespace VS::Menu::container
