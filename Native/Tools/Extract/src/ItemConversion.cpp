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

#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Core/Sha256.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/TextContribution.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Content::ItemKind;
constexpr std::string_view kSchema = "vs.item-import";
constexpr std::string_view kUntitled = "untitled";
constexpr std::string_view kOriginalNote{
    "Rows without a definition: unused (untitled) rows and the "
    "material names. Display names stay in ITEMNAME.BIN; the "
    "table's display_name column is a label only.",
};
constexpr std::string_view kNativeNote{
    "Native names are shared text references. Original name markup and "
    "terminator extents accompany every original byte, including unused "
    "rows, material names and suffix/padding. Offline preservation only.",
};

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

Content::JsonDocument BaseProvenance(const ImportedItems& imported,
                                     std::string_view hash) {
  auto skipped = Content::JsonDocument::array();
  for (const auto& row : imported.skipped) {
    skipped.push_back(
        {{"legacy_id", row.legacy_id}, {"display_name", row.display_name}});
  }
  return {{"schema", kSchema},
          {"schema_version", 1},
          {"source", Content::kItemSource},
          {"source_sha256", hash},
          {"row_bytes", kItemNameBytes},
          {"definitions", imported.rows.size()},
          {"note", kOriginalNote},
          {"skipped_rows", std::move(skipped)}};
}

std::expected<std::vector<std::byte>, std::string> OriginalBytes(
    const Content::JsonDocument& json) {
  const Content::JsonMembers fields(json,
                                    std::string(Content::kItemImportPath));
  auto source =
      Content::JsonSourceOf(fields, Content::kItemImportPath, kSchema, 2);
  if (!source) return std::unexpected(source.error());
  auto stride = fields.Unsigned("row_bytes", kItemNameBytes);
  auto hex = fields.String("original_hex");
  if (source->source != Content::kItemSource || !stride ||
      *stride != kItemNameBytes || !hex) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": incompatible original source");
  }
  auto bytes = source_bytes::Unhex(*hex);
  if (!bytes || bytes->size() % kItemNameBytes != 0 ||
      bytes->size() / kItemNameBytes > Content::kLegacyItemEnd ||
      Core::Sha256Hex(*bytes) != source->source_sha256) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": malformed original bytes or hash mismatch");
  }
  return std::move(*bytes);
}

std::expected<std::string, std::string> ReadText(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

std::expected<std::string, std::string> MigrateTable(
    std::string text, const ImportedItems& imported, bool upgrade) {
  auto csv = Content::ParseCsv(text, Content::kItemTablePath);
  if (!csv) return std::unexpected(csv.error());
  if (csv->empty()) {
    return std::unexpected(std::string(Content::kItemTablePath) +
                           ": missing CSV header");
  }
  auto& header = csv->front().fields;
  const auto name = std::ranges::find(header, "name");
  const auto name_at = static_cast<std::size_t>(name - header.begin());
  bool changed = name == header.end() && upgrade;
  if (changed) {
    for (auto& record : *csv) record.fields.emplace_back();
    header.back() = "name";
  }
  std::vector<std::vector<std::string>> records;
  for (auto& record : *csv) records.push_back(std::move(record.fields));
  if (changed) text = Content::FormatCsv(records);
  auto rows = Content::ReadTable(Content::ItemTableSpec(), text,
                                 Content::kItemTablePath);
  if (!rows) return std::unexpected(rows.error());
  if (upgrade) {
    for (std::size_t index = 0; index < rows->size(); ++index) {
      auto& cell = records[index + 1].at(name_at);
      const auto& row = (*rows)[index];
      if (!cell.empty() || row.cells[1].empty()) continue;
      const auto legacy = static_cast<std::uint32_t>(row.values[1]);
      const auto original = std::ranges::find_if(
          imported.rows, [legacy](const Content::ItemRow& item) {
            return item.definition.legacy_id == legacy;
          });
      if (original != imported.rows.end()) {
        cell = original->definition.name;
        changed = true;
      }
    }
  }
  if (changed) text = Content::FormatCsv(records);
  if (auto checked = Content::ParseItems(text); !checked) {
    return std::unexpected(checked.error());
  }
  return text;
}

std::expected<std::string, std::string> PreserveProvenance(
    const std::filesystem::path& root, const ImportedItems& imported) {
  auto text = ReadText(root, Content::kItemImportPath);
  if (!text) return std::unexpected(text.error());
  auto json = Content::ParseJsonText(std::as_bytes(std::span(*text)),
                                     Content::kItemImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers fields(*json,
                                    std::string(Content::kItemImportPath));
  auto version = fields.Integer("schema_version", 1, 2);
  if (!version) return std::unexpected(version.error());
  auto source = Content::JsonSourceOf(fields, Content::kItemImportPath, kSchema,
                                      static_cast<std::uint32_t>(*version));
  if (!source) return std::unexpected(source.error());
  if (source->source != Content::kItemSource ||
      source->source_sha256 != imported.provenance.at("source_sha256")
                                   .get_ref<const std::string&>()) {
    return std::unexpected(std::string(Content::kItemImportPath) +
                           ": original source changed; refusing migration");
  }
  if (*version == 2) {
    auto checked = ParseItemProvenance(std::as_bytes(std::span(*text)));
    if (!checked) return std::unexpected(checked.error());
    return text;
  }
  auto stride = fields.Unsigned("row_bytes", kItemNameBytes);
  auto count = fields.Unsigned("definitions", Content::kLegacyItemEnd);
  if (!stride || *stride != kItemNameBytes || !count ||
      *count != imported.rows.size()) {
    return std::unexpected(
        std::string(Content::kItemImportPath) +
        ": inconsistent original extent/count; refusing migration");
  }
  for (const auto key : {"original_hex", "names"}) {
    if (const auto* old = fields.Find(key);
        old != nullptr && *old != imported.provenance.at(key)) {
      return std::unexpected(fields.Where(key) +
                             ": conflicts with original; refusing migration");
    }
    (*json)[key] = imported.provenance.at(key);
  }
  (*json)["schema_version"] = 2;
  if (const auto* note = fields.Find("note");
      note != nullptr && note->is_string() &&
      note->get_ref<const std::string&>() == kOriginalNote) {
    (*json)["note"] = kNativeNote;
  }
  return Content::FormatJsonText(*json) + "\n";
}

std::expected<void, std::string> AddChangedFile(
    std::vector<Content::ImageFile>& files, const std::filesystem::path& root,
    std::string_view path, std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  if (std::filesystem::exists(root / Platform::Utf8Path(path))) {
    auto old = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!old) return std::unexpected(old.error());
    if (std::ranges::equal(*old, bytes)) return {};
  }
  files.push_back({std::string(path), {bytes.begin(), bytes.end()}});
  return {};
}

struct PreparedItems {
  std::string table;
  std::vector<Content::ImageFile> files;
};

std::expected<PreparedItems, std::string> PrepareItems(
    const std::filesystem::path& root, const ImportedItems& imported,
    bool force, bool upgrade) {
  PreparedItems prepared{Content::FormatItems(imported.rows), {}};
  if (!force && std::filesystem::exists(root / Content::kItemTablePath)) {
    auto existing = ReadText(root, Content::kItemTablePath);
    if (!existing) return std::unexpected(existing.error());
    auto table = MigrateTable(std::move(*existing), imported, upgrade);
    if (!table) return std::unexpected(table.error());
    prepared.table = std::move(*table);
  }
  auto provenance = Content::FormatJsonText(imported.provenance) + "\n";
  if (!force && std::filesystem::exists(root / Content::kItemImportPath)) {
    auto preserved = PreserveProvenance(root, imported);
    if (!preserved) return std::unexpected(preserved.error());
    provenance = std::move(*preserved);
  }
  const std::array texts{
      std::pair{Content::kItemTablePath, prepared.table},
      std::pair{Content::kItemImportPath, std::move(provenance)}};
  for (const auto& [path, text] : texts) {
    if (auto added = AddChangedFile(prepared.files, root, path, text); !added) {
      return std::unexpected(added.error());
    }
  }
  if (force || upgrade ||
      !std::filesystem::exists(root / Content::kItemSchemaPath)) {
    auto added =
        AddChangedFile(prepared.files, root, Content::kItemSchemaPath,
                       Content::FormatTableSchema(Content::ItemTableSpec()));
    if (!added) return std::unexpected(added.error());
  }
  return prepared;
}

std::expected<void, std::string> ValidatePreparedNames(
    const std::filesystem::path& root, const PreparedItems& items,
    const PreparedTextContribution& text) {
  auto resources = Content::DataStore::LoadResources(root);
  if (!resources) return std::unexpected(resources.error());
  auto assets = Content::PreviewNativeTextAssets(
      **resources, std::as_bytes(std::span(text.catalog_json)));
  if (!assets) return std::unexpected(assets.error());
  auto rows = Content::ReadTable(Content::ItemTableSpec(), items.table,
                                 Content::kItemTablePath);
  if (!rows) return std::unexpected(rows.error());
  return Content::ValidateItemTextReferences(*rows, &assets->catalog);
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
    const auto text_id = std::format("text.item.{}.name", id);
    imported.rows.push_back({.definition = {.id = std::move(id),
                                            .legacy_id = legacy,
                                            .kind = *kind,
                                            .name = text_id},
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
  auto imported = ImportItemNames(names);
  if (!imported) return std::unexpected(imported.error());
  imported->provenance = BaseProvenance(*imported, Core::Sha256Hex(bytes));
  imported->provenance["schema_version"] = 2;
  imported->provenance["note"] = kNativeNote;
  imported->provenance["original_hex"] = source_bytes::Hex(bytes);
  auto originals = Content::JsonDocument::array();
  for (const auto& row : imported->rows) {
    if (!row.definition.legacy_id) {
      return std::unexpected("imported item is missing its original number");
    }
    const auto legacy = *row.definition.legacy_id;
    const auto context =
        std::format("{} item {}", Content::kItemSource, legacy);
    auto decoded = Content::DecodeGameText(
        bytes.subspan(legacy * kItemNameBytes, kItemNameBytes), context);
    if (!decoded) return std::unexpected(decoded.error());
    if (auto native = Content::ParseNativeText(decoded->markup, context);
        !native) {
      return std::unexpected(native.error());
    }
    imported->strings[row.definition.name] = decoded->markup;
    originals.push_back({{"legacy_id", legacy},
                         {"id", row.definition.id},
                         {"name", row.definition.name},
                         {"markup", decoded->markup},
                         {"consumed", decoded->consumed}});
  }
  imported->provenance["names"] = std::move(originals);
  return imported;
}

std::string FormatItemProvenance(const ImportedItems& imported,
                                 std::string_view source_sha256) {
  auto provenance = imported.provenance.empty()
                        ? BaseProvenance(imported, source_sha256)
                        : imported.provenance;
  provenance["source_sha256"] = source_sha256;
  return Content::FormatJsonText(provenance) + "\n";
}

std::expected<std::vector<std::byte>, std::string> ReconstructItemNames(
    const ImportedItems& imported) {
  auto bytes = OriginalBytes(imported.provenance);
  if (!bytes) return std::unexpected(bytes.error());
  auto original = DecodeItemNames(*bytes);
  if (!original) return std::unexpected(original.error());
  const Content::JsonMembers fields(imported.provenance,
                                    std::string(Content::kItemImportPath));
  auto names = fields.Get("names");
  auto count = fields.Unsigned("definitions", Content::kLegacyItemEnd);
  if (!names || **names != original->provenance.at("names") || !count ||
      *count != original->rows.size() ||
      Content::FormatItems(imported.rows) !=
          Content::FormatItems(original->rows) ||
      imported.strings != original->strings) {
    return std::unexpected(
        std::string(Content::kItemImportPath) +
        ": original definitions/text/extents do not match provenance");
  }
  return bytes;
}

std::expected<ImportedItems, std::string> ParseItemProvenance(
    std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, Content::kItemImportPath);
  if (!json) return std::unexpected(json.error());
  auto original = OriginalBytes(*json);
  if (!original) return std::unexpected(original.error());
  auto imported = DecodeItemNames(*original);
  if (!imported) return std::unexpected(imported.error());
  imported->provenance = std::move(*json);
  if (auto exact = ReconstructItemNames(*imported); !exact) {
    return std::unexpected(exact.error());
  }
  return imported;
}

std::expected<TableConversionReport, std::string> ConvertDiscItems(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto entry = std::ranges::find(start->entries, Content::kItemSource,
                                       &Content::DataStore::Entry::path);
  if (entry == start->entries.end()) return TableConversionReport{};
  if (entry->form != "raw") {
    return std::unexpected("item import requires raw MENU/ITEMNAME.BIN");
  }
  const auto source_size = entry->size;
  const auto version =
      start->previous.converters.find(Content::kItemConverterName);
  if (version != start->previous.converters.end() && version->second != 1 &&
      version->second != 2 &&
      version->second != Content::kItemConverterVersion) {
    return std::unexpected("unsupported item table version for migration");
  }
  const bool upgrade = version != start->previous.converters.end() &&
                       version->second < Content::kItemConverterVersion;
  auto source = ReadSource(root, Content::kItemSource);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() != source_size) {
    return std::unexpected(
        "MENU/ITEMNAME.BIN physical size differs from files.tsv");
  }
  auto imported = DecodeItemNames(source->bytes);
  if (!imported) return std::unexpected(imported.error());
  auto exact = ReconstructItemNames(*imported);
  if (!exact || *exact != source->bytes) {
    return std::unexpected(exact ? "item names: round trip mismatch"
                                 : exact.error());
  }
  Content::ConversionOutput output{
      .id = std::string(Content::kItemOutputId),
      .source = source->path,
      .source_sha256 = HashOf(*source),
      .converter = std::string(Content::kItemConverterName),
      .files = {std::string(Content::kItemTablePath),
                std::string(Content::kItemSchemaPath),
                std::string(Content::kItemImportPath)},
      .dependencies = {},
      .note =
          "Semantic item definitions with native text names and optional "
          "original aliases. Every ITEMNAME.BIN byte is preserved offline; "
          "shared native text has one physical owner.",
      .alias_of = {}};
  if (auto owned =
          CheckAuthoringOwnership(start->previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  auto items = PrepareItems(root, *imported, force, upgrade);
  if (!items) return std::unexpected(items.error());
  // Force applies only to items, never to the shared font/save contributor.
  if (auto save = ConvertSaveText(root, false); !save) {
    return std::unexpected(save.error());
  }
  start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto text = PrepareTextContribution(root, start->previous,
                                      {"items",
                                       "text.item.",
                                       {source->path, HashOf(*source)},
                                       imported->strings},
                                      force);
  if (!text) return std::unexpected(text.error());
  if (auto valid = ValidatePreparedNames(root, *items, *text); !valid) {
    return std::unexpected(valid.error());
  }
  auto batch = StartBatch(start->previous, Content::kItemConverterName,
                          Content::kItemConverterVersion, force);
  auto recorded =
      RecordAuthoringOutput(start->previous, root, batch, output, force);
  if (!recorded) return std::unexpected(recorded.error());
  for (auto& file : items->files) text->files.push_back(std::move(file));
  if (text->files.empty() && !*recorded) {
    return TableConversionReport{.unchanged = 1};
  }
  std::vector<OutputBytes> files;
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  const std::array batches{batch, text->batch};
  auto published =
      PublishPreparedBatches(root, start->previous, batches, files);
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
