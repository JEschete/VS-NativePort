#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Extract/ItemConversion.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"

namespace VS::test_support {
template <typename T>
T InventoryValue(std::expected<T, std::string> value) {
  if (!value) FAIL(value.error());
  return std::move(*value);
}

inline void InventoryOk(const std::expected<void, std::string>& value) {
  if (!value) FAIL(value.error());
}

inline const Items::InventoryModel::Catalog& InventoryCatalog() {
  static const auto catalog = [] {
    const auto actions = SyntheticActions();
    std::vector<Content::ItemDefinition> definitions;
    for (auto& row : AllItemRows()) {
      auto& item = row.definition;
      if (const auto code =
              Extract::ImportedItemAction(item.legacy_id.value_or(0))) {
        item.use_action = actions.definitions.actions.at(*code).id;
      }
      definitions.push_back(std::move(item));
    }
    return std::make_shared<const Content::ItemCatalog>(
        InventoryValue(Content::ItemCatalog::Create(std::move(definitions))));
  }();
  return catalog;
}

inline Items::InventoryModel::Catalog InventoryCatalogWithMaterial(
    Content::MaterialDefinition material) {
  auto materials = Content::OriginalMaterialDefinitions();
  materials.push_back(std::move(material));
  return std::make_shared<const Content::ItemCatalog>(
      InventoryValue(InventoryCatalog()->WithMaterials(std::move(materials))));
}

inline std::string ItemDefinition(std::uint32_t legacy) {
  const auto& catalog = InventoryCatalog();
  const auto reference = catalog->FindLegacy(legacy);
  const auto* definition = reference ? catalog->Get(*reference) : nullptr;
  if (definition == nullptr) FAIL("missing test item definition");
  return definition->id;
}

inline Items::InventoryModel EmptyInventory(
    const Items::InventoryPolicy& policy = Items::kCarriedPolicy) {
  return InventoryValue(
      Items::InventoryModel::Create(InventoryCatalog(), policy));
}

inline Items::ItemHandle InventoryHandle(const Items::InventoryModel& inventory,
                                         Items::InventoryTable table,
                                         std::size_t slot = 0) {
  const auto item = inventory.HandleAt(table, slot);
  if (!item) FAIL("missing test inventory instance");
  return *item;
}

inline Items::BladeItem InventoryBlade(std::uint32_t id = 1) {
  return {.definition = ItemDefinition(id),
          .model = 2,
          .category = 1,
          .durability = {.dp = 40, .max_dp = 50, .pp = 5, .max_pp = 100},
          .attributes = {.strength = 3, .intelligence = 0, .agility = -1},
          .damage_type = 2,
          .cost_type = 1,
          .material = "material.bronze"};
}

inline Items::GripItem InventoryGrip(std::uint32_t id = 96) {
  return {.definition = ItemDefinition(id), .category = 1, .gem_capacity = 3};
}

inline Items::GemItem InventoryGem(std::uint32_t id = 261) {
  return {.definition = ItemDefinition(id)};
}

inline Items::ArmorItem InventoryArmor(std::uint32_t id = 143) {
  const auto category = id <= 142   ? 1
                        : id <= 158 ? 2
                        : id <= 174 ? 3
                        : id <= 190 ? 4
                        : id <= 206 ? 5
                                    : 7;
  return {.definition = ItemDefinition(id),
          .model = 1,
          .category = static_cast<std::uint8_t>(category),
          .durability = {.dp = 40, .max_dp = 50, .pp = 5, .max_pp = 100},
          .gem_capacity = 3,
          .material = "material.iron"};
}

inline Items::WeaponDelivery InventoryWeapon() {
  return {.blade = InventoryBlade(), .grip = InventoryGrip(), .gems = {}};
}

class LiveInventoryScope {
 public:
  explicit LiveInventoryScope(
      Items::InventoryModel inventory = EmptyInventory())
      : previous_(std::move(Items::LiveInventoryOwner())),
        previous_invoked_(Items::LiveInvokedMiscSlot()) {
    Items::ReplaceLiveInventory(std::move(inventory));
  }
  ~LiveInventoryScope() {
    Items::LiveInventoryOwner() = std::move(previous_);
    Items::LiveInvokedMiscSlot() = previous_invoked_;
  }
  LiveInventoryScope(const LiveInventoryScope&) = delete;
  LiveInventoryScope& operator=(const LiveInventoryScope&) = delete;
  LiveInventoryScope(LiveInventoryScope&&) = delete;
  LiveInventoryScope& operator=(LiveInventoryScope&&) = delete;

 private:
  std::optional<Items::InventoryModel> previous_;
  std::uint16_t previous_invoked_;
};
}  // namespace VS::test_support
