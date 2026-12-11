#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <utility>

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
                           .label = "{level}2 Test Master",
                           .words = {words, words + 1}});
  catalog.ranks.push_back({.id = "riskbreaker-rank.test-agent",
                           .check_order = 20,
                           .minimum_titles = 0,
                           .minimum_score = 0,
                           .background = 15,
                           .label = "{level}1 Test Agent",
                           .words = {words + 2}});
  for (std::size_t role = 0; role < catalog.colors.size(); ++role) {
    catalog.colors.at(role) = {
        .red = static_cast<std::uint8_t>(role * 10), .green = 100, .blue = 200};
  }
  return catalog;
}

// The sample catalog with the original sixteen Riskbreaker ranks instead of
// its own: their ids, check order, minimums, screens and Score screen labels,
// each title word a region of its original name on page 1.
inline Content::EndingResultsCatalog OriginalRankResults() {
  struct OriginalRank {
    std::string_view name;
    std::uint8_t titles;
    std::uint32_t score;
    std::array<std::string_view, 3> words;
    std::string_view title;
  };
  static constexpr std::array<OriginalRank, 16> kRanks{{
      {"grand-master-breaker",
       16,
       100'000'000,
       {"grand", "master", "breaker"},
       "Grand Master Breaker"},
      {"grand-paladin", 12, 75'000'000, {"grand", "paladin"}, "Grand Paladin"},
      {"radiant-knight",
       8,
       60'000'000,
       {"radiant", "knight"},
       "Radiant Knight"},
      {"raging-berserker",
       0,
       40'000'000,
       {"raging", "berserker"},
       "Raging Berserker"},
      {"dragon-slayer", 0, 32'000'000, {"dragon", "slayer"}, "Dragon Slayer"},
      {"courageous-adventurer",
       0,
       24'000'000,
       {"courageous", "adventurer"},
       "Courageous Adventurer"},
      {"master-gladiator",
       0,
       16'000'000,
       {"master", "gladiator"},
       "Master Gladiator"},
      {"blade-master", 0, 12'000'000, {"blade", "master"}, "Blade Master"},
      {"mystic-wanderer",
       0,
       8'000'000,
       {"mystic", "wanderer"},
       "Mystic Wanderer"},
      {"paladin", 0, 5'000'000, {"paladin"}, "Paladin"},
      {"spectrebane", 0, 4'000'000, {"spectrebane"}, "Spectrebane"},
      {"destroyer", 0, 3'000'000, {"destroyer"}, "Destroyer"},
      {"berserker", 0, 2'000'000, {"berserker"}, "Berserker"},
      {"daredevil", 0, 1'000'000, {"daredevil"}, "Daredevil"},
      {"gladiator", 0, 500'000, {"gladiator"}, "Gladiator"},
      {"normal-agent", 0, 0, {"normal", "agent"}, "Normal Agent"},
  }};
  constexpr std::size_t kWordsPerRow = 8;
  constexpr std::uint8_t kWordWidth = 30;
  constexpr std::uint8_t kWordHeight = 16;
  constexpr std::size_t kFirstWordRow = 2;
  constexpr std::uint32_t kCheckOrderStep = 10;
  auto catalog = SampleEndingResults();
  catalog.ranks.clear();
  const std::size_t first_word = catalog.regions.size();
  const auto region_of = [&catalog, first_word](std::string_view word) {
    const auto id = std::format("results-region.{}", word);
    const auto found =
        std::ranges::find(catalog.regions, id, &Content::ResultsRegion::id);
    if (found != catalog.regions.end()) {
      return static_cast<std::size_t>(found - catalog.regions.begin());
    }
    const std::size_t slot = catalog.regions.size() - first_word;
    catalog.regions.push_back(
        {.id = id,
         .page = 1,
         .x = static_cast<std::uint8_t>((slot % kWordsPerRow) * kWordWidth),
         .y = static_cast<std::uint8_t>((slot / kWordsPerRow + kFirstWordRow) *
                                        kWordHeight),
         .width = kWordWidth,
         .height = kWordHeight});
    return catalog.regions.size() - 1;
  };
  for (std::size_t rank = 0; rank < kRanks.size(); ++rank) {
    const auto& original = kRanks.at(rank);
    Content::RiskbreakerRank row{
        .id = std::format("riskbreaker-rank.{}", original.name),
        .check_order = static_cast<std::uint32_t>(rank + 1) * kCheckOrderStep,
        .minimum_titles = original.titles,
        .minimum_score = original.score,
        .background = static_cast<std::uint8_t>(rank),
        .label = std::format("{{font:base}}{{glyph-cost:0}}{{level}}{} {}",
                             kRanks.size() - rank, original.title),
        .words = {}};
    for (const auto word : original.words) {
      if (!word.empty()) row.words.push_back(region_of(word));
    }
    catalog.ranks.push_back(std::move(row));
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
// and the sample field locations, which count locations 0 and 1, unless the
// test publishes others.
class EndingResultsRoot : public ScratchDataRoot {
 public:
  EndingResultsRoot() : ScratchDataRoot("test-ending-results") { Publish(); }

  Content::EndingResultsCatalog catalog = SampleEndingResults();
  FieldLocationTables locations =
      FieldLocationTablesFor(SampleFieldLocations());
  void Publish() const {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    AddEndingResultsCatalog(Root(), catalog, manifest);
    AddFieldLocationsCatalog(Root(), locations, manifest);
    const auto written = Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};
}  // namespace VS::test_support
