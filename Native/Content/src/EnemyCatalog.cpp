#include "Content/EnemyCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/EquipmentTemplateFields.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/JsonText.hpp"
#include "Content/StatusCatalog.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/ZoneTables.hpp"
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
  kMobility,
  kTargetPart,
  kFacingTurnScale,
  kWanderMovePeriod,
  kWanderRestPeriod,
  kWanderRestartExponent,
  kStepHeight,
  kTileStepLimit,
  kViewAngle,
  kPerceptionRangeSquared,
  kRelationCategory,
  kFleeRule,
  kAvoidedTrapMarks,
  kApproachesTargetPoint,
  kWalksToWaypoints,
  kChasesLostTarget,
  kAreaLock,
  kIgnoresLineOfSight,
  kDecaysHostility,
  kSharesAllyHostility,
  kHostileOnHarm,
  kHostileOnUnprovokedHarm,
  kCanAllyWithAshley,
  kOrbitingBoss,
};
using BodyCounts = std::map<std::string, std::size_t, std::less<>>;
constexpr std::size_t kOwner = 1;
constexpr std::size_t kPart = 2;
constexpr std::size_t kPartHp = 3;
constexpr std::size_t kPartAgility = 4;
constexpr std::size_t kPartChain = 5;
constexpr std::size_t kPartTypes = 6;
constexpr std::size_t kPartAffinitiesColumn = 10;
constexpr std::size_t kPartActions = 17;
constexpr std::size_t kShareTarget = 3;
constexpr std::size_t kSharePercent = 4;
using PartRows = std::map<std::string, TableRow, std::less<>>;
using ShareRows = std::map<std::pair<std::string, std::string>, TableRow>;
struct JoinedRows {
  PartRows parts;
  ShareRows shares;
};
using RowGroups = std::vector<std::vector<const TableRow*>>;
using OrderedSets = std::map<std::string, std::vector<const TableRow*>>;
constexpr std::size_t kArraySet = 1;
constexpr std::size_t kArrayOrder = 2;
enum MobilityColumn : std::size_t {
  kMobilityPart = 3,
  kMobilityStatusCheck,
};
constexpr std::size_t kAction = 3;
constexpr std::size_t kAnimation = 4;
constexpr std::size_t kRefuseAnimation = 5;
using AnimationPairs = std::set<std::pair<std::string, std::string>>;
constexpr std::array<EnumValue, 2> kStatusChecks{{
    {0, "disabled"},
    {1, "enabled"},
}};
constexpr std::array<EnumValue, 3> kTrapMarks{{
    {1, "flag_100"},
    {2, "flag_200"},
    {4, "disabled"},
}};
constexpr std::uint32_t kMaxWanderRestartExponent = 30;
constexpr std::uint32_t kFullViewAngleDegrees = 360;
constexpr std::size_t kImportTable = 7;
constexpr std::size_t kActorBindingTable = 8;
enum ActorBindingColumn : std::size_t {
  kLegacyModel = 1,
  kSecondaryBody,
  kModelLess,
};
enum ImportColumn : std::size_t {
  kImportId,
  kImportEnemy,
  kImportSource,
  kImportHash,
  kImportZone,
  kImportIndex,
  kImportOffset,
  kImportSubType,
  kImportModel,
  kImportAi,
};
using Imports =  // NOLINTNEXTLINE(whitespace/indent_namespace)
    std::map<std::string, std::vector<EnemyImportProvenance>, std::less<>>;

std::expected<EnemyActorBinding, std::string> ReadActorBinding(
    const TableRow& row, const EnemySecondaryBodyResolver& resolve,
    std::set<std::string>& verified) {
  EnemyActorBinding binding;
  if (!row.cells[kLegacyModel].empty()) {
    binding.legacy_model_id =
        static_cast<std::uint8_t>(row.values[kLegacyModel]);
  }
  binding.model_less = row.values[kModelLess] != 0;
  const auto& model = row.cells[kSecondaryBody];
  if (!model.empty() &&
      !IsExplicitNoneReference(
          EnemyActorBindingTableSpec().columns[kSecondaryBody], model)) {
    if (!verified.contains(model)) {
      if (!resolve) {
        return std::unexpected(CellError(row.source, row.line, "secondary_body",
                                         "missing secondary body resolver"));
      }
      auto valid = resolve(model);
      if (!valid) {
        return std::unexpected(
            CellError(row.source, row.line, "secondary_body",
                      std::format("{}: {}", model, valid.error())));
      }
      verified.insert(model);
    }
    binding.secondary_body = model;
  }
  return binding;
}

std::expected<std::vector<EnemyActorBinding>, std::string> InheritActorBindings(
    const TableInheritance& enemies, std::span<const TableRow> rows,
    const EnemySecondaryBodyResolver& resolve) {
  std::map<std::string_view, std::size_t> owners;
  for (std::size_t index = 0; index < enemies.rows.size(); ++index) {
    owners.emplace(enemies.rows[index].cells[kId], index);
  }
  std::vector<const TableRow*> bindings(enemies.rows.size());
  for (const auto& row : rows) {
    const auto owner = owners.find(row.cells[kId]);
    if (owner == owners.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "id", "missing enemy owner"));
    }
    bindings[owner->second] = &row;
  }
  std::vector<EnemyActorBinding> result(enemies.rows.size());
  std::set<std::string> verified;
  for (const auto index : enemies.order) {
    if (bindings[index] == nullptr) {
      if (const auto parent = enemies.parents[index]) {
        bindings[index] = bindings[*parent];
      }
    }
    if (bindings[index] == nullptr) {
      const auto& enemy = enemies.rows[index];
      return std::unexpected(
          CellError(enemy.source, enemy.line, "id",
                    "missing actor binding after enemy inheritance"));
    }
    auto binding = ReadActorBinding(*bindings[index], resolve, verified);
    if (!binding) return std::unexpected(binding.error());
    result[index] = std::move(*binding);
  }
  return result;
}

std::expected<Imports, std::string> ReadImports(
    std::span<const TableRow> rows, std::span<const TableRow> enemies) {
  std::set<std::string_view> owners;
  for (const auto& enemy : enemies) owners.insert(enemy.cells[kId]);
  Imports imports;
  std::set<std::tuple<std::string_view, std::string_view, std::int64_t>>
      records;
  for (const auto& row : rows) {
    const auto& owner = row.cells[kImportEnemy];
    if (!owners.contains(owner)) {
      return std::unexpected(CellError(row.source, row.line, "enemy",
                                       "missing enemy '" + owner + "'"));
    }
    if (!IsDataRelativePath(row.cells[kImportSource])) {
      return std::unexpected(CellError(row.source, row.line, "source",
                                       "expected a data-relative source path"));
    }
    if (!IsLowercaseSha256(row.cells[kImportHash])) {
      return std::unexpected(CellError(row.source, row.line, "source_sha256",
                                       "expected a lowercase SHA-256 digest"));
    }
    if (!records
             .emplace(owner, row.cells[kImportSource], row.values[kImportIndex])
             .second) {
      return std::unexpected(CellError(
          row.source, row.line, "source",
          "duplicate source/template provenance for enemy '" + owner + "'"));
    }
    imports[owner].push_back(EnemyImportProvenance{
        .id = row.cells[kImportId],
        .source = row.cells[kImportSource],
        .source_sha256 = row.cells[kImportHash],
        .zone_index = static_cast<std::uint32_t>(row.values[kImportZone]),
        .template_index = static_cast<std::uint32_t>(row.values[kImportIndex]),
        .template_offset =
            static_cast<std::uint32_t>(row.values[kImportOffset]),
        .sub_type = static_cast<std::uint16_t>(row.values[kImportSubType]),
        .model_id = static_cast<std::uint8_t>(row.values[kImportModel]),
        .ai_settings = static_cast<std::uint32_t>(row.values[kImportAi])});
  }
  for (auto& [owner, origins] : imports) {
    std::ranges::sort(origins, [](const auto& left, const auto& right) {
      return std::tie(left.source, left.template_index) <
             std::tie(right.source, right.template_index);
    });
  }
  return imports;
}

// HP, MP and the attributes the live actor holds as signed 32-bit values.
constexpr ColumnSpec Stat(std::string_view name, std::string_view description) {
  ColumnSpec column = equipment_fields::Quantity(name, description);
  column.maximum = std::numeric_limits<std::int32_t>::max();
  return column;
}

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

constexpr ColumnSpec OptionalEnum(std::string_view name,
                                  std::span<const EnumValue> domain,
                                  std::string_view description) {
  auto column = EnumColumn(name, domain, description);
  column.optional = true;
  return column;
}

constexpr ColumnSpec Switch(std::string_view name,
                            std::string_view description) {
  return OptionalEnum(name, kStatusChecks, description);
}

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<OrderedSets, std::string> ReadOrderedSets(
    std::span<const TableRow> sets, std::span<const TableRow> parts) {
  OrderedSets grouped;
  for (const auto& row : sets) {
    grouped.emplace(row.cells[kId], std::vector<const TableRow*>{});
  }
  for (const auto& row : parts) {
    const auto owner = grouped.find(row.cells[kArraySet]);
    if (owner == grouped.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "set", "missing array set"));
    }
    owner->second.push_back(&row);
  }
  for (auto& [id, rows] : grouped) {
    std::ranges::sort(
        rows, {}, [](const TableRow* row) { return row->values[kArrayOrder]; });
    for (std::size_t index = 0; index < rows.size(); ++index) {
      const auto& row = *rows[index];
      if (row.values[kArrayOrder] != static_cast<std::int64_t>(index)) {
        return std::unexpected(
            CellError(row.source, row.line, "order",
                      "array set '" + id +
                          "': duplicate or noncontiguous order; expected " +
                          std::to_string(index)));
      }
    }
  }
  return grouped;
}

std::expected<void, std::string> BindPartReferences(
    const TableRow& enemy, const BodyPlanDefinition& plan,
    const OrderedSets& sets, EnemyDefinition& definition) {
  const auto has_part = [&](std::string_view part) {
    return std::ranges::find(plan.parts, part, &BodyPartDefinition::part) !=
           plan.parts.end();
  };
  const auto& target = enemy.cells[kTargetPart];
  if (!has_part(target)) {
    return std::unexpected(
        CellError(enemy.source, enemy.line, "default_target_part",
                  "unknown body-plan part '" + target + "'"));
  }
  definition.default_target_part = target;
  if (IsExplicitNoneReference(EnemyTableSpec().columns[kMobility],
                              enemy.cells[kMobility])) {
    return {};
  }
  const auto found = sets.find(enemy.cells[kMobility]);
  if (found == sets.end()) {
    return std::unexpected(CellError(enemy.source, enemy.line, "mobility",
                                     "missing mobility set"));
  }
  for (const auto* row : found->second) {
    const auto& part = row->cells[kMobilityPart];
    if (!has_part(part)) {
      return std::unexpected(CellError(row->source, row->line, "part",
                                       "enemy '" + enemy.cells[kId] +
                                           "': unknown body-plan part '" +
                                           part + "'"));
    }
    definition.mobility.push_back(
        {.part = part, .status_check = row->values[kMobilityStatusCheck] != 0});
  }
  return {};
}

bool NoActionField(const TableRow& row, std::size_t column) {
  return IsExplicitNoneReference(EnemyActionTableSpec().columns[column],
                                 row.cells[column]);
}

std::expected<void, std::string> CheckActionReferences(
    const OrderedSets& sets, const ActionCatalog& catalog) {
  std::set<std::string_view> ids;
  for (const auto rules :
       {std::span<const ActionRule>(catalog.actions),
        std::span<const ActionRule>(catalog.native_actions)}) {
    for (const auto& rule : rules) {
      if (!rule.id.empty() && !ids.insert(rule.id).second) {
        return std::unexpected("enemies: duplicate action identity '" +
                               rule.id + "'");
      }
    }
  }
  for (const auto& entry : sets) {
    for (const auto* row : entry.second) {
      for (const auto column : {kAction, kAnimation}) {
        if (row->cells[column].empty()) {
          return std::unexpected(
              CellError(row->source, row->line,
                        EnemyActionTableSpec().columns[column].name,
                        "use none for an empty binding"));
        }
      }
      if (!NoActionField(*row, kAction) && !ids.contains(row->cells[kAction])) {
        return std::unexpected(CellError(
            row->source, row->line, "action",
            "missing action definition '" + row->cells[kAction] + "'"));
      }
      if (row->values[kRefuseAnimation] != 0 &&
          !NoActionField(*row, kAnimation)) {
        return std::unexpected(
            CellError(row->source, row->line, "refuse_animation",
                      "a refused request cannot also name an animation bank"));
      }
    }
  }
  return {};
}

std::expected<void, std::string> CheckAnimation(
    const TableRow& row, const std::string& archetype,
    const EnemyAnimationResolver& resolve, AnimationPairs& verified) {
  const auto key = std::pair{archetype, row.cells[kAnimation]};
  if (verified.contains(key)) return {};
  if (!resolve) {
    return std::unexpected(CellError(row.source, row.line, "animation",
                                     "missing animation resolver"));
  }
  if (auto valid = resolve(key.first, key.second); !valid) {
    return std::unexpected(CellError(
        row.source, row.line, "animation",
        std::format("{} on {}: {}", key.second, key.first, valid.error())));
  }
  verified.insert(key);
  return {};
}

std::expected<void, std::string> BindPartActions(
    EnemyDefinition& enemy, const PartRows& parts, const OrderedSets& sets,
    const EnemyAnimationResolver& resolve, AnimationPairs& verified) {
  for (auto& part : enemy.parts) {
    const auto& row = parts.at(part.part);
    if (IsExplicitNoneReference(EnemyPartTableSpec().columns[kPartActions],
                                row.cells[kPartActions])) {
      continue;
    }
    const auto found = sets.find(row.cells[kPartActions]);
    if (found == sets.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "actions", "missing action set"));
    }
    for (const auto* entry : found->second) {
      EnemyActionBinding binding;
      binding.refuse_animation = entry->values[kRefuseAnimation] != 0;
      if (!NoActionField(*entry, kAction)) {
        binding.action = entry->cells[kAction];
      }
      if (!NoActionField(*entry, kAnimation)) {
        if (auto valid =
                CheckAnimation(*entry, enemy.archetype, resolve, verified);
            !valid) {
          return std::unexpected(valid.error());
        }
        binding.animation = entry->cells[kAnimation];
      }
      part.actions.push_back(std::move(binding));
    }
  }
  return {};
}

std::expected<RowGroups, std::string> GroupJoinedRows(
    const TableInheritance& enemies, std::span<const TableRow> rows,
    std::span<const std::size_t> key_columns) {
  std::map<std::string_view, std::size_t> owners;
  for (std::size_t index = 0; index < enemies.rows.size(); ++index) {
    owners.emplace(enemies.rows[index].cells[kId], index);
  }
  RowGroups groups(enemies.rows.size());
  std::set<std::pair<std::size_t, std::vector<std::string_view>>> keys;
  for (const auto& row : rows) {
    const auto owner = owners.find(row.cells[kOwner]);
    if (owner == owners.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "enemy",
                    "missing enemy owner '" + row.cells[kOwner] + "'"));
    }
    std::vector<std::string_view> key;
    for (const auto column : key_columns) key.emplace_back(row.cells[column]);
    if (!keys.emplace(owner->second, std::move(key)).second) {
      return std::unexpected(
          CellError(row.source, row.line, "enemy",
                    "duplicate part binding for '" + row.cells[kOwner] + "'"));
    }
    groups[owner->second].push_back(&row);
  }
  return groups;
}

TableRow MergeFields(const TableRow& override_row, const TableRow* parent,
                     std::size_t first_value) {
  auto merged = override_row;
  if (parent != nullptr) {
    for (std::size_t column = first_value; column < merged.cells.size();
         ++column) {
      if (merged.cells[column].empty()) {
        merged.cells[column] = parent->cells[column];
        merged.values[column] = parent->values[column];
      }
    }
  }
  return merged;
}

std::expected<std::vector<JoinedRows>, std::string> InheritJoinedRows(
    const TableInheritance& enemies, std::span<const TableRow> parts,
    std::span<const TableRow> shares) {
  constexpr std::array kPartKey{kPart};
  constexpr std::array kShareKey{kPart, kShareTarget};
  const auto part_groups = GroupJoinedRows(enemies, parts, kPartKey);
  if (!part_groups) return std::unexpected(part_groups.error());
  const auto share_groups = GroupJoinedRows(enemies, shares, kShareKey);
  if (!share_groups) return std::unexpected(share_groups.error());
  std::vector<JoinedRows> result(enemies.rows.size());
  for (const auto index : enemies.order) {
    auto& joined = result[index];
    if (const auto parent = enemies.parents[index]) joined = result[*parent];
    for (const auto* row : (*part_groups)[index]) {
      const auto found = joined.parts.find(row->cells[kPart]);
      auto merged = MergeFields(
          *row, found == joined.parts.end() ? nullptr : &found->second,
          kPartHp);
      joined.parts[row->cells[kPart]] = std::move(merged);
    }
    for (const auto* row : (*share_groups)[index]) {
      const auto key = std::pair{row->cells[kPart], row->cells[kShareTarget]};
      const auto found = joined.shares.find(key);
      auto merged = MergeFields(
          *row, found == joined.shares.end() ? nullptr : &found->second,
          kSharePercent);
      joined.shares[key] = std::move(merged);
    }
  }
  return result;
}

std::expected<EnemyPartDefinition, std::string> ReadPart(const TableRow& row) {
  const auto columns = EnemyPartTableSpec().columns;
  for (std::size_t column = kPartHp; column < columns.size(); ++column) {
    if (row.cells[column].empty()) {
      return std::unexpected(
          CellError(row.source, row.line, columns[column].name,
                    "required after enemy part inheritance"));
    }
  }
  return EnemyPartDefinition{
      .part = row.cells[kPart],
      .hp = static_cast<std::uint32_t>(row.values[kPartHp]),
      .agility_defense_bonus =
          static_cast<std::int32_t>(row.values[kPartAgility]),
      .chain_evasion = static_cast<std::uint32_t>(row.values[kPartChain]),
      .types = equipment_fields::Ratings<kDamageTypes.size()>(row, kPartTypes),
      .affinities = equipment_fields::Ratings<kPartAffinities.size()>(
          row, kPartAffinitiesColumn),
      .damage_shares = {},
      .actions = {}};
}

using PartIndices = std::map<std::string, std::size_t, std::less<>>;

std::expected<void, std::string> BindDamageShares(
    std::vector<EnemyPartDefinition>& parts, const PartIndices& indices,
    const ShareRows& shares) {
  for (const auto& [key, row] : shares) {
    const auto source = indices.find(key.first);
    const auto target = indices.find(key.second);
    if (source == indices.end() || target == indices.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "source_part",
                    std::format("unknown body-plan pair '{}' -> '{}'",
                                key.first, key.second)));
    }
    if (row.cells[kSharePercent].empty()) {
      return std::unexpected(
          CellError(row.source, row.line, "percent",
                    "required after damage-share inheritance"));
    }
    parts[source->second].damage_shares.push_back(
        {key.second, static_cast<std::uint32_t>(row.values[kSharePercent])});
  }
  for (auto& part : parts) {
    std::ranges::sort(part.damage_shares, {},
                      [&](const EnemyDamageShare& share) {
                        return indices.at(share.target_part);
                      });
  }
  return {};
}

std::expected<std::vector<EnemyPartDefinition>, std::string> ResolveParts(
    const TableRow& enemy, const BodyPlanDefinition& plan,
    const JoinedRows& joined) {
  std::vector<EnemyPartDefinition> parts;
  PartIndices indices;
  for (const auto& body_part : plan.parts) {
    const auto found = joined.parts.find(body_part.part);
    if (found == joined.parts.end()) {
      return std::unexpected(CellError(
          enemy.source, enemy.line, "species",
          "missing statistics for body part '" + body_part.part + "'"));
    }
    auto part = ReadPart(found->second);
    if (!part) return std::unexpected(part.error());
    indices.emplace(body_part.part, parts.size());
    parts.push_back(std::move(*part));
  }
  for (const auto& [key, row] : joined.parts) {
    if (!indices.contains(key)) {
      return std::unexpected(CellError(row.source, row.line, "part",
                                       "unknown body-plan part '" + key + "'"));
    }
  }
  if (auto valid = BindDamageShares(parts, indices, joined.shares); !valid) {
    return std::unexpected(valid.error());
  }
  return parts;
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

EnemyAiParameters ReadAi(const TableRow& row) {
  return {
      .facing_turn_scale = Quantity(row, kFacingTurnScale),
      .wander_move_period = Quantity(row, kWanderMovePeriod),
      .wander_rest_period = Quantity(row, kWanderRestPeriod),
      .wander_restart_exponent = Quantity(row, kWanderRestartExponent),
      .step_height = Quantity(row, kStepHeight),
      .tile_step_limit = Quantity(row, kTileStepLimit),
      .view_angle = Quantity(row, kViewAngle),
      .perception_range_squared = Quantity(row, kPerceptionRangeSquared),
      .relation_category = Quantity(row, kRelationCategory),
      .flee_rule = Quantity(row, kFleeRule),
      .avoided_trap_marks = Quantity(row, kAvoidedTrapMarks),
      .approaches_target_point = Quantity(row, kApproachesTargetPoint) != 0,
      .walks_to_waypoints = Quantity(row, kWalksToWaypoints) != 0,
      .chases_lost_target = Quantity(row, kChasesLostTarget) != 0,
      .area_lock = Quantity(row, kAreaLock) != 0,
      .ignores_line_of_sight = Quantity(row, kIgnoresLineOfSight) != 0,
      .decays_hostility = Quantity(row, kDecaysHostility) != 0,
      .shares_ally_hostility = Quantity(row, kSharesAllyHostility) != 0,
      .hostile_on_harm = Quantity(row, kHostileOnHarm) != 0,
      .hostile_on_unprovoked_harm =
          Quantity(row, kHostileOnUnprovokedHarm) != 0,
      .can_ally_with_ashley = Quantity(row, kCanAllyWithAshley) != 0,
      .orbiting_boss = Quantity(row, kOrbitingBoss) != 0,
  };
}

std::expected<EnemyDefinition, std::string> ResolveEnemy(
    const TableRow& row, const EnemyCatalogDependencies& dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
    BodyCounts& bodies, const JoinedRows& joined, const OrderedSets& mobility) {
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
      .movement = {},
      .ai = ReadAi(row),
      .actor = {},
      .parts = {},
      .mobility = {},
      .default_target_part = {},
      .imports = {}};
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
  auto parts = ResolveParts(row, *plan, joined);
  if (!parts) return std::unexpected(parts.error());
  definition.parts = std::move(*parts);
  if (auto valid = BindPartReferences(row, *plan, mobility, definition);
      !valid) {
    return std::unexpected(valid.error());
  }
  return definition;
}

std::vector<ColumnSpec> EnemyColumns() {
  using equipment_fields::Quantity;
  return {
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
      Stat("hp",
           "Initial hit points before spawn variance; up to 999 the result "
           "clamps to 0-999 as originally, above it the value is kept."),
      Stat("mp",
           "Initial magic points; zero stays zero without a spawn-variance "
           "draw."),
      Stat("strength",
           "Base strength before spawn variance; up to 999 the result clamps "
           "to 0-999 as originally, above it the value is kept."),
      Stat("intelligence",
           "Base intelligence before spawn variance; up to 999 the result "
           "clamps to 0-999 as originally, above it the value is kept."),
      Stat("agility",
           "Base agility before spawn variance; up to 999 the result clamps "
           "to 0-999 as originally, above it the value is kept."),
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
      Ref("mobility", "enemy-mobility-sets",
          "Ordered part bindings; replaces the parent array. None clears.",
          true),
      ColumnSpec{.name = "default_target_part",
                 .type = ColumnType::kText,
                 .references = {},
                 .description = "Semantic body-plan part for whole-actor "
                                "targeting; required after inheritance.",
                 .optional = true},
  };
}

void AddEnemyAiColumns(std::vector<ColumnSpec>& columns) {
  using equipment_fields::Quantity;
  columns.insert(
      columns.end(),
      {
          Quantity(
              "facing_turn_scale",
              "Facing angular step scale: times 8 at collision radius up to "
              "128, times 2 above it, in 1/4096-turn units per command. "
              "Zero disables target facing; this is not a wait duration."),
          Quantity("wander_move_period", "Wander moving period in AI updates."),
          Quantity("wander_rest_period",
                   "Wander resting period in AI updates."),
          ColumnSpec{.name = "wander_restart_exponent",
                     .maximum = kMaxWanderRestartExponent,
                     .references = {},
                     .description =
                         "Restart draw uses mask (2^exponent)-1; "
                         "the random API requires a positive signed "
                         "range. Import uses the source rate's low "
                         "five bits and preserves other bits as provenance.",
                     .optional = true},
          Quantity("step_height",
                   "Step rise/drop threshold in world height units."),
          ColumnSpec{.name = "tile_step_limit",
                     .minimum = 1,
                     .maximum = std::numeric_limits<std::uint32_t>::max(),
                     .references = {},
                     .description = "Maximum combined x/z tiles in a movement "
                                    "step, including gap crossing.",
                     .optional = true},
          ColumnSpec{.name = "view_angle",
                     .maximum = kFullViewAngleDegrees,
                     .references = {},
                     .description =
                         "Field of view in degrees; 360 is a full turn. "
                         "The native cosine uses the integer-truncated "
                         "half-angle in degrees.",
                     .optional = true},
          Quantity("perception_range_squared",
                   "Far perception distance squared in world units squared; "
                   "near distance is capped at 1536 squared."),
          OptionalEnum(
              "relation_category", kRelationCategories,
              "Initial relations to Ashley and other enemy categories; "
              "room saved settings can override."),
          OptionalEnum(
              "flee_rule", kFleeRules,
              "Flee policy, including the existing fleeing-status rule; "
              "room saved settings can override."),
          Flags("avoided_trap_marks", kTrapMarks,
                "Room navigation marks to reject: the existing room flag_100/"
                "flag_200 marks and disabled traps. Drop movement retains the "
                "current live mask; room saved settings can override."),
          Switch(
              "approaches_target_point",
              "Approach a near target's current point rather than follow it."),
          Switch("walks_to_waypoints",
                 "Use active room waypoints for eligible candidates, except "
                 "under patrol-combat behavior."),
          Switch("chases_lost_target",
                 "Chase a lost target's last tile rather than look around."),
          Switch("area_lock",
                 "Keep ground movement in the current area unless stuck."),
          Switch("ignores_line_of_sight",
                 "Perceive in-range/in-view actors without a clear body-height "
                 "line of sight."),
          Switch(
              "decays_hostility",
              "Neutralize hostility after 121 unperceived perception updates; "
              "room saved settings can override."),
          Switch(
              "shares_ally_hostility",
              "Adopt allies' hostilities; room saved settings can override."),
          Switch(
              "hostile_on_harm",
              "Become hostile to an attacker, only Ashley when unprovoked-harm "
              "is also enabled; room saved settings can override."),
          Switch("hostile_on_unprovoked_harm",
                 "Become hostile on harm not retaliating for own earlier harm; "
                 "room saved settings can override."),
          Switch("can_ally_with_ashley",
                 "Ashley's beneficial action may form an alliance; harm from "
                 "Ashley ends it. Room saved settings can override."),
          Switch("orbiting_boss",
                 "Use the orbiting-boss state instead of the room decision "
                 "state, independently of any original kind mapping."),
      });
}

}  // namespace

const TableSpec& EnemyTableSpec() {
  static const auto columns = [] {
    auto fields = EnemyColumns();
    AddEnemyAiColumns(fields);
    return fields;
  }();
  static const TableSpec spec{
      .name = "enemies",
      .description =
          "Inherited native enemy scalars and validated relational bindings.",
      .columns = columns,
      .key = kKey};
  return spec;
}

const TableSpec& EnemyPartTableSpec() {
  using equipment_fields::Rating;
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable patch identity for the part override."},
      ColumnSpec{.name = "enemy",
                 .type = ColumnType::kReference,
                 .references = "enemies",
                 .description = "Enemy owning this named-part override."},
      ColumnSpec{
          .name = "part",
          .type = ColumnType::kId,
          .references = {},
          .description =
              "Semantic body-plan part; evaluation follows body-plan order."},
      Stat("hp", "Initial part hit points; zero does not discard the part."),
      Rating("agility_defense_bonus",
             "Signed addition to agility or intelligence in limb hit-chance "
             "calculations."),
      ColumnSpec{.name = "chain_evasion",
                 .minimum = 0,
                 .maximum = 255,
                 .references = {},
                 .description = "Evasion in 1/255 units; base chain hit chance "
                                "is (255-value)*100/255 percent.",
                 .optional = true},
      Rating("type_none", "Untyped defense contribution in percentage points."),
      Rating("type_blunt", "Blunt defense contribution in percentage points."),
      Rating("type_edged", "Edged defense contribution in percentage points."),
      Rating("type_piercing",
             "Piercing defense contribution in percentage points."),
      Rating("affinity_physical",
             "Physical defense contribution in percentage points."),
      Rating("affinity_air", "Air defense contribution in percentage points."),
      Rating("affinity_fire",
             "Fire defense contribution in percentage points."),
      Rating("affinity_earth",
             "Earth defense contribution in percentage points."),
      Rating("affinity_water",
             "Water defense contribution in percentage points."),
      Rating("affinity_light",
             "Light defense contribution in percentage points."),
      Rating("affinity_dark",
             "Dark defense contribution in percentage points."),
      Ref("actions", "enemy-action-sets",
          "Ordered action array; blank inherits, none clears, a set replaces.",
          true),
  };
  static constexpr TableSpec kSpec{.name = "enemy-parts",
                                   .description =
                                       "Inherited named-part statistics; maps "
                                       "merge by part, fields by presence.",
                                   .columns = kColumns,
                                   .key = kKey};
  return kSpec;
}

const TableSpec& EnemyDamageShareTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description =
                     "Stable patch identity for this directed damage share."},
      ColumnSpec{.name = "enemy",
                 .type = ColumnType::kReference,
                 .references = "enemies",
                 .description = "Enemy owning this damage-share override."},
      ColumnSpec{.name = "source_part",
                 .type = ColumnType::kId,
                 .references = {},
                 .description =
                     "Body-plan part struck by a splash-distributing action."},
      ColumnSpec{
          .name = "target_part",
          .type = ColumnType::kId,
          .references = {},
          .description =
              "Body-plan part whose HP and armor DP receive this share."},
      equipment_fields::Quantity(
          "percent",
          "Share of hit damage applied to the target part, not actor HP; may "
          "exceed 100 and need not sum to 100. Unlisted pairs are zero."),
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-damage-shares",
      .description =
          "Inherited directed part damage shares for splash-distributing "
          "action categories.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyMobilitySetTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable replaceable mobility-array identity."},
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-mobility-sets",
      .description = "Ordered semantic mobility arrays, including empty sets.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyMobilityPartTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable mobility binding patch identity."},
      ColumnSpec{.name = "set",
                 .type = ColumnType::kReference,
                 .references = "enemy-mobility-sets",
                 .description = "Owning mobility array."},
      ColumnSpec{.name = "order",
                 .maximum = std::numeric_limits<std::uint32_t>::max(),
                 .references = {},
                 .description = "Evaluation order, contiguous from zero. "
                                "Repeated part references are retained."},
      ColumnSpec{.name = "part",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Semantic part, validated against every "
                                "enemy body using the array."},
      EnumColumn("status_check", kStatusChecks,
                 "Enabled for live cripple checks. Planning always reads "
                 "the part, including when this check is disabled."),
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-mobility-parts",
      .description = "Ordered mobility part and status-participation bindings.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyActionSetTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable replaceable action-array identity."},
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-action-sets",
      .description = "Ordered per-part action arrays, including empty sets.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyActionTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable action binding patch identity."},
      ColumnSpec{.name = "set",
                 .type = ColumnType::kReference,
                 .references = "enemy-action-sets",
                 .description = "Owning action array."},
      ColumnSpec{.name = "order",
                 .maximum = std::numeric_limits<std::uint32_t>::max(),
                 .references = {},
                 .description = "Evaluation order, contiguous from zero, "
                                "including empty slots."},
      Ref("action", "actions",
          "Semantic action identity, or none for an empty slot.", true),
      Ref("animation", "animations",
          "Validated special animation bank, or none to keep the current bank.",
          true),
      EnumColumn("refuse_animation", kStatusChecks,
                 "Enabled explicitly fails the animation request without "
                 "replacing the current bank; animation must be none."),
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-actions",
      .description = "Action and optional special animation-bank bindings.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyImportTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kId,
                 .references = {},
                 .description = "Stable patch identity for one source record."},
      ColumnSpec{.name = "enemy",
                 .type = ColumnType::kReference,
                 .references = "enemies",
                 .description = "Enemy owning this non-inherited provenance."},
      ColumnSpec{.name = "source",
                 .type = ColumnType::kText,
                 .references = {},
                 .description = "Original ZND path relative to the data root."},
      ColumnSpec{.name = "source_sha256",
                 .type = ColumnType::kText,
                 .references = {},
                 .description = "Lowercase SHA-256 of the original ZND."},
      ColumnSpec{
          .name = "zone_index",
          .maximum = std::numeric_limits<std::uint32_t>::max(),
          .references = {},
          .description = "Original zone selector, not a native zone ID."},
      ColumnSpec{
          .name = "template_index",
          .maximum = std::numeric_limits<std::uint32_t>::max(),
          .references = {},
          .description = "Zero-based enemy template index in the source."},
      ColumnSpec{
          .name = "template_offset",
          .maximum = std::numeric_limits<std::uint32_t>::max(),
          .references = {},
          .description = "Byte offset of the template from the ZND start."},
      ColumnSpec{
          .name = "sub_type",
          .maximum = std::numeric_limits<std::uint16_t>::max(),
          .references = {},
          .description = "Original actor sub_type, not a native species ID."},
      ColumnSpec{.name = "model_id",
                 .maximum = std::numeric_limits<std::uint8_t>::max(),
                 .references = {},
                 .description = "Original template actor selector, not the "
                                "archetype's visual model ID."},
      ColumnSpec{.name = "ai_settings",
                 .maximum = std::numeric_limits<std::uint32_t>::max(),
                 .references = {},
                 .description = "Original packed AI selectors and flags, "
                                "not the native resolved AI parameters."},
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-imports",
      .description =
          "Optional original enemy record provenance. Never inherited "
          "or used as authored gameplay settings.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

const TableSpec& EnemyActorBindingTableSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "id",
                 .type = ColumnType::kReference,
                 .references = "enemies",
                 .description = "Enemy owning this complete actor binding."},
      ColumnSpec{
          .name = "legacy_model_id",
          .maximum = std::numeric_limits<std::uint8_t>::max(),
          .references = {},
          .description =
              "Optional original actor selector for copied script/model "
              "consumers, not native identity or the visual ZUD header ID. "
              "Empty means no compatibility mapping; zero is valid.",
          .optional = true},
      Ref("secondary_body", "character-models",
          "Separate character model used as a second body, not a weapon. "
          "Empty or none means no second body.",
          true),
      EnumColumn("model_less", kStatusChecks,
                 "Place the actor without model geometry, equipment models "
                 "or animation banks; independent of compatibility mapping."),
  };
  static constexpr TableSpec kSpec{
      .name = "enemy-actor-bindings",
      .description =
          "Explicit actor policy and compatibility mapping. An absent row "
          "inherits the complete parent binding; a present row replaces it, "
          "including empty optional fields.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

std::expected<EnemyCatalog, std::string> EnemyCatalog::FromRows(
    const Rows& rows, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
    const EnemyAnimationResolver& resolve_animation,
    const EnemySecondaryBodyResolver& resolve_secondary_body) {
  if (!resolve_body) return std::unexpected("enemies: missing body resolver");
  if (rows[0].size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("enemy catalog exceeds the native handle range");
  }
  auto expanded = ResolveTableInheritance(EnemyTableSpec(), rows[0]);
  if (!expanded) return std::unexpected(expanded.error());
  auto imports = ReadImports(rows[kImportTable], expanded->rows);
  if (!imports) return std::unexpected(imports.error());
  auto bindings = InheritActorBindings(*expanded, rows[kActorBindingTable],
                                       resolve_secondary_body);
  if (!bindings) return std::unexpected(bindings.error());
  auto joined = InheritJoinedRows(*expanded, rows[1], rows[2]);
  if (!joined) return std::unexpected(joined.error());
  const auto mobility = ReadOrderedSets(rows[3], rows[4]);
  if (!mobility) return std::unexpected(mobility.error());
  const auto actions = ReadOrderedSets(rows[5], rows[6]);
  if (!actions) return std::unexpected(actions.error());
  if (auto valid = CheckActionReferences(*actions, dependencies.actions);
      !valid) {
    return std::unexpected(valid.error());
  }
  EnemyCatalog catalog;
  catalog.m_dependencies_ = std::move(dependencies);
  BodyCounts bodies;
  AnimationPairs animations;
  for (std::size_t index = 0; index < expanded->rows.size(); ++index) {
    auto definition =
        ResolveEnemy(expanded->rows[index], catalog.m_dependencies_, names,
                     resolve_body, bodies, (*joined)[index], *mobility);
    if (!definition) return std::unexpected(definition.error());
    definition->actor = std::move((*bindings)[index]);
    if (const auto source = imports->find(definition->id);
        source != imports->end()) {
      definition->imports = std::move(source->second);
    }
    if (auto valid = BindPartActions(*definition, (*joined)[index].parts,
                                     *actions, resolve_animation, animations);
        !valid) {
      return std::unexpected(valid.error());
    }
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
    const EnemyCatalogTexts& texts, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
    const EnemyAnimationResolver& resolve_animation,
    const EnemySecondaryBodyResolver& resolve_secondary_body) {
  Rows rows;
  const auto sources = EnemyCatalogSources();
  for (std::size_t table = 0; table < sources.size(); ++table) {
    auto parsed = ReadTable(sources[table].spec, texts[table],
                            Platform::PathText(sources[table].file));
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(dependencies), names, resolve_body,
                  resolve_animation, resolve_secondary_body);
}

std::expected<EnemyCatalog, std::string> EnemyCatalog::Load(
    const CatalogDatabase& database, EnemyCatalogDependencies dependencies,
    const NativeTextCatalog& names, const SpeciesBodyResolver& resolve_body,
    const EnemyAnimationResolver& resolve_animation,
    const EnemySecondaryBodyResolver& resolve_secondary_body) {
  Rows rows;
  const auto sources = EnemyCatalogSources();
  for (std::size_t table = 0; table < sources.size(); ++table) {
    auto parsed = database.Read(sources[table].spec);
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(dependencies), names, resolve_body,
                  resolve_animation, resolve_secondary_body);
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

std::array<CatalogTableSource, kEnemyCatalogTableCount> EnemyCatalogSources() {
  return {{
      {EnemyTableSpec(), Platform::Utf8Path(kEnemiesPath)},
      {EnemyPartTableSpec(), Platform::Utf8Path(kEnemyPartsPath)},
      {EnemyDamageShareTableSpec(), Platform::Utf8Path(kEnemyDamageSharesPath)},
      {EnemyMobilitySetTableSpec(), Platform::Utf8Path(kEnemyMobilitySetsPath)},
      {EnemyMobilityPartTableSpec(),
       Platform::Utf8Path(kEnemyMobilityPartsPath)},
      {EnemyActionSetTableSpec(), Platform::Utf8Path(kEnemyActionSetsPath)},
      {EnemyActionTableSpec(), Platform::Utf8Path(kEnemyActionsPath)},
      {EnemyImportTableSpec(), Platform::Utf8Path(kEnemyImportsPath)},
      {EnemyActorBindingTableSpec(),
       Platform::Utf8Path(kEnemyActorBindingsPath)},
  }};
}

std::expected<std::string, std::string> EnemyImportId(
    std::string_view source, std::uint32_t template_index) {
  auto stem = DiscFileId("enemy-import", source);
  if (!stem) return std::unexpected(stem.error());
  return std::format("{}.{}", *stem, template_index);
}

}  // namespace VS::Content
