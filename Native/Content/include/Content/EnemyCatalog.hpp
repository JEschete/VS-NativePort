#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActionCatalog.hpp"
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
inline constexpr std::string_view kEnemyActionSetsPath{
    "catalogs/enemies/enemy-action-sets.csv",
};
inline constexpr std::string_view kEnemyActionsPath{
    "catalogs/enemies/enemy-actions.csv",
};
inline constexpr std::string_view kEnemyImportsPath{
    "catalogs/enemies/enemy-imports.csv",
};
inline constexpr std::string_view kEnemyActorBindingsPath{
    "catalogs/enemies/enemy-actor-bindings.csv",
};
inline constexpr std::size_t kEnemyCatalogTableCount = 9;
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

struct EnemyActionBinding {
  std::optional<std::string> action;
  // No binding means keep the current bank, not stop animation.
  std::optional<std::string> animation;
  // Explicit failed request, also leaving the current bank unchanged.
  bool refuse_animation = false;
  bool operator==(const EnemyActionBinding&) const = default;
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
  std::vector<EnemyActionBinding> actions;
  bool operator==(const EnemyPartDefinition&) const = default;
};

struct EnemyMobilityPart {
  std::string part;
  // Planning always reads the part; live cripple checks can exclude it.
  bool status_check = true;
  bool operator==(const EnemyMobilityPart&) const = default;
};

struct EnemyAiParameters {
  std::uint32_t facing_turn_scale = 0;
  std::uint32_t wander_move_period = 0;
  std::uint32_t wander_rest_period = 0;
  std::uint32_t wander_restart_exponent = 0;
  std::uint32_t step_height = 0;
  std::uint32_t tile_step_limit = 1;
  std::uint32_t view_angle = 0;
  std::uint32_t perception_range_squared = 0;
  std::uint32_t relation_category = 0;
  std::uint32_t flee_rule = 0;
  std::uint32_t avoided_trap_marks = 0;
  bool approaches_target_point = false;
  bool walks_to_waypoints = false;
  bool chases_lost_target = false;
  bool area_lock = false;
  bool ignores_line_of_sight = false;
  bool decays_hostility = false;
  bool shares_ally_hostility = false;
  bool hostile_on_harm = false;
  bool hostile_on_unprovoked_harm = false;
  bool can_ally_with_ashley = false;
  bool orbiting_boss = false;
  bool operator==(const EnemyAiParameters&) const = default;
};

// Original source values, not inherited gameplay settings or native identity.
// `id` is the import row's (enemy-import.map.zone009.0), the provenance an
// imported room placement names as its `template`.
struct EnemyImportProvenance {
  std::string id;
  std::string source;
  std::string source_sha256;
  std::uint32_t zone_index = 0;
  std::uint32_t template_index = 0;
  std::uint32_t template_offset = 0;
  std::uint16_t sub_type = 0;
  std::uint8_t model_id = 0;
  std::uint32_t ai_settings = 0;
  bool operator==(const EnemyImportProvenance&) const = default;
};

struct EnemyActorBinding {
  // Copied script/model consumers only; the enemy ID remains native identity.
  std::optional<std::uint8_t> legacy_model_id;
  std::optional<std::string> secondary_body;
  bool model_less = false;
  bool operator==(const EnemyActorBinding&) const = default;
};

struct EnemyDefinition {
  std::string id;
  SpeciesRef species;
  std::optional<std::string> name;
  std::string archetype;
  LoadoutRef loadout;
  EnemyLootRef loot;
  EnemyInitialStats stats;
  EnemyMovement movement;
  EnemyAiParameters ai;
  EnemyActorBinding actor;
  std::uint32_t status_immunities = 0;
  std::vector<EnemyPartDefinition> parts;
  std::vector<EnemyMobilityPart> mobility;
  std::string default_target_part;
  std::vector<EnemyImportProvenance> imports;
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
  ActionCatalog actions;
};

// Required when a binding names an animation. The existing model/animation
// producer must validate its payload, dependencies and compatibility with the
// actual archetype body. No legacy encoder is part of this contract.
using EnemyAnimationResolver =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped callback alias.
    std::function<std::expected<void, std::string>(std::string_view archetype,
                                                   std::string_view animation)>;

using EnemySecondaryBodyResolver =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped callback alias.
    std::function<std::expected<void, std::string>(std::string_view model)>;

class EnemyCatalog {
 public:
  // Texts follow EnemyCatalogSources: enemies, part stats, damage shares,
  // mobility sets/bindings, action sets/bindings, provenance and actor
  // bindings.
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> Parse(
      const EnemyCatalogTexts& texts, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
      const EnemyAnimationResolver& resolve_animation = {},
      const EnemySecondaryBodyResolver& resolve_secondary_body = {});
  [[nodiscard]] static std::expected<EnemyCatalog, std::string> Load(
      const CatalogDatabase& database, EnemyCatalogDependencies dependencies,
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
      const EnemyAnimationResolver& resolve_animation = {},
      const EnemySecondaryBodyResolver& resolve_secondary_body = {});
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
      const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
      const EnemyAnimationResolver& resolve_animation,
      const EnemySecondaryBodyResolver& resolve_secondary_body);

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
[[nodiscard]] const TableSpec& EnemyActionSetTableSpec();
[[nodiscard]] const TableSpec& EnemyActionTableSpec();
[[nodiscard]] const TableSpec& EnemyImportTableSpec();
[[nodiscard]] const TableSpec& EnemyActorBindingTableSpec();
[[nodiscard]] std::array<CatalogTableSource, kEnemyCatalogTableCount>
EnemyCatalogSources();

// The enemy-imports row id the import gives original `(source,
// template_index)`: enemy-import.<source's lowercase directories and stem>.
// <template_index>, e.g. enemy-import.map.zone009.0 for MAP/ZONE009.ZND slot
// 0. Refuses a source DiscFileId names no id for.
[[nodiscard]] std::expected<std::string, std::string> EnemyImportId(
    std::string_view source, std::uint32_t template_index);

}  // namespace VS::Content
