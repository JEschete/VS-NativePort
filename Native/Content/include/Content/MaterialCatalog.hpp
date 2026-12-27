#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {

inline constexpr std::string_view kMaterialConverterName = "material-csv";
// Version 2 archives unread class/affinity/DP fields; version 3 separates
// native identity and authored presentation from the optional import number.
inline constexpr std::uint32_t kMaterialConverterVersion = 3;
inline constexpr std::string_view kMaterialSource = "SLUS_010.40";
inline constexpr std::string_view kMaterialOutputId = "catalog.items.materials";
inline constexpr std::string_view kMaterialTablePath{
    "catalogs/items/materials.csv",
};
inline constexpr std::string_view kMaterialSchemaPath{
    "catalogs/items/materials.schema.json",
};

// Original save/import numbers and existing palette appearances, not a limit
// on native material identities.
inline constexpr std::array<std::string_view, 8> kMaterialIds{
    "material.none", "material.wood",   "material.leather", "material.bronze",
    "material.iron", "material.hagane", "material.silver",  "material.damascus",
};
// The workshop's view of a material: only the stat bonuses the game reads.
// The original records' class, affinity and base-DP values are unread and
// stay in the import provenance.
struct MaterialDefinition {
  std::string id;
  std::optional<std::uint32_t> legacy_id;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::string name;
  // Explicit reuse of one existing palette appearance, independent of id.
  std::string appearance;

  bool operator==(const MaterialDefinition&) const = default;
};

using MaterialCatalog = std::vector<MaterialDefinition>;

[[nodiscard]] std::expected<NativeText, std::string> ParseMaterialName(
    const MaterialDefinition& material);
[[nodiscard]] MaterialCatalog OriginalMaterialDefinitions();
[[nodiscard]] const MaterialDefinition* FindMaterial(
    const MaterialCatalog& materials, std::string_view id);
[[nodiscard]] std::optional<std::uint8_t> MaterialAppearance(
    const MaterialDefinition& material);

[[nodiscard]] const TableSpec& MaterialTableSpec();
[[nodiscard]] CatalogTableSource MaterialCatalogSource();
[[nodiscard]] std::string FormatMaterials(const MaterialCatalog& materials);
[[nodiscard]] std::expected<MaterialCatalog, std::string> ParseMaterials(
    std::string_view text);
[[nodiscard]] std::expected<MaterialCatalog, std::string> LoadMaterials(
    const CatalogDatabase& database);

}  // namespace VS::Content
