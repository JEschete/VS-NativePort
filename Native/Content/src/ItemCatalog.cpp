#include "Content/ItemCatalog.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/NativeText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/WepModelFiles.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr auto MakeKindValues() {
  std::array<EnumValue, kItemKindRanges.size()> values{};
  for (std::size_t index = 0; index < values.size(); ++index) {
    values[index] = {static_cast<std::int64_t>(kItemKindRanges[index].kind),
                     kItemKindRanges[index].name};
  }
  return values;
}
constexpr auto kKindValues = MakeKindValues();

constexpr std::array kColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable item definition identity; saves and "
                              "instances name the definition by it."},
    ColumnSpec{.name = "legacy_id",
               .minimum = 1,
               .maximum = kLegacyItemEnd - 1,
               .references = {},
               .description =
                   "Optional original inventory/ITEMNAME.BIN number; unique "
                   "when present. Empty for a native-only definition.",
               .optional = true},
    ColumnSpec{.name = "kind",
               .type = ColumnType::kEnum,
               .minimum = 0,
               .maximum = static_cast<std::int64_t>(ItemKind::kSigil),
               .references = {},
               .description = "What the item is; a supplied import number "
                              "must belong to this kind.",
               .enumeration = kKindValues},
    ColumnSpec{.name = "name",
               .type = ColumnType::kReference,
               .references = kNativeTextCatalogId,
               .description =
                   "Native text name ID; empty only for an identity-only "
                   "definition. The display_name label is not runtime text.",
               .optional = true},
    ColumnSpec{.name = "use_action",
               .type = ColumnType::kReference,
               .references = "actions",
               .description =
                   "Action ID invoked by a consumable or grimoire. Empty "
                   "means no use action; none clears an inherited binding.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{.name = "help",
               .type = ColumnType::kReference,
               .references = kNativeTextCatalogId,
               .description = "Native item description text ID. Empty means "
                              "no item-specific help; none clears a binding.",
               .optional = true,
               .allow_none = true},
    ColumnSpec{.name = "model",
               .type = ColumnType::kReference,
               .references = "weapon-models",
               .description =
                   "Registered blade or shield model ID. Its "
                   "material variant comes from the equipped instance.",
               .optional = true,
               .allow_none = true},
};
constexpr std::array<std::string_view, 1> kKey{"id"};
constexpr std::size_t kLegacyAt = 1;
constexpr std::size_t kKindAt = 2;
constexpr std::size_t kNameAt = 3;
constexpr std::size_t kUseActionAt = 4;
constexpr std::size_t kHelpAt = 5;
constexpr std::size_t kModelAt = 6;
constexpr TableSpec kSpec = {
    .name = "items",
    .description =
        "Native item definitions: stable identity, native text name and kind, "
        "independent of an optional original record number. Every original "
        "ITEMNAME.BIN byte remains in catalogs/items/import/items.json.",
    .columns = kColumns,
    .key = kKey,
};

std::uint64_t NextToken() {
  static std::atomic<std::uint64_t> next{1};
  return next.fetch_add(1, std::memory_order_relaxed);
}

std::expected<ItemCatalog, std::string> FromRows(
    std::span<const TableRow> rows) {
  std::vector<ItemDefinition> definitions;
  definitions.reserve(rows.size());
  for (const auto& row : rows) {
    definitions.push_back(
        {.id = row.cells.at(0),
         .legacy_id = row.cells.at(kLegacyAt).empty()
                          ? std::nullopt
                          : std::optional(static_cast<std::uint32_t>(
                                row.values.at(kLegacyAt))),
         .kind = static_cast<ItemKind>(row.values.at(kKindAt)),
         .name = row.cells.at(kNameAt),
         .use_action = row.cells.at(kUseActionAt) == kNoneReference
                           ? std::string{}
                           : row.cells.at(kUseActionAt),
         .help = row.cells.at(kHelpAt) == kNoneReference
                     ? std::string{}
                     : row.cells.at(kHelpAt),
         .model = row.cells.at(kModelAt) == kNoneReference
                      ? std::string{}
                      : row.cells.at(kModelAt)});
  }
  auto catalog = ItemCatalog::Create(std::move(definitions));
  if (!catalog) {
    return std::unexpected(
        std::format("{}: {}", kItemTablePath, catalog.error()));
  }
  return catalog;
}

}  // namespace

std::string_view ItemKindName(ItemKind kind) {
  for (const auto& range : kItemKindRanges) {
    if (range.kind == kind) return range.name;
  }
  return "unknown";
}

std::optional<ItemKind> LegacyItemKind(std::uint32_t legacy_id) {
  for (const auto& range : kItemKindRanges) {
    if (legacy_id >= range.first && legacy_id <= range.last) {
      return range.kind;
    }
  }
  return std::nullopt;
}

std::expected<ItemCatalog, std::string> ItemCatalog::Create(
    std::vector<ItemDefinition> definitions, MaterialCatalog materials) {
  ItemCatalog catalog;
  const auto bound = catalog.BindMaterials(std::move(materials));
  if (!bound) return std::unexpected(bound.error());
  if (definitions.size() > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected("item definition count exceeds native references");
  }
  for (std::size_t index = 0; index < definitions.size(); ++index) {
    const auto& definition = definitions[index];
    if (!IsContentId(definition.id)) {
      return std::unexpected(
          std::format("item '{}': not a content id", definition.id));
    }
    if (!definition.name.empty() && !IsContentId(definition.name)) {
      return std::unexpected(std::format("item {}: name '{}' is not a text id",
                                         definition.id, definition.name));
    }
    if (!definition.help.empty() &&
        (!IsContentId(definition.help) || definition.help == kNoneReference)) {
      return std::unexpected(std::format("item {}: help '{}' is not a text id",
                                         definition.id, definition.help));
    }
    if (!definition.model.empty() &&
        (!IsContentId(definition.model) || definition.model == kNoneReference ||
         (definition.kind != ItemKind::kBlade &&
          definition.kind != ItemKind::kShield))) {
      return std::unexpected(std::format("item {}: invalid model '{}' for {}",
                                         definition.id, definition.model,
                                         ItemKindName(definition.kind)));
    }
    if (!definition.use_action.empty() &&
        ((!IsContentId(definition.use_action) ||
          definition.use_action == kNoneReference) ||
         (definition.kind != ItemKind::kConsumable &&
          definition.kind != ItemKind::kGrimoire))) {
      return std::unexpected(
          std::format("item {}: invalid use_action '{}' for {}", definition.id,
                      definition.use_action, ItemKindName(definition.kind)));
    }
    if (std::ranges::find(kItemKindRanges, definition.kind,
                          &ItemKindRange::kind) == kItemKindRanges.end()) {
      return std::unexpected(
          std::format("item {}: unknown kind", definition.id));
    }
    if (definition.legacy_id) {
      if (LegacyItemKind(*definition.legacy_id) != definition.kind) {
        return std::unexpected(std::format(
            "item {}: legacy number {} is not a {} number", definition.id,
            *definition.legacy_id, ItemKindName(definition.kind)));
      }
      auto& legacy = catalog.m_by_legacy_.at(*definition.legacy_id);
      if (legacy != 0) {
        return std::unexpected(std::format(
            "item {}: legacy number {} is already {}", definition.id,
            *definition.legacy_id, definitions[legacy - 1].id));
      }
      legacy = static_cast<std::uint32_t>(index + 1);
    }
    catalog.m_by_id_.push_back(static_cast<std::uint32_t>(index));
  }
  std::ranges::sort(catalog.m_by_id_, {}, [&](std::uint32_t index) {
    return std::string_view(definitions[index].id);
  });
  const auto duplicate = std::ranges::adjacent_find(
      catalog.m_by_id_, {}, [&](std::uint32_t index) {
        return std::string_view(definitions[index].id);
      });
  if (duplicate != catalog.m_by_id_.end()) {
    return std::unexpected(
        std::format("item {}: duplicate id", definitions[*duplicate].id));
  }
  catalog.m_definitions_ = std::move(definitions);
  catalog.m_token_ = NextToken();
  return catalog;
}

std::expected<void, std::string> ItemCatalog::BindMaterials(
    MaterialCatalog materials) {
  std::set<std::string_view> identities;
  std::array<bool, kMaterialIds.size()> imported{};
  m_material_names_.clear();
  m_material_names_.reserve(materials.size());
  for (const auto& material : materials) {
    if (!IsContentId(material.id) || !material.id.starts_with("material.") ||
        !identities.insert(material.id).second) {
      return std::unexpected("invalid or duplicate material identity: " +
                             material.id);
    }
    if (!MaterialAppearance(material)) {
      return std::unexpected("material has an unknown appearance: " +
                             material.id);
    }
    if (material.legacy_id) {
      const auto slot = *material.legacy_id;
      if (slot >= kMaterialIds.size() || kMaterialIds[slot] != material.id ||
          imported[slot]) {
        return std::unexpected("material has an invalid import identity: " +
                               material.id);
      }
      imported[slot] = true;
    } else if (material.name.empty()) {
      return std::unexpected("native material requires a display name: " +
                             material.id);
    }
    std::vector<std::uint8_t> name;
    if (!material.name.empty()) {
      const auto encoded = EncodeGameText(material.name, material.id);
      if (!encoded) return std::unexpected(encoded.error());
      name.reserve(encoded->size());
      for (const auto byte : *encoded) {
        name.push_back(std::to_integer<std::uint8_t>(byte));
      }
    }
    m_material_names_.push_back(std::move(name));
  }
  if (!std::ranges::all_of(imported, std::identity{})) {
    return std::unexpected(
        "item catalog is missing an imported material identity");
  }
  m_materials_ = std::move(materials);
  return {};
}

std::expected<ItemCatalog, std::string> ItemCatalog::WithMaterials(
    MaterialCatalog materials) const {
  auto catalog = *this;
  const auto bound = catalog.BindMaterials(std::move(materials));
  if (!bound) return std::unexpected(bound.error());
  return catalog;
}

const MaterialDefinition* ItemCatalog::Material(std::string_view id) const {
  return FindMaterial(m_materials_, id);
}

std::expected<std::span<const std::uint8_t>, std::string>
ItemCatalog::MaterialName(std::string_view id) const {
  const auto found =
      std::ranges::find(m_materials_, id, &MaterialDefinition::id);
  if (found == m_materials_.end()) {
    return std::unexpected("item catalog has no material: " + std::string(id));
  }
  return m_material_names_[static_cast<std::size_t>(found -
                                                    m_materials_.begin())];
}

std::optional<ItemRef> ItemCatalog::Find(std::string_view id) const {
  const auto found =
      std::ranges::lower_bound(m_by_id_, id, {}, [this](std::uint32_t index) {
        return std::string_view(m_definitions_[index].id);
      });
  if (found == m_by_id_.end() || m_definitions_[*found].id != id) {
    return std::nullopt;
  }
  return ItemRef{.index = *found, .catalog = m_token_};
}

std::optional<ItemRef> ItemCatalog::FindLegacy(std::uint32_t legacy_id) const {
  if (legacy_id >= m_by_legacy_.size() || m_by_legacy_[legacy_id] == 0) {
    return std::nullopt;
  }
  return ItemRef{.index = m_by_legacy_[legacy_id] - 1, .catalog = m_token_};
}

const ItemDefinition* ItemCatalog::Get(ItemRef ref) const {
  if (ref.catalog != m_token_ || m_token_ == 0 ||
      ref.index >= m_definitions_.size()) {
    return nullptr;
  }
  return &m_definitions_[ref.index];
}

std::expected<EquipmentAppearance, std::string> ItemCatalog::Appearance(
    ItemRef item, std::string_view material) const {
  const auto* part = Get(item);
  if (!part) return std::unexpected("missing or foreign appearance item");
  if (part->model.empty()) {
    return std::unexpected(std::format("item '{}' has no model", part->id));
  }
  const auto* variant = Material(material);
  if (!variant) {
    return std::unexpected(
        std::format("item '{}': unknown material '{}'", part->id, material));
  }
  return EquipmentAppearance{part->model, variant->appearance};
}

std::optional<std::uint8_t> OriginalWeaponModelNumber(
    const ConversionOutput& model) {
  constexpr std::string_view kPrefix = "OBJ/";
  constexpr std::size_t kDigits = 2;
  constexpr int kHex = 16;
  const std::string_view source = model.source;
  if (model.converter != kWepModelConverterName ||
      source.size() != kPrefix.size() + kDigits + kWepExtension.size() ||
      !source.starts_with(kPrefix) || !source.ends_with(kWepExtension)) {
    return std::nullopt;
  }
  const auto digits = source.substr(kPrefix.size(), kDigits);
  std::uint8_t number = 0;
  const auto* end = digits.data() + digits.size();
  const auto parsed = std::from_chars(digits.data(), end, number, kHex);
  if (parsed.ec != std::errc() || parsed.ptr != end) return std::nullopt;
  return number;
}

std::optional<std::uint8_t> ItemCatalog::OriginalModel(
    std::string_view id) const {
  const auto ref = Find(id);
  if (!ref || ref->index >= m_original_models_.size()) return std::nullopt;
  return m_original_models_[ref->index];
}

std::expected<ItemCatalog, std::string> ItemCatalog::WithModels(
    const ConversionManifest& manifest) const {
  auto bound = *this;
  bound.m_original_models_.assign(m_definitions_.size(), std::nullopt);
  const auto version = manifest.converters.find(kWepModelConverterName);
  for (std::size_t i = 0; i < m_definitions_.size(); ++i) {
    const auto& item = m_definitions_[i];
    if (item.model.empty()) continue;
    const auto* model = manifest.Find(item.model);
    if (!model || model->converter != kWepModelConverterName ||
        version == manifest.converters.end() ||
        version->second != kWepModelConverterVersion) {
      return std::unexpected(
          std::format("item '{}': model '{}' is not a registered weapon model",
                      item.id, item.model));
    }
    bound.m_original_models_[i] = OriginalWeaponModelNumber(*model);
  }
  return bound;
}

const TableSpec& ItemTableSpec() { return kSpec; }

CatalogTableSource ItemCatalogSource() {
  return {kSpec, Platform::Utf8Path(kItemTablePath)};
}

std::string FormatItems(std::span<const ItemRow> rows) {
  std::vector<std::vector<std::string>> records(1);
  for (const auto& column : kColumns) {
    records.front().emplace_back(column.name);
  }
  records.front().emplace_back("display_name");
  for (const auto& row : rows) {
    records.push_back(
        {row.definition.id,
         row.definition.legacy_id ? std::to_string(*row.definition.legacy_id)
                                  : std::string{},
         std::string(ItemKindName(row.definition.kind)), row.definition.name,
         row.definition.use_action, row.definition.help, row.definition.model,
         row.display_name});
  }
  return FormatCsv(records);
}

std::expected<ItemCatalog, std::string> ParseItems(std::string_view text) {
  auto rows = ReadTable(kSpec, text, kItemTablePath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}

std::expected<ItemCatalog, std::string> LoadItems(
    const CatalogDatabase& database) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}

std::expected<void, std::string> ValidateItemTextReferences(
    std::span<const TableRow> rows, const NativeTextCatalog* text) {
  for (const auto& row : rows) {
    for (const auto index : {kNameAt, kHelpAt}) {
      const auto& column = kColumns.at(index);
      const auto& id = row.cells.at(index);
      if (id.empty() || IsExplicitNoneReference(column, id)) continue;
      if (text == nullptr) {
        return std::unexpected(
            CellError(row.source, row.line, column.name,
                      "missing native text catalog for " + id));
      }
      if (auto found = text->Find(id); !found) {
        return std::unexpected(
            CellError(row.source, row.line, column.name, found.error()));
      }
    }
  }
  return {};
}

std::expected<void, std::string> ValidateItemTextReferences(
    const CatalogDatabase& database, const NativeTextCatalog* text) {
  auto rows = database.Read(kSpec);
  if (!rows) return std::unexpected(rows.error());
  return ValidateItemTextReferences(*rows, text);
}

}  // namespace VS::Content
