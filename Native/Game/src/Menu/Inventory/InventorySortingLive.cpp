#include "Menu/Inventory/InventorySortingLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>

#include "Core/Diagnostics.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/SortingKeysLive.hpp"
#include "Menu/Inventory/InventorySorting.hpp"
#include "Menu/Inventory/ItemList.hpp"

namespace VS::Menu::Inventory {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.inventory.sorting", "Inventory sorting refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

auto OrderTables() {
  auto& order = VS::Items::inventoryIndices;
  return std::array<std::span<std::uint8_t>,
                    static_cast<std::size_t>(Items::ItemCategory::kManage)>{
      order.weapons, order.blades, order.grips, order.shields,
      order.armor,   order.gems,   order.misc};
}

std::span<std::uint8_t> KnownOrder(std::uint8_t* pointer) {
  if (pointer == nullptr) Refuse("missing inventory equipment order");
  for (auto table : OrderTables()) {
    for (std::size_t offset = 0; offset < table.size(); ++offset) {
      if (pointer == &table[offset]) return table.subspan(offset);
    }
  }
  Refuse("equipment order is outside known inventory index arrays");
}

bool OverlapsInventory(const VS::Items::EquipmentPart* target) {
  const auto output = reinterpret_cast<std::uintptr_t>(target);
  const auto source = reinterpret_cast<std::uintptr_t>(&VS::Items::inventory);
  return output <= source ? source - output < sizeof(*target)
                          : output - source < sizeof(VS::Items::inventory);
}

class LiveSortingWorld final : public Framework::LiveSortingKeys<SortingWorld> {
 public:
  using LiveSortingKeys::LiveSortingKeys;

  Items::InventoryContents CurrentInventory() override {
    return VS::Items::inventory;
  }
  std::span<std::uint8_t> FixedOrder(Items::ItemCategory category) override {
    return OrderTables()[static_cast<std::size_t>(category)];
  }
  std::span<std::uint8_t> EquipmentOrder(
      Items::ItemCategory category) override {
    return KnownOrder(
        VS::Menu::Inventory::CategoryOrders()[static_cast<std::size_t>(
            category)]);
  }
  std::uint8_t Capacity(Items::ItemCategory category) override {
    return VS::Items::kCategoryCapacities[static_cast<std::size_t>(category)];
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    Inventory::Refuse(reason);
  }
};

constexpr Framework::CategorySorts<SortingWorld> kCategorySorts{
    .weapons = SortWeapons,
    .shields = SortShields,
    .misc = SortMisc,
    .equipment = SortEquipment,
};
}  // namespace

// decomp: sortWeapons (src/MENU/items1.h:736; was _sortWeapons).
void SortLiveWeapons(int stat) {
  LiveSortingWorld world;
  SortWeapons(world, stat);
}

// decomp: sortShields (src/MENU/items1.h:832; was _sortShields).
void SortLiveShields(int stat) {
  LiveSortingWorld world;
  SortShields(world, stat);
}

// decomp: sortMisc (src/MENU/items1.h:904; was _sortMisc).
void SortLiveMisc(int stat) {
  LiveSortingWorld world;
  SortMisc(world, stat);
}

// decomp: copyEquipment (src/MENU/items1.h:999; was _copyEquipment).
void CopyLiveEquipmentStats(VS::Items::EquipmentPart* target, int category,
                            int index) {
  if (!HasEquipmentProjection(category)) return;
  if (target == nullptr) Refuse("missing inventory projection output");
  if (OverlapsInventory(target)) {
    Refuse("equipment output overlaps inventory storage");
  }
  LiveSortingWorld world;
  auto output = *target;
  CopyEquipmentStats(output, category, index, world);
  *target = output;
}

// decomp: sortEquipment (src/MENU/items1.h:1021; was _sortEquipment).
void SortLiveEquipment(int category, int stat) {
  LiveSortingWorld world;
  SortEquipment(world, category, stat);
}

void SortOwnedCategory(Framework::Context& framework,
                       Items::ItemCategory category, int stat) {
  LiveSortingWorld world(&framework);
  kCategorySorts.Sort(world, category, stat);
}
}  // namespace VS::Menu::Inventory
