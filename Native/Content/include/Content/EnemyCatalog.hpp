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

#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/SpeciesCatalog.hpp"

namespace VS::Content {

inline constexpr std::string_view kEnemiesPath{"catalogs/enemies/enemies.csv"};
inline constexpr std::string_view kEnemyPartsPath{
    "catalogs/enemies/enemy-parts.csv",
};
inline constexpr std::string_view kEnemyDamageSharesPath{
    "catalogs/enemies/enemy-damage-shares.csv",
};
inline constexpr std::string_view kEnemyMobilitySetsPath{
    "catalogs/enemies/enemy-mobility-sets.csv",
};
inline constexpr std::string_view kEnemyMobilityPartsPath{
    "catalogs/enemies/enemy-mobility-parts.csv",
};
inline constexpr std::size_t kEnemyCatalogTableCount = 5;
using EnemyCatalogTexts =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped array alias.
    std::array<std::string_view, kEnemyCatalogTableCount>;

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

struct EnemyDamageShare {
  std::string target_part;
  std::uint32_t percent = 0;
  bool operator==(const EnemyDamageShare&) const = default;
};

struct EnemyPartDefinition {
  std::string part;
  std::uint32_t hp = 0;
  std::int32_t agility_defense_bonus = 0;
  std::uint32_t chain_evasion = 0;
  std::array<std::int32_t, kDamageTypes.size()> types{};
  std::array<std::int32_t, kPartAffinities.size()> affinities{};
  // Sparse, in body-plan target order. An unlisted pair contributes zero.
  std::vector<EnemyDamageShare> damage_shares;
  bool operator==(const EnemyPartDefinition&) const = default;
};

struct EnemyMobilityPart {
  std::string part;
  // Planning always reads the part; live cripple checks can exclude it.
  bool status_check = true;
  bool operator==(const EnemyMobilityPart&) const = default;
};

// Action bindings and AI parameters are not yet implemented here.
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
  std::vector<EnemyPartDefinition> parts;
  std::vector<EnemyMobilityPart> mobility;
  std::string default_target_part;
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
  // Texts follow EnemyCatalogSources: enemies, part stats, damage shares,
  // mobility sets and their ordered part bindings.
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> Parse(
      const EnemyCatalogTexts& texts, EnemyCatalogDependencies dependencies,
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
  using Rows = std::array<std::vector<TableRow>, kEnemyCatalogTableCount>;
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> FromRows(
      const Rows& rows, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body);

  EnemyCatalogDependencies m_dependencies_;
  std::vector<EnemyDefinition> m_definitions_;
  std::vector<std::uint32_t> m_by_id_;
  std::uint64_t m_token_ = 0;
};

[[nodiscard]] const TableSpec& EnemyTableSpec();
[[nodiscard]] const TableSpec& EnemyPartTableSpec();
[[nodiscard]] const TableSpec& EnemyDamageShareTableSpec();
[[nodiscard]] const TableSpec& EnemyMobilitySetTableSpec();
[[nodiscard]] const TableSpec& EnemyMobilityPartTableSpec();
[[nodiscard]] std::array<CatalogTableSource, kEnemyCatalogTableCount>
EnemyCatalogSources();

}  // namespace VS::Content
