#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EquipmentTemplate.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/MaterialCatalog.hpp"

namespace VS::Content {

inline constexpr std::string_view kArmorTemplatesPath{
    "catalogs/items/armor-loadouts.csv",
};

struct ArmorTemplateDefinition {
  std::string id;
  ItemRef item;
  std::string material;
  std::optional<std::string> model;
  // Derived from the item's kind, not another authored identity.
  std::uint32_t category = 0;
  EquipmentDurability durability;
  std::uint32_t gem_capacity = 0;
  EquipmentAttributes attributes;
  EquipmentTypeRatings types{};
  EquipmentClassRatings classes{};
  EquipmentAffinities affinities{};
};

struct ArmorTemplateRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const ArmorTemplateRef&) const = default;
};

class ArmorTemplateCatalog {
 public:
  [[nodiscard]] static std::expected<ArmorTemplateCatalog, std::string> Parse(
      std::string_view text, ItemCatalog items,
      const MaterialCatalog& materials,
      const EquipmentAppearanceResolver& resolve_appearance);
  [[nodiscard]] static std::expected<ArmorTemplateCatalog, std::string> Load(
      const CatalogDatabase& database, ItemCatalog items,
      const MaterialCatalog& materials,
      const EquipmentAppearanceResolver& resolve_appearance);
  [[nodiscard]] std::span<const ArmorTemplateDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] const ItemCatalog& Items() const { return m_items_; }
  [[nodiscard]] std::optional<ArmorTemplateRef> Find(std::string_view id) const;
  [[nodiscard]] const ArmorTemplateDefinition* Get(ArmorTemplateRef ref) const;

 private:
  [[nodiscard]] static std::expected<ArmorTemplateCatalog, std::string>
  FromRows(std::span<const TableRow> rows, ItemCatalog items,
           const MaterialCatalog& materials,
           const EquipmentAppearanceResolver& resolve_appearance);

  ItemCatalog m_items_;
  std::vector<ArmorTemplateDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& ArmorTemplateTableSpec();
[[nodiscard]] CatalogTableSource ArmorTemplateCatalogSource();

}  // namespace VS::Content
