#include "Extract/ItemConversion.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Content::ItemKind;
constexpr std::string_view kSchema = "vs.item-import";
constexpr std::string_view kUntitled = "untitled";

// Two blades share a name; the workshop tables already tell them apart by
// blade category, and the catalog uses the same ids.
struct IdOverride {
  std::uint32_t legacy_id;
  std::string_view id;
};
constexpr std::array kOverrides{
    IdOverride{46, "blade.footmans-mace.axe-mace"},
    IdOverride{65, "blade.footmans-mace.heavy-mace"},
};

std::string_view Prefix(ItemKind kind) {
  switch (kind) {
    case ItemKind::kHelm:
    case ItemKind::kBreastArmor:
    case ItemKind::kLeggings:
    case ItemKind::kGlove:
      return "armor";
    default:
      return Content::ItemKindName(kind);
  }
}

std::optional<std::string_view> OverrideOf(std::uint32_t legacy_id) {
  for (const auto& entry : kOverrides) {
    if (entry.legacy_id == legacy_id) return entry.id;
  }
  return std::nullopt;
}

std::expected<void, std::string> Write(const std::filesystem::path& root,
                                       const ImportedItems& imported,
                                       std::string_view hash, bool preserve,
                                       bool upgrade_schema) {
  const auto existing = root / Content::kItemTablePath;
  if (preserve && std::filesystem::exists(existing)) {
    const auto bytes = ReadFileBytes(existing);
    if (!bytes) return std::unexpected(bytes.error());
    const auto checked = Content::ParseItems(std::string_view(
        reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (!checked) return std::unexpected(checked.error());
  }
  const auto table = Content::FormatItems(imported.rows);
  const auto schema = Content::FormatTableSchema(Content::ItemTableSpec());
  const auto provenance = FormatItemProvenance(imported, hash);
  const std::array files{
      OutputBytes{Content::kItemTablePath, std::as_bytes(std::span(table))},
      OutputBytes{Content::kItemSchemaPath, std::as_bytes(std::span(schema))},
      OutputBytes{Content::kItemImportPath,
                  std::as_bytes(std::span(provenance))}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve || !std::filesystem::exists(root / file.name) ||
        (upgrade_schema && file.name == Content::kItemSchemaPath)) {
      pending.push_back(file);
    }
  }
  return WriteOutputFiles(root, pending);
}
}  // namespace

std::expected<ImportedItems, std::string> ImportItemNames(
    std::span<const std::string> names) {
  ImportedItems imported;
  std::map<std::string, std::uint32_t, std::less<>> seen;
  for (std::uint32_t legacy = 1; legacy < names.size(); ++legacy) {
    const auto& name = names[legacy];
    const auto kind = Content::LegacyItemKind(legacy);
    if (!kind || name.empty() || name == kUntitled) {
      imported.skipped.push_back({legacy, name});
      continue;
    }
    std::string id;
    if (const auto fixed = OverrideOf(legacy)) {
      id = *fixed;
    } else {
      auto slug = SemanticSlug(name);
      if (!slug) {
        return std::unexpected(
            std::format("item {} '{}': {}", legacy, name, slug.error()));
      }
      id = std::format("{}.{}", Prefix(*kind), *slug);
    }
    if (const auto [found, added] = seen.emplace(id, legacy); !added) {
      return std::unexpected(
          std::format("items {} and {} both propose id {}; add an explicit "
                      "override",
                      found->second, legacy, id));
    }
    imported.rows.push_back({.definition = {.id = std::move(id),
                                            .legacy_id = legacy,
                                            .kind = *kind},
                             .display_name = name});
  }
  std::vector<Content::ItemDefinition> definitions;
  definitions.reserve(imported.rows.size());
  for (const auto& row : imported.rows) {
    definitions.push_back(row.definition);
  }
  if (auto checked = Content::ItemCatalog::Create(std::move(definitions));
      !checked) {
    return std::unexpected(checked.error());
  }
  return imported;
}

std::expected<ImportedItems, std::string> DecodeItemNames(
    std::span<const std::byte> bytes) {
  if (bytes.size() % kItemNameBytes != 0 ||
      bytes.size() / kItemNameBytes > Content::kLegacyItemEnd) {
    return std::unexpected(std::format(
        "{}: expected at most {} names of {} bytes", Content::kItemSource,
        Content::kLegacyItemEnd, kItemNameBytes));
  }
  std::vector<std::string> names;
  for (std::size_t at = 0; at < bytes.size(); at += kItemNameBytes) {
    auto name = DecodeAssetName(bytes.subspan(at, kItemNameBytes));
    if (!name) {
      return std::unexpected(std::format("{} item {}: {}", Content::kItemSource,
                                         at / kItemNameBytes, name.error()));
    }
    names.push_back(std::move(*name));
  }
  return ImportItemNames(names);
}

std::string FormatItemProvenance(const ImportedItems& imported,
                                 std::string_view source_sha256) {
  auto skipped = Content::JsonDocument::array();
  for (const auto& row : imported.skipped) {
    skipped.push_back(
        {{"legacy_id", row.legacy_id}, {"display_name", row.display_name}});
  }
  return Content::FormatJsonText(
             {{"schema", kSchema},
              {"schema_version", 1},
              {"source", Content::kItemSource},
              {"source_sha256", source_sha256},
              {"row_bytes", kItemNameBytes},
              {"definitions", imported.rows.size()},
              {"note",
               "Rows without a definition: unused (untitled) rows and the "
               "material names. Display names stay in ITEMNAME.BIN; the "
               "table's display_name column is a label only."},
              {"skipped_rows", skipped}}) +
         "\n";
}

std::expected<TableConversionReport, std::string> ConvertDiscItems(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto version =
      start->previous.converters.find(Content::kItemConverterName);
  if (!force && version != start->previous.converters.end() &&
      version->second != 1 &&
      version->second != Content::kItemConverterVersion) {
    return std::unexpected("unsupported item table version for migration");
  }
  const bool upgrade_schema = !force &&
                              version != start->previous.converters.end() &&
                              version->second == 1;
  auto batch = StartBatch(start->previous, Content::kItemConverterName,
                          Content::kItemConverterVersion, force);
  const auto entry = std::ranges::find(start->entries, Content::kItemSource,
                                       &Content::DataStore::Entry::path);
  if (entry == start->entries.end()) return TableConversionReport{};
  if (entry->form != "raw") {
    return std::unexpected("item import requires raw MENU/ITEMNAME.BIN");
  }
  auto source = ReadSource(root, Content::kItemSource);
  if (!source) return std::unexpected(source.error());
  Content::ConversionOutput output{
      .id = std::string(Content::kItemOutputId),
      .source = source->path,
      .source_sha256 = HashOf(*source),
      .converter = std::string(Content::kItemConverterName),
      .files = {},
      .dependencies = {},
      .note =
          "Item definitions: one per named ITEMNAME.BIN row, keyed by a "
          "semantic id with its optional import number and kind. The runtime "
          "still reads the names from ITEMNAME.BIN.",
      .alias_of = {}};
  if (batch.reuse && MatchingOutput(start->previous, root, output) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  auto imported = DecodeItemNames(source->bytes);
  if (!imported) return std::unexpected(imported.error());
  output.files = {std::string(Content::kItemTablePath),
                  std::string(Content::kItemSchemaPath),
                  std::string(Content::kItemImportPath)};
  auto published =
      PublishAuthoredBatch(start->previous, root, batch, output, force, [&] {
        return Write(root, *imported, output.source_sha256, !force,
                     upgrade_schema);
      });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}

std::expected<ItemTable, std::string> ReadItemTable(
    const std::filesystem::path& root) {
  const std::filesystem::path path =
      root / Platform::Utf8Path(Content::kItemTablePath);
  std::error_code error;
  const bool exists = std::filesystem::exists(path, error);
  if (error) {
    return std::unexpected(
        std::format("{}: {}", Platform::PathText(path), error.message()));
  }
  if (!exists) return nullptr;
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  auto items = Content::ParseItems(std::string_view(
      reinterpret_cast<const char*>(bytes->data()), bytes->size()));
  if (!items) {
    return std::unexpected(
        std::format("{}: {}", Content::kItemTablePath, items.error()));
  }
  return std::make_shared<const Content::ItemCatalog>(*std::move(items));
}

}  // namespace VS::Extract
