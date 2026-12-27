#pragma once
// Hand-maintained (tools/port/owned.csv).
// The item rows' Live host: ItemRowsLive.cpp implements it and the equipment
// details' Live binding (EquipmentDetailsLive.cpp) reuses it.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Items/InventoryModel.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Menu::Framework {
struct Context;

// An explicit inventory overrides the model shown by the current menu.
class LiveItemRowsHost : public ItemRowsHost {
 public:
  explicit LiveItemRowsHost(Context* context = nullptr,
                            const Items::InventoryModel* inventory = nullptr)
      : context_(context), inventory_(inventory) {}
  explicit LiveItemRowsHost(const Items::InventoryModel& inventory,
                            Context* context = nullptr)
      : LiveItemRowsHost(context, &inventory) {}

  void Refuse(std::string_view what) override;
  [[nodiscard]] std::span<const std::uint8_t> WeaponHands() override;
  [[nodiscard]] const Items::InventoryModel* Inventory() override;
  [[nodiscard]] std::span<std::uint8_t> StringBuffer() override;
  void DeactivateRow(int row) override;
  MenuRow* SetMenuItemLabel(const RowPlacement& placement,
                            std::string_view name_id) override;

  // The bytes `text` names, including a checked current weapon name.
  [[nodiscard]] std::span<const std::uint8_t> TextBytes(TextRef text);
  [[nodiscard]] std::expected<DetailRowText, std::string> DetailRow(
      Items::ItemHandle item);

 private:
  Context* context_ = nullptr;
  const Items::InventoryModel* inventory_ = nullptr;
};

}  // namespace VS::Menu::Framework
