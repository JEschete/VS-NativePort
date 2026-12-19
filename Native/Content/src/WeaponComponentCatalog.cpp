#include "Content/WeaponComponentCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Content/EquipmentTemplateFields.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

using equipment_fields::Quantity;
using equipment_fields::Rating;
using equipment_fields::Ratings;

constexpr ColumnSpec Reference(std::string_view name, std::string_view target,
                               std::string_view description) {
  return {.name = name,
          .type = ColumnType::kReference,
          .references = target,
          .description = description,
          .optional = true};
}

constexpr ColumnSpec Parent(std::string_view table) {
  auto column = Reference("extends", table, "Parent template; none clears.");
  column.allow_none = true;
  return column;
}

constexpr ColumnSpec Named(std::string_view name,
                           std::span<const EnumValue> values,
                           std::string_view description) {
  return {.name = name,
          .type = ColumnType::kEnum,
          .minimum = values.front().code,
          .maximum = values.back().code,
          .references = {},
          .description = description,
          .enumeration = values,
          .optional = true};
}

constexpr ColumnSpec kId{
    .name = "id",
    .type = ColumnType::kId,
    .references = {},
    .description = "Stable equipment component template identity.",
};
constexpr auto kItem = Reference("item", "items", "Item definition.");
constexpr auto kStrength = Rating("strength", "Final initial part strength.");
constexpr auto kIntelligence = Rating("intelligence", "Final initial INT.");
constexpr auto kAgility = Rating("agility", "Final initial part agility.");
constexpr std::string_view kClassRating{
    "Signed opponent-class contribution for physical hits; "
    "four weapon points add one attack percent, one shield point one defense "
    "percent.",
};
constexpr std::string_view kAffinityRating{
    "Signed affinity contribution; four weapon points add one attack percent, "
    "one shield point one defense percent.",
};
constexpr std::array kClassColumns{
    Rating("class_human", kClassRating),  Rating("class_beast", kClassRating),
    Rating("class_undead", kClassRating), Rating("class_phantom", kClassRating),
    Rating("class_dragon", kClassRating), Rating("class_evil", kClassRating),
};
constexpr std::array kAffinityColumns{
    Rating("affinity_physical", kAffinityRating),
    Rating("affinity_air", kAffinityRating),
    Rating("affinity_fire", kAffinityRating),
    Rating("affinity_earth", kAffinityRating),
    Rating("affinity_water", kAffinityRating),
    Rating("affinity_light", kAffinityRating),
    Rating("affinity_dark", kAffinityRating),
};

template <std::size_t kCount>
consteval auto WithRatings(const std::array<ColumnSpec, kCount>& columns) {
  std::array<ColumnSpec,
             kCount + kClassColumns.size() + kAffinityColumns.size()>
      result{};
  auto next = std::ranges::copy(columns, result.begin()).out;
  next = std::ranges::copy(kClassColumns, next).out;
  std::ranges::copy(kAffinityColumns, next);
  return result;
}

constexpr auto kBladeColumns = WithRatings(std::array{
    kId,
    Parent("blade-loadouts"),
    kItem,
    kStrength,
    kIntelligence,
    kAgility,
    Reference("material", "materials",
              "Material/palette; supplied stats are final."),
    Reference("model", "weapon-models",
              "Explicit appearance, independent of item identity."),
    Named("category", kBladeCategories,
          "Blade category used for equipment and attack animations."),
    Quantity("current_dp", "Initial DP, in hundredths of a displayed point."),
    Quantity("max_dp", "Maximum DP, in hundredths of a displayed point."),
    Quantity("current_pp", "Initial PP, in whole points."),
    Quantity("max_pp", "Maximum PP, in whole points."),
    Named("damage_type", kDamageTypes,
          "Damage type selecting the grip rating."),
    Named("cost_type", kCostResources, "Resource consumed by the base attack."),
    Quantity("cost",
             "Amount of the selected resource consumed by the base attack."),
    Quantity("recovery_delay",
             "Delay units: (this + actor bonus) * 256 / 35 battle updates."),
    Quantity("range_x",
             "Horizontal x extent, in 32-world-unit steps before actor reach."),
    Quantity("range_y",
             "Vertical extent, in 32-world-unit steps before actor reach."),
    Quantity("range_z",
             "Horizontal z extent, in 32-world-unit steps before actor reach."),
    Named("attack_shape", kVolumeShapes,
          "Retained blade shape; effective targeting uses the action shape."),
    ColumnSpec{.name = "attack_pitch",
               .minimum = 0,
               .maximum = 31,
               .references = {},
               .description =
                   "Attack volume pitch in 1/32-turn steps, within one turn.",
               .optional = true},
});
constexpr std::array kGripColumns{
    kId,
    Parent("grip-loadouts"),
    kItem,
    kStrength,
    kIntelligence,
    kAgility,
    Named("category", kGripTypes,
          "Grip family selecting compatible blade categories."),
    Quantity("gem_capacity", "Number of sockets supplied by the grip."),
    Rating("type_none",
           "No-damage-type rating; four points add one attack percent."),
    Rating("type_blunt", "Blunt rating; four points add one attack percent."),
    Rating("type_edged", "Edged rating; four points add one attack percent."),
    Rating("type_piercing",
           "Piercing rating; four points add one attack percent."),
};
constexpr auto kGemColumns = WithRatings(std::array{
    kId,
    Parent("gem-loadouts"),
    kItem,
    kStrength,
    kIntelligence,
    kAgility,
    Named("effect", kGemEffects,
          "Gem effect; active only in the equipment kind that reads it."),
});
constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kSpecs{
    TableSpec{.name = "blade-loadouts",
              .description = "Complete inherited initial blade values.",
              .columns = kBladeColumns,
              .key = kKey},
    TableSpec{.name = "grip-loadouts",
              .description = "Complete inherited initial grip values.",
              .columns = kGripColumns,
              .key = kKey},
    TableSpec{.name = "gem-loadouts",
              .description = "Complete inherited initial gem values.",
              .columns = kGemColumns,
              .key = kKey},
};
constexpr std::array<std::string_view, kWeaponComponentKindCount> kPaths{
    "catalogs/items/blade-loadouts.csv",
    "catalogs/items/grip-loadouts.csv",
    "catalogs/items/gem-loadouts.csv",
};

enum CommonColumn : std::size_t {
  kIdentity,
  kParent,
  kItemRef,
  kStr,
  kInt,
  kAgi
};
enum BladeColumn : std::size_t {
  kMaterial = kAgi + 1,
  kModel,
  kBladeCategory,
  kDp,
  kMaxDp,
  kPp,
  kMaxPp,
  kDamageType,
  kCostType,
  kCost,
  kRecovery,
  kRangeX,
  kRangeY,
  kRangeZ,
  kShape,
  kPitch,
  kBladeClasses,
  kBladeAffinities = kBladeClasses + kEnemyClasses.size()
};
enum GripColumn : std::size_t { kGripCategory = kAgi + 1, kSockets, kTypes };
enum GemColumn : std::size_t {
  kEffect = kAgi + 1,
  kGemClasses,
  kGemAffinities = kGemClasses + kEnemyClasses.size()
};

std::uint32_t QuantityOf(const TableRow& row, std::size_t column) {
  return static_cast<std::uint32_t>(row.values[column]);
}

std::expected<BladeTemplateDefinition, std::string> ReadBlade(
    const TableRow& row, const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve,
    std::set<std::pair<std::string, std::string>>& appearances) {
  const auto material =
      equipment_fields::CheckMaterial(row, kMaterial, materials);
  if (!material) return std::unexpected(material.error());
  if (row.values[kDp] > row.values[kMaxDp] ||
      row.values[kPp] > row.values[kMaxPp]) {
    const auto column =
        row.values[kDp] > row.values[kMaxDp] ? "current_dp" : "current_pp";
    return std::unexpected(CellError(row.source, row.line, column,
                                     "initial value exceeds its maximum"));
  }
  if (row.values[kCostType] == 0 && row.values[kCost] != 0) {
    return std::unexpected(CellError(row.source, row.line, "cost",
                                     "none cost_type requires zero cost"));
  }
  if (!resolve) {
    return std::unexpected(CellError(row.source, row.line, "model",
                                     "blade requires an appearance resolver"));
  }
  const auto appearance = std::pair{row.cells[kModel], (*material)->appearance};
  if (!appearances.contains(appearance)) {
    if (auto valid = resolve(appearance.first, appearance.second); !valid) {
      return std::unexpected(
          CellError(row.source, row.line, "model",
                    std::format("{}: {}", appearance.first, valid.error())));
    }
    appearances.insert(appearance);
  }
  BladeTemplateDefinition blade{};
  blade.material = row.cells[kMaterial];
  blade.model = row.cells[kModel];
  blade.category = QuantityOf(row, kBladeCategory);
  blade.durability = {QuantityOf(row, kDp), QuantityOf(row, kMaxDp),
                      QuantityOf(row, kPp), QuantityOf(row, kMaxPp)};
  blade.damage_type = QuantityOf(row, kDamageType);
  blade.cost_type = QuantityOf(row, kCostType);
  blade.cost = QuantityOf(row, kCost);
  blade.recovery_delay = QuantityOf(row, kRecovery);
  blade.range = {QuantityOf(row, kRangeX), QuantityOf(row, kRangeY),
                 QuantityOf(row, kRangeZ), QuantityOf(row, kShape),
                 QuantityOf(row, kPitch)};
  blade.classes = Ratings<kEnemyClasses.size()>(row, kBladeClasses);
  blade.affinities = Ratings<kPartAffinities.size()>(row, kBladeAffinities);
  return blade;
}

std::expected<GripTemplateDefinition, std::string> ReadGrip(
    const TableRow& row) {
  GripTemplateDefinition grip{};
  grip.category = QuantityOf(row, kGripCategory);
  grip.gem_capacity = QuantityOf(row, kSockets);
  grip.types = Ratings<kDamageTypes.size()>(row, kTypes);
  return grip;
}

std::expected<GemTemplateDefinition, std::string> ReadGem(const TableRow& row) {
  GemTemplateDefinition gem{};
  gem.effect = QuantityOf(row, kEffect);
  gem.classes = Ratings<kEnemyClasses.size()>(row, kGemClasses);
  gem.affinities = Ratings<kPartAffinities.size()>(row, kGemAffinities);
  return gem;
}

template <class Definition, class Read>
std::expected<std::vector<Definition>, std::string> ReadComponents(
    const TableSpec& spec, std::span<const TableRow> rows,
    const ItemCatalog& items, ItemKind kind, Read read) {
  if (rows.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(
        std::format("{} exceeds the native handle range", spec.name));
  }
  auto expanded = ExpandTableInheritance(spec, rows);
  if (!expanded) return std::unexpected(expanded.error());
  std::vector<Definition> definitions;
  for (const auto& row : *expanded) {
    for (std::size_t column = kItemRef; column < spec.columns.size();
         ++column) {
      if (row.cells[column].empty()) {
        return std::unexpected(CellError(row.source, row.line,
                                         spec.columns[column].name,
                                         "required after inheritance"));
      }
    }
    const auto ref = items.Find(row.cells[kItemRef]);
    const auto* item = ref ? items.Get(*ref) : nullptr;
    if (!ref || item == nullptr || item->kind != kind) {
      return std::unexpected(CellError(
          row.source, row.line, "item",
          std::format("expected a resolved {} item", ItemKindName(kind))));
    }
    auto definition = read(row);
    if (!definition) return std::unexpected(definition.error());
    definition->id = row.cells[kIdentity];
    definition->item = *ref;
    definition->attributes = {static_cast<std::int32_t>(row.values[kStr]),
                              static_cast<std::int32_t>(row.values[kInt]),
                              static_cast<std::int32_t>(row.values[kAgi])};
    definitions.push_back(std::move(*definition));
  }
  return definitions;
}

}  // namespace

std::expected<WeaponComponentCatalog, std::string>
WeaponComponentCatalog::FromRows(
    const std::array<std::vector<TableRow>, kWeaponComponentKindCount>& rows,
    ItemCatalog items, const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  auto bound_items = items.WithMaterials(materials);
  if (!bound_items) return std::unexpected(bound_items.error());
  items = std::move(*bound_items);
  std::set<std::pair<std::string, std::string>> appearances;
  auto blades = ReadComponents<BladeTemplateDefinition>(
      kSpecs[0], rows[0], items, ItemKind::kBlade, [&](const TableRow& row) {
        return ReadBlade(row, materials, resolve_appearance, appearances);
      });
  if (!blades) return std::unexpected(blades.error());
  auto grips = ReadComponents<GripTemplateDefinition>(
      kSpecs[1], rows[1], items, ItemKind::kGrip, ReadGrip);
  if (!grips) return std::unexpected(grips.error());
  auto gems = ReadComponents<GemTemplateDefinition>(kSpecs[2], rows[2], items,
                                                    ItemKind::kGem, ReadGem);
  if (!gems) return std::unexpected(gems.error());
  static std::atomic<std::uint64_t> next{1};
  WeaponComponentCatalog catalog;
  catalog.m_token_ = next.fetch_add(1, std::memory_order_relaxed);
  catalog.m_items_ = std::move(items);
  catalog.m_blades_ = std::move(*blades);
  catalog.m_grips_ = std::move(*grips);
  catalog.m_gems_ = std::move(*gems);
  const std::array counts{catalog.m_blades_.size(), catalog.m_grips_.size(),
                          catalog.m_gems_.size()};
  for (std::size_t kind = 0; kind < counts.size(); ++kind) {
    for (std::size_t index = 0; index < counts[kind]; ++index) {
      catalog.m_by_id_.push_back({static_cast<WeaponComponentKind>(kind),
                                  static_cast<std::uint32_t>(index),
                                  catalog.m_token_});
    }
  }
  std::ranges::sort(catalog.m_by_id_, {}, [&](WeaponComponentRef ref) {
    return std::pair{ref.kind, catalog.IdOf(ref)};
  });
  return catalog;
}

std::expected<WeaponComponentCatalog, std::string>
WeaponComponentCatalog::Parse(
    std::string_view blades, std::string_view grips, std::string_view gems,
    ItemCatalog items, const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  const std::array texts{blades, grips, gems};
  std::array<std::vector<TableRow>, kWeaponComponentKindCount> rows;
  for (std::size_t table = 0; table < rows.size(); ++table) {
    auto parsed = ReadTable(kSpecs[table], texts[table], kPaths[table]);
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(items), materials, resolve_appearance);
}

std::expected<WeaponComponentCatalog, std::string> WeaponComponentCatalog::Load(
    const CatalogDatabase& database, ItemCatalog items,
    const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  std::array<std::vector<TableRow>, kWeaponComponentKindCount> rows;
  for (std::size_t table = 0; table < rows.size(); ++table) {
    auto parsed = database.Read(kSpecs[table]);
    if (!parsed) return std::unexpected(parsed.error());
    rows[table] = std::move(*parsed);
  }
  return FromRows(rows, std::move(items), materials, resolve_appearance);
}

std::string_view WeaponComponentCatalog::IdOf(WeaponComponentRef ref) const {
  switch (ref.kind) {
    case WeaponComponentKind::kBlade:
      return m_blades_.at(ref.index).id;
    case WeaponComponentKind::kGrip:
      return m_grips_.at(ref.index).id;
    case WeaponComponentKind::kGem:
      return m_gems_.at(ref.index).id;
  }
  throw std::logic_error("invalid indexed weapon component kind");
}

std::optional<WeaponComponentRef> WeaponComponentCatalog::Find(
    WeaponComponentKind kind, std::string_view id) const {
  const auto key = std::pair{kind, id};
  const auto found = std::ranges::lower_bound(
      m_by_id_, key, {}, [this](WeaponComponentRef ref) {
        return std::pair{ref.kind, IdOf(ref)};
      });
  if (found == m_by_id_.end() || found->kind != kind || IdOf(*found) != id) {
    return std::nullopt;
  }
  return *found;
}

const BladeTemplateDefinition* WeaponComponentCatalog::Blade(
    WeaponComponentRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.kind != WeaponComponentKind::kBlade ||
      ref.index >= m_blades_.size()) {
    return nullptr;
  }
  return &m_blades_[ref.index];
}

const GripTemplateDefinition* WeaponComponentCatalog::Grip(
    WeaponComponentRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.kind != WeaponComponentKind::kGrip || ref.index >= m_grips_.size()) {
    return nullptr;
  }
  return &m_grips_[ref.index];
}

const GemTemplateDefinition* WeaponComponentCatalog::Gem(
    WeaponComponentRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.kind != WeaponComponentKind::kGem || ref.index >= m_gems_.size()) {
    return nullptr;
  }
  return &m_gems_[ref.index];
}

const TableSpec& BladeTemplateTableSpec() { return kSpecs[0]; }
const TableSpec& GripTemplateTableSpec() { return kSpecs[1]; }
const TableSpec& GemTemplateTableSpec() { return kSpecs[2]; }

std::array<CatalogTableSource, kWeaponComponentKindCount>
WeaponComponentCatalogSources() {
  return {{{kSpecs[0], Platform::Utf8Path(kPaths[0])},
           {kSpecs[1], Platform::Utf8Path(kPaths[1])},
           {kSpecs[2], Platform::Utf8Path(kPaths[2])}}};
}

}  // namespace VS::Content
