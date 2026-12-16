#include "Extract/HelpAtlasConversion.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/HelpAtlas.hpp"
#include "Content/HelpIllustrations.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Extract/ImageFilesWriter.hpp"

namespace VS::Extract {
namespace {
using Content::ConversionOutput;
using Content::DataStore;
using Content::HelpAsset;
using Content::HelpIllustrationReference;
using Content::HelpPageArtContext;
using Content::ImageDepth;
using Content::ImageDocument;
using Content::ImageMaterial;
using Content::ImageProvenance;
using Content::NativeImage;

constexpr std::string_view kHelpPrefix = "SMALL/HELP";
constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kHelpDirectory = "textures/ui/help";
constexpr std::size_t kHelpTopicCount = 14;
constexpr std::size_t kTilesPerAtlasRow = 48;
constexpr std::size_t kTileHeight = 16;
constexpr std::size_t kFourBitTileWidth = 16;
constexpr std::size_t kEightBitTileWidth = 8;
constexpr std::size_t kBytesPerTileRow = 8;
constexpr std::size_t kFourBitTexelsPerByte = 2;
constexpr std::int16_t kFourBitColorCount = 16;
constexpr auto kContextRole = "HF0 sprite references and palette bindings";

enum class HelpFile : std::uint8_t { kPage, kAssets };

struct HelpEntryPair {
  const DataStore::Entry* page = nullptr;
  const DataStore::Entry* assets = nullptr;
};

std::optional<std::size_t> TopicOf(std::string_view path,
                                   std::string_view extension) {
  if (!path.starts_with(kHelpPrefix) ||
      path.size() != kHelpPrefix.size() + 2 + extension.size() ||
      !path.ends_with(extension)) {
    return std::nullopt;
  }
  const std::string_view number = path.substr(kHelpPrefix.size(), 2);
  std::size_t topic = 0;
  const auto [end, error] =
      std::from_chars(number.data(), number.data() + number.size(), topic);
  if (error != std::errc() || end != number.data() + number.size() ||
      topic == 0 || topic > kHelpTopicCount) {
    return std::nullopt;
  }
  return topic;
}

std::string PagePath(std::size_t topic, HelpFile file) {
  return std::format("SMALL/HELP{:02}.HF{}", topic,
                     file == HelpFile::kAssets ? "1" : "0");
}

std::vector<Content::SourceDependency> DependenciesOf(
    const HelpAtlasSource& source) {
  return {{.source = source.page.path, .source_sha256 = HashOf(source.page)}};
}

ConversionOutput OutputOf(const HelpAtlasSource& source, std::string id) {
  return ConversionOutput{
      .id = std::move(id),
      .source = source.assets.path,
      .source_sha256 = HashOf(source.assets),
      .converter = std::string(Content::kHelpAtlasConverter.name),
      .files = {},
      .dependencies = DependenciesOf(source),
      .unreferenced = false,
      .note = {},
      .alias_of = {}};
}

std::expected<NativeImage, std::string> AtlasOf(const HelpAsset& asset,
                                                ImageDepth depth) {
  const bool four_bit = depth == ImageDepth::kIndexed4;
  const std::size_t tile_width =
      four_bit ? kFourBitTileWidth : kEightBitTileWidth;
  const std::size_t tile_rows =
      (asset.sprite_tile_count + kTilesPerAtlasRow - 1) / kTilesPerAtlasRow;
  if (tile_rows == 0) {
    return std::unexpected("cannot build an atlas with no referenced tiles");
  }
  NativeImage image{
      .depth = depth,
      .width = static_cast<std::uint32_t>(kTilesPerAtlasRow * tile_width),
      .height = static_cast<std::uint32_t>(tile_rows * kTileHeight),
      .indices = {},
      .texels = {},
      .palettes = {}};
  image.indices.resize(static_cast<std::size_t>(image.width) * image.height);
  for (std::size_t tile = 0; tile < asset.sprite_tile_count; ++tile) {
    const std::size_t source_start = tile * Content::kHelpSpriteTileBytes;
    const std::size_t tile_x = (tile % kTilesPerAtlasRow) * tile_width;
    const std::size_t tile_y = (tile / kTilesPerAtlasRow) * kTileHeight;
    for (std::size_t row = 0; row < kTileHeight; ++row) {
      for (std::size_t column = 0; column < tile_width; ++column) {
        const std::size_t source_byte =
            source_start + row * kBytesPerTileRow +
            (four_bit ? column / kFourBitTexelsPerByte : column);
        const std::uint8_t packed =
            std::to_integer<std::uint8_t>(asset.sprite_tile_bytes[source_byte]);
        const std::uint8_t index =
            four_bit ? static_cast<std::uint8_t>(
                           (packed >> ((column % kFourBitTexelsPerByte) * 4U)) &
                           0x0FU)
                     : packed;
        const std::size_t destination =
            (tile_y + row) * image.width + tile_x + column;
        image.indices[destination] = index;
      }
    }
  }

  const std::size_t palette_width = four_bit ? 16 : 16 * 16;
  const std::size_t palette_rows =
      four_bit ? asset.clut_count : asset.clut_count / 16;
  image.palettes.reserve(palette_rows);
  for (std::size_t row = 0; row < palette_rows; ++row) {
    const std::size_t first_clut = four_bit ? row : row * 16;
    const std::size_t first_word = first_clut * 16;
    image.palettes.emplace_back(
        asset.clut_words.begin() + static_cast<std::ptrdiff_t>(first_word),
        asset.clut_words.begin() +
            static_cast<std::ptrdiff_t>(first_word + palette_width));
  }
  if (auto valid = Content::ValidateImage(image); !valid) {
    return std::unexpected(valid.error());
  }
  return image;
}

Content::HelpAtlasDocument MetadataOf(const HelpAtlasSource& source,
                                      const HelpAsset& asset,
                                      const HelpPageArtContext& context,
                                      const ImageDocument& image,
                                      std::size_t topic) {
  const bool four_bit = image.image.depth == ImageDepth::kIndexed4;
  const auto topic_id = static_cast<std::uint32_t>(topic);
  const std::uint32_t tile_width = static_cast<std::uint32_t>(
      four_bit ? kFourBitTileWidth : kEightBitTileWidth);
  Content::HelpAtlasDocument atlas{
      .id = Content::HelpAtlasId(topic_id, image.image.depth),
      .image_id = image.id,
      .source = {.source = source.assets.path,
                 .source_sha256 = HashOf(source.assets)},
      .context = {.source = source.page.path,
                  .source_sha256 = HashOf(source.page)},
      .depth = image.image.depth,
      .width = image.image.width,
      .height = image.image.height,
      .tile_width = tile_width,
      .tile_height = static_cast<std::uint32_t>(kTileHeight),
      .columns = static_cast<std::uint32_t>(kTilesPerAtlasRow),
      .tiles = {},
      .palettes = {},
      .sprites = {}};
  atlas.tiles.reserve(asset.sprite_tile_count);
  for (std::uint32_t index = 0; index < asset.sprite_tile_count; ++index) {
    const std::uint32_t column = index % atlas.columns;
    const std::uint32_t row = index / atlas.columns;
    const std::uint32_t u0 = column * atlas.tile_width;
    const std::uint32_t v0 = row * atlas.tile_height;
    atlas.tiles.push_back(
        {.id = Content::HelpAtlasTileId(topic_id, image.image.depth, index),
         .source_index = index,
         .uv_rect = {.u0 = u0,
                     .v0 = v0,
                     .u1 = u0 + atlas.tile_width,
                     .v1 = v0 + atlas.tile_height}});
  }

  const std::uint32_t cluts_per_palette = four_bit ? 1 : 16;
  const std::uint32_t entries = four_bit ? 16 : 256;
  atlas.palettes.reserve(image.image.palettes.size());
  for (std::size_t row = 0; row < image.image.palettes.size(); ++row) {
    const std::uint32_t source_clut =
        static_cast<std::uint32_t>(row) * cluts_per_palette;
    atlas.palettes.push_back({.id = Content::HelpAtlasPaletteId(
                                  topic_id, image.image.depth, source_clut),
                              .row = static_cast<std::uint32_t>(row),
                              .source_clut_start = source_clut,
                              .source_clut_count = cluts_per_palette,
                              .entries = entries});
  }

  const std::int16_t expected_colors = four_bit ? 16 : 256;
  for (std::size_t index = 0; index < context.illustrations.size(); ++index) {
    const HelpIllustrationReference& illustration =
        context.illustrations.at(index);
    if (illustration.tile_indices.empty() ||
        illustration.source_color_count != expected_colors) {
      continue;
    }
    Content::HelpAtlasSpriteReference sprite{
        .id = Content::HelpAtlasSpriteId(topic_id,
                                         static_cast<std::uint32_t>(index)),
        .source_record_index = static_cast<std::uint32_t>(index),
        .source_record_byte_offset =
            static_cast<std::uint64_t>(illustration.record_byte_offset),
        .tile_ids = {}};
    sprite.tile_ids.reserve(illustration.tile_indices.size());
    for (const std::uint16_t tile : illustration.tile_indices) {
      sprite.tile_ids.push_back(
          Content::HelpAtlasTileId(topic_id, image.image.depth, tile));
    }
    atlas.sprites.push_back(std::move(sprite));
  }
  return atlas;
}

std::expected<ConvertedImage, std::string> ConvertDepth(
    const HelpAtlasSource& source, const HelpAsset& asset,
    const HelpPageArtContext& context, ImageDepth depth, std::size_t topic) {
  auto image = AtlasOf(asset, depth);
  if (!image) {
    return std::unexpected(
        std::format("{}: {}", source.assets.path, image.error()));
  }
  const bool four_bit = depth == ImageDepth::kIndexed4;
  const auto topic_id = static_cast<std::uint32_t>(topic);
  const Content::HelpTopicName name = Content::HelpTopicNameOf(topic_id);
  const std::string stem =
      std::format("help-{}-{}", name.slug, Content::HelpAtlasDepthName(depth));
  const std::string id = Content::HelpAtlasImageId(topic_id, depth);
  const std::size_t tile_bytes =
      static_cast<std::size_t>(asset.sprite_tile_count) *
      Content::kHelpSpriteTileBytes;
  const std::string note = std::format(
      "HF1 tiles: {} 128-byte blocks from byte 8; HF1 palettes: {} 16-colour "
      "CLUTs from byte {}; HF0 sprite references: {}. {}",
      asset.sprite_tile_count, asset.clut_count,
      Content::kHelpAssetHeaderBytes + tile_bytes, context.illustrations.size(),
      four_bit ? "Palette row is the HF0 CLUT index."
               : "Palette row is the HF0 CLUT index divided by 16.");
  ImageDocument document{
      .id = id,
      .image = std::move(*image),
      .material =
          ImageMaterial{.zero_word = Content::ZeroWord::kTransparent,
                        .semi_transparency = Content::SemiTransparency::kOff},
      .unreferenced = false,
      .provenance = ImageProvenance{
          .source = source.assets.path,
          .source_sha256 = HashOf(source.assets),
          .offset = Content::kHelpAssetHeaderBytes,
          .tim = std::nullopt,
          .texture_page = std::nullopt,
          .preview_palette = std::nullopt,
          .dependencies = {{.source = source.page.path,
                            .source_sha256 = HashOf(source.page),
                            .role = std::string(kContextRole)}},
          .note = note}};
  auto named = EncodeNamedImageFiles(
      document, stem,
      std::format("{} manual illustrations ({})", name.title,
                  four_bit ? "4-bit" : "8-bit"),
      source.assets);
  if (!named) {
    return std::unexpected(
        std::format("{}: {}", source.assets.path, named.error()));
  }
  const Content::HelpAtlasDocument atlas =
      MetadataOf(source, asset, context, document, topic);
  auto atlas_text = Content::WriteHelpAtlas(atlas);
  if (!atlas_text) {
    return std::unexpected(
        std::format("{}: {}", source.assets.path, atlas_text.error()));
  }
  const std::span<const char> atlas_chars(atlas_text->data(),
                                          atlas_text->size());
  const std::span<const std::byte> atlas_bytes = std::as_bytes(atlas_chars);
  named->files.push_back({.name = stem + std::string(Content::kHelpAtlasSuffix),
                          .bytes = std::vector<std::byte>(atlas_bytes.begin(),
                                                          atlas_bytes.end())});
  return ListConvertedImage(
      OutputOf(source, id),
      {.directory = std::string(kHelpDirectory), .stem = stem},
      std::move(named->files));
}

}  // namespace

std::expected<std::vector<HelpAtlasSource>, std::string>
PlanHelpAtlasConversions(std::span<const DataStore::Entry> entries,
                         const SourceReader& read) {
  std::array<HelpEntryPair, kHelpTopicCount> pairs{};
  bool found_help_files = false;
  for (const DataStore::Entry& entry : entries) {
    const bool page =
        entry.path.starts_with(kHelpPrefix) && entry.path.ends_with(".HF0");
    const bool assets =
        entry.path.starts_with(kHelpPrefix) && entry.path.ends_with(".HF1");
    if (!page && !assets) continue;
    found_help_files = true;
    const auto topic = TopicOf(
        entry.path, page ? std::string_view{".HF0"} : std::string_view{".HF1"});
    if (!topic) {
      return std::unexpected(std::format(
          "{}: help resources must be HELP01 through HELP14", entry.path));
    }
    if (entry.form != kRawForm) {
      return std::unexpected(
          std::format("{}: a help resource must be listed raw, not {}",
                      entry.path, entry.form));
    }
    HelpEntryPair& pair = pairs[*topic - 1];
    const DataStore::Entry*& slot = page ? pair.page : pair.assets;
    if (slot != nullptr) {
      return std::unexpected(
          std::format("{}: duplicate help resource entry", entry.path));
    }
    slot = &entry;
  }
  if (!found_help_files) return std::vector<HelpAtlasSource>{};

  std::vector<HelpAtlasSource> sources;
  sources.reserve(kHelpTopicCount);
  for (std::size_t index = 0; index < pairs.size(); ++index) {
    const std::size_t topic = index + 1;
    const HelpEntryPair& pair = pairs[index];
    if (pair.page == nullptr || pair.assets == nullptr) {
      return std::unexpected(std::format(
          "SMALL/HELP{:02}: both HF0 and HF1 must be configured", topic));
    }
    auto assets = read(PagePath(topic, HelpFile::kAssets));
    if (!assets) return std::unexpected(assets.error());
    auto page = read(PagePath(topic, HelpFile::kPage));
    if (!page) return std::unexpected(page.error());
    sources.push_back({.assets = std::move(*assets), .page = std::move(*page)});
  }
  return sources;
}

std::expected<std::vector<ConvertedImage>, std::string> ConvertHelpAtlas(
    const HelpAtlasSource& source) {
  auto asset = Content::DecodeHelpAsset(source.assets.bytes);
  if (!asset) {
    return std::unexpected(
        std::format("{}: {}", source.assets.path, asset.error()));
  }
  auto context = Content::DecodeHelpPageArtContext(source.page.bytes);
  if (!context) {
    return std::unexpected(
        std::format("{}: {}", source.page.path, context.error()));
  }
  if (auto valid = Content::ValidateHelpAssetContext(*asset, *context);
      !valid) {
    return std::unexpected(std::format("{} paired with {}: {}",
                                       source.assets.path, source.page.path,
                                       valid.error()));
  }
  if (context->illustrations.empty()) return std::vector<ConvertedImage>{};

  const std::size_t topic = TopicOf(source.assets.path, ".HF1").value_or(0);
  if (topic == 0) {
    return std::unexpected(
        std::format("{}: expected SMALL/HELP01.HF1 through HELP14.HF1",
                    source.assets.path));
  }
  std::array<bool, 2> used_depths{};
  for (const HelpIllustrationReference& illustration : context->illustrations) {
    if (illustration.tile_indices.empty()) continue;
    used_depths[illustration.source_color_count == kFourBitColorCount ? 0 : 1] =
        true;
  }

  std::vector<ConvertedImage> converted;
  converted.reserve(2);
  if (used_depths[0]) {
    auto image =
        ConvertDepth(source, *asset, *context, ImageDepth::kIndexed4, topic);
    if (!image) return std::unexpected(image.error());
    converted.push_back(std::move(*image));
  }
  if (used_depths[1]) {
    auto image =
        ConvertDepth(source, *asset, *context, ImageDepth::kIndexed8, topic);
    if (!image) return std::unexpected(image.error());
    converted.push_back(std::move(*image));
  }
  return converted;
}

}  // namespace VS::Extract
