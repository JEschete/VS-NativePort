#pragma once

#include "Items/ItemHandle.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::container {
void DrawLiveCapacityCount(int limit, int position, int occupied);
void DrawLiveStorageCapacities();
void DrawOwnedCapacityCount(Framework::Context& framework, int limit,
                            int position, int occupied);
void DrawOwnedStorageCapacities(Framework::Context& framework);
[[nodiscard]] int WouldExceedLiveCapacity(int category, int additional);
[[nodiscard]] int LiveTransferCapacityError(Items::ItemHandle item);
void UndoLivePendingTransfer(int row);
void StageLiveItemTransfer(Items::ItemHandle item);
}  // namespace VS::Menu::container
