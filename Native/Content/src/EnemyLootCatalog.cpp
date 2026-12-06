#include "Content/EnemyLootCatalog.hpp"

#include <algorithm>
#include <atomic>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr std::int64_t kDrawLimit = std::numeric_limits<std::int32_t>::max();
constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kDefinitionColumns{
    ColumnSpec{
        .name = "id",
        .type = ColumnType::kId,
        .references = {},
        .description = "Stable, shareable enemy equipment-loot identity."},
};
constexpr TableSpec kDefinitions{
    .name = "loot",
    .description = "Equipment-drop tables referenced by enemy definitions.",
    .columns = kDefinitionColumns,
    .key = kKey,
};
constexpr std::array<EnumValue, 4> kSources{{
    {0, "equipped-weapon"},
    {1, "equipped-shield"},
    {2, "equipped-accessory"},
    {3, "equipped-armor"},
}};
constexpr std::array kRollColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable identity of this roll for patch layers."},
    ColumnSpec{.name = "loot",
               .type = ColumnType::kReference,
               .references = "loot",
               .description = "The equipment-loot table that owns this roll."},
    ColumnSpec{.name = "order",
               .minimum = 0,
               .maximum = kDrawLimit,
               .references = {},
               .description =
                   "Evaluation order, contiguous from zero in each "
                   "table; imported rolls retain the original order."},
    EnumColumn(
        "source", kSources,
        "The actor's current equipment instance, including wear. Weapon, "
        "shield and accessory always draw; armor draws only when present."),
    ColumnSpec{.name = "limb",
               .type = ColumnType::kText,
               .references = {},
               .description = "Named body-plan part for equipped armor; empty "
                              "for all other equipment sources.",
               .optional = true},
    ColumnSpec{
        .name = "chance_num",
        .minimum = 0,
        .maximum = kDrawLimit,
        .references = {},
        .description = "Exact chance numerator, no greater than chance_den."},
    ColumnSpec{.name = "chance_den",
               .minimum = 1,
               .maximum = kDrawLimit,
               .references = {},
               .description =
                   "Bound of the random draw; imported chances retain "
                   "255 without reducing the fraction."},
};
constexpr TableSpec kRolls{
    .name = "loot-rolls",
    .description =
        "Ordered equipment rolls with exact rational probabilities. "
        "A zero or certain chance still consumes its source's draw.",
    .columns = kRollColumns,
    .key = kKey,
};
enum RollColumn : std::size_t {
  kId,
  kLoot,
  kOrder,
  kSource,
  kLimb,
  kNumerator,
  kDenominator,
};

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

struct RollProblem {
  std::string_view column;
  std::string_view message;
};

std::expected<void, RollProblem> ValidateRoll(const EnemyLootRoll& roll) {
  if (!IsContentId(roll.id)) {
    return std::unexpected(
        RollProblem{"id", "roll identity must be a content id"});
  }
  if (static_cast<unsigned>(roll.source) >= kSources.size()) {
    return std::unexpected(RollProblem{"source", "unknown equipment source"});
  }
  if (roll.source == EnemyLootSource::kArmor) {
    if (!IsContentId(roll.limb)) {
      return std::unexpected(RollProblem{
          "limb", "equipped armor requires a named body-plan part"});
    }
  } else if (!roll.limb.empty()) {
    return std::unexpected(
        RollProblem{"limb", "only equipped armor may name a body-plan part"});
  }
  if (roll.chance.denominator == 0 || roll.chance.denominator > kDrawLimit) {
    return std::unexpected(RollProblem{
        "chance_den", "chance denominator must be in the bounded-draw range"});
  }
  if (roll.chance.numerator > roll.chance.denominator) {
    return std::unexpected(
        RollProblem{"chance_num", "chance numerator exceeds its denominator"});
  }
  return {};
}

std::expected<void, std::string> ValidateDefinition(
    EnemyLootDefinition& definition, std::set<std::string>& roll_ids) {
  if (!IsContentId(definition.id)) {
    return std::unexpected(
        std::format("loot '{}': not a content id", definition.id));
  }
  std::ranges::sort(definition.rolls, {}, &EnemyLootRoll::order);
  for (std::size_t index = 0; index < definition.rolls.size(); ++index) {
    const auto& roll = definition.rolls[index];
    const auto context = std::format("loot {}/roll {}", definition.id, roll.id);
    if (const auto valid = ValidateRoll(roll); !valid) {
      return std::unexpected(
          std::format("{}: {}", context, valid.error().message));
    }
    if (!roll_ids.insert(roll.id).second) {
      return std::unexpected(std::format("{}: duplicate roll id", context));
    }
    if (roll.order != index) {
      return std::unexpected(
          std::format("{}: order must be contiguous from zero", context));
    }
  }
  return {};
}

std::expected<void, std::string> CheckRowOrder(std::span<const TableRow> rows) {
  std::map<std::string, std::vector<const TableRow*>, std::less<>> tables;
  for (const auto& row : rows) tables[row.cells[kLoot]].push_back(&row);
  for (auto& [id, ordered] : tables) {
    std::ranges::sort(ordered, {},
                      [](const TableRow* row) { return row->values[kOrder]; });
    for (std::size_t index = 0; index < ordered.size(); ++index) {
      const auto& row = *ordered[index];
      if (row.values[kOrder] != static_cast<std::int64_t>(index)) {
        return std::unexpected(CellError(
            row.source, row.line, "order",
            std::format("loot {}: order must be contiguous from zero", id)));
      }
    }
  }
  return {};
}

std::expected<EnemyLootCatalog, std::string> FromRows(
    std::span<const TableRow> tables, std::span<const TableRow> rolls) {
  std::vector<EnemyLootDefinition> definitions;
  std::map<std::string, std::size_t, std::less<>> by_id;
  for (const auto& row : tables) {
    by_id.emplace(row.cells[kId], definitions.size());
    definitions.push_back({.id = row.cells[kId], .rolls = {}});
  }
  for (const auto& row : rolls) {
    const auto owner = by_id.find(row.cells[kLoot]);
    if (owner == by_id.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "loot",
                    std::format("missing loot table '{}'", row.cells[kLoot])));
    }
    EnemyLootRoll roll{
        .id = row.cells[kId],
        .order = static_cast<std::uint32_t>(row.values[kOrder]),
        .source = static_cast<EnemyLootSource>(row.values[kSource]),
        .limb = row.cells[kLimb],
        .chance = {
            .numerator = static_cast<std::uint32_t>(row.values[kNumerator]),
            .denominator =
                static_cast<std::uint32_t>(row.values[kDenominator])}};
    if (auto valid = ValidateRoll(roll); !valid) {
      return std::unexpected(CellError(
          row.source, row.line, valid.error().column, valid.error().message));
    }
    definitions[owner->second].rolls.push_back(std::move(roll));
  }
  if (auto order = CheckRowOrder(rolls); !order) {
    return std::unexpected(order.error());
  }
  return EnemyLootCatalog::Create(std::move(definitions));
}

}  // namespace

std::expected<EnemyLootCatalog, std::string> EnemyLootCatalog::Create(
    std::vector<EnemyLootDefinition> definitions) {
  if (definitions.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("loot catalog exceeds the native handle range");
  }
  EnemyLootCatalog catalog;
  std::set<std::string> roll_ids;
  for (std::size_t index = 0; index < definitions.size(); ++index) {
    if (auto valid = ValidateDefinition(definitions[index], roll_ids); !valid) {
      return std::unexpected(valid.error());
    }
    catalog.m_by_id_.push_back(static_cast<std::uint32_t>(index));
  }
  const auto id_at = [&](std::uint32_t index) {
    return std::string_view(definitions[index].id);
  };
  std::ranges::sort(catalog.m_by_id_, {}, id_at);
  const auto duplicate =
      std::ranges::adjacent_find(catalog.m_by_id_, {}, id_at);
  if (duplicate != catalog.m_by_id_.end()) {
    return std::unexpected(
        std::format("loot {}: duplicate id", definitions[*duplicate].id));
  }
  catalog.m_definitions_ = std::move(definitions);
  catalog.m_token_ = NextToken();
  return catalog;
}

std::optional<EnemyLootRef> EnemyLootCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return EnemyLootRef{.index = *found, .catalog = m_token_};
}

const EnemyLootDefinition* EnemyLootCatalog::Get(EnemyLootRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

const TableSpec& EnemyLootTableSpec() { return kDefinitions; }
const TableSpec& EnemyLootRollTableSpec() { return kRolls; }

std::array<CatalogTableSource, 2> EnemyLootCatalogSources() {
  return {CatalogTableSource{kDefinitions, Platform::Utf8Path(kEnemyLootPath)},
          CatalogTableSource{kRolls, Platform::Utf8Path(kEnemyLootRollsPath)}};
}

std::expected<EnemyLootCatalog, std::string> ParseEnemyLoot(
    std::string_view definitions, std::string_view rolls) {
  auto tables = ReadTable(kDefinitions, definitions, kEnemyLootPath);
  if (!tables) return std::unexpected(tables.error());
  auto entries = ReadTable(kRolls, rolls, kEnemyLootRollsPath);
  if (!entries) return std::unexpected(entries.error());
  return FromRows(*tables, *entries);
}

std::expected<EnemyLootCatalog, std::string> LoadEnemyLoot(
    const CatalogDatabase& database) {
  auto tables = database.Read(kDefinitions);
  if (!tables) return std::unexpected(tables.error());
  auto rolls = database.Read(kRolls);
  if (!rolls) return std::unexpected(rolls.error());
  return FromRows(*tables, *rolls);
}

}  // namespace VS::Content
