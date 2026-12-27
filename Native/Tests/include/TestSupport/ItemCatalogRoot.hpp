#pragma once

#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ItemCatalog.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
// A definition for every legacy number the item kinds own, named
// "{kind}.item-{number}", so tests can build records from any number.
inline std::vector<Content::ItemRow> AllItemRows() {
  std::vector<Content::ItemRow> rows;
  for (const auto& range : Content::kItemKindRanges) {
    for (auto legacy = range.first; legacy <= range.last; ++legacy) {
      rows.push_back(
          {.definition = {.id = std::format("{}.item-{}", range.name, legacy),
                          .legacy_id = legacy,
                          .kind = range.kind},
           .display_name = std::format("Item {}", legacy)});
    }
  }
  return rows;
}

inline std::shared_ptr<const Content::ItemCatalog> AllItemCatalog(
    bool named = false) {
  std::vector<Content::ItemDefinition> definitions;
  for (auto& row : AllItemRows()) {
    if (named) {
      row.definition.name = "text." + row.definition.id;
      row.definition.help = row.definition.name + ".help";
    }
    definitions.push_back(std::move(row.definition));
  }
  auto catalog = Content::ItemCatalog::Create(std::move(definitions));
  if (!catalog) FAIL(catalog.error());
  return std::make_shared<const Content::ItemCatalog>(std::move(*catalog));
}

// Publishes the item table under `root` and registers its conversion.
inline void AddItemCatalog(const std::filesystem::path& root,
                           std::span<const Content::ItemRow> rows,
                           Content::ConversionManifest& manifest) {
  WriteTestFile(root, Content::kItemTablePath, Content::FormatItems(rows));
  WriteTestFile(root, Content::kItemSchemaPath,
                Content::FormatTableSchema(Content::ItemTableSpec()));
  manifest.converters.emplace(Content::kItemConverterName,
                              Content::kItemConverterVersion);
  manifest.outputs.push_back(
      {.id = std::string(Content::kItemOutputId),
       .source = std::string(Content::kItemSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(Content::kItemConverterName),
       .files = {std::string(Content::kItemTablePath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

// The active store for tests that need only the item catalog of AllItemRows.
class ItemCatalogDataRoot : public ScratchDataRoot {
 public:
  ItemCatalogDataRoot() : ScratchDataRoot("test-item-catalog") {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    AddItemCatalog(Root(), AllItemRows(), manifest);
    const auto written = Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};
}  // namespace VS::test_support
