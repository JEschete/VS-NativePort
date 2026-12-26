#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::sorting_test {
template <typename Base, typename Derived, typename Op>
class KeyedWorld : public Base {
 public:
  struct Key {
    Items::ItemHandle item;
    std::int32_t value{};
  };
  std::vector<Key> keys;
  std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> misc_keys;
  std::vector<Items::WeaponLoadout> weapon_reads;
  std::vector<Items::ShieldLoadout> shield_reads;
  std::vector<Framework::MiscSortStats> misc_reads;
  std::vector<Items::EquipmentPart> equipment_reads;

  void SetKey(Items::ItemHandle item, std::int32_t value) {
    const auto found = std::ranges::find(keys, item, &Key::item);
    if (found == keys.end()) {
      keys.push_back({item, value});
    } else {
      found->value = value;
    }
  }
  void SetMiscKey(Framework::MiscSortStats item, std::int32_t value) {
    misc_keys[{item.definition_order, item.count}] = value;
  }

  std::int32_t WeaponValue(std::int32_t stat,
                           const Items::WeaponLoadout& weapon) override {
    weapon_reads.push_back(weapon);
    return Observer().Observe(
        Op::kWeapon, stat,
        KeyValue(weapon.inventory_item, weapon.attributes.current_strength));
  }
  std::int32_t ShieldValue(std::int32_t stat,
                           const Items::ShieldLoadout& shield) override {
    shield_reads.push_back(shield);
    return Observer().Observe(
        Op::kShield, stat,
        KeyValue(shield.inventory_item, shield.attributes.current_strength));
  }
  std::int32_t MiscValue(std::int32_t stat,
                         const Framework::MiscSortStats& item) override {
    misc_reads.push_back(item);
    const auto found = misc_keys.find({item.definition_order, item.count});
    const auto value = found == misc_keys.end()
                           ? Framework::MiscSortValue(stat, item)
                           : found->second;
    return Observer().Observe(Op::kMisc, stat, value);
  }
  std::int32_t EquipmentValue(std::int32_t stat,
                              const Items::EquipmentPart& part) override {
    equipment_reads.push_back(part);
    return Observer().Observe(Op::kEquipment, stat,
                              KeyValue(part.inventory_item, part.strength));
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    throw std::runtime_error(std::string(reason));
  }

 private:
  friend Derived;
  KeyedWorld() = default;
  Derived& Observer() { return static_cast<Derived&>(*this); }

  std::int32_t KeyValue(std::optional<Items::ItemHandle> item,
                        std::int32_t fallback) {
    if (!item) Refuse("projected sort item has no native handle");
    const auto found = std::ranges::find(keys, *item, &Key::item);
    return found == keys.end() ? fallback : found->value;
  }
};

inline constexpr int kFirstWideCategory = 256;
inline constexpr auto kUnsupportedEquipmentCategories = std::to_array<int>({
    -1,
    static_cast<int>(Items::ItemCategory::kWeapon),
    static_cast<int>(Items::ItemCategory::kShield),
    static_cast<int>(Items::ItemCategory::kMisc),
    static_cast<int>(Items::ItemCategory::kManage),
    kFirstWideCategory,
    kFirstWideCategory + 1,
    std::numeric_limits<int>::min(),
    std::numeric_limits<int>::max(),
});
}  // namespace VS::Menu::sorting_test
