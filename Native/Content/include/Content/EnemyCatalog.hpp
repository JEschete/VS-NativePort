#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/SpeciesCatalog.hpp"

namespace VS::Content {

inline constexpr std::string_view kEnemiesPath{"catalogs/enemies/enemies.csv"};

struct EnemyInitialStats {
  std::uint32_t hp = 0;
  std::uint32_t mp = 0;
  std::uint32_t strength = 0;
  std::uint32_t intelligence = 0;
  std::uint32_t agility = 0;
  std::uint32_t reach = 0;
  std::uint32_t recovery_delay_bonus = 0;
  bool operator==(const EnemyInitialStats&) const = default;
};

struct EnemyMovement {
  std::uint32_t movement_class = 0;
  std::uint32_t walk_speed = 0;
  std::uint32_t gait_class = 0;
  std::uint32_t run_speed = 0;
  bool operator==(const EnemyMovement&) const = default;
};

// The scalar/relational portion of an enemy definition. Part statistics,
// action bindings and AI parameters are not yet implemented here.
struct EnemyDefinition {
  std::string id;
  SpeciesRef species;
  std::optional<std::string> name;
  std::string archetype;
  LoadoutRef loadout;
  EnemyLootRef loot;
  EnemyInitialStats stats;
  EnemyMovement movement;
  std::uint32_t status_immunities = 0;
};

struct EnemyRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;
  bool operator==(const EnemyRef&) const = default;
};

struct EnemyCatalogDependencies {
  SpeciesCatalog species;
  EquipmentTemplateCatalog equipment;
  LoadoutCatalog loadouts;
  EnemyLootCatalog loot;
};

class EnemyCatalog {
 public:
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> Parse(
      std::string_view text, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body);
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> Load(
      const CatalogDatabase& database, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body);
  [[nodiscard]] const EnemyCatalogDependencies& Dependencies() const {
    return m_dependencies_;
  }
  [[nodiscard]] std::span<const EnemyDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] std::optional<EnemyRef> Find(std::string_view id) const;
  [[nodiscard]] const EnemyDefinition* Get(EnemyRef ref) const;

 private:
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> FromRows(
      std::span<const TableRow> rows, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body);

  EnemyCatalogDependencies m_dependencies_;
  std::vector<EnemyDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& EnemyTableSpec();
[[nodiscard]] CatalogTableSource EnemyCatalogSource();

}  // namespace VS::Content
