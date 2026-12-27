#include "Menu/Inventory/ItemListRowsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Core/Log.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Inventory/ItemListRows.hpp"

namespace VS::Menu::Inventory {
namespace {
constexpr std::uint64_t kRefusalLogLimit = 16;
constexpr std::uint64_t kRefusalLogInterval = 1024;
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.inventory", "{} (refusal {})", reason, refusals);
  }
}

std::string_view Describe(ItemRowsRefusal refusal) {
  switch (refusal) {
    case ItemRowsRefusal::kOrder:
      return "item list order outside its index table";
    case ItemRowsRefusal::kSlot:
      return "item list entry outside its inventory table";
    case ItemRowsRefusal::kMiscItem:
      return "missing misc definition or unresolved use action";
    case ItemRowsRefusal::kParentWeapon:
      return "item list part names a weapon outside the inventory";
    case ItemRowsRefusal::kParentShield:
      return "item list gem names a shield outside the inventory";
    case ItemRowsRefusal::kRows:
      return "item list longer than its row buffers";
    case ItemRowsRefusal::kMiscRows:
      return "misc list longer than the misc actions";
    case ItemRowsRefusal::kCursorMemory:
      return "restored item list cursor outside the menu memory";
    case ItemRowsRefusal::kRow:
      return "restored item list without menu rows";
    case ItemRowsRefusal::kStalled:
      return "item list animation made no progress";
  }
  return "item list refused";
}

// Restores the list on a screen's framework context.
class LiveRestoreWorld final : public ItemRowsRestoreWorld {
 public:
  explicit LiveRestoreWorld(Framework::Context& framework)
      : framework_(framework) {}

  std::uint8_t ListAnimationRow() override {
    return VS::Menu::Framework::SessionState().main_menu.items_list_row;
  }
  void AdvanceListRows() override { Framework::UpdateRowSelection(framework_); }
  Framework::MenuRow* Row(std::int32_t index) override {
    if (VS::Menu::Framework::SessionWorkspace().rows.empty() || index < 0 ||
        static_cast<std::size_t>(index) >= Framework::kRowCount) {
      return nullptr;
    }
    return &Framework::MenuItem(framework_, index);
  }
  std::span<const std::uint8_t> CursorMemory() override {
    return framework_.host.MenuMemory();
  }

 private:
  Framework::Context& framework_;
};
}  // namespace

// decomp: MENU3.PRG getParentWeaponIndex (src/MENU/items2.h:16; was
// _getParentWeaponIndex), 80104EC0.
int LiveParentWeaponIndex(int item_category, int index) {
  const auto parent =
      ParentWeaponIndex(item_category, index, Items::LiveInventory());
  if (!parent) {
    Refuse(parent ? Describe(ItemRowsRefusal::kParentWeapon)
                  : Describe(ItemRowsRefusal::kSlot));
    return 0;
  }
  return *parent;
}

// decomp: MENU3.PRG getParentShieldIndex (src/MENU/items2.h:43; was
// _getParentShieldIndex), 80104F50.
int LiveParentShieldIndex(int item_category, int item_index) {
  const auto parent =
      ParentShieldIndex(item_category, item_index, Items::LiveInventory());
  if (!parent) {
    Refuse(parent ? Describe(ItemRowsRefusal::kParentShield)
                  : Describe(ItemRowsRefusal::kSlot));
    return 0;
  }
  return *parent;
}

// Both overlay variants are handled by BuildItemRows in ItemListRows.cpp.
// decomp: MENU3.PRG populateItemRows (src/MENU/items2.h:65; was
// _populateItemRows), 80104F94.
// decomp: MENUB.PRG populateItemRows (src/MENU/items2.h:65; was
// _populateItemRows), 80105088.

// decomp: MENU3.PRG restoreItemMenu (src/MENU/items2.h:180; was
// _restoreItemMenu), 80105314.
void LiveRestoreItemRows(int item_category) {
  Framework::WithLiveContext([item_category](Framework::Context& framework) {
    RestoreOwnedItemRows(framework, item_category);
  });
}

void RestoreOwnedItemRows(Framework::Context& framework, int item_category) {
  LiveRestoreWorld world(framework);
  const auto restored = RestoreItemRows(world, item_category);
  if (!restored) Refuse(Describe(restored.error()));
}

std::uint64_t ItemListRowsLiveRefusalCount() noexcept { return refusals; }
}  // namespace VS::Menu::Inventory
