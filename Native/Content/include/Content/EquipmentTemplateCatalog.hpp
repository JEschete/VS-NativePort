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

#include "Content/ArmorTemplateCatalog.hpp"
#include "Content/LoadoutCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/WeaponComponentCatalog.hpp"

namespace VS::Content {

struct EnemyLootDefinition;

using TemplateGemSockets = std::vector<std::optional<WeaponComponentRef>>;

struct WeaponTemplateDefinition {
  std::string id;
  WeaponComponentRef blade;
  std::optional<WeaponComponentRef> grip;
  std::optional<std::string> name;
  TemplateGemSockets gems;
};

struct ShieldTemplateDefinition {
  std::string id;
  ArmorTemplateRef base;
  TemplateGemSockets gems;
};

struct EquipmentTemplateRef {
  LoadoutEquipmentKind kind = LoadoutEquipmentKind::kWeapon;
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const EquipmentTemplateRef&) const = default;
};

inline constexpr std::size_t kEquipmentTemplateTableCount = 4;
using EquipmentTemplateTexts =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped array alias.
    std::array<std::string_view, kEquipmentTemplateTableCount>;

class EquipmentTemplateCatalog {
 public:
  // Texts follow EquipmentTemplateCatalogSources: weapons, shields, gem sets,
  // then their explicitly ordered sockets.
  [[nodiscard]] static std::expected<EquipmentTemplateCatalog, std::string>
  Parse(const EquipmentTemplateTexts& texts, WeaponComponentCatalog components,
        ArmorTemplateCatalog armor, const NativeTextCatalog& names);
  [[nodiscard]] static std::expected<EquipmentTemplateCatalog, std::string>
  Load(const CatalogDatabase& database, WeaponComponentCatalog components,
       ArmorTemplateCatalog armor, const NativeTextCatalog& names);
  [[nodiscard]] const WeaponComponentCatalog& Components() const {
    return m_components_;
  }
  [[nodiscard]] const ArmorTemplateCatalog& ArmorTemplates() const {
    return m_armor_;
  }
  [[nodiscard]] std::span<const WeaponTemplateDefinition> Weapons() const {
    return m_weapons_;
  }
  [[nodiscard]] std::span<const ShieldTemplateDefinition> Shields() const {
    return m_shields_;
  }
  [[nodiscard]] std::optional<EquipmentTemplateRef> Find(
      LoadoutEquipmentKind kind, std::string_view id) const;
  [[nodiscard]] const WeaponTemplateDefinition* Weapon(
      EquipmentTemplateRef ref) const;
  [[nodiscard]] const ShieldTemplateDefinition* Shield(
      EquipmentTemplateRef ref) const;
  [[nodiscard]] const ArmorTemplateDefinition* Armor(
      EquipmentTemplateRef ref) const;
  [[nodiscard]] std::expected<void, std::string> Validate(
      LoadoutEquipmentKind kind, std::string_view id) const;
  // Bind structurally validated catalogs for one enemy. Zero-chance absent
  // slots remain valid; this checks the graph, not RNG execution.
  [[nodiscard]] std::expected<void, std::string> ValidateEnemyBinding(
      const LoadoutDefinition& loadout, const BodyPlanDefinition& plan,
      const EnemyLootDefinition& loot) const;

 private:
  using Rows = std::array<std::vector<TableRow>, kEquipmentTemplateTableCount>;
  [[nodiscard]] static std::expected<EquipmentTemplateCatalog, std::string>
  FromRows(const Rows& rows, WeaponComponentCatalog components,
           ArmorTemplateCatalog armor, const NativeTextCatalog& names);
  [[nodiscard]] std::string_view IdOf(EquipmentTemplateRef ref) const;
  void Index();

  WeaponComponentCatalog m_components_;
  ArmorTemplateCatalog m_armor_;
  std::vector<WeaponTemplateDefinition> m_weapons_;
  std::vector<ShieldTemplateDefinition> m_shields_;
  std::vector<EquipmentTemplateRef> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] std::array<CatalogTableSource, kEquipmentTemplateTableCount>
EquipmentTemplateCatalogSources();

}  // namespace VS::Content
