#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {

inline constexpr std::size_t kItemNameBytes = 24;

[[nodiscard]] std::optional<std::uint8_t> ImportedItemAction(
    std::uint32_t legacy_item);

// ITEMNAME.BIN rows that become no definition: the unused "untitled" rows and
// the material names, which name no item.
struct SkippedItemName {
  std::uint32_t legacy_id = 0;
  std::string display_name;
};

struct ImportedItems {
  std::vector<Content::ItemRow> rows;
  std::vector<SkippedItemName> skipped;
  Content::JsonDocument strings = Content::JsonDocument::object();
  Content::JsonDocument other_names = Content::JsonDocument::object();
  Content::JsonDocument provenance = Content::JsonDocument::object();
};

// Definitions for decoded names indexed by legacy number. Ids are
// <prefix>.<name slug>, with the workshop's prefixes; a name that would
// collide, or that has no readable slug, is refused unless it is one of the
// explicit overrides (the two Footman's Maces).
[[nodiscard]] std::expected<ImportedItems, std::string> ImportItemNames(
    std::span<const std::string> names);
[[nodiscard]] std::expected<ImportedItems, std::string> DecodeItemNames(
    std::span<const std::byte> bytes);
[[nodiscard]] std::string FormatItemProvenance(const ImportedItems& imported,
                                               std::string_view source_sha256);
// Offline original reconstruction only; never encodes authored native names.
// Label-only ImportItemNames results have no original bytes to reconstruct.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ReconstructItemNames(const ImportedItems& imported);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ReconstructItemHelp(const ImportedItems& imported);
[[nodiscard]] std::expected<ImportedItems, std::string> ParseItemProvenance(
    std::span<const std::byte> bytes);

// Item definitions, exact import provenance and a shared native text
// contribution from MENU/ITEMNAME.BIN and, when present, MENU/ITEMHELP.BIN.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscItems(const std::filesystem::path& root, bool force);

// The item catalog catalogs/items/items.csv holds under `root`; null when the
// tree has no item table.
using ItemTable = std::shared_ptr<const Content::ItemCatalog>;
[[nodiscard]] std::expected<ItemTable, std::string> ReadItemTable(
    const std::filesystem::path& root);

}  // namespace VS::Extract
