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

// ItemRowsHost over the item texts (ItemRowsLiveState.hpp), the model
// the session shows (SessionShownItems), vs_battle_stringContext,
// vs_battle_stringBuf and the menu rows. An explicit inventory overrides the
// session binding. A Context routes string-buffer access and row writes
// through its host; legacy callers use the compatibility globals. Refusals
// are logged on the "menu.framework" channel.
class LiveItemRowsHost : public ItemRowsHost {
 public:
  explicit LiveItemRowsHost(Context* context = nullptr,
                            const Items::InventoryModel* inventory = nullptr)
      : context_(context), inventory_(inventory) {}
  explicit LiveItemRowsHost(const Items::InventoryModel& inventory,
                            Context* context = nullptr)
      : LiveItemRowsHost(context, &inventory) {}

  void Refuse(std::string_view what) override;
  [[nodiscard]] std::span<const std::uint8_t> HelpText() override;
  [[nodiscard]] std::span<const std::uint8_t> NameText() override;
  [[nodiscard]] std::span<const std::uint8_t> WeaponHands() override;
  [[nodiscard]] Render::EncodedTextArguments TextArguments() override;
  void SetStringArgument(std::size_t slot,
                         std::span<const std::uint8_t> text) override;
  [[nodiscard]] const Items::InventoryModel* Inventory() override;
  [[nodiscard]] std::span<std::uint8_t> StringBuffer() override;
  void DeactivateRow(int row) override;
  MenuRow* SetMenuItem(const RowPlacement& placement, TextRef text) override;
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

// The remaining registered char** entries cannot transport a catalog ID.
// Keep their original encoded outputs isolated from typed screen callers.
class RegisteredItemRowsHost final : public LiveItemRowsHost {
 public:
  using LiveItemRowsHost::LiveItemRowsHost;
  const Content::ItemDefinition* NamedDefinition(std::string_view) override {
    return nullptr;
  }
};
}  // namespace VS::Menu::Framework
