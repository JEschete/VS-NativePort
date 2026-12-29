#include "Content/HelpArt.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"

namespace VS::Content {
namespace {
constexpr std::size_t kTileRowHalfwords = 4;
constexpr std::uint32_t kFourBitTexelsPerHalfword = 4;
constexpr std::uint32_t kEightBitTexelsPerHalfword = 2;
constexpr unsigned kFourBitTexelBits = 4;
constexpr unsigned kEightBitTexelBits = 8;
constexpr std::array kDepths{ImageDepth::kIndexed4, ImageDepth::kIndexed8};

using TileWords = std::array<std::uint16_t, kHelpArtTileHalfwords>;
using ClutColors = std::array<std::uint16_t, kHelpArtClutColors>;

// The tile's texels, first texel in the lowest bits of each halfword, as the
// HF1 tile bank and VRAM hold them.
std::expected<TileWords, std::string> TileWordsOf(const HelpAtlasAssets& assets,
                                                  const HelpAtlasTile& tile) {
  const NativeImage& image = assets.image.image;
  const bool four_bit = image.depth == ImageDepth::kIndexed4;
  const std::uint32_t per_halfword =
      four_bit ? kFourBitTexelsPerHalfword : kEightBitTexelsPerHalfword;
  const unsigned texel_bits = four_bit ? kFourBitTexelBits : kEightBitTexelBits;
  const HelpAtlasUvRect& rect = tile.uv_rect;
  if (rect.u1 > image.width || rect.v1 > image.height ||
      rect.u1 - rect.u0 != per_halfword * kTileRowHalfwords ||
      rect.v1 - rect.v0 != kHelpAtlasTileHeight) {
    return std::unexpected(std::format("{}: tile {} lies outside its image",
                                       assets.atlas.id, tile.id));
  }
  TileWords words{};
  for (std::uint32_t row = 0; row < kHelpAtlasTileHeight; ++row) {
    const std::size_t line =
        static_cast<std::size_t>(rect.v0 + row) * image.width;
    for (std::size_t halfword = 0; halfword < kTileRowHalfwords; ++halfword) {
      std::uint32_t packed = 0;
      for (std::uint32_t texel = 0; texel < per_halfword; ++texel) {
        const std::size_t x = rect.u0 + (halfword * per_halfword) + texel;
        packed |= static_cast<std::uint32_t>(image.indices.at(line + x))
                  << (texel * texel_bits);
      }
      words.at((row * kTileRowHalfwords) + halfword) =
          static_cast<std::uint16_t>(packed);
    }
  }
  return words;
}

template <typename Words>
std::expected<void, std::string> Place(std::map<std::uint32_t, Words>& slots,
                                       std::uint32_t slot, const Words& words,
                                       std::string_view kind,
                                       std::string_view atlas) {
  const auto [placed, inserted] = slots.try_emplace(slot, words);
  if (!inserted && placed->second != words) {
    return std::unexpected(
        std::format("{}: {} {} differs from the same slot in another depth's "
                    "atlas; both atlases must hold the same HF1 data",
                    atlas, kind, slot));
  }
  return {};
}

std::expected<void, std::string> PlaceAtlas(
    const HelpAtlasAssets& assets, std::map<std::uint32_t, TileWords>& tiles,
    std::map<std::uint32_t, ClutColors>& cluts) {
  const HelpAtlasDocument& atlas = assets.atlas;
  for (const HelpAtlasTile& tile : atlas.tiles) {
    auto words = TileWordsOf(assets, tile);
    if (!words) return std::unexpected(words.error());
    if (auto placed = Place(tiles, tile.source_index, *words, "tile", atlas.id);
        !placed) {
      return placed;
    }
  }
  const auto& palettes = assets.image.image.palettes;
  if (palettes.size() != atlas.palettes.size()) {
    return std::unexpected(
        std::format("{}: the image has {} palette rows for {} bindings",
                    atlas.id, palettes.size(), atlas.palettes.size()));
  }
  for (std::size_t row = 0; row < atlas.palettes.size(); ++row) {
    const HelpAtlasPalette& binding = atlas.palettes.at(row);
    const std::vector<std::uint16_t>& colors = palettes.at(row);
    if (colors.size() != static_cast<std::size_t>(binding.source_clut_count) *
                             kHelpArtClutColors) {
      return std::unexpected(
          std::format("{}: palette row {} does not hold {} CLUTs", atlas.id,
                      row, binding.source_clut_count));
    }
    for (std::uint32_t clut = 0; clut < binding.source_clut_count; ++clut) {
      ClutColors words{};
      for (std::size_t color = 0; color < kHelpArtClutColors; ++color) {
        words.at(color) = colors.at((clut * kHelpArtClutColors) + color);
      }
      if (auto placed = Place(cluts, binding.source_clut_start + clut, words,
                              "CLUT", atlas.id);
          !placed) {
        return placed;
      }
    }
  }
  return {};
}
}  // namespace

std::expected<HelpArt, std::string> PackHelpArt(
    std::span<const HelpAtlasAssets> atlases) {
  std::map<std::uint32_t, TileWords> tiles;
  std::map<std::uint32_t, ClutColors> cluts;
  for (const HelpAtlasAssets& assets : atlases) {
    if (auto valid = ValidateHelpAtlasImage(assets.atlas, assets.image);
        !valid) {
      return std::unexpected(valid.error());
    }
    if (auto placed = PlaceAtlas(assets, tiles, cluts); !placed) {
      return std::unexpected(placed.error());
    }
  }
  HelpArt art;
  art.tiles.reserve(tiles.size());
  for (const auto& [slot, words] : tiles) {
    art.tiles.push_back({.slot = slot, .words = words});
  }
  art.cluts.reserve(cluts.size());
  for (const auto& [slot, colors] : cluts) {
    art.cluts.push_back({.slot = slot, .colors = colors});
  }
  return art;
}

std::expected<std::vector<HelpAtlasAssets>, std::string> LoadHelpAtlases(
    const DataStore& store, std::uint32_t topic) {
  const HelpTopicName name = HelpTopicNameOf(topic);
  if (name.slug.empty()) {
    return std::unexpected(
        std::format("manual topic {} is not one of topics 1 to {}", topic,
                    kHelpTopicCount));
  }
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected(std::format(
        "{} art: no conversion manifest is loaded; run VS.Extract", name.slug));
  }
  if (auto current = CheckRequiredConverters(
          *manifest, std::span(&kHelpAtlasConverter, 1));
      !current) {
    return std::unexpected(std::format("{} art: {}; rerun VS.Extract images",
                                       name.slug, current.error()));
  }
  std::vector<std::string> ids;
  for (const ImageDepth depth : kDepths) {
    std::string id = HelpAtlasImageId(topic, depth);
    if (manifest->Find(id) != nullptr) ids.push_back(std::move(id));
  }
  if (ids.empty()) return std::vector<HelpAtlasAssets>{};

  std::vector<ConversionRequirement> requirements;
  requirements.reserve(ids.size());
  for (const std::string& id : ids) {
    requirements.push_back({.id = id, .converter = kHelpAtlasConverter});
  }
  if (auto current = store.RequireConversionOutputs(requirements); !current) {
    return std::unexpected(
        std::format("{} art: {}", name.slug, current.error()));
  }
  std::vector<HelpAtlasAssets> atlases;
  atlases.reserve(ids.size());
  for (const std::string& id : ids) {
    auto assets = LoadHelpAtlasAssets(store.Root(), *manifest, id);
    if (!assets) {
      return std::unexpected(
          std::format("{} art: {}", name.slug, assets.error()));
    }
    atlases.push_back(std::move(*assets));
  }
  return atlases;
}

std::expected<HelpArt, std::string> LoadHelpArt(const DataStore& store,
                                                std::uint32_t topic) {
  auto atlases = LoadHelpAtlases(store, topic);
  if (!atlases) return std::unexpected(atlases.error());
  const HelpTopicName name = HelpTopicNameOf(topic);
  auto art = PackHelpArt(*atlases);
  if (!art) {
    return std::unexpected(std::format("{} art: {}", name.slug, art.error()));
  }
  return art;
}

}  // namespace VS::Content
