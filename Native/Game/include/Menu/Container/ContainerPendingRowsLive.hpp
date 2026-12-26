#pragma once

#include <array>
#include <cstdint>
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
        labels(count),
        texts(count) {}
  // The text views point into this workspace until CreateMenuRows copies them.
  ItemRowsWorkspace(const ItemRowsWorkspace&) = delete;
  ItemRowsWorkspace& operator=(const ItemRowsWorkspace&) = delete;
  std::vector<std::array<std::uint8_t, Framework::kItemNameBytes>> names;
  std::vector<std::uint8_t> descriptions;
  std::vector<int> types;
  std::vector<Framework::ListTextIds> labels;
  std::vector<Framework::RowText> texts;
};

[[nodiscard]] int FindLivePendingTransfer(Items::ItemHandle item);
void AppendLivePendingTransfer(Items::ItemHandle item);
void RebuildLivePendingTransfers();
[[nodiscard]] int BuildLiveItemRows(int category, ItemRowsWorkspace& rows);
}  // namespace VS::Menu::container
