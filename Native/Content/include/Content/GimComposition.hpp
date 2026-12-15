#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"

namespace VS::Content {

inline constexpr std::string_view kGimAtlasDirectory = "textures/gim";
inline constexpr std::string_view kGimCompositionSchema = "vs.gim-composition";
inline constexpr std::uint32_t kGimCompositionSchemaVersion = 2;
inline constexpr std::string_view kGimCompositionSuffix = ".composition.json";
inline constexpr std::uint8_t kGimPagesPerStrip = 17;
inline constexpr std::uint8_t kGimPageBase = 2;
inline constexpr std::uint8_t kGimMaxPages = 7;
inline constexpr std::size_t kGimMaxCompositionCells = 1024;

enum class GimPaletteMode : std::uint8_t {
  kIndexed4Layer,
  kIndexed8Shared,
  kIndexed8Owned,
};

struct GimTileCell {
  bool empty = true;
  std::uint8_t page_offset = 0;
  std::uint8_t row = 0;
  std::uint8_t column = 0;
  // Original GIM tile word; native occupancy and atlas location are editable.
  std::uint16_t source_word = 0;

  bool operator==(const GimTileCell&) const = default;
};

struct GimCompositionLayer {
  std::string name;
  // Import provenance, not the native layer's presentation position.
  std::uint8_t source_layer_index = 0;
  GimPaletteMode source_palette_mode = GimPaletteMode::kIndexed4Layer;
  std::uint32_t table_offset_words = 0;
  GimPaletteMode palette_mode = GimPaletteMode::kIndexed4Layer;
  std::string image_id;
  std::uint8_t palette_row = 0;
  std::uint8_t columns = 0;
  std::uint8_t rows = 0;
  std::uint16_t backdrop_color_word = 0;
  std::vector<GimTileCell> cells;

  bool operator==(const GimCompositionLayer&) const = default;
};

struct GimCompositionDocument {
  std::string id;
  std::string display_name;
  std::string source;
  std::string source_sha256;
  std::uint64_t source_bytes = 0;
  // Source layout provenance; strip_rows/page_count describe the native atlas.
  std::uint32_t palette_offset_words = 0;
  std::uint32_t strips_offset_words = 0;
  std::uint16_t source_strip_word = 0;
  std::uint8_t strip_rows = 0;
  std::uint8_t page_count = 0;
  std::string indexed4_image_id;
  std::string indexed8_image_id;
  std::vector<GimCompositionLayer> layers;

  bool operator==(const GimCompositionDocument&) const = default;
};

struct GimCompositionAssets {
  GimCompositionDocument composition;
  ImageDocument indexed4;
  ImageDocument indexed8;
};

[[nodiscard]] std::string_view GimPaletteModeName(GimPaletteMode mode) noexcept;
[[nodiscard]] std::expected<GimPaletteMode, std::string> ParseGimPaletteMode(
    std::string_view name);
[[nodiscard]] std::expected<void, std::string> ValidateGimComposition(
    const GimCompositionDocument& composition);
[[nodiscard]] std::expected<void, std::string> ValidateGimCompositionImages(
    const GimCompositionDocument& composition,
    std::span<const ImageDocument> images);
[[nodiscard]] std::expected<void, std::string> ValidateGimCompositionImages(
    const GimCompositionDocument& composition, const ImageDocument& indexed4,
    const ImageDocument& indexed8);
[[nodiscard]] std::expected<std::string, std::string> WriteGimComposition(
    const GimCompositionDocument& composition);
[[nodiscard]] std::expected<GimCompositionDocument, std::string>
ReadGimComposition(std::span<const std::byte> bytes, std::string_view name);
[[nodiscard]] std::expected<GimCompositionDocument, std::string>
LoadGimComposition(const std::filesystem::path& root,
                   const ConversionManifest& manifest, std::string_view id);
[[nodiscard]] std::expected<GimCompositionAssets, std::string>
LoadGimCompositionAssets(const std::filesystem::path& root,
                         const ConversionManifest& manifest,
                         std::string_view id);

}  // namespace VS::Content
