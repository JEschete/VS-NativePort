#include "Extract/EndingResultsConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"
#include "Content/ScoreText.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kSchema = "vs.ending-results-import";
// Version 2 adds MENU9.PRG's rank text.
constexpr std::uint32_t kSchemaVersion = 2;
constexpr std::string_view kRegionsSchema{
    "catalogs/ending/results-regions.schema.json",
};
constexpr std::string_view kRanksSchema{
    "catalogs/ending/riskbreaker-ranks.schema.json",
};
constexpr std::string_view kWordsSchema{
    "catalogs/ending/riskbreaker-rank-words.schema.json",
};
constexpr std::string_view kColorsSchema{
    "catalogs/ending/results-colors.schema.json",
};
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr std::size_t kRegionBytes = 8;
constexpr std::size_t kTintBytes = 4;
// Region record layout: u, v, width and height bytes, then the texture page
// and CLUT halfwords.
constexpr std::size_t kRegionHeightOffset = 3;
constexpr std::size_t kRegionPageOffset = 4;
constexpr std::size_t kRegionClutOffset = 6;
// Tint record layout: red, green and blue, then the command byte.
constexpr std::size_t kTintPadOffset = 3;
// The source extent: rooms, regions, rank labels, tints, title thresholds
// and score thresholds, with nothing between them.
constexpr std::size_t kRegionsOffset = kEndingResultsRoomWords * kWordBytes;
constexpr std::size_t kLabelsOffset{
    kRegionsOffset + (kEndingResultsRegionCount * kRegionBytes),
};
constexpr std::size_t kTintsOffset{
    kLabelsOffset + (kEndingResultsRankCount * kEndingResultsLabelBytes),
};
constexpr std::size_t kTitlesOffset{
    kTintsOffset + (Content::kResultsColorCount * kTintBytes),
};
constexpr std::size_t kScoresOffset{
    kTitlesOffset + (kEndingResultsRankCount * kHalfBytes),
};
static_assert(kScoresOffset + (kEndingResultsScoreWords * kWordBytes) ==
              kEndingResultsSourceBytes);
// MENU9.PRG's rank text starts with its offset table; offsets count halfwords.
constexpr std::size_t kRankTextTableBytes{
    kEndingResultsRankCount * kHalfBytes,
};
// Every original region is cut from one of the atlas pages ClearResultsCore
// uploads at texture pages 0x1D-0x1F, drawn with its palette at (0x300, 0x1FF).
constexpr std::uint16_t kFirstAtlasPage = 0x1D;
constexpr std::uint16_t kAtlasClut = 0x7FF0;
// Ranks import ten apart, leaving room to insert ranks between them.
constexpr std::uint32_t kCheckOrderStep = 10;

static_assert(Content::kScoreRankIds.size() == kEndingResultsRankCount);

using source_bytes::Append;
using source_bytes::Read;

std::expected<void, std::string> Write(const std::filesystem::path& staging,
                                       const std::filesystem::path& root,
                                       const ImportedEndingResults& imported,
                                       const EndingResultsHashes& hashes,
                                       bool preserve) {
  const auto& catalog = imported.definitions;
  const auto regions = Content::FormatResultsRegions(catalog);
  const auto ranks = Content::FormatRiskbreakerRanks(catalog);
  const auto words = Content::FormatRiskbreakerRankWords(catalog);
  const auto colors = Content::FormatResultsColors(catalog);
  const auto regions_schema =
      Content::FormatTableSchema(Content::ResultsRegionsSpec());
  const auto ranks_schema =
      Content::FormatTableSchema(Content::RiskbreakerRanksSpec());
  const auto words_schema =
      Content::FormatTableSchema(Content::RiskbreakerRankWordsSpec());
  const auto colors_schema =
      Content::FormatTableSchema(Content::ResultsColorsSpec());
  const auto provenance =
      FormatEndingResultsProvenance(imported.original, hashes);
  const auto bytes = [](const std::string& text) {
    return std::as_bytes(std::span(text));
  };
  const std::array files{
      OutputBytes{Content::kResultsRegionsPath, bytes(regions)},
      OutputBytes{Content::kRiskbreakerRanksPath, bytes(ranks)},
      OutputBytes{Content::kRiskbreakerRankWordsPath, bytes(words)},
      OutputBytes{Content::kResultsColorsPath, bytes(colors)},
      OutputBytes{kRegionsSchema, bytes(regions_schema)},
      OutputBytes{kRanksSchema, bytes(ranks_schema)},
      OutputBytes{kWordsSchema, bytes(words_schema)},
      OutputBytes{kColorsSchema, bytes(colors_schema)},
      OutputBytes{kEndingResultsImportPath, bytes(provenance)}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve || !std::filesystem::exists(root / file.name)) {
      pending.push_back(file);
    }
  }
  return WriteOutputFiles(staging, pending);
}

std::expected<Content::ResultsRegion, std::string> RegionOf(
    const EndingResultsSource& source, std::size_t index) {
  const auto& region = source.regions[index];
  if (region.clut != kAtlasClut || region.texture_page < kFirstAtlasPage ||
      region.texture_page >=
          kFirstAtlasPage + Content::kResultsAtlasPageCount) {
    return std::unexpected(std::format(
        "ending results region {}: texture page {:#x} and CLUT {:#x} are not "
        "an atlas page and the atlas palette",
        index, region.texture_page, region.clut));
  }
  return Content::ResultsRegion{
      .id = EndingResultsRegionIdentity(index),
      .page = static_cast<std::uint8_t>(region.texture_page - kFirstAtlasPage),
      .x = region.u,
      .y = region.v,
      .width = region.width,
      .height = region.height};
}

std::expected<Content::RiskbreakerRank, std::string> RankOf(
    const EndingResultsSource& source, std::size_t rank) {
  const auto titles = static_cast<std::int16_t>(source.title_thresholds[rank]);
  if (titles < 0 || titles > Content::kRankedTitleCount) {
    return std::unexpected(
        std::format("ending results rank {}: title threshold {} is outside "
                    "0..{}",
                    rank, titles, Content::kRankedTitleCount));
  }
  const auto& label = source.rank_labels[rank];
  const std::size_t count = label[0];
  if (count == 0 || count >= label.size()) {
    return std::unexpected(std::format(
        "ending results rank {}: its label names {} regions; a label names 1 "
        "to {}",
        rank, count, label.size() - 1));
  }
  Content::RiskbreakerRank imported{
      .id = EndingResultsRankIdentity(rank),
      .check_order = static_cast<std::uint32_t>((rank + 1) * kCheckOrderStep),
      .minimum_titles = static_cast<std::uint8_t>(titles),
      .minimum_score = source.score_thresholds[rank],
      .background = static_cast<std::uint8_t>(rank),
      .label =
          source.rank_text[rank].markup.starts_with(Content::kRankTextPrefix)
              ? std::string(Content::kScoreRankIds.at(rank))
              : source.rank_text[rank].markup,
      .words = {}};
  for (std::size_t word = 1; word <= count; ++word) {
    if (label[word] >= kEndingResultsRegionCount) {
      return std::unexpected(
          std::format("ending results rank {}: its label names region {}; "
                      "there are {}",
                      rank, label[word], kEndingResultsRegionCount));
    }
    imported.words.push_back(label[word]);
  }
  return imported;
}

std::expected<std::uint64_t, std::string> WholeNumber(
    const Content::JsonDocument& value, std::uint64_t maximum) {
  const auto number = Content::JsonWholeNumber(value);
  if (!number || *number < 0 || static_cast<std::uint64_t>(*number) > maximum) {
    return std::unexpected("not a whole number in range");
  }
  return static_cast<std::uint64_t>(*number);
}

template <typename Value, std::size_t Count>
bool ReadNumbers(const Content::JsonMembers& members, std::string_view key,
                 std::uint64_t maximum, std::array<Value, Count>& values) {
  auto array = members.Get(key);
  if (!array || !(*array)->is_array() || (*array)->size() != Count) {
    return false;
  }
  for (std::size_t index = 0; index < Count; ++index) {
    auto number = WholeNumber((**array)[index], maximum);
    if (!number) return false;
    values[index] = static_cast<Value>(*number);
  }
  return true;
}

bool ReadRegions(const Content::JsonDocument& rows,
                 EndingResultsSource& source) {
  if (!rows.is_array() || rows.size() != kEndingResultsRegionCount) {
    return false;
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const Content::JsonMembers row(
        rows[index], std::format("ending results region {}", index));
    auto ordinal = row.Unsigned("legacy_region", rows.size() - 1);
    auto id = row.String("id");
    auto u = row.Unsigned("u", UINT8_MAX);
    auto v = row.Unsigned("v", UINT8_MAX);
    auto width = row.Unsigned("width", UINT8_MAX);
    auto height = row.Unsigned("height", UINT8_MAX);
    auto page = row.Unsigned("texture_page", UINT16_MAX);
    auto clut = row.Unsigned("clut", UINT16_MAX);
    if (!row.Only({"legacy_region", "id", "u", "v", "width", "height",
                   "texture_page", "clut"}) ||
        !ordinal || *ordinal != index || !id ||
        *id != EndingResultsRegionIdentity(index) || !u || !v || !width ||
        !height || !page || !clut) {
      return false;
    }
    source.regions[index] = {
        static_cast<std::uint8_t>(*u),     static_cast<std::uint8_t>(*v),
        static_cast<std::uint8_t>(*width), static_cast<std::uint8_t>(*height),
        static_cast<std::uint16_t>(*page), static_cast<std::uint16_t>(*clut)};
  }
  return true;
}

bool ReadLabels(const Content::JsonDocument& rows,
                EndingResultsSource& source) {
  if (!rows.is_array() || rows.size() != kEndingResultsRankCount) return false;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const Content::JsonMembers row(
        rows[index], std::format("ending results rank label {}", index));
    auto ordinal = row.Unsigned("legacy_rank", rows.size() - 1);
    auto id = row.String("id");
    if (!row.Only({"legacy_rank", "id", "bytes"}) || !ordinal ||
        *ordinal != index || !id || *id != EndingResultsRankIdentity(index) ||
        !ReadNumbers(row, "bytes", UINT8_MAX, source.rank_labels[index])) {
      return false;
    }
  }
  return true;
}

bool ReadTints(const Content::JsonDocument& rows, EndingResultsSource& source) {
  if (!rows.is_array() || rows.size() != Content::kResultsColorCount) {
    return false;
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const Content::JsonMembers row(
        rows[index], std::format("ending results tint {}", index));
    auto id = row.String("id");
    auto red = row.Unsigned("red", UINT8_MAX);
    auto green = row.Unsigned("green", UINT8_MAX);
    auto blue = row.Unsigned("blue", UINT8_MAX);
    auto pad = row.Unsigned("pad", UINT8_MAX);
    if (!row.Only({"id", "red", "green", "blue", "pad"}) || !id ||
        *id != Content::ResultsColorIdentity(
                   static_cast<Content::ResultsColorRole>(index)) ||
        !red || !green || !blue || !pad) {
      return false;
    }
    source.tints[index] = {
        static_cast<std::uint8_t>(*red), static_cast<std::uint8_t>(*green),
        static_cast<std::uint8_t>(*blue), static_cast<std::uint8_t>(*pad)};
  }
  return true;
}

bool ReadRankText(const Content::JsonDocument& rows,
                  EndingResultsSource& source) {
  if (!rows.is_array() || rows.size() != kEndingResultsRankCount) return false;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const Content::JsonMembers row(
        rows[index], std::format("ending results rank text {}", index));
    auto ordinal = row.Unsigned("legacy_rank", rows.size() - 1);
    auto id = row.String("id");
    auto markup = row.String("markup");
    auto padding = row.Get("padding");
    if (!row.Only({"legacy_rank", "id", "markup", "padding"}) || !ordinal ||
        *ordinal != index || !id || *id != EndingResultsRankIdentity(index) ||
        !markup || !padding || !(*padding)->is_array() ||
        (*padding)->size() >= kEndingResultsRankTextBytes) {
      return false;
    }
    auto& text = source.rank_text[index];
    text.markup = std::move(*markup);
    text.padding.clear();
    for (const auto& value : **padding) {
      auto byte = WholeNumber(value, UINT8_MAX);
      if (!byte) return false;
      text.padding.push_back(static_cast<std::uint8_t>(*byte));
    }
  }
  return true;
}

// The labels follow the offset table one after another in rank order, each
// ending where the next begins (the last at the end of the extent).
std::expected<void, std::string> DecodeRankText(
    std::span<const std::byte> bytes, EndingResultsSource& source) {
  if (bytes.size() != kEndingResultsRankTextBytes) {
    return std::unexpected(
        std::format("ending results rank text: expected {} bytes",
                    kEndingResultsRankTextBytes));
  }
  const auto offset = [&](std::size_t rank) -> std::size_t {
    return rank == kEndingResultsRankCount
               ? bytes.size()
               : Read(bytes, rank * kHalfBytes, kHalfBytes) * kHalfBytes;
  };
  for (std::size_t rank = 0; rank < kEndingResultsRankCount; ++rank) {
    const auto at = offset(rank);
    const auto end = offset(rank + 1);
    if ((rank == 0 && at != kRankTextTableBytes) || end <= at ||
        end > bytes.size()) {
      return std::unexpected(std::format(
          "ending results rank text {}: the label at byte {} does not follow "
          "the previous one and end where the next begins",
          rank, at));
    }
    const auto id = EndingResultsRankIdentity(rank);
    auto decoded = Content::DecodeGameText(bytes.subspan(at, end - at), id);
    if (!decoded) {
      return std::unexpected("ending results rank text: " + decoded.error());
    }
    if (!decoded->ignored_font_bits.empty()) {
      return std::unexpected(
          std::format("ending results rank text {}: a move-down carries bits "
                      "the label cannot hold",
                      rank));
    }
    auto& text = source.rank_text[rank];
    text.markup = std::move(decoded->markup);
    text.padding.clear();
    for (auto pad = at + decoded->consumed; pad < end; ++pad) {
      text.padding.push_back(std::to_integer<std::uint8_t>(bytes[pad]));
    }
  }
  return {};
}
std::expected<bool, std::string> UpgradeRankLabels(
    const std::filesystem::path& root, std::span<const std::byte> rank_text) {
  const auto bytes = ReadFileBytes(root / Content::kRiskbreakerRanksPath);
  if (!bytes) return std::unexpected(bytes.error());
  const std::string csv(reinterpret_cast<const char*>(bytes->data()),
                        bytes->size());
  if (!csv.contains(Content::kRankTextPrefix)) return false;
  EndingResultsSource original;
  if (auto decoded = DecodeRankText(rank_text, original); !decoded) {
    return std::unexpected(decoded.error());
  }
  auto rows = Content::ParseCsv(csv, Content::kRiskbreakerRanksPath);
  if (!rows) return std::unexpected(rows.error());
  if (rows->empty()) return std::unexpected("empty rank table");
  const auto& header = rows->front().fields;
  const auto label = std::ranges::find(header, "label");
  if (header.empty() || header.front() != "id" || label == header.end()) {
    return std::unexpected("missing rank identity or label column");
  }
  const auto column = static_cast<std::size_t>(label - header.begin());
  bool changed = false;
  std::vector<std::vector<std::string>> fields;
  for (auto& row : *rows) {
    if (row.fields.size() <= column) {
      return std::unexpected("short rank record");
    }
    auto& value = row.fields.at(column);
    if (value.starts_with(Content::kRankTextPrefix)) {
      for (std::size_t rank = 0; rank < kEndingResultsRankCount; ++rank) {
        // Only replace the original label on its original identity. Custom
        // ranks and edited labels remain explicit overrides, even on reorder.
        if (row.fields.front() == EndingResultsRankIdentity(rank) &&
            value == original.rank_text.at(rank).markup) {
          value = Content::kScoreRankIds.at(rank);
          changed = true;
          break;
        }
      }
    }
    fields.push_back(std::move(row.fields));
  }
  if (!changed) return false;
  const auto upgraded = Content::FormatCsv(fields);
  const auto schema =
      Content::FormatTableSchema(Content::RiskbreakerRanksSpec());
  const std::array files{
      OutputBytes{Content::kRiskbreakerRanksPath,
                  std::as_bytes(std::span(upgraded))},
      OutputBytes{kRanksSchema, std::as_bytes(std::span(schema))}};
  if (auto written = WriteOutputFiles(root, files); !written) {
    return std::unexpected(written.error());
  }
  return true;
}
}  // namespace

std::string EndingResultsRegionIdentity(std::size_t region) {
  return Content::OriginalResultsRegionIdentity(region);
}
std::string EndingResultsRankIdentity(std::size_t rank) {
  constexpr std::string_view kText = "text.";
  return std::string(Content::kScoreRankIds.at(rank).substr(kText.size()));
}

std::expected<EndingResultsSource, std::string> DecodeEndingResultsSource(
    std::span<const std::byte> bytes, std::span<const std::byte> rank_text) {
  if (bytes.size() != kEndingResultsSourceBytes) {
    return std::unexpected(std::format(
        "ending results source: expected {} bytes", kEndingResultsSourceBytes));
  }
  EndingResultsSource source;
  for (std::size_t word = 0; word < source.countable_room_words.size();
       ++word) {
    source.countable_room_words[word] =
        Read(bytes, word * kWordBytes, kWordBytes);
  }
  for (std::size_t index = 0; index < source.regions.size(); ++index) {
    const auto at = kRegionsOffset + (index * kRegionBytes);
    const auto byte = [&](std::size_t offset) {
      return static_cast<std::uint8_t>(Read(bytes, at + offset, 1));
    };
    source.regions[index] = {byte(0),
                             byte(1),
                             byte(2),
                             byte(kRegionHeightOffset),
                             static_cast<std::uint16_t>(Read(
                                 bytes, at + kRegionPageOffset, kHalfBytes)),
                             static_cast<std::uint16_t>(Read(
                                 bytes, at + kRegionClutOffset, kHalfBytes))};
  }
  for (std::size_t rank = 0; rank < source.rank_labels.size(); ++rank) {
    for (std::size_t index = 0; index < kEndingResultsLabelBytes; ++index) {
      source.rank_labels[rank][index] = static_cast<std::uint8_t>(Read(
          bytes, kLabelsOffset + (rank * kEndingResultsLabelBytes) + index, 1));
    }
  }
  for (std::size_t index = 0; index < source.tints.size(); ++index) {
    const auto at = kTintsOffset + (index * kTintBytes);
    const auto byte = [&](std::size_t offset) {
      return static_cast<std::uint8_t>(Read(bytes, at + offset, 1));
    };
    source.tints[index] = {byte(0), byte(1), byte(2), byte(kTintPadOffset)};
  }
  for (std::size_t rank = 0; rank < source.title_thresholds.size(); ++rank) {
    source.title_thresholds[rank] = static_cast<std::uint16_t>(
        Read(bytes, kTitlesOffset + (rank * kHalfBytes), kHalfBytes));
  }
  for (std::size_t index = 0; index < source.score_thresholds.size(); ++index) {
    source.score_thresholds[index] =
        Read(bytes, kScoresOffset + (index * kWordBytes), kWordBytes);
  }
  if (auto text = DecodeRankText(rank_text, source); !text) {
    return std::unexpected(text.error());
  }
  return source;
}

std::vector<std::byte> ReconstructEndingResultsSource(
    const EndingResultsSource& source) {
  std::vector<std::byte> bytes;
  for (const auto word : source.countable_room_words) {
    Append(bytes, word, kWordBytes);
  }
  for (const auto& region : source.regions) {
    for (const auto byte : {region.u, region.v, region.width, region.height}) {
      Append(bytes, byte, 1);
    }
    Append(bytes, region.texture_page, kHalfBytes);
    Append(bytes, region.clut, kHalfBytes);
  }
  for (const auto& label : source.rank_labels) {
    for (const auto byte : label) Append(bytes, byte, 1);
  }
  for (const auto& tint : source.tints) {
    for (const auto byte : {tint.red, tint.green, tint.blue, tint.pad}) {
      Append(bytes, byte, 1);
    }
  }
  for (const auto titles : source.title_thresholds) {
    Append(bytes, titles, kHalfBytes);
  }
  for (const auto score : source.score_thresholds) {
    Append(bytes, score, kWordBytes);
  }
  return bytes;
}

std::expected<std::vector<std::byte>, std::string>
ReconstructEndingResultsRankText(const EndingResultsSource& source) {
  std::vector<std::byte> bytes;
  std::vector<std::byte> labels;
  for (std::size_t rank = 0; rank < source.rank_text.size(); ++rank) {
    const auto at = kRankTextTableBytes + labels.size();
    if (at % kHalfBytes != 0 || at / kHalfBytes > UINT16_MAX) {
      return std::unexpected(std::format(
          "ending results rank text {}: the label at byte {} does not start "
          "on a halfword the offset table can name",
          rank, at));
    }
    Append(bytes, static_cast<std::uint32_t>(at / kHalfBytes), kHalfBytes);
    const auto& text = source.rank_text[rank];
    auto encoded =
        Content::EncodeGameText(text.markup, EndingResultsRankIdentity(rank));
    if (!encoded) {
      return std::unexpected("ending results rank text: " + encoded.error());
    }
    labels.insert(labels.end(), encoded->begin(), encoded->end());
    for (const auto pad : text.padding) Append(labels, pad, 1);
  }
  bytes.insert(bytes.end(), labels.begin(), labels.end());
  if (bytes.size() != kEndingResultsRankTextBytes) {
    return std::unexpected(
        std::format("ending results rank text: the labels fill {} bytes; the "
                    "extent holds {}",
                    bytes.size(), kEndingResultsRankTextBytes));
  }
  return bytes;
}

std::expected<ImportedEndingResults, std::string> DecodeEndingResults(
    std::span<const std::byte> results, std::span<const std::byte> rank_text) {
  auto source = DecodeEndingResultsSource(results, rank_text);
  if (!source) return std::unexpected(source.error());
  ImportedEndingResults imported{.original = *source, .definitions = {}};
  auto& catalog = imported.definitions;
  for (std::size_t index = 0; index < source->regions.size(); ++index) {
    auto region = RegionOf(*source, index);
    if (!region) return std::unexpected(region.error());
    catalog.regions.push_back(std::move(*region));
  }
  for (std::size_t rank = 0; rank < kEndingResultsRankCount; ++rank) {
    auto imported_rank = RankOf(*source, rank);
    if (!imported_rank) return std::unexpected(imported_rank.error());
    catalog.ranks.push_back(std::move(*imported_rank));
  }
  for (std::size_t index = 0; index < source->tints.size(); ++index) {
    const auto& tint = source->tints[index];
    catalog.colors[index] = {tint.red, tint.green, tint.blue};
  }
  // The tables' own reader decides the glyph roles and refuses what they
  // cannot hold; the import is that reading of the formatted tables.
  const auto regions = Content::FormatResultsRegions(catalog);
  const auto ranks = Content::FormatRiskbreakerRanks(catalog);
  const auto words = Content::FormatRiskbreakerRankWords(catalog);
  const auto colors = Content::FormatResultsColors(catalog);
  auto checked = Content::ParseEndingResultsCatalog(
      {.regions = regions, .ranks = ranks, .words = words, .colors = colors});
  if (!checked) return std::unexpected(checked.error());
  catalog = std::move(*checked);
  return imported;
}

std::string FormatEndingResultsProvenance(const EndingResultsSource& source,
                                          const EndingResultsHashes& hashes) {
  auto regions = Content::JsonDocument::array();
  for (std::size_t index = 0; index < source.regions.size(); ++index) {
    const auto& region = source.regions[index];
    regions.push_back({{"legacy_region", index},
                       {"id", EndingResultsRegionIdentity(index)},
                       {"u", region.u},
                       {"v", region.v},
                       {"width", region.width},
                       {"height", region.height},
                       {"texture_page", region.texture_page},
                       {"clut", region.clut}});
  }
  auto labels = Content::JsonDocument::array();
  for (std::size_t rank = 0; rank < source.rank_labels.size(); ++rank) {
    labels.push_back({{"legacy_rank", rank},
                      {"id", EndingResultsRankIdentity(rank)},
                      {"bytes", source.rank_labels[rank]}});
  }
  auto tints = Content::JsonDocument::array();
  for (std::size_t index = 0; index < source.tints.size(); ++index) {
    const auto& tint = source.tints[index];
    tints.push_back({{"id", Content::ResultsColorIdentity(
                                static_cast<Content::ResultsColorRole>(index))},
                     {"red", tint.red},
                     {"green", tint.green},
                     {"blue", tint.blue},
                     {"pad", tint.pad}});
  }
  auto rank_text = Content::JsonDocument::array();
  for (std::size_t rank = 0; rank < source.rank_text.size(); ++rank) {
    const auto& text = source.rank_text[rank];
    rank_text.push_back({{"legacy_rank", rank},
                         {"id", EndingResultsRankIdentity(rank)},
                         {"markup", text.markup},
                         {"padding", text.padding}});
  }
  return Content::FormatJsonText(
             {{"schema", kSchema},
              {"schema_version", kSchemaVersion},
              {"source", Content::kEndingResultsSource},
              {"source_sha256", hashes.results},
              {"byte_offset", kEndingResultsSourceOffset},
              {"countable_room_words", source.countable_room_words},
              {"regions", regions},
              {"rank_labels", labels},
              {"tints", tints},
              {"title_threshold_halfwords", source.title_thresholds},
              {"score_threshold_words", source.score_thresholds},
              {"rank_text_source", kEndingResultsRankTextSource},
              {"rank_text_sha256", hashes.rank_text},
              {"rank_text_byte_offset", kEndingResultsRankTextOffset},
              {"rank_text", rank_text}}) +
         "\n";
}

std::expected<EndingResultsSource, std::string> ParseEndingResultsProvenance(
    std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, kEndingResultsImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers members(*json,
                                     std::string(kEndingResultsImportPath));
  auto only = members.Only(
      {"schema", "schema_version", "source", "source_sha256", "byte_offset",
       "countable_room_words", "regions", "rank_labels", "tints",
       "title_threshold_halfwords", "score_threshold_words", "rank_text_source",
       "rank_text_sha256", "rank_text_byte_offset", "rank_text"});
  if (!only) return std::unexpected(only.error());
  auto source = Content::JsonSourceOf(members, kEndingResultsImportPath,
                                      kSchema, kSchemaVersion);
  auto offset = members.Unsigned("byte_offset", kEndingResultsSourceOffset);
  auto text_source = members.String("rank_text_source");
  auto text_hash = members.String("rank_text_sha256");
  auto text_offset =
      members.Unsigned("rank_text_byte_offset", kEndingResultsRankTextOffset);
  if (!source || source->source != Content::kEndingResultsSource || !offset ||
      *offset != kEndingResultsSourceOffset || !text_source ||
      *text_source != kEndingResultsRankTextSource || !text_hash ||
      !text_offset || *text_offset != kEndingResultsRankTextOffset) {
    return std::unexpected(
        "ending results provenance: incompatible source extent");
  }
  EndingResultsSource original;
  auto regions = members.Get("regions");
  auto labels = members.Get("rank_labels");
  auto tints = members.Get("tints");
  auto rank_text = members.Get("rank_text");
  if (!ReadNumbers(members, "countable_room_words", UINT32_MAX,
                   original.countable_room_words) ||
      !regions || !ReadRegions(**regions, original) || !labels ||
      !ReadLabels(**labels, original) || !tints ||
      !ReadTints(**tints, original) ||
      !ReadNumbers(members, "title_threshold_halfwords", UINT16_MAX,
                   original.title_thresholds) ||
      !ReadNumbers(members, "score_threshold_words", UINT32_MAX,
                   original.score_thresholds) ||
      !rank_text || !ReadRankText(**rank_text, original)) {
    return std::unexpected("ending results provenance: invalid source record");
  }
  return original;
}

std::expected<TableConversionReport, std::string> ConvertDiscEndingResults(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch =
      StartBatch(start->previous, Content::kEndingResultsConverter.name,
                 Content::kEndingResultsConverter.version, force);
  const auto raw = [&](std::string_view path) {
    const auto entry = std::ranges::find(start->entries, path,
                                         &Content::DataStore::Entry::path);
    return entry == start->entries.end() ? std::optional<bool>{}
                                         : entry->form == "raw";
  };
  const auto results_raw = raw(Content::kEndingResultsSource);
  if (!results_raw) return TableConversionReport{};
  const auto text_raw = raw(kEndingResultsRankTextSource);
  if (!*results_raw || !text_raw || !*text_raw) {
    return std::unexpected(
        "ending results import requires raw ENDING.PRG and MENU9.PRG");
  }
  auto source = ReadSource(root, Content::kEndingResultsSource);
  if (!source) return std::unexpected(source.error());
  auto menu = ReadSource(root, kEndingResultsRankTextSource);
  if (!menu) return std::unexpected(menu.error());
  if (source->bytes.size() <
          kEndingResultsSourceOffset + kEndingResultsSourceBytes ||
      menu->bytes.size() <
          kEndingResultsRankTextOffset + kEndingResultsRankTextBytes) {
    return std::unexpected(
        "ENDING.PRG or MENU9.PRG is too short for the results tables at "
        "0x72FD4 or the rank text at 0x5D64");
  }
  const std::string text_hash = HashOf(*menu);
  Content::ConversionOutput output{
      .id = std::string(Content::kEndingResultsOutputId),
      .source = source->path,
      .source_sha256 = HashOf(*source),
      .converter = std::string(Content::kEndingResultsConverter.name),
      .files = {},
      .dependencies = {{.source = menu->path, .source_sha256 = text_hash}},
      .note =
          "G00804-G00817 and G01463 only: ENDING.PRG's 916-byte results "
          "tables at 0x72FD4 and MENU9.PRG's 384-byte rank text at 0x5D64. "
          "The countable rooms duplicate BATTLE.PRG's (G00038); they, the "
          "region texture pages and CLUTs, the label counts, unused label "
          "bytes, tint pads, the twenty zero score words and the rank text's "
          "offsets and padding are preserved offline. Not whole ENDING.PRG or "
          "MENU9.PRG conversion.",
      .alias_of = {}};
  auto original =
      std::span(source->bytes)
          .subspan(kEndingResultsSourceOffset, kEndingResultsSourceBytes);
  auto original_text =
      std::span(menu->bytes)
          .subspan(kEndingResultsRankTextOffset, kEndingResultsRankTextBytes);
  if (batch.reuse) {
    const auto* old = MatchingOutput(start->previous, root, output);
    if (old &&
        std::ranges::find(old->files, Content::kRiskbreakerRanksPath) !=
            old->files.end() &&
        std::ranges::find(old->files, kRanksSchema) != old->files.end()) {
      auto upgraded = UpgradeRankLabels(root, original_text);
      if (!upgraded) return std::unexpected(upgraded.error());
      return *upgraded ? TableConversionReport{.converted = 1}
                       : TableConversionReport{.unchanged = 1};
    }
  }
  auto imported = DecodeEndingResults(original, original_text);
  if (!imported) return std::unexpected(imported.error());
  auto rebuilt_text = ReconstructEndingResultsRankText(imported->original);
  if (!std::ranges::equal(ReconstructEndingResultsSource(imported->original),
                          original) ||
      !rebuilt_text || !std::ranges::equal(*rebuilt_text, original_text)) {
    return std::unexpected("ending results exact source preservation failed");
  }
  output.files = {std::string(Content::kResultsRegionsPath),
                  std::string(Content::kRiskbreakerRanksPath),
                  std::string(Content::kRiskbreakerRankWordsPath),
                  std::string(Content::kResultsColorsPath),
                  std::string(kRegionsSchema),
                  std::string(kRanksSchema),
                  std::string(kWordsSchema),
                  std::string(kColorsSchema),
                  std::string(kEndingResultsImportPath)};
  const EndingResultsHashes hashes{.results = output.source_sha256,
                                   .rank_text = text_hash};
  auto published = PublishAuthoredBatch(
      start->previous, root, batch, output, force, [&](const auto& staging) {
        return Write(staging, root, *imported, hashes, !force);
      });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
