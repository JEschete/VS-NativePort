#include "Menu/Container/ContainerSortingLive.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <string_view>

#include "Core/Diagnostics.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTables.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerSorting.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Framework/SortingKeysLive.hpp"

namespace VS::Menu::container {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.container.sorting", "Container sorting refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

VS::Items::ContainerData* CurrentData() {
  return containerData == nullptr ? nullptr : &containerData->items;
}

bool Overlap(const void* first, std::size_t first_bytes, const void* second,
             std::size_t second_bytes) {
  const auto left = reinterpret_cast<std::uintptr_t>(first);
  const auto right = reinterpret_cast<std::uintptr_t>(second);
  return left <= right ? right - left < first_bytes
                       : left - right < second_bytes;
}

class LiveSortingWorld final : public Framework::LiveSortingKeys<SortingWorld> {
 public:
  using LiveSortingKeys::LiveSortingKeys;

  Items::ContainerWorld& SourceRecords() override {
    source_.emplace(CurrentData());
    return source_.value();
  }
  Items::ContainerWorld& CurrentRecords() override {
    current_.emplace(CurrentData());
    return current_.value();
  }
  std::span<std::uint16_t> Order(Items::ItemCategory category) override {
    if (containerData == nullptr) {
      Items::LiveContainerWorld capacities;
      static_cast<void>(Items::ContainerCategoryIndices(category, capacities));
      return {};
    }
    return Items::LiveContainerCategoryOrder(category, containerData);
  }
  std::uint16_t Capacity(Items::ItemCategory category) override {
    Items::LiveContainerWorld capacities;
    return capacities.Capacity(category);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }

 private:
  std::optional<Items::LiveContainerWorld> source_;
  std::optional<Items::LiveContainerWorld> current_;
};

constexpr Framework::CategorySorts<SortingWorld> kCategorySorts{
    .weapons = SortWeapons,
    .shields = SortShields,
    .misc = SortMisc,
    .equipment = SortEquipment,
};
}  // namespace

// decomp: sortWeaponsByStat (src/MENU/MENUD.PRG/234.c:1307; was
// _sortWeaponsByStat).
void SortLiveWeapons(int stat) {
  LiveSortingWorld world;
  SortWeapons(world, stat);
}

// decomp: sortShieldsByStat (src/MENU/MENUD.PRG/234.c:1389; was
// _sortShieldsByStat).
void SortLiveShields(int stat) {
  LiveSortingWorld world;
  SortShields(world, stat);
}

// decomp: sortItemsByStat (src/MENU/MENUD.PRG/234.c:1446; was
// _sortItemsByStat).
void SortLiveMisc(int stat) {
  LiveSortingWorld world;
  SortMisc(world, stat);
}

// decomp: sortEquipment (src/MENU/MENUD.PRG/234.c:1529; was _sortEquipment).
void CopyLiveEquipmentStats(VS::Items::EquipmentPart* target, int category,
                            int index) {
  if (!HasEquipmentProjection(category)) return;
  const auto selected = static_cast<Items::ItemCategory>(category);
  auto* owner = CurrentData();
  Items::LiveContainerWorld records(owner);
  if (index < 0) records.Refuse("negative equipment projection source index");
  const auto record = records.Read(selected, static_cast<std::size_t>(index));
  if (target == nullptr) Refuse("missing equipment projection output");
  if (owner == nullptr) Refuse("missing equipment projection source owner");
  Items::Live::VisitContainerTable(*owner, selected, [&](const auto& table) {
    if (static_cast<std::size_t>(index) >= std::size(table)) {
      Refuse("equipment projection index outside current source table");
    }
    if (Overlap(target, sizeof(*target), &table[index], sizeof(table[index]))) {
      Refuse("byte-overlapped equipment projection source and output");
    }
  });
  auto output = *target;
  CopyEquipmentStats(output, category, &record, records);
  *target = output;
}

// decomp: copyEquipmentByStat (src/MENU/MENUD.PRG/234.c:1550; was
// _copyEquipmentByStat).
void SortLiveEquipment(int category, int stat) {
  LiveSortingWorld world;
  SortEquipment(world, category, stat);
}

void SortOwnedCategory(Framework::Context& framework,
                       Items::ItemCategory category, int stat) {
  LiveSortingWorld world(&framework);
  kCategorySorts.Sort(world, category, stat);
}
}  // namespace VS::Menu::container
