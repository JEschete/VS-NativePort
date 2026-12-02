#pragma once

#include <cstdint>

#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"

namespace VS::Menu::Framework {
// The sort keys on a screen's framework context, or through the Live entries
// without one.
template <typename World>
class LiveSortingKeys : public World {
 public:
  explicit LiveSortingKeys(Context* framework = nullptr)
      : framework_(framework) {}

  std::int32_t WeaponValue(std::int32_t stat,
                           const Items::WeaponLoadout& weapon) override {
    if (framework_ != nullptr) {
      return WeaponSortValue(*framework_, stat, WeaponSortStats(weapon));
    }
    return LiveWeaponSortValue(stat, &weapon);
  }
  std::int32_t ShieldValue(std::int32_t stat,
                           const Items::ShieldLoadout& shield) override {
    if (framework_ != nullptr) {
      return ShieldSortValue(*framework_, stat, ShieldSortStats(shield));
    }
    return LiveShieldSortValue(stat, &shield);
  }
  std::int32_t MiscValue(std::int32_t stat,
                         const Items::InventoryMisc& item) override {
    return LiveMiscSortValue(stat, &item);
  }
  std::int32_t EquipmentValue(std::int32_t stat,
                              const Items::EquipmentPart& part) override {
    if (framework_ != nullptr) {
      return EquipmentSortValue(*framework_, stat, EquipmentSortStats(part));
    }
    return LiveEquipmentSortValue(stat, &part);
  }

 private:
  Context* framework_;
};

// A sorting module's sorts, one for each list a category selects.
template <typename World>
struct CategorySorts {
  void (*weapons)(World&, std::int32_t);
  void (*shields)(World&, std::int32_t);
  void (*misc)(World&, std::int32_t);
  void (*equipment)(World&, std::int32_t, std::int32_t);

  // Runs the sort for a category's list; the equipment sort takes the
  // category.
  void Sort(World& world, Items::ItemCategory category,
            std::int32_t stat) const {
    switch (category) {
      case Items::ItemCategory::kWeapon:
        weapons(world, stat);
        break;
      case Items::ItemCategory::kShield:
        shields(world, stat);
        break;
      case Items::ItemCategory::kMisc:
        misc(world, stat);
        break;
      default:
        equipment(world, static_cast<std::int32_t>(category), stat);
        break;
    }
  }
};
}  // namespace VS::Menu::Framework
