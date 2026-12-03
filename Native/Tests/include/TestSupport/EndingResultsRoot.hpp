#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
// A small valid results catalog: every glyph on the labels page, a rank that
// needs four titles and 1000 points titled by two words over rank screen 0,
// the fallback rank titled by one word over rank screen 15, and every color.
inline Content::EndingResultsCatalog SampleEndingResults() {
  constexpr std::uint8_t kGlyphPitch = 12;
  Content::EndingResultsCatalog catalog;
  for (std::size_t glyph = 0; glyph < Content::kResultsGlyphCount; ++glyph) {
    catalog.regions.push_back(
        {.id = Content::ResultsGlyphIdentity(
             static_cast<Content::ResultsGlyph>(glyph)),
         .page = 0,
         .x = static_cast<std::uint8_t>(glyph * kGlyphPitch),
         .y = 0,
         .width = 10,
         .height = 16});
    catalog.glyphs.at(glyph) = glyph;
  }
  const std::size_t words = catalog.regions.size();
  catalog.regions.push_back({.id = "results-region.test-grand",
                             .page = 1,
                             .x = 0,
                             .y = 0,
                             .width = 40,
                             .height = 16});
  catalog.regions.push_back({.id = "results-region.test-master",
                             .page = 1,
                             .x = 40,
                             .y = 0,
                             .width = 48,
                             .height = 16});
  catalog.regions.push_back({.id = "results-region.test-agent",
                             .page = 2,
                             .x = 0,
                             .y = 16,
                             .width = 36,
                             .height = 16});
  catalog.ranks.push_back({.id = "riskbreaker-rank.test-master",
                           .check_order = 10,
                           .minimum_titles = 4,
                           .minimum_score = 1000,
                           .background = 0,
                           .words = {words, words + 1}});
  catalog.ranks.push_back({.id = "riskbreaker-rank.test-agent",
                           .check_order = 20,
                           .minimum_titles = 0,
                           .minimum_score = 0,
                           .background = 15,
                           .words = {words + 2}});
  for (std::size_t role = 0; role < catalog.colors.size(); ++role) {
    catalog.colors.at(role) = {
        .red = static_cast<std::uint8_t>(role * 10), .green = 100, .blue = 200};
  }
  return catalog;
}

// Publishes the results tables under `root` and registers their conversion.
inline void AddEndingResultsCatalog(
    const std::filesystem::path& root,
    const Content::EndingResultsCatalog& catalog,
    Content::ConversionManifest& manifest) {
  WriteTestFile(root, Content::kResultsRegionsPath,
                Content::FormatResultsRegions(catalog));
  WriteTestFile(root, Content::kRiskbreakerRanksPath,
                Content::FormatRiskbreakerRanks(catalog));
  WriteTestFile(root, Content::kRiskbreakerRankWordsPath,
                Content::FormatRiskbreakerRankWords(catalog));
  WriteTestFile(root, Content::kResultsColorsPath,
                Content::FormatResultsColors(catalog));
  WriteTestFile(root, "catalogs/ending/results-regions.schema.json",
                Content::FormatTableSchema(Content::ResultsRegionsSpec()));
  WriteTestFile(root, "catalogs/ending/riskbreaker-ranks.schema.json",
                Content::FormatTableSchema(Content::RiskbreakerRanksSpec()));
  WriteTestFile(
      root, "catalogs/ending/riskbreaker-rank-words.schema.json",
      Content::FormatTableSchema(Content::RiskbreakerRankWordsSpec()));
  WriteTestFile(root, "catalogs/ending/results-colors.schema.json",
                Content::FormatTableSchema(Content::ResultsColorsSpec()));
  manifest.converters.emplace(Content::kEndingResultsConverter.name,
                              Content::kEndingResultsConverter.version);
  manifest.outputs.push_back(
      {.id = std::string(Content::kEndingResultsOutputId),
       .source = std::string(Content::kEndingResultsSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(Content::kEndingResultsConverter.name),
       .files = {std::string(Content::kResultsRegionsPath),
                 std::string(Content::kRiskbreakerRanksPath),
                 std::string(Content::kRiskbreakerRankWordsPath),
                 std::string(Content::kResultsColorsPath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

// The active store for tests that commit a clear: the sample results catalog
// and the sample field locations, which count locations 0 and 1.
class EndingResultsRoot : public ScratchDataRoot {
 public:
  EndingResultsRoot() : ScratchDataRoot("test-ending-results") { Publish(); }

  Content::EndingResultsCatalog catalog = SampleEndingResults();
  void Publish() const {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    AddEndingResultsCatalog(Root(), catalog, manifest);
    const auto locations = SampleFieldLocations();
    AddFieldLocationsCatalog(Root(), FieldLocationTablesFor(locations),
                             manifest);
    const auto written = Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};
}  // namespace VS::test_support
