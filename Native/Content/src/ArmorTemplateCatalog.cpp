#include "Content/ArmorTemplateCatalog.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Content/CatalogIndex.hpp"
#include "Content/EquipmentTemplateFields.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

using equipment_fields::Quantity;
using equipment_fields::Rating;
using equipment_fields::Ratings;

constexpr std::string_view kTypeRating{
    "Signed damage-type rating: one defense percent per point; "
    "an accessory also adds one attack percent per four points.",
};
constexpr std::string_view kClassRating{
    "Signed opponent-class rating for physical hits: one defense percent per "
    "point; "
    "an accessory also adds one attack percent per four points.",
};
constexpr std::string_view kAffinityRating{
    "Signed affinity rating: one defense percent per point; "
    "an accessory also adds one attack percent per four points.",
};
constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::array kColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description =
                   "Stable armor, accessory or shield-base template identity."},
    ColumnSpec{.name = "extends",
               .type = ColumnType::kReference,
               .references = "armor-loadouts",
               .description =
                   "Parent equipment template; blank or none for no parent.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{
        .name = "item",
        .type = ColumnType::kReference,
        .references = "items",
        .description =
            "Item definition; its kind also determines the equipment category.",
        .optional = true},
    ColumnSpec{.name = "material",
               .type = ColumnType::kReference,
               .references = "materials",
               .description = "Material identity. Supplied part stats are "
                              "final, not recalculated.",
               .optional = true},
    ColumnSpec{
        .name = "model",
        .type = ColumnType::kReference,
        .references = "weapon-models",
        .description =
            "Shield appearance; other armor has no WEP model. None clears.",
        .optional = true,
        .allow_none = true},
    Quantity("current_dp", "Initial DP, in hundredths of a displayed point."),
    Quantity("max_dp", "Maximum DP, in hundredths of a displayed point."),
    Quantity("current_pp", "Initial PP, in whole points."),
    Quantity("max_pp", "Maximum PP, in whole points."),
    Quantity("gem_capacity",
             "Number of gem sockets; only shields accept gems."),
    Rating("strength", "Final initial strength contributed by this part."),
    Rating("intelligence",
           "Final initial intelligence contributed by this part."),
    Rating("agility", "Final initial agility contributed by this part."),
    Rating("type_none", kTypeRating),
    Rating("type_blunt", kTypeRating),
    Rating("type_edged", kTypeRating),
    Rating("type_piercing", kTypeRating),
    Rating("class_human", kClassRating),
    Rating("class_beast", kClassRating),
    Rating("class_undead", kClassRating),
    Rating("class_phantom", kClassRating),
    Rating("class_dragon", kClassRating),
    Rating("class_evil", kClassRating),
    Rating("affinity_physical", kAffinityRating),
    Rating("affinity_air", kAffinityRating),
    Rating("affinity_fire", kAffinityRating),
    Rating("affinity_earth", kAffinityRating),
    Rating("affinity_water", kAffinityRating),
    Rating("affinity_light", kAffinityRating),
    Rating("affinity_dark", kAffinityRating),
};
constexpr TableSpec kSpec{
    .name = "armor-loadouts",
    .description =
        "Immutable initial equipment values; item, material and numeric fields "
        "must resolve after inheritance.",
    .columns = kColumns,
    .key = kKey,
};
enum Column : std::size_t {
  kId,
  kParent,
  kItem,
  kMaterial,
  kModel,
  kDp,
  kMaxDp,
  kPp,
  kMaxPp,
  kGemCapacity,
  kStrength,
  kIntelligence,
  kAgility,
  kTypes,
  kClasses = kTypes + kDamageTypes.size(),
  kAffinities = kClasses + kEnemyClasses.size()
};
using AppearanceSet = std::set<std::pair<std::string, std::string>>;

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<void, std::string> CheckComplete(const TableRow& row) {
  for (std::size_t column = kItem; column < kColumns.size(); ++column) {
    if (column != kModel && row.cells[column].empty()) {
      return std::unexpected(CellError(row.source, row.line,
                                       kColumns[column].name,
                                       "required after inheritance"));
    }
  }
  if (row.values[kDp] > row.values[kMaxDp]) {
    return std::unexpected(CellError(row.source, row.line, "current_dp",
                                     "initial DP exceeds its maximum"));
  }
  if (row.values[kPp] > row.values[kMaxPp]) {
    return std::unexpected(CellError(row.source, row.line, "current_pp",
                                     "initial PP exceeds its maximum"));
  }
  return {};
}

std::expected<std::uint32_t, std::string> CategoryOf(
    const TableRow& row, const ItemDefinition& item) {
  const auto found = std::ranges::find(kWornCategories, ItemKindName(item.kind),
                                       &EnumValue::name);
  if (found == kWornCategories.end()) {
    return std::unexpected(CellError(row.source, row.line, "item",
                                     "expected armor, accessory or shield"));
  }
  return static_cast<std::uint32_t>(found->code);
}

std::expected<std::optional<std::string>, std::string> ResolveAppearance(
    const TableRow& row, ItemKind kind, std::string_view material,
    const EquipmentAppearanceResolver& resolve, AppearanceSet& appearances) {
  const auto& model = row.cells[kModel];
  const bool absent =
      model.empty() || IsExplicitNoneReference(kColumns[kModel], model);
  if (kind != ItemKind::kShield) {
    if (!absent || row.values[kGemCapacity] != 0) {
      return std::unexpected(
          CellError(row.source, row.line, absent ? "gem_capacity" : "model",
                    "only shield bases have WEP appearances or gem sockets"));
    }
    return std::nullopt;
  }
  if (absent || !resolve) {
    return std::unexpected(
        CellError(row.source, row.line, "model",
                  "shield requires a model and appearance resolver"));
  }
  const auto key = std::pair{model, std::string(material)};
  if (!appearances.contains(key)) {
    if (auto valid = resolve(key.first, key.second); !valid) {
      return std::unexpected(
          CellError(row.source, row.line, "model",
                    std::format("{}: {}", model, valid.error())));
    }
    appearances.insert(key);
  }
  return model;
}

std::expected<ArmorTemplateDefinition, std::string> ReadArmor(
    const TableRow& row, const ItemCatalog& items,
    const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve, AppearanceSet& appearances) {
  if (auto complete = CheckComplete(row); !complete) {
    return std::unexpected(complete.error());
  }
  const auto reference = items.Find(row.cells[kItem]);
  const auto* item = reference ? items.Get(*reference) : nullptr;
  if (!reference || item == nullptr) {
    return std::unexpected(
        CellError(row.source, row.line, "item", "missing item definition"));
  }
  const auto category = CategoryOf(row, *item);
  if (!category) return std::unexpected(category.error());
  const auto material =
      equipment_fields::CheckMaterial(row, kMaterial, materials);
  if (!material) return std::unexpected(material.error());
  auto model = ResolveAppearance(row, item->kind, (*material)->appearance,
                                 resolve, appearances);
  if (!model) return std::unexpected(model.error());
  return ArmorTemplateDefinition{
      .id = row.cells[kId],
      .item = *reference,
      .material = row.cells[kMaterial],
      .model = std::move(*model),
      .category = *category,
      .durability = {.dp = static_cast<std::uint32_t>(row.values[kDp]),
                     .max_dp = static_cast<std::uint32_t>(row.values[kMaxDp]),
                     .pp = static_cast<std::uint32_t>(row.values[kPp]),
                     .max_pp = static_cast<std::uint32_t>(row.values[kMaxPp])},
      .gem_capacity = static_cast<std::uint32_t>(row.values[kGemCapacity]),
      .attributes =
          {.strength = static_cast<std::int32_t>(row.values[kStrength]),
           .intelligence = static_cast<std::int32_t>(row.values[kIntelligence]),
           .agility = static_cast<std::int32_t>(row.values[kAgility])},
      .types = Ratings<kDamageTypes.size()>(row, kTypes),
      .classes = Ratings<kEnemyClasses.size()>(row, kClasses),
      .affinities = Ratings<kPartAffinities.size()>(row, kAffinities)};
}

}  // namespace

std::expected<ArmorTemplateCatalog, std::string> ArmorTemplateCatalog::FromRows(
    std::span<const TableRow> rows, ItemCatalog items,
    const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  if (rows.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(
        "armor template catalog exceeds the native handle range");
  }
  auto expanded = ExpandTableInheritance(kSpec, rows);
  if (!expanded) return std::unexpected(expanded.error());
  auto bound_items = items.WithMaterials(materials);
  if (!bound_items) return std::unexpected(bound_items.error());
  ArmorTemplateCatalog catalog;
  catalog.m_items_ = std::move(*bound_items);
  AppearanceSet appearances;
  for (const auto& row : *expanded) {
    auto definition = ReadArmor(row, catalog.m_items_, materials,
                                resolve_appearance, appearances);
    if (!definition) return std::unexpected(definition.error());
    catalog.m_definitions_.push_back(std::move(*definition));
  }
  auto index = BuildCatalogIndex(catalog.m_definitions_, "armor template");
  if (!index) return std::unexpected(index.error());
  catalog.m_by_id_ = std::move(*index);
  catalog.m_token_ = NextToken();
  return catalog;
}

std::expected<ArmorTemplateCatalog, std::string> ArmorTemplateCatalog::Parse(
    std::string_view text, ItemCatalog items, const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  auto rows = ReadTable(kSpec, text, kArmorTemplatesPath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(items), materials, resolve_appearance);
}

std::expected<ArmorTemplateCatalog, std::string> ArmorTemplateCatalog::Load(
    const CatalogDatabase& database, ItemCatalog items,
    const MaterialCatalog& materials,
    const EquipmentAppearanceResolver& resolve_appearance) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows, std::move(items), materials, resolve_appearance);
}

std::optional<ArmorTemplateRef> ArmorTemplateCatalog::Find(
    std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return ArmorTemplateRef{.index = *found, .catalog = m_token_};
}

const ArmorTemplateDefinition* ArmorTemplateCatalog::Get(
    ArmorTemplateRef ref) const {
  if (m_token_ == 0 || ref.catalog != m_token_ ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

const TableSpec& ArmorTemplateTableSpec() { return kSpec; }

CatalogTableSource ArmorTemplateCatalogSource() {
  return {kSpec, Platform::Utf8Path(kArmorTemplatesPath)};
}

}  // namespace VS::Content
