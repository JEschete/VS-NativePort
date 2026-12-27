#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "Items/ContainerTransfersLiveFixture.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Container/ContainerDetailControllersLive.hpp"
#include "Menu/ItemDetailDispatchLiveFixture.hpp"

namespace container_detail_controllers_tests {
namespace detail = VS::Menu::container;
namespace items = VS::Items;
namespace fw = VS::Menu::Framework;
using equipment_detail_tests::kBladeStrength;
using equipment_detail_tests::kGripStrength;
using equipment_detail_tests::ValueRestore;
inline constexpr std::size_t kContainerWeapon = 31;
inline constexpr std::size_t kContainerPart = 63;
inline constexpr std::size_t kContainerGem = 191;
inline constexpr int kContainerFrames = 11;
inline constexpr int kContainerRow = 20;
inline constexpr int kWeaponStrength = kBladeStrength + kGripStrength;
inline constexpr int kChangedStrength = 19;
inline constexpr std::uint8_t kFirstGripHelpId = 6;
inline constexpr std::uint8_t kGripCategory = 1;

struct ContainerLiveFixture : item_detail_tests::DispatchLiveFixture {
  container_transfers_tests::LiveFixture containers;
  ValueRestore<std::uint8_t> saved_container_title{
      VS::Menu::container::categoryTitleVisible};
  ValueRestore<std::uint8_t> saved_container_icons{
      VS::Menu::container::categoryIconsVisible};
  ValueRestore<std::uint8_t> saved_container_controls{
      VS::Menu::container::controlsPanelMode};
  ValueRestore<std::uint8_t> saved_container_phase{
      VS::Menu::container::detailsViewPhase};
  ValueRestore<int> saved_triangle{
      VS::Menu::container::detailsClosedWithTriangle};

  ContainerLiveFixture() {
    detail::ResetLiveContainerDetailControllers();
    Bind(containers.storage->container);
  }
  ~ContainerLiveFixture() { detail::ResetLiveContainerDetailControllers(); }

  static void Bind(items::ContainerStorage& owner) {
    VS::Menu::container::containerData = &owner;
    VS::Menu::Framework::SessionShownItems().Show(owner.items);
  }
  void AddContainerWeapon() {
    items::InventoryState state;
    state.blades = {{0, Blade(1, kBladeStrength)},
                    {kContainerPart, Blade(1, kBladeStrength)}};
    state.grips = {{0, Grip(101, 2)}, {kContainerPart, Grip(101, 2)}};
    items::WeaponItem weapon{.blade = 0, .grip = 0};
    weapon.name.fill(static_cast<char>(VS::Render::kTextTerminator));
    weapon.name[0] = 1;
    state.weapons.push_back({0, weapon});
    weapon.blade = kContainerPart;
    weapon.grip = kContainerPart;
    state.weapons.push_back({kContainerWeapon, weapon});
    SetItems(std::move(state), items::ItemCategory::kWeapon,
             {kContainerWeapon, 0});
  }
  void AddContainerBlade() {
    items::InventoryState state;
    state.blades = {{0, Blade(1, kBladeStrength)},
                    {kContainerPart,
                     Blade(2, equipment_detail_tests::kSecondBladeStrength)}};
    SetItems(std::move(state), items::ItemCategory::kBlade,
             {kContainerPart, 0});
  }
  void AddContainerGrip() {
    items::InventoryState state;
    state.grips = {{0, Grip(101, 2)}, {kContainerPart, Grip(102, 3)}};
    SetItems(std::move(state), items::ItemCategory::kGrip, {kContainerPart, 0});
  }
  void AddContainerShield() {
    auto base = container_test_models::Shield().base;
    base.durability = {.dp = equipment_detail_tests::kCurrentDp,
                       .max_dp = equipment_detail_tests::kMaxDp,
                       .pp = equipment_detail_tests::kCurrentPp,
                       .max_pp = equipment_detail_tests::kMaxPp};
    items::InventoryState state;
    state.shields = {{0, {.base = base}}, {kContainerWeapon, {.base = base}}};
    SetItems(std::move(state), items::ItemCategory::kShield,
             {kContainerWeapon, 0});
  }
  void AddContainerArmor() {
    auto armor = container_test_models::Armor();
    armor.durability = {.dp = 500, .max_dp = 1000};
    armor.attributes = {.strength = -7, .intelligence = 9};
    armor.classes[0] = -3;
    armor.affinities[0] = 4;
    items::InventoryState state;
    state.armor.push_back({0, armor});
    armor.definition = "helm.item-144";
    state.armor.push_back({kContainerPart, armor});
    SetItems(std::move(state), items::ItemCategory::kArmor,
             {0, kContainerPart});
  }
  void AddContainerGems() {
    auto gem = container_test_models::Gem();
    gem.attributes = {.strength = 5};
    gem.classes[0] = -4;
    gem.affinities[0] = 7;
    items::InventoryState state;
    state.gems.push_back({0, gem});
    gem.definition = "gem.item-262";
    gem.attributes.strength = 9;
    state.gems.push_back({kContainerGem, gem});
    SetItems(std::move(state), items::ItemCategory::kGem, {kContainerGem, 0});
  }
  void Advance(int (*update)(int)) {
    for (int tick = 0; tick < kContainerFrames; ++tick) {
      IdleRows();
      (void)update(0);
    }
  }

 private:
  static items::BladeItem Blade(int id, int strength) {
    auto blade = container_test_models::Blade(id);
    blade.durability = {.dp = equipment_detail_tests::kCurrentDp,
                        .max_dp = equipment_detail_tests::kMaxDp,
                        .pp = equipment_detail_tests::kCurrentPp,
                        .max_pp = equipment_detail_tests::kMaxPp};
    blade.attributes = {.strength = strength};
    blade.cost = equipment_detail_tests::kBladeCost;
    blade.damage_type = 1;
    blade.range.range = equipment_detail_tests::kBladeRange;
    blade.classes[0] = equipment_detail_tests::kBladeClass;
    blade.affinities[0] = equipment_detail_tests::kBladeAffinity;
    return blade;
  }
  static items::GripItem Grip(int id, std::uint8_t sockets) {
    auto grip = container_test_models::Grip(id);
    grip.gem_capacity = sockets;
    grip.attributes = {.strength = kGripStrength};
    grip.types[1] = -2;
    return grip;
  }
  void SetItems(items::InventoryState state, items::ItemCategory category,
                std::initializer_list<std::uint16_t> slots) {
    auto& owner = containers.storage->container;
    owner = items::ContainerStorage(
        container_test_models::Take(items::InventoryModel::FromState(
            MenuCatalog(), items::kStoragePolicy, std::move(state))));
    const auto table = items::Inventory::TableForCategory(category);
    if (!table) throw std::invalid_argument("missing native test category");
    std::vector<items::ItemHandle> order;
    for (const auto slot : slots) {
      order.push_back(container_test_models::Handle(owner.items, *table, slot));
    }
    owner.SetOrder(category, order);
    Bind(owner);
  }
};
}  // namespace container_detail_controllers_tests
