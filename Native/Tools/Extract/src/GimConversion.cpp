#include "Extract/GimConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/GimComposition.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SplashImages.hpp"
#include "Extract/ImageFilesWriter.hpp"

namespace VS::Extract {
namespace {
namespace Content = VS::Content;

constexpr std::size_t kGimSectorBytes = 2048;
constexpr std::size_t kWordBytes = sizeof(std::uint16_t);
constexpr std::size_t kLayerHeaderWords = 4;
constexpr std::size_t kMaxTileCells = 250;
constexpr std::size_t kLayerPaletteWords = 64;
constexpr std::size_t kSharedPaletteOffset = 64;
constexpr std::size_t kPaletteColors = 256;
constexpr std::size_t kOwnedPaletteOffset = 320;
constexpr std::size_t kStripWords = 0x3FC0;
constexpr std::size_t kStripWordsPerTileRow = std::size_t{64} * 15;
constexpr std::uint32_t kTileHeight = 15;
constexpr std::uint32_t kIndexed4PageWidth = 256;
constexpr std::uint32_t kIndexed8PageWidth = 128;
constexpr std::uint32_t kStripRowWords = 64;
constexpr std::uint32_t kAtlasColumns = 4;
constexpr std::size_t kIndexed4PaletteRows = 4;
constexpr std::size_t kIndexed4PaletteColors = 16;
constexpr std::uint32_t kByteBits = 8;
constexpr std::uint16_t kLowByteMask = 0xFFU;
// Source tile words keep the atlas row in bits 2-6 and the column in bits 0-1.
constexpr std::uint16_t kAtlasRowMask = 31U;
constexpr std::uint16_t kAtlasColumnMask = 3U;
constexpr std::string_view kIndexed4Suffix = ".indexed4";
constexpr std::string_view kIndexed8Suffix = ".indexed8";

struct GimLayerSource {
  std::uint32_t table_offset_words = 0;
  std::uint8_t columns = 0;
  std::uint8_t rows = 0;
  std::uint16_t palette_mode = 0;
  std::vector<std::uint16_t> tiles;
};

struct GimSourceLayout {
  std::vector<GimLayerSource> layers;
  std::uint32_t palette_offset_words = 0;
  std::uint32_t strips_offset_words = 0;
  std::uint16_t strip_word = 0;
  std::uint8_t strip_rows = 0;
  std::uint8_t page_count = 0;
  std::vector<std::uint16_t> palette4;
  std::vector<std::uint16_t> palette8_shared;
  std::vector<std::uint16_t> palette8_owned;
};

std::string Lowercase(std::string_view value) {
  std::string result(value);
  std::ranges::transform(result, result.begin(), [](char character) {
    return character >= 'A' && character <= 'Z'
               ? static_cast<char>(character - 'A' + 'a')
               : character;
  });
  return result;
}

std::expected<std::string, std::string> GimStem(std::string_view path) {
  const std::size_t separator = path.rfind('/');
  const std::string_view name =
      path.substr(separator == std::string_view::npos ? 0 : separator + 1);
  const std::size_t extension = name.rfind('.');
  if (extension == std::string_view::npos || extension == 0 ||
      name.substr(extension) != ".GIM" ||
      (separator != std::string_view::npos &&
       path.substr(0, separator) != "GIM")) {
    return std::unexpected(std::format("'{}' is not a GIM source path", path));
  }
  if (const auto* identity = Content::SplashImageForSource(path)) {
    return std::string(identity->slug);
  }
  return Lowercase(name.substr(0, extension));
}

std::uint16_t Word(std::span<const std::byte> bytes, std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<std::uint16_t>(bytes[offset]) |
      (std::to_integer<std::uint16_t>(bytes[offset + 1]) << kByteBits));
}

std::expected<std::vector<std::uint16_t>, std::string> ReadPaddedWords(
    const SourceFile& source) {
  if (source.bytes.empty() ||
      source.bytes.size() > std::numeric_limits<std::uint32_t>::max() ||
      source.bytes.size() % kWordBytes != 0) {
    return std::unexpected(std::format(
        "{}: expected a nonempty halfword-aligned GIM file", source.path));
  }
  const std::size_t sectors =
      (source.bytes.size() + kGimSectorBytes - 1) / kGimSectorBytes;
  if (sectors > std::numeric_limits<std::uint8_t>::max()) {
    return std::unexpected(std::format(
        "{}: sector-rounded GIM file exceeds 255 sectors", source.path));
  }
  std::vector<std::byte> padded = source.bytes;
  padded.resize(sectors * kGimSectorBytes);
  std::vector<std::uint16_t> words;
  words.reserve(padded.size() / kWordBytes);
  for (std::size_t offset = 0; offset < padded.size(); offset += kWordBytes) {
    words.push_back(Word(padded, offset));
  }
  return words;
}

std::expected<std::size_t, std::string> ReadLayers(
    const SourceFile& source, std::span<const std::uint16_t> words,
    std::size_t layer_count, GimSourceLayout& layout) {
  std::size_t offset = 0;
  layout.layers.reserve(layer_count);
  for (std::size_t index = 0; index < layer_count; ++index) {
    if (offset > words.size() || words.size() - offset < kLayerHeaderWords) {
      return std::unexpected(
          std::format("{}: layer {} header is outside the sector-rounded file",
                      source.path, index));
    }
    const std::uint16_t grid = words[offset];
    const std::uint8_t columns = static_cast<std::uint8_t>(grid & 0xFFU);
    const std::uint8_t rows = static_cast<std::uint8_t>(grid >> 8U);
    const std::size_t count = std::size_t{columns} * rows;
    if (columns == 0 || rows == 0 || count > kMaxTileCells) {
      return std::unexpected(
          std::format("{}: layer {} grid {} by {} exceeds the {} cell table",
                      source.path, index, columns, rows, kMaxTileCells));
    }
    if (words.size() - offset - kLayerHeaderWords < count) {
      return std::unexpected(std::format(
          "{}: layer {} tile table is outside the sector-rounded file",
          source.path, index));
    }
    const std::uint16_t palette_mode = words[offset + 2];
    if (palette_mode > 2) {
      return std::unexpected(
          std::format("{}: layer {} has unsupported palette mode {}",
                      source.path, index, palette_mode));
    }
    GimLayerSource layer{
        .table_offset_words = static_cast<std::uint32_t>(offset),
        .columns = columns,
        .rows = rows,
        .palette_mode = palette_mode,
        .tiles = {}};
    layer.tiles.assign(
        words.begin() + static_cast<std::ptrdiff_t>(offset + kLayerHeaderWords),
        words.begin() +
            static_cast<std::ptrdiff_t>(offset + kLayerHeaderWords + count));
    layout.layers.push_back(std::move(layer));
    offset += kLayerHeaderWords + count;
  }
  return offset;
}

void ReadPalettes(std::span<const std::uint16_t> words, bool owned_palette,
                  GimSourceLayout& layout) {
  layout.palette4.assign(
      words.begin() + static_cast<std::ptrdiff_t>(layout.palette_offset_words),
      words.begin() + static_cast<std::ptrdiff_t>(layout.palette_offset_words +
                                                  kLayerPaletteWords));
  layout.palette8_shared.assign(
      words.begin() + static_cast<std::ptrdiff_t>(layout.palette_offset_words +
                                                  kSharedPaletteOffset),
      words.begin() +
          static_cast<std::ptrdiff_t>(layout.palette_offset_words +
                                      kSharedPaletteOffset + kPaletteColors));
  if (owned_palette) {
    layout.palette8_owned.assign(
        words.begin() + static_cast<std::ptrdiff_t>(
                            layout.palette_offset_words + kOwnedPaletteOffset),
        words.begin() +
            static_cast<std::ptrdiff_t>(layout.palette_offset_words +
                                        kOwnedPaletteOffset + kPaletteColors));
  }
}

std::expected<void, std::string> ValidateTiles(const SourceFile& source,
                                               const GimSourceLayout& layout) {
  for (std::size_t layer_index = 0; layer_index < layout.layers.size();
       ++layer_index) {
    const GimLayerSource& layer = layout.layers.at(layer_index);
    for (std::size_t cell_index = 0; cell_index < layer.tiles.size();
         ++cell_index) {
      const std::uint16_t tile = layer.tiles.at(cell_index);
      if (tile == 0) continue;
      const std::uint32_t page = (tile >> 8U) & 7U;
      const std::uint32_t row = (tile >> 2U) & 31U;
      const std::uint32_t column = tile & 3U;
      if (page < Content::kGimPageBase ||
          page - Content::kGimPageBase >= layout.page_count) {
        return std::unexpected(std::format(
            "{}: layer {} cell {} references texture page {} outside 0..{}",
            source.path, layer_index, cell_index, page,
            layout.page_count == 0 ? 0 : layout.page_count - 1));
      }
      const std::uint32_t page_first_row =
          (page - Content::kGimPageBase) * Content::kGimPagesPerStrip;
      const std::uint32_t valid_rows = std::min<std::uint32_t>(
          Content::kGimPagesPerStrip, layout.strip_rows - page_first_row);
      if (row >= valid_rows || column >= kAtlasColumns) {
        return std::unexpected(std::format(
            "{}: layer {} cell {} references atlas cell ({}, {}, {}) outside "
            "its {} by 4 page",
            source.path, layer_index, cell_index, page, row, column,
            valid_rows));
      }
    }
  }
  return {};
}

std::expected<GimSourceLayout, std::string> ReadLayout(
    const SourceFile& source, std::span<const std::uint16_t> words) {
  if (words.size() < kLayerHeaderWords) {
    return std::unexpected(std::format(
        "{}: file is shorter than its first layer header", source.path));
  }
  const std::uint16_t extra_layers = words[3];
  if (extra_layers > 2) {
    return std::unexpected(std::format("{}: unsupported layer count {}",
                                       source.path, extra_layers + 1));
  }
  GimSourceLayout layout;
  const std::size_t layer_count = extra_layers + 1;
  auto layers_end = ReadLayers(source, words, layer_count, layout);
  if (!layers_end) return std::unexpected(layers_end.error());
  const std::size_t offset = *layers_end;
  layout.palette_offset_words =
      static_cast<std::uint32_t>((offset + 1U) & ~std::size_t{1});
  layout.strip_word = words[1];
  layout.strip_rows =
      static_cast<std::uint8_t>(layout.strip_word & kLowByteMask);
  const std::uint32_t page_count =
      (layout.strip_rows + Content::kGimPagesPerStrip - 1) /
      Content::kGimPagesPerStrip;
  if (page_count > Content::kGimMaxPages) {
    return std::unexpected(std::format(
        "{}: strip data requires {} texture pages", source.path, page_count));
  }
  layout.page_count = static_cast<std::uint8_t>(page_count);
  const std::size_t strip_block =
      static_cast<std::size_t>(layout.strip_word >> 8U) * 16;
  if (strip_block >
      std::numeric_limits<std::uint32_t>::max() - layout.palette_offset_words) {
    return std::unexpected(
        std::format("{}: strip offset overflows", source.path));
  }
  layout.strips_offset_words =
      layout.palette_offset_words + static_cast<std::uint32_t>(strip_block);
  const bool owned_palette = std::ranges::any_of(
      layout.layers,
      [](const GimLayerSource& layer) { return layer.palette_mode == 2; });
  const std::size_t palette_end =
      layout.palette_offset_words +
      (owned_palette ? kOwnedPaletteOffset + kPaletteColors
                     : kSharedPaletteOffset + kPaletteColors);
  const std::size_t strips_end =
      layout.strips_offset_words +
      (std::size_t{layout.strip_rows} * kStripWordsPerTileRow);
  if (palette_end > words.size() || strips_end > words.size()) {
    return std::unexpected(
        std::format("{}: palette or strip data exceeds its sector-rounded file",
                    source.path));
  }
  ReadPalettes(words, owned_palette, layout);
  if (auto valid = ValidateTiles(source, layout); !valid) {
    return std::unexpected(valid.error());
  }
  return layout;
}

std::vector<std::uint8_t> DecodeAtlas(std::span<const std::uint16_t> words,
                                      const GimSourceLayout& layout,
                                      bool indexed4) {
  const std::uint32_t page_width =
      indexed4 ? kIndexed4PageWidth : kIndexed8PageWidth;
  const std::uint32_t pages = std::max<std::uint32_t>(1, layout.page_count);
  const std::uint32_t height = std::max<std::uint32_t>(
      kTileHeight,
      std::min<std::uint32_t>(layout.strip_rows, Content::kGimPagesPerStrip) *
          kTileHeight);
  std::vector<std::uint8_t> indices(
      static_cast<std::size_t>(page_width * pages * height), 0);
  for (std::uint32_t page = 0; page < layout.page_count; ++page) {
    const std::uint32_t page_rows = std::min<std::uint32_t>(
        Content::kGimPagesPerStrip,
        layout.strip_rows - page * Content::kGimPagesPerStrip);
    const std::size_t page_offset =
        layout.strips_offset_words + std::size_t{page} * kStripWords;
    for (std::uint32_t row = 0; row < page_rows * kTileHeight; ++row) {
      for (std::uint32_t halfword = 0; halfword < kStripRowWords; ++halfword) {
        const std::uint16_t value =
            words[page_offset + (std::size_t{row} * kStripRowWords) + halfword];
        const std::uint32_t texels_per_word = indexed4 ? 4 : 2;
        const std::uint32_t bits_per_texel = indexed4 ? 4 : 8;
        for (std::uint32_t packed = 0; packed < texels_per_word; ++packed) {
          const std::uint32_t texel =
              (value >> (packed * bits_per_texel)) & (indexed4 ? 0xFU : 0xFFU);
          const std::uint32_t x =
              (page * page_width) + halfword * texels_per_word + packed;
          const std::size_t target =
              static_cast<std::size_t>(row) * page_width * pages + x;
          indices[target] = static_cast<std::uint8_t>(texel);
        }
      }
    }
  }
  return indices;
}

std::string LayerName(std::size_t layer_count, std::size_t index) {
  if (layer_count == 1) return "Artwork";
  switch (index) {
    case 0:
      return "Base artwork";
    case 1:
      return "Overlay artwork";
    case 2:
      return "Top artwork";
    default:
      break;
  }
  return "Artwork";
}

std::expected<Content::ImageDocument, std::string> MakeAtlas(
    const SourceFile& source, std::string_view image_id,
    const GimSourceLayout& layout, bool indexed4,
    std::span<const std::uint16_t> words) {
  Content::NativeImage image;
  image.depth = indexed4 ? Content::ImageDepth::kIndexed4
                         : Content::ImageDepth::kIndexed8;
  const std::uint32_t page_width =
      indexed4 ? kIndexed4PageWidth : kIndexed8PageWidth;
  const std::uint32_t page_count =
      std::max<std::uint32_t>(1, layout.page_count);
  image.width = page_width * page_count;
  image.height = std::max<std::uint32_t>(
      kTileHeight,
      std::min<std::uint32_t>(layout.strip_rows, Content::kGimPagesPerStrip) *
          kTileHeight);
  image.indices = DecodeAtlas(words, layout, indexed4);
  if (indexed4) {
    for (std::size_t palette_row = 0; palette_row < kIndexed4PaletteRows;
         ++palette_row) {
      const std::size_t begin = palette_row * kIndexed4PaletteColors;
      image.palettes.emplace_back(
          layout.palette4.begin() + static_cast<std::ptrdiff_t>(begin),
          layout.palette4.begin() +
              static_cast<std::ptrdiff_t>(begin + kIndexed4PaletteColors));
    }
  } else {
    image.palettes.push_back(layout.palette8_shared);
    if (!layout.palette8_owned.empty()) {
      image.palettes.push_back(layout.palette8_owned);
    }
  }
  Content::ImageDocument document{
      .id = std::string(image_id),
      .image = std::move(image),
      .material = std::nullopt,
      .unreferenced = false,
      .provenance = {
          .source = source.path,
          .source_sha256 = HashOf(source),
          .offset = std::uint64_t{layout.strips_offset_words} * kWordBytes,
          .tim = std::nullopt,
          .texture_page = std::nullopt,
          .preview_palette = std::nullopt,
          .dependencies = {},
          .note = indexed4 ? "Indexed 4-bit GIM atlas; pages proceed left to "
                             "right."
                           : "Indexed 8-bit GIM atlas; pages proceed left to "
                             "right."}};
  if (auto valid = Content::ValidateImage(document.image); !valid) {
    return std::unexpected(std::format("{}: {}", source.path, valid.error()));
  }
  if (auto valid = Content::ValidateImageProvenance(document.provenance);
      !valid) {
    return std::unexpected(std::format("{}: {}", source.path, valid.error()));
  }
  return document;
}

std::expected<Content::GimCompositionDocument, std::string> MakeComposition(
    const SourceFile& source, std::string_view asset_id, std::string_view stem,
    const GimSourceLayout& layout) {
  const std::string indexed4_id = std::format("image.gim.{}.indexed4", stem);
  const std::string indexed8_id = std::format("image.gim.{}.indexed8", stem);
  const auto* identity = Content::SplashImageForSource(source.path);
  Content::GimCompositionDocument composition{
      .id = std::string(asset_id),
      .display_name = identity != nullptr ? std::string(identity->display_name)
                                          : std::format("{} GIM artwork", stem),
      .source = source.path,
      .source_sha256 = HashOf(source),
      .source_bytes = source.bytes.size(),
      .palette_offset_words = layout.palette_offset_words,
      .strips_offset_words = layout.strips_offset_words,
      .source_strip_word = layout.strip_word,
      .strip_rows = layout.strip_rows,
      .page_count = layout.page_count,
      .indexed4_image_id = indexed4_id,
      .indexed8_image_id = indexed8_id,
      .layers = {}};
  composition.layers.reserve(layout.layers.size());
  for (std::size_t layer_index = 0; layer_index < layout.layers.size();
       ++layer_index) {
    const GimLayerSource& layer = layout.layers.at(layer_index);
    const auto palette_mode =
        static_cast<Content::GimPaletteMode>(layer.palette_mode);
    const std::string image_id =
        layer.palette_mode == 0 ? indexed4_id : indexed8_id;
    std::uint8_t palette_row = 0;
    std::uint16_t backdrop = 0;
    switch (layer.palette_mode) {
      case 0:
        palette_row = static_cast<std::uint8_t>(layer_index);
        backdrop = layout.palette4.at(layer_index * kIndexed4PaletteColors);
        break;
      case 1:
        backdrop = layout.palette8_shared.front();
        break;
      case 2:
        palette_row = 1;
        backdrop = layout.palette8_owned.front();
        break;
      default:
        return std::unexpected(std::format("{}: unsupported palette mode {}",
                                           source.path, layer.palette_mode));
    }
    Content::GimCompositionLayer converted{
        .name = LayerName(layout.layers.size(), layer_index),
        .source_layer_index = static_cast<std::uint8_t>(layer_index),
        .source_palette_mode = palette_mode,
        .table_offset_words = layer.table_offset_words,
        .palette_mode = palette_mode,
        .image_id = image_id,
        .palette_row = palette_row,
        .columns = layer.columns,
        .rows = layer.rows,
        .backdrop_color_word = backdrop,
        .cells = {}};
    converted.cells.reserve(layer.tiles.size());
    for (const std::uint16_t tile : layer.tiles) {
      const std::uint32_t page = (tile >> 8U) & 7U;
      converted.cells.push_back(
          {.empty = tile == 0,
           .page_offset = static_cast<std::uint8_t>(
               tile == 0 ? 0 : page - Content::kGimPageBase),
           .row = static_cast<std::uint8_t>((tile >> 2U) & kAtlasRowMask),
           .column = static_cast<std::uint8_t>(tile & kAtlasColumnMask),
           .source_word = tile});
    }
    composition.layers.push_back(std::move(converted));
  }
  if (auto valid = Content::ValidateGimComposition(composition); !valid) {
    return std::unexpected(std::format("{}: {}", source.path, valid.error()));
  }
  return composition;
}

Content::ConversionOutput Output(std::string id, const SourceFile& source) {
  return {.id = std::move(id),
          .source = source.path,
          .source_sha256 = HashOf(source),
          .converter = std::string(Content::kGimCompositionConverter.name),
          .files = {},
          .dependencies = {},
          .unreferenced = false,
          .note = {},
          .alias_of = {}};
}

Content::ImageFile JsonFile(std::string name, std::string text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {.name = std::move(name),
          .bytes = std::vector<std::byte>(bytes.begin(), bytes.end())};
}

std::expected<std::vector<ConvertedImage>, std::string> EncodeGimAssets(
    const SourceFile& source, std::string_view stem,
    const Content::GimCompositionAssets& assets) {
  const auto& composition = assets.composition;
  if (auto valid = Content::ValidateGimCompositionImages(
          composition, assets.indexed4, assets.indexed8);
      !valid) {
    return std::unexpected(valid.error());
  }
  auto expected = GimOutputsOf(source);
  if (!expected) return std::unexpected(expected.error());
  const std::array documents{&assets.indexed4, &assets.indexed8};
  std::vector<ConvertedImage> converted;
  converted.reserve(expected->size());
  for (std::size_t index = 0; index < documents.size(); ++index) {
    const std::string_view suffix =
        index == 0 ? kIndexed4Suffix : kIndexed8Suffix;
    const std::string image_stem = std::string(stem) + std::string(suffix);
    auto encoded = EncodeNamedImageFiles(
        *documents.at(index), image_stem,
        std::format("{} {} atlas", composition.display_name,
                    index == 0 ? "4-bit" : "8-bit"),
        source);
    if (!encoded) return std::unexpected(encoded.error());
    ConvertedImage image = ListConvertedImage(
        std::move(expected->at(index + 1)),
        {.directory = std::string(Content::kGimAtlasDirectory),
         .stem = image_stem},
        std::move(encoded->files));
    std::ranges::sort(image.output.files);
    converted.push_back(std::move(image));
  }
  auto json = Content::WriteGimComposition(composition);
  if (!json) return std::unexpected(json.error());
  ConvertedImage document = ListConvertedImage(
      std::move(expected->front()),
      {.directory = std::string(Content::kGimAtlasDirectory),
       .stem = std::string(stem)},
      {JsonFile(std::string(stem) + std::string(Content::kGimCompositionSuffix),
                std::move(*json))});
  std::ranges::sort(document.output.files);
  converted.push_back(std::move(document));
  return converted;
}

}  // namespace

std::expected<std::vector<Content::ConversionOutput>, std::string> GimOutputsOf(
    const SourceFile& source) {
  auto stem = GimStem(source.path);
  if (!stem) return std::unexpected(stem.error());
  const auto asset_id = Content::AssetIdForDiscPath(source.path);
  if (!asset_id) {
    return std::unexpected(
        std::format("{}: cannot form a stable asset id", source.path));
  }
  const std::string indexed4_id = std::format("image.gim.{}.indexed4", *stem);
  const std::string indexed8_id = std::format("image.gim.{}.indexed8", *stem);
  std::vector<Content::ConversionOutput> outputs;
  outputs.push_back(Output(Content::CanonicalSplashImageId(*asset_id), source));
  outputs.push_back(Output(indexed4_id, source));
  outputs.push_back(Output(indexed8_id, source));
  return outputs;
}

std::expected<std::vector<ConvertedImage>, std::string> ConvertGimFile(
    const SourceFile& source) {
  auto expected_outputs = GimOutputsOf(source);
  if (!expected_outputs) {
    return std::unexpected(expected_outputs.error());
  }
  auto stem = GimStem(source.path);
  if (!stem) return std::unexpected(stem.error());
  auto padded_words = ReadPaddedWords(source);
  if (!padded_words) return std::unexpected(padded_words.error());
  auto layout = ReadLayout(source, *padded_words);
  if (!layout) return std::unexpected(layout.error());
  auto composition =
      MakeComposition(source, expected_outputs->front().id, *stem, *layout);
  if (!composition) return std::unexpected(composition.error());
  auto indexed4 = MakeAtlas(source, composition->indexed4_image_id, *layout,
                            true, *padded_words);
  if (!indexed4) return std::unexpected(indexed4.error());
  auto indexed8 = MakeAtlas(source, composition->indexed8_image_id, *layout,
                            false, *padded_words);
  if (!indexed8) return std::unexpected(indexed8.error());
  return EncodeGimAssets(source, *stem,
                         {.composition = std::move(*composition),
                          .indexed4 = std::move(*indexed4),
                          .indexed8 = std::move(*indexed8)});
}

std::expected<std::vector<ConvertedImage>, std::string> UpgradeGimIdentity(
    const SourceFile& source, Content::GimCompositionAssets assets) {
  auto& composition = assets.composition;
  if (composition.source != source.path ||
      composition.source_sha256 != HashOf(source) ||
      composition.source_bytes != source.bytes.size()) {
    return std::unexpected(std::format(
        "{}: GIM import source changed; use images --force to reimport "
        "instead of preserving authored artwork",
        source.path));
  }
  if (auto valid = Content::ValidateGimCompositionImages(
          composition, assets.indexed4, assets.indexed8);
      !valid) {
    return std::unexpected(valid.error());
  }
  const auto outputs = GimOutputsOf(source);
  if (!outputs) return std::unexpected(outputs.error());
  const auto stem = GimStem(source.path);
  if (!stem) return std::unexpected(stem.error());
  for (auto& layer : composition.layers) {
    layer.image_id = layer.image_id == composition.indexed4_image_id
                         ? outputs->at(1).id
                         : outputs->at(2).id;
  }
  composition.id = outputs->front().id;
  composition.indexed4_image_id = outputs->at(1).id;
  composition.indexed8_image_id = outputs->at(2).id;
  assets.indexed4.id = composition.indexed4_image_id;
  assets.indexed8.id = composition.indexed8_image_id;
  if (const auto* identity = Content::SplashImageForSource(source.path)) {
    const std::string old_name =
        std::format("{} GIM artwork",
                    Lowercase(source.path.substr(4, source.path.size() - 8)));
    if (composition.display_name == old_name) {
      composition.display_name = identity->display_name;
    }
  }
  return EncodeGimAssets(source, *stem, assets);
}

}  // namespace VS::Extract
