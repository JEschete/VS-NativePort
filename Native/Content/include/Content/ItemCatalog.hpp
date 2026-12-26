#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/MaterialCatalog.hpp"

// Immutable item definitions: the stable semantic identity of every named
// item, its native text name, kind, and optional import number. Native
// identities need no original record. Instances (Items::InventoryModel) refer
// to definitions through ItemRef, never through the import number.
namespace VS::Content {

inline constexpr std::string_view kItemConverterName = "item-csv";
inline constexpr std::uint32_t kItemConverterVersion = 6;
inline constexpr std::string_view kItemSource = "MENU/ITEMNAME.BIN";
inline constexpr std::string_view kItemHelpSource = "MENU/ITEMHELP.BIN";
inline constexpr std::string_view kItemOutputId = "catalog.items.definitions";
inline constexpr std::string_view kItemTablePath{"catalogs/items/items.csv"};
inline constexpr std::string_view kItemSchemaPath{
    "catalogs/items/items.schema.json",
};
inline constexpr std::string_view kItemImportPath{
    "catalogs/items/import/items.json",
};
// Legacy item numbers are 1-based below this bound (ITEMNAME.BIN rows).
inline constexpr std::uint32_t kLegacyItemEnd = 512;

enum class ItemKind : std::uint8_t {
  kBlade,
  kGrip,
  kShield,
  kHelm,
  kBreastArmor,
  kLeggings,
  kGlove,
  kAccessory,
  kGem,
  kConsumable,
  kGrimoire,
  kKey,
  kSigil,
};

// The legacy numbers each kind owns, inclusive. Rows without a name inside a
// range are unused by the original and have no definition.
struct ItemKindRange {
  ItemKind kind;
  std::string_view name;
  std::uint32_t first;
  std::uint32_t last;
};
inline constexpr std::array kItemKindRanges{
    ItemKindRange{ItemKind::kBlade, "blade", 1, 95},
    ItemKindRange{ItemKind::kGrip, "grip", 96, 126},
    ItemKindRange{ItemKind::kShield, "shield", 127, 142},
    ItemKindRange{ItemKind::kHelm, "helm", 143, 158},
    ItemKindRange{ItemKind::kBreastArmor, "breast-armor", 159, 174},
    ItemKindRange{ItemKind::kLeggings, "leggings", 175, 190},
    ItemKindRange{ItemKind::kGlove, "glove", 191, 206},
    ItemKindRange{ItemKind::kAccessory, "accessory", 207, 253},
    ItemKindRange{ItemKind::kGem, "gem", 261, 307},
    ItemKindRange{ItemKind::kConsumable, "consumable", 308, 385},
    ItemKindRange{ItemKind::kGrimoire, "grimoire", 386, 457},
    ItemKindRange{ItemKind::kKey, "key", 458, 465},
    ItemKindRange{ItemKind::kSigil, "sigil", 466, 511},
};

[[nodiscard]] std::string_view ItemKindName(ItemKind kind);
// The kind whose range holds `legacy_id`; none for 0, the material names
// (254-260) and numbers past the table.
[[nodiscard]] std::optional<ItemKind> LegacyItemKind(std::uint32_t legacy_id);

struct ItemDefinition {
  std::string id;
  std::optional<std::uint32_t> legacy_id{};
  ItemKind kind = ItemKind::kBlade;
  std::string name{};  // Native text ID; empty for an identity-only definition.
  std::string use_action{};
  std::string help{};
  std::string model{};

  bool operator==(const ItemDefinition&) const = default;
};

// A definition of one catalog. A reference made by another catalog, or a
// default-constructed one, resolves to nothing.
struct ItemRef {
  std::uint32_t index = 0;
  std::uint64_t catalog = 0;

  bool operator==(const ItemRef&) const = default;
};

struct EquipmentAppearance {
  std::string model;
  std::string palette;
  bool operator==(const EquipmentAppearance&) const = default;
};

struct ConversionManifest;
struct ConversionOutput;
[[nodiscard]] std::optional<std::uint8_t> OriginalWeaponModelNumber(
    const ConversionOutput& model);

class ItemCatalog {
 public:
  // Refuses malformed/duplicate ids, unknown kinds, duplicate import numbers
  // and a kind that disagrees with a supplied import number.
  [[nodiscard]] static std::expected<ItemCatalog, std::string> Create(
      std::vector<ItemDefinition> definitions,
      MaterialCatalog materials = OriginalMaterialDefinitions());

  [[nodiscard]] std::span<const ItemDefinition> Definitions() const {
    return m_definitions_;
  }
  [[nodiscard]] std::optional<ItemRef> Find(std::string_view id) const;
  [[nodiscard]] std::optional<ItemRef> FindLegacy(
      std::uint32_t legacy_id) const;
  // Null for a reference this catalog did not issue.
  [[nodiscard]] const ItemDefinition* Get(ItemRef ref) const;
  [[nodiscard]] std::uint64_t Token() const { return m_token_; }
  [[nodiscard]] const MaterialDefinition* Material(std::string_view id) const;
  [[nodiscard]] std::expected<EquipmentAppearance, std::string> Appearance(
      ItemRef item, std::string_view material) const;
  [[nodiscard]] std::expected<ItemCatalog, std::string> WithModels(
      const ConversionManifest& manifest) const;
  // Only an explicit original-layout export needs the model's source number.
  [[nodiscard]] std::optional<std::uint8_t> OriginalModel(
      std::string_view id) const;
  // Empty only for an imported name retained by the existing text catalog.
  [[nodiscard]] std::expected<std::span<const std::uint8_t>, std::string>
  MaterialName(std::string_view id) const;
  [[nodiscard]] const MaterialCatalog& Materials() const {
    return m_materials_;
  }
  [[nodiscard]] std::expected<ItemCatalog, std::string> WithMaterials(
      MaterialCatalog materials) const;

 private:
  [[nodiscard]] std::expected<void, std::string> BindMaterials(
      MaterialCatalog materials);
  std::vector<ItemDefinition> m_definitions_;
  std::vector<std::optional<std::uint8_t>> m_original_models_;
  std::vector<std::uint32_t> m_by_id_;  // definition indices sorted by id
  std::array<std::uint32_t, kLegacyItemEnd> m_by_legacy_{};  // index + 1
  std::uint64_t m_token_ = 0;
  MaterialCatalog m_materials_;
  std::vector<std::vector<std::uint8_t>> m_material_names_;
};

// A definition with the informational display_name label the table carries.
struct ItemRow {
  ItemDefinition definition;
  std::string display_name;
};

[[nodiscard]] const TableSpec& ItemTableSpec();
[[nodiscard]] CatalogTableSource ItemCatalogSource();
[[nodiscard]] std::string FormatItems(std::span<const ItemRow> rows);
[[nodiscard]] std::expected<ItemCatalog, std::string> ParseItems(
    std::string_view text);
[[nodiscard]] std::expected<ItemCatalog, std::string> LoadItems(
    const CatalogDatabase& database);

struct NativeTextCatalog;
// Empty text fields need no catalog. Every nonempty reference is resolved with
// its CSV source/row/column, including rows restored from the compiled cache.
// The row overload accepts rows read with ItemTableSpec.
[[nodiscard]] std::expected<void, std::string> ValidateItemTextReferences(
    std::span<const TableRow> rows, const NativeTextCatalog* text);
[[nodiscard]] std::expected<void, std::string> ValidateItemTextReferences(
    const CatalogDatabase& database, const NativeTextCatalog* text);

}  // namespace VS::Content
