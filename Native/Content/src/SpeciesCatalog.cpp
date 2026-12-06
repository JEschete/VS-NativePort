#include "Content/SpeciesCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <utility>

#include "Content/NativeText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable species identity, distinct from variant "
                              "and display-name identities."},
    ColumnSpec{.name = "name",
               .type = ColumnType::kReference,
               .references = kNativeTextCatalogId,
               .description = "Native text identity of the species name."},
    EnumColumn("class", kEnemyClasses, "Combat and bestiary enemy class."),
    ColumnSpec{.name = "body_plan",
               .type = ColumnType::kReference,
               .references = "body-plans",
               .description = "Named part layout, validated against the "
                              "resolved archetype's body skeleton."},
    ColumnSpec{.name = "archetype",
               .type = ColumnType::kReference,
               .references = "archetypes",
               .description = "Default actor-archetype identity, owned by the "
                              "validated JSON/manifest producer."},
    ColumnSpec{.name = "legacy_kind",
               .minimum = 0,
               .maximum = std::numeric_limits<std::uint16_t>::max(),
               .references = {},
               .description = "Optional original actor sub_type for import "
                              "and compatibility, never a native identity.",
               .optional = true},
};
constexpr TableSpec kSpec{
    .name = "species",
    .description = "Immutable species shared by concrete enemy variants.",
    .columns = kColumns,
    .key = kKey,
};
enum Column : std::size_t { kId, kName, kClass, kPlan, kArchetype, kLegacy };
using BodyCounts = std::map<std::string, std::size_t, std::less<>>;

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<std::size_t, std::string> ResolveBody(
    const TableRow& row, const SpeciesBodyResolver& resolve_body,
    BodyCounts& bodies) {
  const auto& id = row.cells[kArchetype];
  const auto found = bodies.find(id);
  if (found != bodies.end()) return found->second;
  auto count = resolve_body(id);
  if (!count) {
    return std::unexpected(CellError(row.source, row.line, "archetype",
                                     std::format("{}: {}", id, count.error())));
  }
  bodies.emplace(id, *count);
  return *count;
}

std::expected<SpeciesDefinition, std::string> ResolveSpecies(
    const TableRow& row, const BodyPlanCatalog& plans,
    const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names,
    BodyCounts& bodies) {
  const auto plan_ref = plans.Find(row.cells[kPlan]);
  const auto* plan = plan_ref ? plans.Get(*plan_ref) : nullptr;
  if (!plan_ref || plan == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "body_plan",
                  std::format("missing body plan '{}'", row.cells[kPlan])));
  }
  const auto count = ResolveBody(row, resolve_body, bodies);
  if (!count) return std::unexpected(count.error());
  if (auto valid = ValidateBodyPlanSkeleton(*plan, *count); !valid) {
    return std::unexpected(CellError(
        row.source, row.line, "body_plan",
        std::format("archetype {}: {}", row.cells[kArchetype], valid.error())));
  }
  if (auto name = names.Find(row.cells[kName]); !name) {
    return std::unexpected(
        CellError(row.source, row.line, "name", name.error()));
  }
  SpeciesDefinition definition{
      .id = row.cells[kId],
      .name = row.cells[kName],
      .enemy_class = static_cast<EnemyClass>(row.values[kClass]),
      .body_plan = *plan_ref,
      .archetype = row.cells[kArchetype],
      .legacy_kind = std::nullopt};
  if (!row.cells[kLegacy].empty()) {
    definition.legacy_kind = static_cast<std::uint32_t>(row.values[kLegacy]);
  }
  return definition;
}

}  // namespace

std::expected<SpeciesCatalog, std::string> SpeciesCatalog::FromRows(
    std::span<const TableRow> rows, BodyPlanCatalog plans,
    const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names) {
  if (!resolve_body) return std::unexpected("species: missing body resolver");
  if (rows.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("species catalog exceeds the native handle range");
  }
  SpeciesCatalog catalog;
  catalog.m_plans_ = std::move(plans);
  BodyCounts bodies;
  for (const auto& row : rows) {
    auto definition =
        ResolveSpecies(row, catalog.m_plans_, resolve_body, names, bodies);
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

std::expected<SpeciesCatalog, std::string> SpeciesCatalog::Parse(
    std::string_view text, BodyPlanCatalog plans,
    const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names) {
  auto rows = ReadTable(kSpec, text, kSpeciesPath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(plans), resolve_body, names);
}

std::expected<SpeciesCatalog, std::string> SpeciesCatalog::Load(
    const CatalogDatabase& database, BodyPlanCatalog plans,
    const SpeciesBodyResolver& resolve_body, const NativeTextCatalog& names) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(plans), resolve_body, names);
}

std::optional<SpeciesRef> SpeciesCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return SpeciesRef{.index = *found, .catalog = m_token_};
}

const SpeciesDefinition* SpeciesCatalog::Get(SpeciesRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

const TableSpec& SpeciesTableSpec() { return kSpec; }

CatalogTableSource SpeciesCatalogSource() {
  return {kSpec, Platform::Utf8Path(kSpeciesPath)};
}

}  // namespace VS::Content
