#include "Content/LoadoutCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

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
               .description = "Stable equipment-loadout identity."},
    ColumnSpec{.name = "extends",
               .type = ColumnType::kReference,
               .references = "loadouts",
               .description = "Parent loadout; empty or none for no parent.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{.name = "weapon",
               .type = ColumnType::kReference,
               .references = "weapon-loadouts",
               .description = "Weapon template; blank inherits, none removes.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{.name = "shield",
               .type = ColumnType::kReference,
               .references = "shield-loadouts",
               .description = "Shield template; blank inherits, none removes.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{
        .name = "accessory",
        .type = ColumnType::kReference,
        .references = "armor-loadouts",
        .description = "Accessory template; blank inherits, none removes.",
        .optional = true,
        .allow_none = true},
    ColumnSpec{.name = "unarmed_name",
               .type = ColumnType::kReference,
               .references = kNativeTextCatalogId,
               .description = "Native-text label without a weapon; blank "
                              "inherits, none clears. Requires no weapon.",
               .optional = true,
               .allow_none = true},
};
constexpr std::array kArmorColumns{
    ColumnSpec{
        .name = "id",
        .type = ColumnType::kId,
        .references = {},
        .description = "Stable identity of this authored armor override."},
    ColumnSpec{.name = "loadout",
               .type = ColumnType::kReference,
               .references = "loadouts",
               .description = "Loadout receiving this named-part override."},
    ColumnSpec{.name = "part",
               .type = ColumnType::kId,
               .references = {},
               .description =
                   "Local semantic body-part key, checked at enemy binding."},
    ColumnSpec{.name = "armor",
               .type = ColumnType::kReference,
               .references = "armor-loadouts",
               .description =
                   "Armor template; blank inherits this part, none removes it.",
               .optional = true,
               .allow_none = true},
};
constexpr TableSpec kSpec{
    .name = "loadouts",
    .description =
        "Inherited immutable equipment composition, not mutable instances.",
    .columns = kColumns,
    .key = kKey,
};
constexpr TableSpec kArmorSpec{
    .name = "loadout-armor",
    .description =
        "Armor map overrides merged by semantic part after catalog layers.",
    .columns = kArmorColumns,
    .key = kKey,
};
enum Column : std::size_t {
  kId,
  kParent,
  kWeapon,
  kShield,
  kAccessory,
  kUnarmedName
};
enum ArmorColumn : std::size_t { kArmorId, kLoadout, kPart, kArmor };
using ArmorMap = std::map<std::string, std::string, std::less<>>;
using ArmorOverrides = std::vector<std::vector<const TableRow*>>;
using EquipmentSet = std::set<std::pair<LoadoutEquipmentKind, std::string>>;

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<ArmorOverrides, std::string> GroupArmor(
    std::span<const TableRow> loadouts, std::span<const TableRow> armor) {
  std::map<std::string_view, std::size_t> by_id;
  for (std::size_t index = 0; index < loadouts.size(); ++index) {
    by_id.emplace(loadouts[index].cells[kId], index);
  }
  ArmorOverrides groups(loadouts.size());
  std::set<std::pair<std::size_t, std::string>> keys;
  for (const auto& row : armor) {
    const auto found = by_id.find(row.cells[kLoadout]);
    if (found == by_id.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "loadout",
                    std::format("missing loadout '{}'", row.cells[kLoadout])));
    }
    if (!keys.emplace(found->second, row.cells[kPart]).second) {
      return std::unexpected(
          CellError(row.source, row.line, "part",
                    std::format("repeated part '{}' in loadout '{}'",
                                row.cells[kPart], row.cells[kLoadout])));
    }
    groups[found->second].push_back(&row);
  }
  return groups;
}

std::expected<void, std::string> ResolveEquipment(
    const TableRow& row, const ColumnSpec& column, std::string_view id,
    LoadoutEquipmentKind kind,
    const LoadoutEquipmentResolver& resolve_equipment, EquipmentSet& resolved) {
  const auto key = std::pair{kind, std::string(id)};
  if (resolved.contains(key)) return {};
  if (auto valid = resolve_equipment(kind, id); !valid) {
    return std::unexpected(CellError(row.source, row.line, column.name,
                                     std::format("{}: {}", id, valid.error())));
  }
  resolved.insert(key);
  return {};
}

std::expected<void, std::string> ReadReference(
    const TableRow& row, Column column, LoadoutEquipmentKind kind,
    const LoadoutEquipmentResolver& resolve_equipment, EquipmentSet& resolved,
    std::optional<std::string>& target) {
  const auto& cell = row.cells[column];
  if (cell.empty() || IsExplicitNoneReference(kColumns[column], cell)) {
    target.reset();
    return {};
  }
  if (auto valid = ResolveEquipment(row, kColumns[column], cell, kind,
                                    resolve_equipment, resolved);
      !valid) {
    return valid;
  }
  target = cell;
  return {};
}

std::expected<void, std::string> MergeArmor(
    ArmorMap& target, std::span<const TableRow* const> overrides,
    const LoadoutEquipmentResolver& resolve_equipment, EquipmentSet& resolved) {
  for (const auto* row : overrides) {
    const auto& cell = row->cells[kArmor];
    if (cell.empty()) continue;
    if (IsExplicitNoneReference(kArmorColumns[kArmor], cell)) {
      target.erase(row->cells[kPart]);
      continue;
    }
    if (auto valid = ResolveEquipment(*row, kArmorColumns[kArmor], cell,
                                      LoadoutEquipmentKind::kArmor,
                                      resolve_equipment, resolved);
        !valid) {
      return valid;
    }
    target[row->cells[kPart]] = cell;
  }
  return {};
}

std::expected<LoadoutDefinition, std::string> ReadLoadout(
    const TableRow& row, const ArmorMap& armor,
    const LoadoutEquipmentResolver& resolve_equipment, EquipmentSet& resolved,
    const NativeTextCatalog& names) {
  LoadoutDefinition definition{};
  definition.id = row.cells[kId];
  if (auto valid =
          ReadReference(row, kWeapon, LoadoutEquipmentKind::kWeapon,
                        resolve_equipment, resolved, definition.weapon);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid =
          ReadReference(row, kShield, LoadoutEquipmentKind::kShield,
                        resolve_equipment, resolved, definition.shield);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid =
          ReadReference(row, kAccessory, LoadoutEquipmentKind::kAccessory,
                        resolve_equipment, resolved, definition.accessory);
      !valid) {
    return std::unexpected(valid.error());
  }
  for (const auto& [part, item] : armor) {
    definition.armor.push_back({part, item});
  }
  const auto& name = row.cells[kUnarmedName];
  if (!name.empty() && !IsExplicitNoneReference(kColumns[kUnarmedName], name)) {
    if (definition.weapon) {
      return std::unexpected(CellError(row.source, row.line, "unarmed_name",
                                       "requires an absent weapon"));
    }
    if (auto valid = names.Find(name); !valid) {
      return std::unexpected(
          CellError(row.source, row.line, "unarmed_name", valid.error()));
    }
    definition.unarmed_name = name;
  }
  return definition;
}

}  // namespace

std::expected<LoadoutCatalog, std::string> LoadoutCatalog::FromRows(
    std::span<const TableRow> loadouts, std::span<const TableRow> armor,
    const LoadoutEquipmentResolver& resolve_equipment,
    const NativeTextCatalog& names) {
  if (!resolve_equipment) {
    return std::unexpected("loadouts: missing equipment resolver");
  }
  if (loadouts.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("loadout catalog exceeds the native handle range");
  }
  auto inherited = ResolveTableInheritance(kSpec, loadouts);
  if (!inherited) return std::unexpected(inherited.error());
  auto overrides = GroupArmor(inherited->rows, armor);
  if (!overrides) return std::unexpected(overrides.error());
  LoadoutCatalog catalog;
  catalog.m_definitions_.resize(loadouts.size());
  std::vector<ArmorMap> maps(loadouts.size());
  EquipmentSet resolved;
  for (const auto index : inherited->order) {
    if (const auto parent = inherited->parents[index]) {
      maps[index] = maps[*parent];
    }
    if (auto valid = MergeArmor(maps[index], (*overrides)[index],
                                resolve_equipment, resolved);
        !valid) {
      return std::unexpected(valid.error());
    }
    auto definition = ReadLoadout(inherited->rows[index], maps[index],
                                  resolve_equipment, resolved, names);
    if (!definition) return std::unexpected(definition.error());
    catalog.m_definitions_[index] = std::move(*definition);
    catalog.m_by_id_.push_back(static_cast<std::uint32_t>(index));
  }
  std::ranges::sort(catalog.m_by_id_, {}, [&](std::uint32_t index) {
    return std::string_view(catalog.m_definitions_[index].id);
  });
  catalog.m_token_ = NextToken();
  return catalog;
}

std::expected<LoadoutCatalog, std::string> LoadoutCatalog::Parse(
    std::string_view loadouts, std::string_view armor,
    const LoadoutEquipmentResolver& resolve_equipment,
    const NativeTextCatalog& names) {
  auto rows = ReadTable(kSpec, loadouts, kLoadoutsPath);
  if (!rows) return std::unexpected(rows.error());
  auto armor_rows = ReadTable(kArmorSpec, armor, kLoadoutArmorPath);
  if (!armor_rows) return std::unexpected(armor_rows.error());
  return FromRows(*rows, *armor_rows, resolve_equipment, names);
}

std::expected<LoadoutCatalog, std::string> LoadoutCatalog::Load(
    const CatalogDatabase& database,
    const LoadoutEquipmentResolver& resolve_equipment,
    const NativeTextCatalog& names) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  auto armor = database.Read(kArmorSpec);
  if (!armor) return std::unexpected(armor.error());
  return FromRows(*rows, *armor, resolve_equipment, names);
}

std::optional<LoadoutRef> LoadoutCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return LoadoutRef{.index = *found, .catalog = m_token_};
}

const LoadoutDefinition* LoadoutCatalog::Get(LoadoutRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

std::expected<void, std::string> ValidateLoadoutBodyPlan(
    const LoadoutDefinition& loadout, const BodyPlanDefinition& plan) {
  for (const auto& binding : loadout.armor) {
    if (std::ranges::find(plan.parts, binding.part,
                          &BodyPartDefinition::part) == plan.parts.end()) {
      return std::unexpected(
          std::format("loadout {}: armor part '{}' is absent from body plan {}",
                      loadout.id, binding.part, plan.id));
    }
  }
  return {};
}

const TableSpec& LoadoutTableSpec() { return kSpec; }
const TableSpec& LoadoutArmorTableSpec() { return kArmorSpec; }

std::array<CatalogTableSource, 2> LoadoutCatalogSources() {
  return {{
      {kSpec, Platform::Utf8Path(kLoadoutsPath)},
      {kArmorSpec, Platform::Utf8Path(kLoadoutArmorPath)},
  }};
}

}  // namespace VS::Content
