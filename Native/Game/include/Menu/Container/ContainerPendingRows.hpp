#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Items/ContainerIndexing.hpp"
#include "Menu/Container/ContainerCapacity.hpp"
#include "Menu/Framework/ItemRows.hpp"

namespace VS::Menu::container {
class PendingTransferWorld {
 public:
  virtual ~PendingTransferWorld() = default;
  [[nodiscard]] virtual std::vector<Items::ItemHandle>& PendingTransfers() = 0;
  [[nodiscard]] virtual Items::ContainerWorld& StagingRecords() = 0;
  [[noreturn]] virtual void Refuse(std::string_view reason) = 0;
};

enum class ItemRowStorage : std::uint8_t { kActive, kStaged };

struct ContainerRowOutput {
  std::size_t row{};
  Items::ItemHandle item{};
  ItemRowStorage storage{};
  Framework::ItemRowText text{};
  std::optional<Framework::StandaloneItemRow> label{};
};

// Captured rows keep complete handles. Rebinding an active owner refuses old
// rows instead of resolving the same slots in a different inventory.
class ContainerItemRowsWorld : public PendingTransferWorld {
 public:
  [[nodiscard]] virtual std::vector<Items::ItemHandle> CaptureOrder(
      Items::ItemCategory category) = 0;
  [[nodiscard]] virtual Items::ContainerWorld& ActiveRecords() = 0;
  [[nodiscard]] virtual Framework::ItemTextHost& TextHost(
      const Items::InventoryModel& inventory) = 0;
  [[nodiscard]] virtual std::span<std::uint8_t> Description(
      std::size_t row) = 0;
  virtual void StoreRow(const ContainerRowOutput& output) = 0;
  virtual void AddRowFlags(std::size_t row, std::uint32_t flags) = 0;
  virtual void ReportItemStatus(Items::ItemsStatus status) = 0;
};

[[nodiscard]] std::int32_t FindPendingTransfer(Items::ItemHandle item,
                                               PendingTransferWorld& world);
void AppendPendingTransfer(Items::ItemHandle item, PendingTransferWorld& world);
void RebuildPendingTransfers(PendingTransferWorld& world);
[[nodiscard]] std::int32_t BuildItemRows(Items::ItemCategory category,
                                         ContainerItemRowsWorld& world);
}  // namespace VS::Menu::container
