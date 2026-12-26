#pragma once

#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ItemCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/InventoryModel.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"

namespace workshop_tests {
namespace items = VS::Items;
namespace content = VS::Content;

inline std::string Definition(std::uint32_t legacy) {
  return std::format("workshop.item-{}", legacy);
}

inline content::WorkshopRecipeTable RecipeTable(content::WorkshopKind kind) {
  auto table = VS::test_support::FullWorkshopTable(kind);
  for (auto& blade : table.blades) {
    if (!blade.legacy_id) FAIL("missing blade import alias");
    blade.id = Definition(*blade.legacy_id);
  }
  for (auto& piece : table.pieces) {
    if (!piece.legacy_id) FAIL("missing piece import alias");
    piece.id = Definition(*piece.legacy_id + 126);
  }
  return table;
}

inline items::InventoryModel::Catalog Catalog() {
  static const auto catalog = [] {
    std::vector<content::ItemDefinition> definitions;
    for (const auto& range : content::kItemKindRanges) {
      for (auto id = range.first; id <= range.last; ++id) {
        definitions.push_back(
            {.id = Definition(id), .legacy_id = id, .kind = range.kind});
      }
    }
    auto built = content::ItemCatalog::Create(std::move(definitions));
    REQUIRE(built.has_value());
    return std::make_shared<const content::ItemCatalog>(std::move(*built));
  }();
  return catalog;
}

inline content::ItemCatalog RecipeCatalog() {
  const auto source = Catalog()->Definitions();
  std::vector<content::ItemDefinition> definitions(source.begin(),
                                                   source.end());
  content::ConversionManifest manifest;
  const std::string converter(content::kWepModelConverterName);
  manifest.converters.emplace(converter, content::kWepModelConverterVersion);
  for (auto& item : definitions) {
    if (item.legacy_id == 31) item.model = "model.weapon.blade";
    if (item.legacy_id == 127) item.model = "model.weapon.buckler";
    if (item.legacy_id == 138) item.model = "model.weapon.shield";
    if (item.model.empty()) continue;
    auto& output = manifest.outputs.emplace_back();
    output.id = item.model;
    output.source = item.legacy_id == 31    ? "OBJ/23.WEP"
                    : item.legacy_id == 127 ? "OBJ/07.WEP"
                                            : "OBJ/09.WEP";
    output.converter = converter;
  }
  auto catalog = content::ItemCatalog::Create(std::move(definitions));
  if (!catalog) FAIL(catalog.error());
  auto bound = catalog->WithModels(manifest);
  if (!bound) FAIL(bound.error());
  return std::move(*bound);
}

inline items::InventoryModel Inventory(
    const items::InventoryPolicy& policy = items::kCarriedPolicy,
    items::InventoryState state = {}) {
  auto inventory =
      items::InventoryModel::FromState(Catalog(), policy, std::move(state));
  INFO(inventory.error_or(""));
  REQUIRE(inventory.has_value());
  return std::move(*inventory);
}

inline items::BladeItem Blade(std::uint32_t id = 1, std::uint8_t category = 1,
                              std::size_t material = 3) {
  return {.definition = Definition(id),
          .category = category,
          .material = std::string(content::kMaterialIds.at(material))};
}

inline items::GripItem Grip(std::uint8_t sockets = 0) {
  return {.definition = Definition(96), .category = 1, .gem_capacity = sockets};
}

inline items::ArmorItem Armor(std::uint32_t id = 143, std::uint8_t category = 2,
                              std::size_t material = 3) {
  return {.definition = Definition(id),
          .category = category,
          .material = std::string(content::kMaterialIds.at(material))};
}

inline items::GemItem Gem(std::uint32_t id = 261) {
  return {.definition = Definition(id)};
}

inline items::ItemHandle At(const items::InventoryModel& inventory,
                            items::InventoryTable table, std::size_t slot) {
  const auto handle = inventory.HandleAt(table, slot);
  REQUIRE(handle.has_value());
  return *handle;
}

class LiveInventory {
 public:
  explicit LiveInventory(items::InventoryModel inventory = Inventory())
      : saved_(std::move(items::LiveInventoryOwner())),
        saved_invoked_(items::LiveInvokedMiscSlot()) {
    items::ReplaceLiveInventory(std::move(inventory));
  }
  ~LiveInventory() {
    items::LiveInventoryOwner() = std::move(saved_);
    items::LiveInvokedMiscSlot() = saved_invoked_;
  }
  LiveInventory(const LiveInventory&) = delete;
  LiveInventory& operator=(const LiveInventory&) = delete;
  LiveInventory(LiveInventory&&) = delete;
  LiveInventory& operator=(LiveInventory&&) = delete;

 private:
  std::optional<items::InventoryModel> saved_;
  std::uint16_t saved_invoked_;
};
}  // namespace workshop_tests
