#pragma once

#include <array>
#include <cstddef>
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

struct EquipmentRange {
  // Extents use 32-world-unit steps; pitch uses 1/32 turns.
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  std::uint32_t z = 0;
  std::uint32_t shape = 0;
  std::uint32_t pitch = 0;
  bool operator==(const EquipmentRange&) const = default;
};

struct BladeTemplateDefinition {
  std::string id;
  ItemRef item;
  EquipmentAttributes attributes;
  std::string material;
  std::string model;
  std::uint32_t category = 0;
  EquipmentDurability durability;
  std::uint32_t damage_type = 0;
  std::uint32_t cost_type = 0;
  std::uint32_t cost = 0;
  std::uint32_t recovery_delay = 0;
  EquipmentRange range;
  EquipmentClassRatings classes{};
  EquipmentAffinities affinities{};
};

struct GripTemplateDefinition {
  std::string id;
  ItemRef item;
  EquipmentAttributes attributes;
  std::uint32_t category = 0;
  std::uint32_t gem_capacity = 0;
  EquipmentTypeRatings types{};
};

struct GemTemplateDefinition {
  std::string id;
  ItemRef item;
  EquipmentAttributes attributes;
  std::uint32_t effect = 0;
  EquipmentClassRatings classes{};
  EquipmentAffinities affinities{};
};

enum class WeaponComponentKind { kBlade, kGrip, kGem };
inline constexpr std::size_t kWeaponComponentKindCount = 3;

struct WeaponComponentRef {
  WeaponComponentKind kind = WeaponComponentKind::kBlade;
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const WeaponComponentRef&) const = default;
};

class WeaponComponentCatalog {
 public:
  [[nodiscard]] static std::expected<WeaponComponentCatalog, std::string> Parse(
      std::string_view blades, std::string_view grips, std::string_view gems,
      ItemCatalog items, const MaterialCatalog& materials,
      const EquipmentAppearanceResolver& resolve_appearance);
  [[nodiscard]] static std::expected<WeaponComponentCatalog, std::string> Load(
      const CatalogDatabase& database, ItemCatalog items,
      const MaterialCatalog& materials,
      const EquipmentAppearanceResolver& resolve_appearance);
  [[nodiscard]] const ItemCatalog& Items() const { return m_items_; }
  [[nodiscard]] std::span<const BladeTemplateDefinition> Blades() const {
    return m_blades_;
  }
  [[nodiscard]] std::span<const GripTemplateDefinition> Grips() const {
    return m_grips_;
  }
  [[nodiscard]] std::span<const GemTemplateDefinition> Gems() const {
    return m_gems_;
  }
  [[nodiscard]] std::optional<WeaponComponentRef> Find(
      WeaponComponentKind kind, std::string_view id) const;
  [[nodiscard]] const BladeTemplateDefinition* Blade(
      WeaponComponentRef ref) const;
  [[nodiscard]] const GripTemplateDefinition* Grip(
      WeaponComponentRef ref) const;
  [[nodiscard]] const GemTemplateDefinition* Gem(WeaponComponentRef ref) const;

 private:
  [[nodiscard]] static std::expected<WeaponComponentCatalog, std::string>
  FromRows(
      const std::array<std::vector<TableRow>, kWeaponComponentKindCount>& rows,
      ItemCatalog items, const MaterialCatalog& materials,
      const EquipmentAppearanceResolver& resolve_appearance);
  [[nodiscard]] std::string_view IdOf(WeaponComponentRef ref) const;

  ItemCatalog m_items_;
  std::vector<BladeTemplateDefinition> m_blades_;
  std::vector<GripTemplateDefinition> m_grips_;
  std::vector<GemTemplateDefinition> m_gems_;
  std::vector<WeaponComponentRef> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& BladeTemplateTableSpec();
[[nodiscard]] const TableSpec& GripTemplateTableSpec();
[[nodiscard]] const TableSpec& GemTemplateTableSpec();
[[nodiscard]] std::array<CatalogTableSource, kWeaponComponentKindCount>
WeaponComponentCatalogSources();

}  // namespace VS::Content
