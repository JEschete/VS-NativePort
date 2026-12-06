#include "Content/BodyPlanCatalog.hpp"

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

constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kPlanColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable body-plan identity shared by species."},
};
constexpr TableSpec kPlans{
    .name = "body-plans",
    .description = "Named body-part layouts, independent of enemy statistics.",
    .columns = kPlanColumns,
    .key = kKey,
};
constexpr std::array kPartColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable identity of this part for patch layers."},
    ColumnSpec{.name = "body_plan",
               .type = ColumnType::kReference,
               .references = "body-plans",
               .description = "The body plan that owns this part."},
    ColumnSpec{.name = "part",
               .type = ColumnType::kId,
               .references = {},
               .description = "Local semantic part key, unique within the "
                              "plan, used by stats, armor, actions and loot."},
    ColumnSpec{.name = "order",
               .minimum = 0,
               .maximum = std::numeric_limits<std::uint32_t>::max(),
               .references = {},
               .description = "Part evaluation order, contiguous from zero. "
                              "Imported plans retain source limb order."},
    ColumnSpec{.name = "bone",
               .minimum = 0,
               .maximum = std::numeric_limits<std::uint32_t>::max(),
               .references = {},
               .description = "Zero-based anchor in the resolved body "
                              "skeleton's bone array; validated per species."},
    ColumnSpec{.name = "name",
               .type = ColumnType::kText,
               .references = {},
               .description = "Authored part display text, not its identity. "
                              "Empty text does not discard the part.",
               .optional = true},
};
constexpr TableSpec kParts{
    .name = "body-parts",
    .description = "Ordered semantic parts and explicit body-skeleton anchors.",
    .columns = kPartColumns,
    .key = kKey,
};
enum PartColumn : std::size_t { kId, kPlan, kPart, kOrder, kBone, kName };
using RowLocations = std::map<std::string, const TableRow*, std::less<>>;

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<void, std::string> NormalizePlan(BodyPlanDefinition& plan,
                                               std::set<std::string>& part_ids,
                                               const RowLocations& locations) {
  if (!IsContentId(plan.id)) {
    return std::unexpected(
        std::format("body plan '{}': not a content id", plan.id));
  }
  std::ranges::sort(plan.parts, {}, &BodyPartDefinition::order);
  std::set<std::string> part_keys;
  for (std::size_t index = 0; index < plan.parts.size(); ++index) {
    const auto& part = plan.parts[index];
    const auto location = locations.find(part.id);
    const auto source = location == locations.end()
                            ? std::format("body plan {}", plan.id)
                            : location->second->source;
    const auto line =
        location == locations.end() ? index + 1 : location->second->line;
    const std::array cells{part.id,
                           plan.id,
                           part.part,
                           std::to_string(part.order),
                           std::to_string(part.bone),
                           part.name};
    if (const auto valid = ReadTableRow(kParts, cells, source, line); !valid) {
      return std::unexpected(valid.error());
    }
    if (!part_ids.insert(part.id).second) {
      return std::unexpected(CellError(
          source, line, "id", std::format("duplicate part id '{}'", part.id)));
    }
    if (!part_keys.insert(part.part).second) {
      return std::unexpected(
          CellError(source, line, "part",
                    std::format("body plan {}: duplicate part '{}'", plan.id,
                                part.part)));
    }
    if (part.order != index) {
      return std::unexpected(
          CellError(source, line, "order",
                    std::format("body plan {}: order must be contiguous "
                                "from zero",
                                plan.id)));
    }
  }
  return {};
}

std::expected<BodyPlanCatalog, std::string> FromRows(
    std::span<const TableRow> plans, std::span<const TableRow> parts) {
  std::vector<BodyPlanDefinition> definitions;
  std::map<std::string, std::size_t, std::less<>> by_id;
  for (const auto& row : plans) {
    by_id.emplace(row.cells[kId], definitions.size());
    definitions.push_back({.id = row.cells[kId], .parts = {}});
  }
  RowLocations locations;
  for (const auto& row : parts) {
    const auto owner = by_id.find(row.cells[kPlan]);
    if (owner == by_id.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "body_plan",
                    std::format("missing body plan '{}'", row.cells[kPlan])));
    }
    locations.emplace(row.cells[kId], &row);
    definitions[owner->second].parts.push_back(
        {.id = row.cells[kId],
         .part = row.cells[kPart],
         .order = static_cast<std::uint32_t>(row.values[kOrder]),
         .bone = static_cast<std::uint32_t>(row.values[kBone]),
         .name = row.cells[kName]});
  }
  std::set<std::string> part_ids;
  for (auto& plan : definitions) {
    if (auto valid = NormalizePlan(plan, part_ids, locations); !valid) {
      return std::unexpected(valid.error());
    }
  }
  return BodyPlanCatalog::Create(std::move(definitions));
}

}  // namespace

std::expected<BodyPlanCatalog, std::string> BodyPlanCatalog::Create(
    std::vector<BodyPlanDefinition> definitions) {
  if (definitions.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("body-plan catalog exceeds the native handle range");
  }
  BodyPlanCatalog catalog;
  std::set<std::string> part_ids;
  for (std::size_t index = 0; index < definitions.size(); ++index) {
    if (auto valid = NormalizePlan(definitions[index], part_ids, {}); !valid) {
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
        std::format("body plan {}: duplicate id", definitions[*duplicate].id));
  }
  catalog.m_definitions_ = std::move(definitions);
  catalog.m_token_ = NextToken();
  return catalog;
}

std::optional<BodyPlanRef> BodyPlanCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return BodyPlanRef{.index = *found, .catalog = m_token_};
}

const BodyPlanDefinition* BodyPlanCatalog::Get(BodyPlanRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

const BodyPartDefinition* BodyPlanCatalog::FindPart(
    BodyPlanRef ref, std::string_view part) const {
  const auto* plan = Get(ref);
  if (plan == nullptr) return nullptr;
  const auto found =
      std::ranges::find(plan->parts, part, &BodyPartDefinition::part);
  return found == plan->parts.end() ? nullptr : &*found;
}

std::expected<void, std::string> ValidateBodyPlanSkeleton(
    const BodyPlanDefinition& plan, std::size_t bone_count) {
  for (const auto& part : plan.parts) {
    if (part.bone >= bone_count) {
      return std::unexpected(std::format(
          "body plan {}/part {}: bone {} is outside the resolved body's "
          "{} bones",
          plan.id, part.part, part.bone, bone_count));
    }
  }
  return {};
}

const TableSpec& BodyPlanTableSpec() { return kPlans; }
const TableSpec& BodyPartTableSpec() { return kParts; }

std::array<CatalogTableSource, 2> BodyPlanCatalogSources() {
  return {CatalogTableSource{kPlans, Platform::Utf8Path(kBodyPlansPath)},
          CatalogTableSource{kParts, Platform::Utf8Path(kBodyPartsPath)}};
}

std::expected<BodyPlanCatalog, std::string> ParseBodyPlans(
    std::string_view plans, std::string_view parts) {
  auto definitions = ReadTable(kPlans, plans, kBodyPlansPath);
  if (!definitions) return std::unexpected(definitions.error());
  auto entries = ReadTable(kParts, parts, kBodyPartsPath);
  if (!entries) return std::unexpected(entries.error());
  return FromRows(*definitions, *entries);
}

std::expected<BodyPlanCatalog, std::string> LoadBodyPlans(
    const CatalogDatabase& database) {
  auto plans = database.Read(kPlans);
  if (!plans) return std::unexpected(plans.error());
  auto parts = database.Read(kParts);
  if (!parts) return std::unexpected(parts.error());
  return FromRows(*plans, *parts);
}

}  // namespace VS::Content
