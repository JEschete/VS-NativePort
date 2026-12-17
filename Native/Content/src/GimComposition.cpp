#include "Content/GimComposition.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/JsonText.hpp"
#include "Content/SplashImages.hpp"

namespace VS::Content {
namespace {

constexpr std::uint32_t kMaxGridCoordinate = 254;
constexpr std::uint32_t kMaxSourceLayer = 2;
constexpr std::uint32_t kMaxColorWord = 0xFFFF;
constexpr std::uint32_t kGimSectorBytes = 2048;
constexpr std::uint32_t kIndexed4PaletteRows = 4;
constexpr std::uint32_t kIndexed8SharedPaletteRows = 1;
constexpr std::uint32_t kIndexed8OwnedPaletteRows = 2;
constexpr std::uint32_t kIndexed4Width = 256;
constexpr std::uint32_t kIndexed8Width = 128;
constexpr std::uint32_t kTileWidth = 64;
constexpr std::uint32_t kTileHeight = 15;
constexpr std::uint32_t kAtlasCellColumns = 4;
constexpr std::uint32_t kMaxAtlasColumn = kAtlasCellColumns - 1;
// The atlas row field of a source tile word is five bits wide.
constexpr std::uint32_t kMaxAtlasRowField = 31;
constexpr std::uint32_t kMaxPaletteRow = kIndexed4PaletteRows - 1;
constexpr std::uint32_t kMaxByteValue = 0xFFU;
constexpr std::size_t kIndexed4PaletteColors = 16;
constexpr std::size_t kIndexed8PaletteColors = 256;

bool IsKnownMode(GimPaletteMode mode) {
  return mode == GimPaletteMode::kIndexed4Layer ||
         mode == GimPaletteMode::kIndexed8Shared ||
         mode == GimPaletteMode::kIndexed8Owned;
}

JsonDocument CellJson(const GimTileCell& cell, std::uint32_t index,
                      std::uint32_t columns) {
  JsonDocument atlas = nullptr;
  if (!cell.empty) {
    atlas = {{"page_offset", cell.page_offset},
             {"row", cell.row},
             {"column", cell.column}};
  }
  return {{"screen", {{"column", index % columns}, {"row", index / columns}}},
          {"atlas", std::move(atlas)},
          {"import_provenance", {{"source_word", cell.source_word}}}};
}

JsonDocument LayerJson(const GimCompositionLayer& layer) {
  JsonDocument cells = JsonDocument::array();
  for (std::size_t index = 0; index < layer.cells.size(); ++index) {
    cells.push_back(CellJson(layer.cells.at(index),
                             static_cast<std::uint32_t>(index), layer.columns));
  }
  return {
      {"name", layer.name},
      {"image", layer.image_id},
      {"palette_mode", GimPaletteModeName(layer.palette_mode)},
      {"palette_row", layer.palette_row},
      {"grid",
       {{"columns", layer.columns},
        {"rows", layer.rows},
        {"cell_width", kTileWidth},
        {"cell_height", kTileHeight}}},
      {"backdrop_color_word", layer.backdrop_color_word},
      {"cells", std::move(cells)},
      {"import_provenance",
       {{"source_layer_index", layer.source_layer_index},
        {"source_palette_mode", GimPaletteModeName(layer.source_palette_mode)},
        {"table_offset_words", layer.table_offset_words}}}};
}

struct LayerGrid {
  std::uint32_t columns = 0;
  std::uint32_t rows = 0;
};

std::expected<LayerGrid, std::string> ReadLayerGrid(
    const JsonMembers& dimensions) {
  if (auto valid =
          dimensions.Only({"columns", "rows", "cell_width", "cell_height"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto columns = dimensions.Unsigned("columns", kMaxByteValue);
  auto rows = dimensions.Unsigned("rows", kMaxByteValue);
  auto width = dimensions.Unsigned("cell_width", kTileWidth);
  auto height = dimensions.Unsigned("cell_height", kTileHeight);
  if (!columns) return std::unexpected(columns.error());
  if (!rows) return std::unexpected(rows.error());
  if (!width) return std::unexpected(width.error());
  if (!height) return std::unexpected(height.error());
  if (*width != kTileWidth || *height != kTileHeight) {
    return std::unexpected(
        std::format("{}: GIM tile dimensions must be {} by {}",
                    dimensions.Where("grid"), kTileWidth, kTileHeight));
  }
  return LayerGrid{.columns = static_cast<std::uint32_t>(*columns),
                   .rows = static_cast<std::uint32_t>(*rows)};
}

std::expected<void, std::string> ReadAtlasLocation(const JsonMembers& location,
                                                   GimTileCell& tile) {
  if (auto valid = location.Only({"page_offset", "row", "column"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto page_offset = location.Unsigned("page_offset", kGimMaxPages - 1);
  auto row = location.Unsigned("row", kMaxAtlasRowField);
  auto column = location.Unsigned("column", kMaxAtlasColumn);
  if (!page_offset) return std::unexpected(page_offset.error());
  if (!row) return std::unexpected(row.error());
  if (!column) return std::unexpected(column.error());
  tile.empty = false;
  tile.page_offset = static_cast<std::uint8_t>(*page_offset);
  tile.row = static_cast<std::uint8_t>(*row);
  tile.column = static_cast<std::uint8_t>(*column);
  return {};
}

std::expected<GimTileCell, std::string> ReadCell(const JsonDocument& json,
                                                 const std::string& cell_where,
                                                 std::size_t index,
                                                 std::uint32_t columns) {
  const JsonMembers cell(json, cell_where);
  if (auto valid = cell.Only({"screen", "atlas", "import_provenance"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto screen = cell.Get("screen");
  auto atlas = cell.Get("atlas");
  auto cell_origin = cell.Get("import_provenance");
  if (!screen) return std::unexpected(screen.error());
  if (!atlas) return std::unexpected(atlas.error());
  if (!cell_origin) return std::unexpected(cell_origin.error());

  const JsonMembers screen_position(**screen, cell.Where("screen"));
  if (auto valid = screen_position.Only({"column", "row"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto screen_column = screen_position.Unsigned("column", kMaxGridCoordinate);
  auto screen_row = screen_position.Unsigned("row", kMaxGridCoordinate);
  if (!screen_column) return std::unexpected(screen_column.error());
  if (!screen_row) return std::unexpected(screen_row.error());
  if (*screen_column != index % columns || *screen_row != index / columns) {
    return std::unexpected(std::format(
        "{}: cells must be in row-major screen order", cell.Where("screen")));
  }

  const JsonMembers source(**cell_origin, cell.Where("import_provenance"));
  if (auto valid = source.Only({"source_word"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto source_word = source.Unsigned("source_word", kMaxColorWord);
  if (!source_word) return std::unexpected(source_word.error());
  GimTileCell tile{.source_word = static_cast<std::uint16_t>(*source_word)};
  if (!(**atlas).is_null()) {
    const JsonMembers location(**atlas, cell.Where("atlas"));
    if (auto read = ReadAtlasLocation(location, tile); !read) {
      return std::unexpected(read.error());
    }
  }
  return tile;
}

struct LayerOrigin {
  std::uint8_t source_index = 0;
  GimPaletteMode source_mode{};
  std::uint32_t table_offset_words = 0;
};

std::expected<LayerOrigin, std::string> ReadLayerOrigin(
    const JsonMembers& origin) {
  if (auto valid = origin.Only(
          {"source_layer_index", "source_palette_mode", "table_offset_words"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto source_index = origin.Unsigned("source_layer_index", kMaxSourceLayer);
  auto source_mode_name = origin.String("source_palette_mode");
  auto table_offset = origin.Unsigned(
      "table_offset_words", std::numeric_limits<std::uint32_t>::max());
  if (!source_index) return std::unexpected(source_index.error());
  if (!source_mode_name) return std::unexpected(source_mode_name.error());
  if (!table_offset) return std::unexpected(table_offset.error());
  auto source_mode = ParseGimPaletteMode(*source_mode_name);
  if (!source_mode) return std::unexpected(source_mode.error());
  return LayerOrigin{
      .source_index = static_cast<std::uint8_t>(*source_index),
      .source_mode = *source_mode,
      .table_offset_words = static_cast<std::uint32_t>(*table_offset)};
}

// The layer's cells, one per grid position in row-major screen order.
std::expected<std::vector<GimTileCell>, std::string> ReadCells(
    const JsonMembers& members, const JsonDocument& cells, LayerGrid grid) {
  if (!cells.is_array()) {
    return std::unexpected(members.Where("cells") + ": expected an array");
  }
  const std::size_t expected_cells = std::size_t{grid.columns} * grid.rows;
  if (expected_cells > kGimMaxCompositionCells ||
      cells.size() != expected_cells) {
    return std::unexpected(std::format(
        "{}: expected {} cells for a {} by {} grid", members.Where("cells"),
        expected_cells, grid.columns, grid.rows));
  }
  std::vector<GimTileCell> tiles;
  tiles.reserve(expected_cells);
  for (std::size_t index = 0; index < expected_cells; ++index) {
    const std::string cell_where =
        std::format("{}[{}]", members.Where("cells"), index);
    auto tile = ReadCell(cells.at(index), cell_where, index, grid.columns);
    if (!tile) return std::unexpected(tile.error());
    tiles.push_back(*tile);
  }
  return tiles;
}

std::expected<GimCompositionLayer, std::string> ReadLayer(
    const JsonDocument& json, std::string where) {
  const JsonMembers members(json, where);
  if (auto valid =
          members.Only({"name", "image", "palette_mode", "palette_row", "grid",
                        "backdrop_color_word", "cells", "import_provenance"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto name = members.String("name");
  auto image = members.String("image");
  auto mode_name = members.String("palette_mode");
  auto palette_row = members.Unsigned("palette_row", kMaxPaletteRow);
  auto grid = members.Get("grid");
  auto backdrop = members.Unsigned("backdrop_color_word", kMaxColorWord);
  auto cells = members.Get("cells");
  auto provenance = members.Get("import_provenance");
  if (!name) return std::unexpected(name.error());
  if (!image) return std::unexpected(image.error());
  if (!mode_name) return std::unexpected(mode_name.error());
  if (!palette_row) return std::unexpected(palette_row.error());
  if (!grid) return std::unexpected(grid.error());
  if (!backdrop) return std::unexpected(backdrop.error());
  if (!cells) return std::unexpected(cells.error());
  if (!provenance) return std::unexpected(provenance.error());
  auto mode = ParseGimPaletteMode(*mode_name);
  if (!mode) return std::unexpected(mode.error());

  auto dimensions = ReadLayerGrid(JsonMembers(**grid, members.Where("grid")));
  if (!dimensions) return std::unexpected(dimensions.error());
  auto origin = ReadLayerOrigin(
      JsonMembers(**provenance, members.Where("import_provenance")));
  if (!origin) return std::unexpected(origin.error());
  auto tiles = ReadCells(members, **cells, *dimensions);
  if (!tiles) return std::unexpected(tiles.error());
  return GimCompositionLayer{
      .name = std::move(*name),
      .source_layer_index = origin->source_index,
      .source_palette_mode = origin->source_mode,
      .table_offset_words = origin->table_offset_words,
      .palette_mode = *mode,
      .image_id = std::move(*image),
      .palette_row = static_cast<std::uint8_t>(*palette_row),
      .columns = static_cast<std::uint8_t>(dimensions->columns),
      .rows = static_cast<std::uint8_t>(dimensions->rows),
      .backdrop_color_word = static_cast<std::uint16_t>(*backdrop),
      .cells = std::move(*tiles)};
}

std::expected<void, std::string> ValidateSourceOffsets(
    const GimCompositionDocument& composition) {
  const std::uint32_t strip_blocks = composition.source_strip_word >> 8U;
  const std::uint64_t expected_strips =
      std::uint64_t{composition.palette_offset_words} +
      (std::uint64_t{strip_blocks} * 16U);
  const std::uint64_t padded_words =
      ((composition.source_bytes / kGimSectorBytes) +
       (composition.source_bytes % kGimSectorBytes != 0)) *
      (kGimSectorBytes / sizeof(std::uint16_t));
  const bool owned_palette = std::ranges::any_of(
      composition.layers, [](const GimCompositionLayer& layer) {
        return layer.source_palette_mode == GimPaletteMode::kIndexed8Owned;
      });
  const std::uint64_t palette_end =
      std::uint64_t{composition.palette_offset_words} +
      (owned_palette ? 576U : 320U);
  const std::uint32_t source_strip_rows = composition.source_strip_word & 0xFFU;
  const std::uint64_t source_strips_end =
      std::uint64_t{composition.strips_offset_words} +
      (std::uint64_t{source_strip_rows} * 15U * 64U);
  if (expected_strips != composition.strips_offset_words ||
      palette_end > padded_words || source_strips_end > padded_words) {
    return std::unexpected(composition.id +
                           ": source offsets exceed the sector-rounded file");
  }
  return {};
}

std::expected<void, std::string> ValidateLayerCells(
    const GimCompositionDocument& composition, const GimCompositionLayer& layer,
    const std::string& where) {
  const bool indexed4 = layer.palette_mode == GimPaletteMode::kIndexed4Layer;
  for (std::size_t cell_index = 0; cell_index < layer.cells.size();
       ++cell_index) {
    const GimTileCell& cell = layer.cells.at(cell_index);
    const std::string cell_where = std::format("{} cell {}", where, cell_index);
    if (cell.empty) continue;
    const std::uint32_t sampled_page =
        std::uint32_t{cell.page_offset} +
        (indexed4 ? 0U : std::uint32_t{cell.column} / 2U);
    const std::uint32_t first_row = sampled_page * kGimPagesPerStrip;
    const std::uint32_t remaining = composition.strip_rows > first_row
                                        ? composition.strip_rows - first_row
                                        : 0;
    const std::uint32_t valid_rows =
        std::min<std::uint32_t>(kGimPagesPerStrip, remaining);
    if (cell.page_offset >= composition.page_count ||
        sampled_page >= composition.page_count || cell.row >= valid_rows ||
        cell.column >= kAtlasCellColumns) {
      return std::unexpected(std::format(
          "{}: atlas cell ({}, {}, {}) is outside the {} page rows", cell_where,
          cell.page_offset, cell.row, cell.column, valid_rows));
    }
  }
  return {};
}

}  // namespace

std::string_view GimPaletteModeName(GimPaletteMode mode) noexcept {
  switch (mode) {
    case GimPaletteMode::kIndexed4Layer:
      return "indexed4-layer";
    case GimPaletteMode::kIndexed8Shared:
      return "indexed8-shared";
    case GimPaletteMode::kIndexed8Owned:
      return "indexed8-owned";
  }
  return "unknown";
}

std::expected<GimPaletteMode, std::string> ParseGimPaletteMode(
    std::string_view name) {
  if (name == "indexed4-layer") return GimPaletteMode::kIndexed4Layer;
  if (name == "indexed8-shared") return GimPaletteMode::kIndexed8Shared;
  if (name == "indexed8-owned") return GimPaletteMode::kIndexed8Owned;
  return std::unexpected(std::format("unknown GIM palette mode '{}'", name));
}

std::expected<void, std::string> ValidateGimComposition(
    const GimCompositionDocument& composition) {
  if (!IsValidAssetId(composition.id)) {
    return std::unexpected(
        std::format("invalid GIM asset id '{}'", composition.id));
  }
  if (composition.display_name.empty()) {
    return std::unexpected(composition.id + ": display name is empty");
  }
  if (!IsDataRelativePath(composition.source) ||
      !IsLowercaseSha256(composition.source_sha256) ||
      composition.source_bytes == 0 ||
      composition.source_bytes > std::numeric_limits<std::uint32_t>::max()) {
    return std::unexpected(composition.id +
                           ": invalid source path, hash or byte length");
  }
  if (!IsContentId(composition.indexed4_image_id) ||
      !IsContentId(composition.indexed8_image_id) ||
      !composition.indexed4_image_id.starts_with("image.gim.") ||
      !composition.indexed8_image_id.starts_with("image.gim.") ||
      composition.indexed4_image_id == composition.indexed8_image_id) {
    return std::unexpected(composition.id + ": indexed atlas ids are invalid");
  }
  if (composition.strip_rows >
          std::uint32_t{kGimMaxPages} * kGimPagesPerStrip ||
      composition.page_count > kGimMaxPages ||
      composition.page_count !=
          (composition.strip_rows + kGimPagesPerStrip - 1) /
              kGimPagesPerStrip) {
    return std::unexpected(composition.id +
                           ": strip row and page counts disagree");
  }
  if (auto valid = ValidateSourceOffsets(composition); !valid) {
    return valid;
  }
  if (composition.layers.empty() ||
      composition.layers.size() > kMaxSourceLayer + 1) {
    return std::unexpected(composition.id + ": expected one to three layers");
  }
  for (std::size_t index = 0; index < composition.layers.size(); ++index) {
    const GimCompositionLayer& layer = composition.layers.at(index);
    const std::string where = std::format("{} layer {}", composition.id, index);
    if (layer.name.empty() || !IsContentId(layer.image_id) ||
        layer.source_layer_index > kMaxSourceLayer || layer.columns == 0 ||
        layer.rows == 0 ||
        std::size_t{layer.columns} * layer.rows > kGimMaxCompositionCells ||
        layer.cells.size() != std::size_t{layer.columns} * layer.rows ||
        !IsKnownMode(layer.palette_mode) ||
        !IsKnownMode(layer.source_palette_mode)) {
      return std::unexpected(where + ": invalid name, grid, image or mode");
    }
    const bool indexed4 = layer.palette_mode == GimPaletteMode::kIndexed4Layer;
    const std::string_view expected_image = indexed4
                                                ? composition.indexed4_image_id
                                                : composition.indexed8_image_id;
    if (layer.image_id != expected_image) {
      return std::unexpected(where + ": atlas disagrees with its palette mode");
    }
    if (layer.palette_mode != GimPaletteMode::kIndexed4Layer &&
        layer.palette_row !=
            (layer.palette_mode == GimPaletteMode::kIndexed8Owned ? 1 : 0)) {
      return std::unexpected(where +
                             ": 8-bit palette row disagrees with its mode");
    }
    if (auto valid = ValidateLayerCells(composition, layer, where); !valid) {
      return valid;
    }
  }
  return {};
}

std::expected<void, std::string> ValidateGimCompositionImages(
    const GimCompositionDocument& composition,
    std::span<const ImageDocument> images) {
  if (auto valid = ValidateGimComposition(composition); !valid) {
    return valid;
  }
  const ImageDocument* indexed4 = nullptr;
  const ImageDocument* indexed8 = nullptr;
  for (const ImageDocument& image : images) {
    if (image.id == composition.indexed4_image_id) indexed4 = &image;
    if (image.id == composition.indexed8_image_id) indexed8 = &image;
  }
  if (indexed4 == nullptr || indexed8 == nullptr) {
    return std::unexpected(composition.id +
                           ": one or both atlas images are missing");
  }
  return ValidateGimCompositionImages(composition, *indexed4, *indexed8);
}

std::expected<void, std::string> ValidateGimCompositionImages(
    const GimCompositionDocument& composition, const ImageDocument& indexed4,
    const ImageDocument& indexed8) {
  if (auto valid = ValidateGimComposition(composition); !valid) {
    return valid;
  }
  if (indexed4.id != composition.indexed4_image_id ||
      indexed8.id != composition.indexed8_image_id) {
    return std::unexpected(composition.id +
                           ": atlas image ids do not match the composition");
  }
  const std::uint32_t page_columns =
      std::max<std::uint32_t>(1, composition.page_count);
  const bool owned_palette = std::ranges::any_of(
      composition.layers, [](const GimCompositionLayer& layer) {
        return layer.palette_mode == GimPaletteMode::kIndexed8Owned;
      });
  const std::uint32_t height = std::max<std::uint32_t>(
      kTileHeight,
      std::min<std::uint32_t>(composition.strip_rows, kGimPagesPerStrip) *
          kTileHeight);
  const auto check =
      [&](const ImageDocument& image, ImageDepth depth,
          std::uint32_t page_width,
          std::uint32_t palette_rows) -> std::expected<void, std::string> {
    if (image.image.depth != depth ||
        image.image.width != page_width * page_columns ||
        image.image.height != height ||
        image.image.palettes.size() != palette_rows ||
        image.provenance.source != composition.source ||
        image.provenance.source_sha256 != composition.source_sha256 ||
        image.provenance.offset !=
            std::uint64_t{composition.strips_offset_words} *
                sizeof(std::uint16_t)) {
      return std::unexpected(std::format(
          "{}: image dimensions, palettes or provenance disagree with {}",
          image.id, composition.id));
    }
    if (auto valid = ValidateImage(image.image); !valid) {
      return std::unexpected(std::format("{}: {}", image.id, valid.error()));
    }
    return {};
  };
  if (auto valid = check(indexed4, ImageDepth::kIndexed4, kIndexed4Width,
                         kIndexed4PaletteRows);
      !valid) {
    return valid;
  }
  if (auto valid = check(indexed8, ImageDepth::kIndexed8, kIndexed8Width,
                         owned_palette ? kIndexed8OwnedPaletteRows
                                       : kIndexed8SharedPaletteRows);
      !valid) {
    return valid;
  }
  if (std::ranges::any_of(indexed4.image.palettes,
                          [](const auto& palette) {
                            return palette.size() != kIndexed4PaletteColors;
                          }) ||
      std::ranges::any_of(indexed8.image.palettes, [](const auto& palette) {
        return palette.size() != kIndexed8PaletteColors;
      })) {
    return std::unexpected(composition.id +
                           ": atlas palette entries are incomplete");
  }
  if (PackedWords(indexed4.image) != PackedWords(indexed8.image)) {
    return std::unexpected(composition.id +
                           ": indexed atlases do not share source texels");
  }
  for (std::size_t index = 0; index < composition.layers.size(); ++index) {
    const GimCompositionLayer& layer = composition.layers.at(index);
    const auto& palettes = layer.palette_mode == GimPaletteMode::kIndexed4Layer
                               ? indexed4.image.palettes
                               : indexed8.image.palettes;
    if (layer.palette_row >= palettes.size()) {
      return std::unexpected(std::format(
          "{} layer {}: palette row {} is outside the {} rows", composition.id,
          index, layer.palette_row, palettes.size()));
    }
    if (palettes.at(layer.palette_row).front() != layer.backdrop_color_word) {
      return std::unexpected(std::format(
          "{} layer {}: backdrop color disagrees with palette row {}",
          composition.id, index, layer.palette_row));
    }
  }
  return {};
}

std::expected<std::string, std::string> WriteGimComposition(
    const GimCompositionDocument& composition) {
  if (auto valid = ValidateGimComposition(composition); !valid) {
    return std::unexpected(valid.error());
  }
  JsonDocument layers = JsonDocument::array();
  for (const GimCompositionLayer& layer : composition.layers) {
    layers.push_back(LayerJson(layer));
  }
  JsonDocument document{
      {"schema", kGimCompositionSchema},
      {"schema_version", kGimCompositionSchemaVersion},
      {"id", composition.id},
      {"display_name", composition.display_name},
      {"source",
       {{"path", composition.source}, {"sha256", composition.source_sha256}}},
      {"source_bytes", composition.source_bytes},
      {"atlas",
       {{"indexed4_image", composition.indexed4_image_id},
        {"indexed8_image", composition.indexed8_image_id},
        {"strip_rows", composition.strip_rows},
        {"page_count", composition.page_count},
        {"page_rows", kGimPagesPerStrip},
        {"base_page", kGimPageBase}}},
      {"layers", std::move(layers)},
      {"import_provenance",
       {{"palette_offset_words", composition.palette_offset_words},
        {"strips_offset_words", composition.strips_offset_words},
        {"source_strip_word", composition.source_strip_word}}}};
  return FormatJsonText(document);
}

namespace {

struct AtlasFields {
  std::string indexed4;
  std::string indexed8;
  std::uint8_t strip_rows = 0;
  std::uint8_t page_count = 0;
};

std::expected<AtlasFields, std::string> ReadAtlasFields(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers atlas_members(json, where);
  if (auto valid =
          atlas_members.Only({"indexed4_image", "indexed8_image", "strip_rows",
                              "page_count", "page_rows", "base_page"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto indexed4 = atlas_members.String("indexed4_image");
  auto indexed8 = atlas_members.String("indexed8_image");
  auto strip_rows = atlas_members.Unsigned("strip_rows", kMaxByteValue);
  auto page_count = atlas_members.Unsigned("page_count", kGimMaxPages);
  auto page_rows = atlas_members.Unsigned("page_rows", kGimPagesPerStrip);
  auto base_page = atlas_members.Unsigned("base_page", kGimPageBase);
  if (!indexed4) return std::unexpected(indexed4.error());
  if (!indexed8) return std::unexpected(indexed8.error());
  if (!strip_rows) return std::unexpected(strip_rows.error());
  if (!page_count) return std::unexpected(page_count.error());
  if (!page_rows) return std::unexpected(page_rows.error());
  if (!base_page) return std::unexpected(base_page.error());
  if (*page_rows != kGimPagesPerStrip || *base_page != kGimPageBase) {
    return std::unexpected(where + ": unsupported page layout");
  }
  return AtlasFields{.indexed4 = std::move(*indexed4),
                     .indexed8 = std::move(*indexed8),
                     .strip_rows = static_cast<std::uint8_t>(*strip_rows),
                     .page_count = static_cast<std::uint8_t>(*page_count)};
}

struct ImportOrigin {
  std::uint32_t palette_offset_words = 0;
  std::uint32_t strips_offset_words = 0;
  std::uint16_t source_strip_word = 0;
};

std::expected<ImportOrigin, std::string> ReadImportOrigin(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers origin(json, where);
  if (auto valid = origin.Only(
          {"palette_offset_words", "strips_offset_words", "source_strip_word"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto palette_offset = origin.Unsigned(
      "palette_offset_words", std::numeric_limits<std::uint32_t>::max());
  auto strips_offset = origin.Unsigned(
      "strips_offset_words", std::numeric_limits<std::uint32_t>::max());
  auto source_strip_word = origin.Unsigned("source_strip_word", kMaxColorWord);
  if (!palette_offset) return std::unexpected(palette_offset.error());
  if (!strips_offset) return std::unexpected(strips_offset.error());
  if (!source_strip_word) return std::unexpected(source_strip_word.error());
  return ImportOrigin{
      .palette_offset_words = static_cast<std::uint32_t>(*palette_offset),
      .strips_offset_words = static_cast<std::uint32_t>(*strips_offset),
      .source_strip_word = static_cast<std::uint16_t>(*source_strip_word)};
}

struct SourceFields {
  std::string path;
  std::string sha256;
};

std::expected<SourceFields, std::string> ReadSourceFields(
    const JsonMembers& source) {
  if (auto valid = source.Only({"path", "sha256"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto path = source.String("path");
  auto sha256 = source.String("sha256");
  if (!path) return std::unexpected(path.error());
  if (!sha256) return std::unexpected(sha256.error());
  return SourceFields{.path = std::move(*path), .sha256 = std::move(*sha256)};
}

std::expected<void, std::string> ReadLayers(const JsonDocument& layers,
                                            std::string_view name,
                                            GimCompositionDocument& out) {
  out.layers.reserve(layers.size());
  for (std::size_t index = 0; index < layers.size(); ++index) {
    auto layer =
        ReadLayer(layers.at(index), std::format("{}.layers[{}]", name, index));
    if (!layer) return std::unexpected(layer.error());
    out.layers.push_back(std::move(*layer));
  }
  return {};
}

}  // namespace

std::expected<GimCompositionDocument, std::string> ReadGimComposition(
    std::span<const std::byte> bytes, std::string_view name) {
  auto parsed = ParseJsonText(bytes, name);
  if (!parsed) return std::unexpected(parsed.error());
  const JsonMembers members(*parsed, std::string(name));
  if (auto valid = members.Only({"schema", "schema_version", "id",
                                 "display_name", "source", "source_bytes",
                                 "atlas", "layers", "import_provenance"});
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto schema = CheckJsonSchema(members, name, kGimCompositionSchema,
                                    kGimCompositionSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto id = members.String("id");
  auto display_name = members.String("display_name");
  auto source = members.Get("source");
  auto source_bytes = members.Unsigned(
      "source_bytes", std::numeric_limits<std::uint64_t>::max());
  auto atlas = members.Get("atlas");
  auto layers = members.Get("layers");
  auto provenance = members.Get("import_provenance");
  if (!id) return std::unexpected(id.error());
  if (!display_name) return std::unexpected(display_name.error());
  if (!source) return std::unexpected(source.error());
  if (!source_bytes) return std::unexpected(source_bytes.error());
  if (!atlas) return std::unexpected(atlas.error());
  if (!layers) return std::unexpected(layers.error());
  if (!provenance) return std::unexpected(provenance.error());
  auto source_fields =
      ReadSourceFields(JsonMembers(**source, members.Where("source")));
  if (!source_fields) return std::unexpected(source_fields.error());

  auto atlas_fields = ReadAtlasFields(**atlas, members.Where("atlas"));
  if (!atlas_fields) return std::unexpected(atlas_fields.error());
  if (!(**layers).is_array()) {
    return std::unexpected(members.Where("layers") + ": expected an array");
  }

  auto origin =
      ReadImportOrigin(**provenance, members.Where("import_provenance"));
  if (!origin) return std::unexpected(origin.error());

  GimCompositionDocument composition{
      .id = std::move(*id),
      .display_name = std::move(*display_name),
      .source = std::move(source_fields->path),
      .source_sha256 = std::move(source_fields->sha256),
      .source_bytes = *source_bytes,
      .palette_offset_words = origin->palette_offset_words,
      .strips_offset_words = origin->strips_offset_words,
      .source_strip_word = origin->source_strip_word,
      .strip_rows = atlas_fields->strip_rows,
      .page_count = atlas_fields->page_count,
      .indexed4_image_id = std::move(atlas_fields->indexed4),
      .indexed8_image_id = std::move(atlas_fields->indexed8),
      .layers = {}};
  if (auto read = ReadLayers(**layers, name, composition); !read) {
    return std::unexpected(read.error());
  }
  if (auto valid = ValidateGimComposition(composition); !valid) {
    return std::unexpected(std::format("{}: {}", name, valid.error()));
  }
  return composition;
}

std::expected<GimCompositionDocument, std::string> LoadGimComposition(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view id) {
  if (!IsValidAssetId(id)) {
    return std::unexpected(std::format("invalid GIM asset id '{}'", id));
  }
  const ConversionOutput* output = manifest.Find(id);
  if (output == nullptr) output = manifest.Find(CanonicalSplashImageId(id));
  if (output == nullptr || output->converter != kGimCompositionConverter.name ||
      !output->alias_of.empty()) {
    return std::unexpected(
        std::format("no native GIM composition is registered for '{}'", id));
  }
  std::string path;
  for (const std::string& file : output->files) {
    if (!file.ends_with(kGimCompositionSuffix)) continue;
    if (!path.empty()) {
      return std::unexpected(std::format("{} lists multiple compositions", id));
    }
    path = file;
  }
  if (path.empty()) {
    return std::unexpected(std::format("{} lists no GIM composition file", id));
  }
  const ImageFileReader read = DirectoryFileReader(root);
  auto bytes = read(path);
  if (!bytes) {
    return std::unexpected(std::format("{}: cannot read {}", id, path));
  }
  auto composition = ReadGimComposition(std::as_bytes(std::span(*bytes)), path);
  if (!composition) return composition;
  if (composition->id != output->id || composition->source != output->source ||
      composition->source_sha256 != output->source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", path));
  }
  return composition;
}

std::expected<GimCompositionAssets, std::string> LoadGimCompositionAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view id) {
  auto composition = LoadGimComposition(root, manifest, id);
  if (!composition) return std::unexpected(composition.error());
  auto indexed4 =
      LoadConvertedImageById(root, manifest, composition->indexed4_image_id);
  if (!indexed4) return std::unexpected(indexed4.error());
  auto indexed8 =
      LoadConvertedImageById(root, manifest, composition->indexed8_image_id);
  if (!indexed8) return std::unexpected(indexed8.error());
  if (auto valid =
          ValidateGimCompositionImages(*composition, *indexed4, *indexed8);
      !valid) {
    return std::unexpected(valid.error());
  }
  return GimCompositionAssets{.composition = std::move(*composition),
                              .indexed4 = std::move(*indexed4),
                              .indexed8 = std::move(*indexed8)};
}

}  // namespace VS::Content
