#include "Content/MaterialCatalog.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Content/VariableLabel.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr ColumnSpec Modifier(std::string_view name,
                              std::string_view description) {
  return {.name = name,
          .type = ColumnType::kInteger,
          .minimum = std::numeric_limits<std::int32_t>::min(),
          .maximum = std::numeric_limits<std::int32_t>::max(),
          .references = {},
          .description = description};
}

// decomp: vs_main_materialModifiers (src/SLUS_010.40/main.c:350)
// Field families follow MaterialModifiers in src/SLUS_010.40/modifiers.h.
// Only the workshop reads the table, and only its strength, intelligence and
// agility (the three combine functions); items carry their own class and
// affinity ratings and DP, so those fields are archived, not columns.
// decomp: MENUC.PRG combineShields (src/MENU/MENUC.PRG/168.c:5017)
constexpr std::array kColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Stable material definition identity."},
    ColumnSpec{.name = "legacy_id",
               .minimum = 0,
               .maximum = 7,
               .references = {},
               .description =
                   "Original save/import number, absent for a native-only "
                   "material. Not its identity or palette.",
               .optional = true},
    Modifier("strength",
             "Added to a workshop result's base strength when it is made of "
             "this material."),
    Modifier("intelligence",
             "Added to a workshop result's base intelligence when it is made "
             "of this material."),
    Modifier("agility",
             "Added to a workshop result's base agility when it is made of "
             "this material."),
    ColumnSpec{.name = "name",
               .type = ColumnType::kText,
               .references = {},
               .description =
                   "Authored display name; required without a legacy_id. "
                   "Empty preserves an imported material's localized name.",
               .optional = true},
    ColumnSpec{.name = "appearance",
               .type = ColumnType::kReference,
               .references = "materials",
               .description =
                   "Existing palette appearance reused by this material; "
                   "independent of its identity and bonuses."},
};
constexpr std::array<std::string_view, 1> kKey{"id"};
// strength, intelligence and agility follow id and legacy_id.
constexpr std::size_t kStrengthAt = 2;
constexpr std::size_t kNameAt = 5;
constexpr std::size_t kAppearanceAt = 6;
constexpr std::string_view kDescription{
    "Native material definitions: the stat bonuses a workshop result made of "
    "the material gains. The original records' class, affinity and base-DP "
    "values are not columns: no game code reads them (items carry their own "
    "ratings and DP), so catalogs/items/import/materials.json keeps them "
    "with the reserved bytes.",
};
constexpr TableSpec kSpec = {
    .name = "materials",
    .description = kDescription,
    .columns = kColumns,
    .key = kKey,
};
constexpr std::array<std::string_view, 8> kLabels = {
    "None", "Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus",
};

std::expected<MaterialCatalog, std::string> FromRows(
    std::span<const TableRow> rows) {
  MaterialCatalog materials(kMaterialIds.size());
  std::array<bool, kMaterialIds.size()> seen{};
  std::unordered_set<std::string> identities;
  for (const auto& row : rows) {
    const std::string& id = row.cells.at(0);
    if (!id.starts_with("material.") || !identities.insert(id).second) {
      return std::unexpected(
          CellError(row.source, row.line, "id",
                    "invalid or duplicate material identity"));
    }
    MaterialDefinition material;
    material.id = id;
    material.strength = static_cast<std::int32_t>(row.values.at(kStrengthAt));
    material.intelligence =
        static_cast<std::int32_t>(row.values.at(kStrengthAt + 1));
    material.agility =
        static_cast<std::int32_t>(row.values.at(kStrengthAt + 2));
    material.name = row.cells.at(kNameAt);
    material.appearance = row.cells.at(kAppearanceAt);
    if (!MaterialAppearance(material)) {
      return std::unexpected(CellError(row.source, row.line, "appearance",
                                       "unknown palette appearance"));
    }
    if (!material.name.empty()) {
      if (const auto name = ParseMaterialName(material); !name) {
        return std::unexpected(
            CellError(row.source, row.line, "name", name.error()));
      }
    }
    if (row.cells.at(1).empty()) {
      if (material.name.empty()) {
        return std::unexpected(
            CellError(row.source, row.line, "name",
                      "native material requires a display name"));
      }
      materials.push_back(std::move(material));
      continue;
    }
    const auto slot = static_cast<std::size_t>(row.values.at(1));
    if (slot >= kMaterialIds.size() || id != kMaterialIds.at(slot) ||
        seen[slot]) {
      return std::unexpected(
          CellError(row.source, row.line, "legacy_id",
                    "duplicate or mismatched import identity"));
    }
    material.legacy_id = static_cast<std::uint32_t>(slot);
    seen[slot] = true;
    materials[slot] = std::move(material);
  }
  for (std::size_t slot = 0; slot < seen.size(); ++slot) {
    if (!seen[slot]) {
      return std::unexpected(
          CellError(kMaterialTablePath, 1, "id",
                    std::format("missing required material reference {}",
                                kMaterialIds[slot])));
    }
  }
  return materials;
}

}  // namespace

std::expected<NativeText, std::string> ParseMaterialName(
    const MaterialDefinition& material) {
  auto name = ParseNativeText(material.name, material.id);
  if (!name) return std::unexpected(name.error());
  if (auto valid = ValidateVariableLabel(*name, material.id); !valid) {
    return std::unexpected(valid.error());
  }
  return name;
}

MaterialCatalog OriginalMaterialDefinitions() {
  MaterialCatalog materials;
  materials.reserve(kMaterialIds.size());
  for (std::size_t slot = 0; slot < kMaterialIds.size(); ++slot) {
    materials.push_back({.id = std::string(kMaterialIds[slot]),
                         .legacy_id = static_cast<std::uint32_t>(slot),
                         .name = {},
                         .appearance = std::string(kMaterialIds[slot])});
  }
  return materials;
}

const MaterialDefinition* FindMaterial(const MaterialCatalog& materials,
                                       std::string_view id) {
  const auto found = std::ranges::find(materials, id, &MaterialDefinition::id);
  return found == materials.end() ? nullptr : &*found;
}

std::optional<std::uint8_t> MaterialAppearance(
    const MaterialDefinition& material) {
  const auto found = std::ranges::find(kMaterialIds, material.appearance);
  if (found == kMaterialIds.end()) return std::nullopt;
  return static_cast<std::uint8_t>(found - kMaterialIds.begin());
}

const TableSpec& MaterialTableSpec() { return kSpec; }

CatalogTableSource MaterialCatalogSource() {
  return {kSpec, Platform::Utf8Path(kMaterialTablePath)};
}

std::string FormatMaterials(const MaterialCatalog& materials) {
  std::vector<std::vector<std::string>> rows(1);
  for (const auto& column : kColumns) {
    rows.front().emplace_back(column.name);
  }
  rows.front().emplace_back("display_name");
  for (const auto& material : materials) {
    std::vector<std::string> row{
        material.id, material.legacy_id ? std::to_string(*material.legacy_id)
                                        : std::string{}};
    row.push_back(std::to_string(material.strength));
    row.push_back(std::to_string(material.intelligence));
    row.push_back(std::to_string(material.agility));
    row.push_back(material.name);
    row.push_back(material.appearance);
    row.emplace_back(material.name.empty() && material.legacy_id
                         ? kLabels.at(*material.legacy_id)
                         : std::string_view(material.name));
    rows.push_back(std::move(row));
  }
  return FormatCsv(rows);
}

std::expected<MaterialCatalog, std::string> ParseMaterials(
    std::string_view text) {
  auto rows = ReadTable(kSpec, text, kMaterialTablePath);
  if (!rows) {
    return std::unexpected(rows.error());
  }
  return FromRows(*rows);
}

std::expected<MaterialCatalog, std::string> LoadMaterials(
    const CatalogDatabase& database) {
  auto rows = database.Read(kSpec);
  if (!rows) {
    return std::unexpected(rows.error());
  }
  return FromRows(*rows);
}

}  // namespace VS::Content
