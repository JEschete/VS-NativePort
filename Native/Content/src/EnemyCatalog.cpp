#include "Content/EnemyCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <utility>

#include "Content/EquipmentTemplateFields.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/StatusCatalog.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr std::array<std::string_view, 1> kKey{"id"};
enum Column : std::size_t {
  kId,
  kExtends,
  kSpecies,
  kName,
  kArchetype,
  kLoadout,
  kLoot,
  kHp,
  kMp,
  kStrength,
  kIntelligence,
  kAgility,
  kReach,
  kRecovery,
  kMovement,
  kWalkSpeed,
  kGait,
  kRunSpeed,
  kImmunities,
};
using BodyCounts = std::map<std::string, std::size_t, std::less<>>;

constexpr ColumnSpec Ref(std::string_view name, std::string_view target,
                         std::string_view description, bool clearable = false) {
  return {.name = name,
          .type = ColumnType::kReference,
          .references = target,
          .description = description,
          .optional = true,
          .allow_none = clearable};
}

ColumnSpec Flags(std::string_view name, std::span<const EnumValue> domain,
                 std::string_view description) {
  return {.name = name,
          .type = ColumnType::kFlags,
          .maximum = std::numeric_limits<std::uint32_t>::max(),
          .references = {},
          .description = description,
          .enumeration = domain,
          .optional = true};
}

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<void, std::string> CheckComplete(const TableRow& row) {
  const auto columns = EnemyTableSpec().columns;
  for (std::size_t column = kSpecies; column < columns.size(); ++column) {
    if (column != kName && column != kArchetype && row.cells[column].empty()) {
      return std::unexpected(CellError(row.source, row.line,
                                       columns[column].name,
                                       "required after enemy inheritance"));
    }
  }
  return {};
}

std::expected<void, std::string> CheckBody(
    const TableRow& row, const std::string& archetype,
    const BodyPlanDefinition& plan, const SpeciesBodyResolver& resolve_body,
    BodyCounts& bodies) {
  auto found = bodies.find(archetype);
  if (found == bodies.end()) {
    auto count = resolve_body(archetype);
    if (!count) {
      return std::unexpected(
          CellError(row.source, row.line, "archetype",
                    std::format("{}: {}", archetype, count.error())));
    }
    found = bodies.emplace(archetype, *count).first;
  }
  if (auto valid = ValidateBodyPlanSkeleton(plan, found->second); !valid) {
    return std::unexpected(
        CellError(row.source, row.line, "archetype", valid.error()));
  }
  return {};
}

std::expected<void, std::string> CheckName(
    const TableRow& row, const std::optional<std::string>& name,
    const NativeTextCatalog& names) {
  if (name) {
    if (auto found = names.Find(*name); !found) {
      return std::unexpected(
          CellError(row.source, row.line, "name", found.error()));
    }
  }
  return {};
}

std::uint32_t Quantity(const TableRow& row, std::size_t column) {
  return static_cast<std::uint32_t>(row.values[column]);
}

void ReadStats(const TableRow& row, EnemyDefinition& definition) {
  definition.stats = {.hp = Quantity(row, kHp),
                      .mp = Quantity(row, kMp),
                      .strength = Quantity(row, kStrength),
                      .intelligence = Quantity(row, kIntelligence),
                      .agility = Quantity(row, kAgility),
                      .reach = Quantity(row, kReach),
                      .recovery_delay_bonus = Quantity(row, kRecovery)};
  definition.movement = {.movement_class = Quantity(row, kMovement),
                         .walk_speed = Quantity(row, kWalkSpeed),
                         .gait_class = Quantity(row, kGait),
                         .run_speed = Quantity(row, kRunSpeed)};
  definition.status_immunities = Quantity(row, kImmunities);
}

std::expected<EnemyDefinition, std::string> ResolveEnemy(
    const TableRow& row, const EnemyCatalogDependencies& dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
    BodyCounts& bodies) {
  if (auto valid = CheckComplete(row); !valid) {
    return std::unexpected(valid.error());
  }
  const auto species_ref = dependencies.species.Find(row.cells[kSpecies]);
  const auto* species =
      species_ref ? dependencies.species.Get(*species_ref) : nullptr;
  if (!species_ref || species == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "species", "missing species"));
  }
  const auto* plan = dependencies.species.BodyPlans().Get(species->body_plan);
  if (plan == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "species", "invalid body plan"));
  }
  const auto loadout_ref = dependencies.loadouts.Find(row.cells[kLoadout]);
  const auto* loadout =
      loadout_ref ? dependencies.loadouts.Get(*loadout_ref) : nullptr;
  if (!loadout_ref || loadout == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "loadout", "missing loadout"));
  }
  const auto loot_ref = dependencies.loot.Find(row.cells[kLoot]);
  const auto* loot = loot_ref ? dependencies.loot.Get(*loot_ref) : nullptr;
  if (!loot_ref || loot == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "loot", "missing loot definition"));
  }
  if (auto valid =
          dependencies.equipment.ValidateEnemyBinding(*loadout, *plan, *loot);
      !valid) {
    return std::unexpected(
        CellError(row.source, row.line, "loadout", valid.error()));
  }
  EnemyDefinition definition{
      .id = row.cells[kId],
      .species = *species_ref,
      .name = row.cells[kName].empty() ? species->name : row.cells[kName],
      .archetype = row.cells[kArchetype].empty() ? species->archetype
                                                 : row.cells[kArchetype],
      .loadout = *loadout_ref,
      .loot = *loot_ref,
      .stats = {},
      .movement = {}};
  if (IsExplicitNoneReference(EnemyTableSpec().columns[kName],
                              row.cells[kName])) {
    definition.name.reset();
  }
  if (auto valid = CheckName(row, definition.name, names); !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid =
          CheckBody(row, definition.archetype, *plan, resolve_body, bodies);
      !valid) {
    return std::unexpected(valid.error());
  }
  ReadStats(row, definition);
  return definition;
}

}  // namespace

const TableSpec& EnemyTableSpec() {
  using equipment_fields::Quantity;
  static const std::array columns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable concrete enemy identity, independent "
                                "of zone and display name."},
      Ref("extends", "enemies", "Parent variant; none clears.", true),
      Ref("species", "species",
          "Species and body plan, required after inheritance."),
      Ref("name", kNativeTextCatalogId,
          "Native-text name override; blank root uses the species name, none "
          "means unnamed.",
          true),
      Ref("archetype", "archetypes",
          "Body/animation override; blank root uses the species archetype."),
      Ref("loadout", "loadouts",
          "Required complete equipment composition; use an empty loadout for "
          "none."),
      Ref("loot", "loot",
          "Required equipment-loot definition; use an empty definition for no "
          "rolls."),
      Quantity("hp",
               "Initial hit points before the existing spawn variance and stat "
               "clamp."),
      Quantity("mp",
               "Initial magic points; zero stays zero without a spawn-variance "
               "draw."),
      Quantity("strength",
               "Base strength before spawn variance and stat clamping."),
      Quantity("intelligence",
               "Base intelligence before spawn variance and stat clamping."),
      Quantity("agility",
               "Base agility before spawn variance and stat clamping."),
      Quantity("reach",
               "Added to each weapon range extent in 32-world-unit steps."),
      Quantity("recovery_delay_bonus",
               "Added to applicable action delays; combined delay is scaled by "
               "256/35 battle updates."),
      Flags("movement_class", kEnemyMovementFlags,
            "Walking capabilities; exact flight/drop gaits also select initial "
            "placement."),
      Quantity("walk_speed",
               "Walking speed before the existing 9/10 spawn scaling."),
      Flags("gait_class", kEnemyMovementFlags,
            "Alternate capabilities using run_speed, not initial placement."),
      Quantity("run_speed",
               "Running speed before the existing 9/10 spawn scaling."),
      Flags("status_immunities", StatusFlags(),
            "Statuses the enemy cannot receive; spell-immunity also starts "
            "active."),
  };
  static const TableSpec spec{
      .name = "enemies",
      .description =
          "Inherited native enemy scalars and validated relational bindings.",
      .columns = columns,
      .key = kKey};
  return spec;
}

std::expected<EnemyCatalog, std::string> EnemyCatalog::FromRows(
    std::span<const TableRow> rows, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body) {
  if (!resolve_body) return std::unexpected("enemies: missing body resolver");
  if (rows.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("enemy catalog exceeds the native handle range");
  }
  auto expanded = ExpandTableInheritance(EnemyTableSpec(), rows);
  if (!expanded) return std::unexpected(expanded.error());
  EnemyCatalog catalog;
  catalog.m_dependencies_ = std::move(dependencies);
  BodyCounts bodies;
  for (const auto& row : *expanded) {
    auto definition =
        ResolveEnemy(row, catalog.m_dependencies_, names, resolve_body, bodies);
    if (!definition) return std::unexpected(definition.error());
    catalog.m_by_id_.push_back(
        static_cast<std::uint32_t>(catalog.m_definitions_.size()));
    catalog.m_definitions_.push_back(std::move(*definition));
  }
  std::ranges::sort(catalog.m_by_id_, {}, [&](std::uint32_t index) {
    return std::string_view(catalog.m_definitions_[index].id);
  });
  catalog.m_token_ = NextToken();
  return catalog;
}

std::expected<EnemyCatalog, std::string> EnemyCatalog::Parse(
    std::string_view text, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body) {
  auto rows = ReadTable(EnemyTableSpec(), text, kEnemiesPath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(dependencies), names, resolve_body);
}

std::expected<EnemyCatalog, std::string> EnemyCatalog::Load(
    const CatalogDatabase& database, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body) {
  auto rows = database.Read(EnemyTableSpec());
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(dependencies), names, resolve_body);
}

std::optional<EnemyRef> EnemyCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return EnemyRef{.index = *found, .catalog = m_token_};
}

const EnemyDefinition* EnemyCatalog::Get(EnemyRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

CatalogTableSource EnemyCatalogSource() {
  return {EnemyTableSpec(), Platform::Utf8Path(kEnemiesPath)};
}

}  // namespace VS::Content
