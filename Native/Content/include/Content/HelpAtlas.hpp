#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {

inline constexpr std::string_view kHelpAtlasSchema = "vs.help-atlas";
inline constexpr std::uint32_t kHelpAtlasSchemaVersion = 1;
inline constexpr std::string_view kHelpAtlasSuffix = ".atlas.json";
inline constexpr std::uint32_t kHelpAtlasTilesPerRow = 48;
inline constexpr std::uint32_t kHelpAtlasTileHeight = 16;
inline constexpr std::uint32_t kHelpAtlasTileLimit = 768;
inline constexpr std::uint32_t kHelpTopicCount = 14;

// A manual topic's id segment and display title (topics 1 to 14). The slug is
// the topic list's string in MENUE.PRG's menu text table (module offset
// 0x2654) in lower case with hyphens. Out of range: empty.
struct HelpTopicName {
  std::string_view slug;
  std::string_view title;
};
[[nodiscard]] HelpTopicName HelpTopicNameOf(std::uint32_t topic) noexcept;

struct HelpAtlasUvRect {
  // Integer texel coordinates; divide u by atlas width and v by atlas height
  // for normalized texture coordinates.
  std::uint32_t u0 = 0;
  std::uint32_t v0 = 0;
  std::uint32_t u1 = 0;
  std::uint32_t v1 = 0;

  bool operator==(const HelpAtlasUvRect&) const = default;
};

struct HelpAtlasTile {
  std::string id;
  std::uint32_t source_index = 0;
  HelpAtlasUvRect uv_rect;

  bool operator==(const HelpAtlasTile&) const = default;
};

struct HelpAtlasPalette {
  std::string id;
  std::uint32_t row = 0;
  std::uint32_t source_clut_start = 0;
  std::uint32_t source_clut_count = 0;
  std::uint32_t entries = 0;

  bool operator==(const HelpAtlasPalette&) const = default;
};

struct HelpAtlasSpriteReference {
  std::string id;
  std::uint32_t source_record_index = 0;
  std::uint64_t source_record_byte_offset = 0;
  std::vector<std::string> tile_ids;

  bool operator==(const HelpAtlasSpriteReference&) const = default;
};

struct HelpAtlasDocument {
  std::string id;
  std::string image_id;
  JsonSource source;
  JsonSource context;
  ImageDepth depth = ImageDepth::kIndexed4;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t tile_width = 0;
  std::uint32_t tile_height = 0;
  std::uint32_t columns = 0;
  std::vector<HelpAtlasTile> tiles;
  std::vector<HelpAtlasPalette> palettes;
  std::vector<HelpAtlasSpriteReference> sprites;

  bool operator==(const HelpAtlasDocument&) const = default;
};

struct HelpAtlasAssets {
  HelpAtlasDocument atlas;
  ImageDocument image;
};

[[nodiscard]] std::string_view HelpAtlasDepthName(ImageDepth depth) noexcept;
// The ids a topic's atlas assigns: atlas.ui.help.<slug>.<depth>,
// image.ui.help.<slug>.<depth>, tile.ui.help.<slug>.<depth>.source-NNN,
// palette.ui.help.<slug>.<depth>.clut-NNN and
// sprite.ui.help.<slug>.illustration-NNN.
[[nodiscard]] std::string HelpAtlasId(std::uint32_t topic, ImageDepth depth);
[[nodiscard]] std::string HelpAtlasImageId(std::uint32_t topic,
                                           ImageDepth depth);
[[nodiscard]] std::string HelpAtlasTileId(std::uint32_t topic, ImageDepth depth,
                                          std::uint32_t source_index);
[[nodiscard]] std::string HelpAtlasPaletteId(std::uint32_t topic,
                                             ImageDepth depth,
                                             std::uint32_t source_clut);
[[nodiscard]] std::string HelpAtlasSpriteId(std::uint32_t topic,
                                            std::uint32_t record_index);
[[nodiscard]] std::expected<void, std::string> ValidateHelpAtlas(
    const HelpAtlasDocument& atlas);
[[nodiscard]] std::expected<void, std::string> ValidateHelpAtlasImage(
    const HelpAtlasDocument& atlas, const ImageDocument& image);
[[nodiscard]] std::expected<std::string, std::string> WriteHelpAtlas(
    const HelpAtlasDocument& atlas);
[[nodiscard]] std::expected<HelpAtlasDocument, std::string> ReadHelpAtlas(
    std::span<const std::byte> bytes, std::string_view name);
[[nodiscard]] std::expected<HelpAtlasDocument, std::string> LoadHelpAtlas(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view image_id);
[[nodiscard]] std::expected<HelpAtlasAssets, std::string> LoadHelpAtlasAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view image_id);

}  // namespace VS::Content
