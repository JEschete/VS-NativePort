#include "Content/HelpAtlas.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/NativeImage.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kHelpPrefix = "SMALL/HELP";
constexpr auto kContextRole = "HF0 sprite references and palette bindings";
constexpr std::uint32_t kHelpClutLimit = 256;
constexpr std::uint32_t kHelpFourBitTileWidth = 16;
constexpr std::uint32_t kHelpEightBitTileWidth = 8;
constexpr std::uint32_t kHelpAssetHeaderBytes = 8;
constexpr std::uint32_t kFourBitEntries = 16;
constexpr std::uint32_t kEightBitEntries = 256;
constexpr std::uint32_t kEightBitCluts = kEightBitEntries / kFourBitEntries;
// The first HF0 illustration record follows the page's 16-byte header.
constexpr std::uint64_t kFirstRecordOffset = 16;
// An HF0 record index is a signed halfword.
using RecordIndexLimits = std::numeric_limits<std::int16_t>;
constexpr std::uint64_t kRecordIndexLimit = RecordIndexLimits::max();
// The widest atlas: a full row of 4-bit tiles, with as many rows as the tile
// limit fills.
using AtlasExtent = std::uint64_t;
constexpr AtlasExtent kRowTiles = kHelpAtlasTilesPerRow;
constexpr AtlasExtent kAtlasTileRows = kHelpAtlasTileLimit / kRowTiles;
constexpr AtlasExtent kAtlasWidthLimit = kRowTiles * kHelpFourBitTileWidth;
constexpr AtlasExtent kAtlasHeightLimit = kAtlasTileRows * kHelpAtlasTileHeight;

constexpr std::array<HelpTopicName, kHelpTopicCount> kTopicNames{{
    {.slug = "basic-controls", .title = "Basic Controls"},
    {.slug = "game-modes", .title = "Game Modes"},
    {.slug = "status", .title = "Status"},
    {.slug = "damage-effects", .title = "Damage Effects"},
    {.slug = "risk-effects", .title = "Risk Effects"},
    {.slug = "learning-magic", .title = "Learning Magic"},
    {.slug = "chain-abilities", .title = "Chain Abilities"},
    {.slug = "defense-abilities", .title = "Defense Abilities"},
    {.slug = "break-arts", .title = "Break Arts"},
    {.slug = "puzzle-cubes", .title = "Puzzle Cubes"},
    {.slug = "arms-and-armor", .title = "Arms and Armor"},
    {.slug = "simple-map", .title = "Simple Map"},
    {.slug = "area-map", .title = "Area Map"},
    {.slug = "read-me", .title = "Read Me"},
}};

std::expected<std::uint32_t, std::string> TopicOf(std::string_view path,
                                                  std::string_view extension) {
  if (!path.starts_with(kHelpPrefix) ||
      path.size() != kHelpPrefix.size() + 2 + extension.size() ||
      !path.ends_with(extension)) {
    return std::unexpected(
        std::format("{}: expected a HELP01 through HELP14 resource", path));
  }
  const std::string_view number = path.substr(kHelpPrefix.size(), 2);
  std::uint32_t topic = 0;
  const auto [end, error] =
      std::from_chars(number.data(), number.data() + number.size(), topic);
  if (error != std::errc() || end != number.data() + number.size() ||
      topic == 0 || topic > kHelpTopicCount) {
    return std::unexpected(
        std::format("{}: expected a HELP01 through HELP14 resource", path));
  }
  return topic;
}

std::string_view SlugOf(std::uint32_t topic) {
  return HelpTopicNameOf(topic).slug;
}

std::expected<HelpAtlasUvRect, std::string> ReadUvRect(const JsonDocument& json,
                                                       std::string where) {
  const JsonMembers members(json, std::move(where));
  if (auto valid = members.Only({"u0", "v0", "u1", "v1"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto u0 = members.Unsigned("u0", std::numeric_limits<std::uint32_t>::max());
  auto v0 = members.Unsigned("v0", std::numeric_limits<std::uint32_t>::max());
  auto u1 = members.Unsigned("u1", std::numeric_limits<std::uint32_t>::max());
  auto v1 = members.Unsigned("v1", std::numeric_limits<std::uint32_t>::max());
  if (!u0) return std::unexpected(u0.error());
  if (!v0) return std::unexpected(v0.error());
  if (!u1) return std::unexpected(u1.error());
  if (!v1) return std::unexpected(v1.error());
  return HelpAtlasUvRect{.u0 = static_cast<std::uint32_t>(*u0),
                         .v0 = static_cast<std::uint32_t>(*v0),
                         .u1 = static_cast<std::uint32_t>(*u1),
                         .v1 = static_cast<std::uint32_t>(*v1)};
}

std::expected<JsonSource, std::string> ReadSource(const JsonDocument& json,
                                                  std::string where) {
  const JsonMembers members(json, where);
  if (auto valid = members.Only({"path", "sha256"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto path = members.String("path");
  auto hash = members.String("sha256");
  if (!path) return std::unexpected(path.error());
  if (!hash) return std::unexpected(hash.error());
  return JsonSource{.source = std::move(*path),
                    .source_sha256 = std::move(*hash)};
}

std::expected<ImageDepth, std::string> ParseDepth(std::string_view name) {
  if (name == "indexed4") return ImageDepth::kIndexed4;
  if (name == "indexed8") return ImageDepth::kIndexed8;
  return std::unexpected(std::format("unknown help atlas depth '{}'", name));
}

std::expected<HelpAtlasTile, std::string> ReadTile(const JsonDocument& json,
                                                   std::string where) {
  const JsonMembers members(json, where);
  if (auto valid = members.Only({"id", "source_index", "uv_rect"}); !valid) {
    return std::unexpected(valid.error());
  }
  auto id = members.String("id");
  auto source_index = members.Unsigned("source_index", kHelpAtlasTileLimit - 1);
  auto uv = members.Get("uv_rect");
  if (!id) return std::unexpected(id.error());
  if (!source_index) return std::unexpected(source_index.error());
  if (!uv) return std::unexpected(uv.error());
  auto rect = ReadUvRect(**uv, members.Where("uv_rect"));
  if (!rect) return std::unexpected(rect.error());
  return HelpAtlasTile{
      .id = std::move(*id),
      .source_index = static_cast<std::uint32_t>(*source_index),
      .uv_rect = *rect};
}

std::expected<HelpAtlasPalette, std::string> ReadPalette(
    const JsonDocument& json, std::string where) {
  const JsonMembers members(json, where);
  if (auto valid = members.Only(
          {"id", "row", "source_clut_start", "source_clut_count", "entries"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto id = members.String("id");
  auto row = members.Unsigned("row", kHelpClutLimit - 1);
  auto source_start = members.Unsigned("source_clut_start", kHelpClutLimit - 1);
  auto source_count = members.Unsigned("source_clut_count", kEightBitCluts);
  auto entries = members.Unsigned("entries", kEightBitEntries);
  if (!id) return std::unexpected(id.error());
  if (!row) return std::unexpected(row.error());
  if (!source_start) return std::unexpected(source_start.error());
  if (!source_count) return std::unexpected(source_count.error());
  if (!entries) return std::unexpected(entries.error());
  return HelpAtlasPalette{
      .id = std::move(*id),
      .row = static_cast<std::uint32_t>(*row),
      .source_clut_start = static_cast<std::uint32_t>(*source_start),
      .source_clut_count = static_cast<std::uint32_t>(*source_count),
      .entries = static_cast<std::uint32_t>(*entries)};
}

std::expected<HelpAtlasSpriteReference, std::string> ReadSprite(
    const JsonDocument& json, std::string where) {
  const JsonMembers members(json, where);
  if (auto valid = members.Only({"id", "source_record_index",
                                 "source_record_byte_offset", "tile_ids"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto id = members.String("id");
  auto record_index =
      members.Unsigned("source_record_index", kRecordIndexLimit);
  auto record_offset = members.Unsigned(
      "source_record_byte_offset", std::numeric_limits<std::uint64_t>::max());
  auto tile_ids = members.Get("tile_ids");
  if (!id) return std::unexpected(id.error());
  if (!record_index) return std::unexpected(record_index.error());
  if (!record_offset) return std::unexpected(record_offset.error());
  if (!tile_ids) return std::unexpected(tile_ids.error());
  if (!(**tile_ids).is_array()) {
    return std::unexpected(members.Where("tile_ids") + ": expected an array");
  }
  if ((**tile_ids).empty() || (**tile_ids).size() > kHelpAtlasTileLimit) {
    return std::unexpected(members.Where("tile_ids") +
                           ": expected one to 768 tile ids");
  }
  HelpAtlasSpriteReference sprite{
      .id = std::move(*id),
      .source_record_index = static_cast<std::uint32_t>(*record_index),
      .source_record_byte_offset = *record_offset,
      .tile_ids = {}};
  sprite.tile_ids.reserve((**tile_ids).size());
  for (std::size_t index = 0; index < (**tile_ids).size(); ++index) {
    const JsonDocument& entry = (**tile_ids).at(index);
    if (!entry.is_string()) {
      return std::unexpected(std::format("{}[{}]: expected a string",
                                         members.Where("tile_ids"), index));
    }
    sprite.tile_ids.push_back(entry.get<std::string>());
  }
  return sprite;
}

bool HasDependency(const ImageDocument& image, const JsonSource& source) {
  return std::ranges::any_of(
      image.provenance.dependencies, [&](const ImageDependency& dependency) {
        return dependency.source == source.source &&
               dependency.source_sha256 == source.source_sha256 &&
               dependency.role == kContextRole;
      });
}

struct AtlasLayout {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t tile_width = 0;
  std::uint32_t tile_height = 0;
  std::uint32_t columns = 0;
};

std::expected<AtlasLayout, std::string> ReadLayout(const JsonDocument& json,
                                                   std::string where) {
  const JsonMembers layout(json, std::move(where));
  if (auto valid = layout.Only(
          {"width", "height", "tile_width", "tile_height", "columns"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto width = layout.Unsigned("width", kAtlasWidthLimit);
  auto height = layout.Unsigned("height", kAtlasHeightLimit);
  auto tile_width = layout.Unsigned("tile_width", kHelpFourBitTileWidth);
  auto tile_height = layout.Unsigned("tile_height", kHelpAtlasTileHeight);
  auto columns = layout.Unsigned("columns", kHelpAtlasTilesPerRow);
  if (!width) return std::unexpected(width.error());
  if (!height) return std::unexpected(height.error());
  if (!tile_width) return std::unexpected(tile_width.error());
  if (!tile_height) return std::unexpected(tile_height.error());
  if (!columns) return std::unexpected(columns.error());
  return AtlasLayout{.width = static_cast<std::uint32_t>(*width),
                     .height = static_cast<std::uint32_t>(*height),
                     .tile_width = static_cast<std::uint32_t>(*tile_width),
                     .tile_height = static_cast<std::uint32_t>(*tile_height),
                     .columns = static_cast<std::uint32_t>(*columns)};
}

std::expected<void, std::string> CheckRecordArrays(
    const JsonMembers& members, const JsonDocument& tiles,
    const JsonDocument& palettes, const JsonDocument& sprites) {
  if (!tiles.is_array() || tiles.empty() ||
      tiles.size() > kHelpAtlasTileLimit) {
    return std::unexpected(members.Where("tiles") +
                           ": expected one to 768 tile records");
  }
  if (!palettes.is_array() || palettes.empty() ||
      palettes.size() > kHelpClutLimit) {
    return std::unexpected(members.Where("palettes") +
                           ": expected one to 256 palette rows");
  }
  if (!sprites.is_array() || sprites.empty()) {
    return std::unexpected(members.Where("sprites") +
                           ": expected at least one sprite reference");
  }
  return {};
}

template <typename Record, typename Reader>
std::expected<std::vector<Record>, std::string> ReadRecords(
    const JsonDocument& json, const std::string& where, Reader read) {
  std::vector<Record> records;
  records.reserve(json.size());
  for (std::size_t index = 0; index < json.size(); ++index) {
    auto record = read(json.at(index), std::format("{}[{}]", where, index));
    if (!record) return std::unexpected(record.error());
    records.push_back(std::move(*record));
  }
  return records;
}

struct AtlasMembers {
  std::string id;
  std::string image_id;
  std::string depth;
  const JsonDocument* source = nullptr;
  const JsonDocument* context = nullptr;
  const JsonDocument* layout = nullptr;
  const JsonDocument* tiles = nullptr;
  const JsonDocument* palettes = nullptr;
  const JsonDocument* sprites = nullptr;
};

std::expected<AtlasMembers, std::string> FindAtlasMembers(
    const JsonMembers& members, std::string_view name) {
  if (auto valid = members.Only({"schema", "schema_version", "id", "image_id",
                                 "source", "context", "depth", "layout",
                                 "tiles", "palettes", "sprites"});
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto schema = CheckJsonSchema(members, name, kHelpAtlasSchema,
                                    kHelpAtlasSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto id = members.String("id");
  auto image_id = members.String("image_id");
  auto source = members.Get("source");
  auto context = members.Get("context");
  auto depth = members.String("depth");
  auto layout = members.Get("layout");
  auto tiles = members.Get("tiles");
  auto palettes = members.Get("palettes");
  auto sprites = members.Get("sprites");
  if (!id) return std::unexpected(id.error());
  if (!image_id) return std::unexpected(image_id.error());
  if (!source) return std::unexpected(source.error());
  if (!context) return std::unexpected(context.error());
  if (!depth) return std::unexpected(depth.error());
  if (!layout) return std::unexpected(layout.error());
  if (!tiles) return std::unexpected(tiles.error());
  if (!palettes) return std::unexpected(palettes.error());
  if (!sprites) return std::unexpected(sprites.error());
  return AtlasMembers{.id = std::move(*id),
                      .image_id = std::move(*image_id),
                      .depth = std::move(*depth),
                      .source = *source,
                      .context = *context,
                      .layout = *layout,
                      .tiles = *tiles,
                      .palettes = *palettes,
                      .sprites = *sprites};
}
}  // namespace

HelpTopicName HelpTopicNameOf(std::uint32_t topic) noexcept {
  if (topic == 0 || topic > kHelpTopicCount) return {};
  return kTopicNames.at(topic - 1);
}

std::string HelpAtlasId(std::uint32_t topic, ImageDepth depth) {
  return std::format("atlas.ui.help.{}.{}", SlugOf(topic),
                     HelpAtlasDepthName(depth));
}

std::string HelpAtlasImageId(std::uint32_t topic, ImageDepth depth) {
  return std::format("image.ui.help.{}.{}", SlugOf(topic),
                     HelpAtlasDepthName(depth));
}

std::string HelpAtlasTileId(std::uint32_t topic, ImageDepth depth,
                            std::uint32_t source_index) {
  return std::format("tile.ui.help.{}.{}.source-{:03}", SlugOf(topic),
                     HelpAtlasDepthName(depth), source_index);
}

std::string HelpAtlasPaletteId(std::uint32_t topic, ImageDepth depth,
                               std::uint32_t source_clut) {
  return std::format("palette.ui.help.{}.{}.clut-{:03}", SlugOf(topic),
                     HelpAtlasDepthName(depth), source_clut);
}

std::string HelpAtlasSpriteId(std::uint32_t topic, std::uint32_t record_index) {
  return std::format("sprite.ui.help.{}.illustration-{:03}", SlugOf(topic),
                     record_index);
}

std::string_view HelpAtlasDepthName(ImageDepth depth) noexcept {
  switch (depth) {
    case ImageDepth::kIndexed4:
      return "indexed4";
    case ImageDepth::kIndexed8:
      return "indexed8";
    case ImageDepth::kDirect16:
      break;
  }
  return "unknown";
}

namespace {
std::expected<void, std::string> ValidateAtlasHeader(
    const HelpAtlasDocument& atlas, std::uint32_t topic) {
  const std::string expected_context =
      std::format("SMALL/HELP{:02}.HF0", topic);
  if (!IsContentId(atlas.id) || !IsContentId(atlas.image_id) ||
      atlas.id != HelpAtlasId(topic, atlas.depth) ||
      atlas.image_id != HelpAtlasImageId(topic, atlas.depth)) {
    return std::unexpected(atlas.id + ": invalid help atlas or image id");
  }
  if (!IsDataRelativePath(atlas.source.source) ||
      !IsLowercaseSha256(atlas.source.source_sha256) ||
      atlas.context.source != expected_context ||
      !IsLowercaseSha256(atlas.context.source_sha256)) {
    return std::unexpected(atlas.id +
                           ": invalid HF1 source or paired HF0 context");
  }
  const bool four_bit = atlas.depth == ImageDepth::kIndexed4;
  if (!four_bit && atlas.depth != ImageDepth::kIndexed8) {
    return std::unexpected(atlas.id + ": unsupported indexed image depth");
  }
  const std::uint32_t expected_tile_width =
      four_bit ? kHelpFourBitTileWidth : kHelpEightBitTileWidth;
  if (atlas.columns != kHelpAtlasTilesPerRow ||
      atlas.tile_width != expected_tile_width ||
      atlas.tile_height != kHelpAtlasTileHeight ||
      atlas.width != atlas.columns * atlas.tile_width || atlas.tiles.empty() ||
      atlas.tiles.size() > kHelpAtlasTileLimit) {
    return std::unexpected(atlas.id +
                           ": invalid atlas dimensions or tile count");
  }
  const std::uint32_t rows =
      (static_cast<std::uint32_t>(atlas.tiles.size()) + atlas.columns - 1) /
      atlas.columns;
  if (atlas.height != rows * atlas.tile_height) {
    return std::unexpected(atlas.id +
                           ": atlas height disagrees with its tiles");
  }
  return {};
}

std::expected<void, std::string> ValidateAtlasTiles(
    const HelpAtlasDocument& atlas, std::uint32_t topic) {
  for (std::size_t index = 0; index < atlas.tiles.size(); ++index) {
    const HelpAtlasTile& tile = atlas.tiles.at(index);
    const std::uint32_t source_index = static_cast<std::uint32_t>(index);
    const std::uint32_t u0 =
        (source_index % kHelpAtlasTilesPerRow) * atlas.tile_width;
    const std::uint32_t v0 =
        (source_index / kHelpAtlasTilesPerRow) * atlas.tile_height;
    if (tile.id != HelpAtlasTileId(topic, atlas.depth, source_index) ||
        tile.source_index != source_index ||
        tile.uv_rect != HelpAtlasUvRect{.u0 = u0,
                                        .v0 = v0,
                                        .u1 = u0 + atlas.tile_width,
                                        .v1 = v0 + atlas.tile_height}) {
      return std::unexpected(std::format(
          "{}: tile {} has an unstable id, source index or UV rectangle",
          atlas.id, index));
    }
  }
  return {};
}

std::expected<void, std::string> ValidateAtlasPalettes(
    const HelpAtlasDocument& atlas, std::uint32_t topic) {
  if (atlas.palettes.empty() || atlas.palettes.size() > kHelpClutLimit) {
    return std::unexpected(atlas.id + ": invalid palette row count");
  }
  const bool four_bit = atlas.depth == ImageDepth::kIndexed4;
  const std::uint32_t cluts_per_palette = four_bit ? 1 : kEightBitCluts;
  const std::uint32_t entries = four_bit ? kFourBitEntries : kEightBitEntries;
  const std::uint32_t max_palette_rows =
      four_bit ? kHelpClutLimit : kHelpClutLimit / kEightBitCluts;
  if (atlas.palettes.size() > max_palette_rows) {
    return std::unexpected(atlas.id + ": palette row count exceeds its depth");
  }
  for (std::size_t row = 0; row < atlas.palettes.size(); ++row) {
    const HelpAtlasPalette& palette = atlas.palettes.at(row);
    const std::uint32_t source_start =
        static_cast<std::uint32_t>(row) * cluts_per_palette;
    if (palette.id != HelpAtlasPaletteId(topic, atlas.depth, source_start) ||
        palette.row != row || palette.source_clut_start != source_start ||
        palette.source_clut_count != cluts_per_palette ||
        palette.entries != entries) {
      return std::unexpected(
          std::format("{}: palette row {} has an invalid source CLUT binding",
                      atlas.id, row));
    }
  }
  return {};
}

std::expected<void, std::string> ValidateAtlasSprites(
    const HelpAtlasDocument& atlas, std::uint32_t topic) {
  if (atlas.sprites.empty()) {
    return std::unexpected(atlas.id + ": atlas has no HF0 sprite references");
  }
  std::uint32_t previous_record = 0;
  bool first_record = true;
  for (const HelpAtlasSpriteReference& sprite : atlas.sprites) {
    if (!IsContentId(sprite.id) ||
        sprite.id != HelpAtlasSpriteId(topic, sprite.source_record_index) ||
        sprite.source_record_byte_offset < kFirstRecordOffset ||
        (!first_record && sprite.source_record_index <= previous_record) ||
        sprite.tile_ids.empty() ||
        sprite.tile_ids.size() > kHelpAtlasTileLimit) {
      return std::unexpected(atlas.id +
                             ": invalid or unsorted HF0 sprite references");
    }
    first_record = false;
    previous_record = sprite.source_record_index;
    for (const std::string& tile_id : sprite.tile_ids) {
      if (std::ranges::none_of(atlas.tiles, [&](const HelpAtlasTile& tile) {
            return tile.id == tile_id;
          })) {
        return std::unexpected(
            std::format("{}: sprite {} references missing tile {}", atlas.id,
                        sprite.id, tile_id));
      }
    }
  }
  return {};
}
}  // namespace

std::expected<void, std::string> ValidateHelpAtlas(
    const HelpAtlasDocument& atlas) {
  auto topic = TopicOf(atlas.source.source, ".HF1");
  if (!topic) return std::unexpected(topic.error());
  if (auto valid = ValidateAtlasHeader(atlas, *topic); !valid) {
    return valid;
  }
  if (auto valid = ValidateAtlasTiles(atlas, *topic); !valid) {
    return valid;
  }
  if (auto valid = ValidateAtlasPalettes(atlas, *topic); !valid) {
    return valid;
  }
  return ValidateAtlasSprites(atlas, *topic);
}

std::expected<void, std::string> ValidateHelpAtlasImage(
    const HelpAtlasDocument& atlas, const ImageDocument& image) {
  if (auto valid = ValidateHelpAtlas(atlas); !valid) {
    return valid;
  }
  if (image.id != atlas.image_id || image.image.depth != atlas.depth ||
      image.image.width != atlas.width || image.image.height != atlas.height ||
      image.image.palettes.size() != atlas.palettes.size() ||
      image.provenance.source != atlas.source.source ||
      image.provenance.source_sha256 != atlas.source.source_sha256 ||
      image.provenance.offset != kHelpAssetHeaderBytes ||
      !HasDependency(image, atlas.context) || !image.material.has_value() ||
      image.material->zero_word != ZeroWord::kTransparent ||
      image.material->semi_transparency != SemiTransparency::kOff) {
    return std::unexpected(atlas.id +
                           ": atlas metadata disagrees with its image sidecar");
  }
  const std::uint32_t entries =
      atlas.depth == ImageDepth::kIndexed4 ? kFourBitEntries : kEightBitEntries;
  for (std::size_t row = 0; row < atlas.palettes.size(); ++row) {
    if (image.image.palettes.at(row).size() != entries) {
      return std::unexpected(std::format(
          "{}: palette row {} has {} entries, expected {}", atlas.id, row,
          image.image.palettes.at(row).size(), entries));
    }
  }
  if (auto valid = ValidateImage(image.image); !valid) {
    return std::unexpected(std::format("{}: {}", atlas.id, valid.error()));
  }
  return {};
}

std::expected<std::string, std::string> WriteHelpAtlas(
    const HelpAtlasDocument& atlas) {
  if (auto valid = ValidateHelpAtlas(atlas); !valid) {
    return std::unexpected(valid.error());
  }
  JsonDocument tiles = JsonDocument::array();
  for (const HelpAtlasTile& tile : atlas.tiles) {
    tiles.push_back({{"id", tile.id},
                     {"source_index", tile.source_index},
                     {"uv_rect",
                      {{"u0", tile.uv_rect.u0},
                       {"v0", tile.uv_rect.v0},
                       {"u1", tile.uv_rect.u1},
                       {"v1", tile.uv_rect.v1}}}});
  }
  JsonDocument palettes = JsonDocument::array();
  for (const HelpAtlasPalette& palette : atlas.palettes) {
    palettes.push_back({{"id", palette.id},
                        {"row", palette.row},
                        {"source_clut_start", palette.source_clut_start},
                        {"source_clut_count", palette.source_clut_count},
                        {"entries", palette.entries}});
  }
  JsonDocument sprites = JsonDocument::array();
  for (const HelpAtlasSpriteReference& sprite : atlas.sprites) {
    sprites.push_back(
        {{"id", sprite.id},
         {"source_record_index", sprite.source_record_index},
         {"source_record_byte_offset", sprite.source_record_byte_offset},
         {"tile_ids", sprite.tile_ids}});
  }
  JsonDocument document{
      {"schema", kHelpAtlasSchema},
      {"schema_version", kHelpAtlasSchemaVersion},
      {"id", atlas.id},
      {"image_id", atlas.image_id},
      {"source",
       {{"path", atlas.source.source}, {"sha256", atlas.source.source_sha256}}},
      {"context",
       {{"path", atlas.context.source},
        {"sha256", atlas.context.source_sha256}}},
      {"depth", HelpAtlasDepthName(atlas.depth)},
      {"layout",
       {{"width", atlas.width},
        {"height", atlas.height},
        {"tile_width", atlas.tile_width},
        {"tile_height", atlas.tile_height},
        {"columns", atlas.columns}}},
      {"tiles", std::move(tiles)},
      {"palettes", std::move(palettes)},
      {"sprites", std::move(sprites)}};
  return FormatJsonText(document);
}

std::expected<HelpAtlasDocument, std::string> ReadHelpAtlas(
    std::span<const std::byte> bytes, std::string_view name) {
  auto parsed = ParseJsonText(bytes, name);
  if (!parsed) return std::unexpected(parsed.error());
  const JsonMembers members(*parsed, std::string(name));
  auto found = FindAtlasMembers(members, name);
  if (!found) return std::unexpected(found.error());
  auto source = ReadSource(*found->source, members.Where("source"));
  if (!source) return std::unexpected(source.error());
  auto context = ReadSource(*found->context, members.Where("context"));
  if (!context) return std::unexpected(context.error());
  auto depth = ParseDepth(found->depth);
  if (!depth) return std::unexpected(depth.error());
  auto layout = ReadLayout(*found->layout, members.Where("layout"));
  if (!layout) return std::unexpected(layout.error());
  if (auto valid = CheckRecordArrays(members, *found->tiles, *found->palettes,
                                     *found->sprites);
      !valid) {
    return std::unexpected(valid.error());
  }
  auto tiles = ReadRecords<HelpAtlasTile>(*found->tiles, members.Where("tiles"),
                                          ReadTile);
  if (!tiles) return std::unexpected(tiles.error());
  auto palettes = ReadRecords<HelpAtlasPalette>(
      *found->palettes, members.Where("palettes"), ReadPalette);
  if (!palettes) return std::unexpected(palettes.error());
  auto sprites = ReadRecords<HelpAtlasSpriteReference>(
      *found->sprites, members.Where("sprites"), ReadSprite);
  if (!sprites) return std::unexpected(sprites.error());
  HelpAtlasDocument atlas{.id = std::move(found->id),
                          .image_id = std::move(found->image_id),
                          .source = std::move(*source),
                          .context = std::move(*context),
                          .depth = *depth,
                          .width = layout->width,
                          .height = layout->height,
                          .tile_width = layout->tile_width,
                          .tile_height = layout->tile_height,
                          .columns = layout->columns,
                          .tiles = std::move(*tiles),
                          .palettes = std::move(*palettes),
                          .sprites = std::move(*sprites)};
  if (auto valid = ValidateHelpAtlas(atlas); !valid) {
    return std::unexpected(std::format("{}: {}", name, valid.error()));
  }
  return atlas;
}

std::expected<HelpAtlasDocument, std::string> LoadHelpAtlas(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view image_id) {
  const auto version = manifest.converters.find(kHelpAtlasConverter.name);
  if (version == manifest.converters.end() ||
      version->second < kHelpAtlasConverter.version) {
    return std::unexpected(std::format(
        "converted data needs {} version {}; rerun VS.Extract images",
        kHelpAtlasConverter.name, kHelpAtlasConverter.version));
  }
  const ConversionOutput* const output = manifest.Find(image_id);
  if (output == nullptr || output->converter != kHelpAtlasConverter.name ||
      !output->alias_of.empty()) {
    return std::unexpected(
        std::format("no native help atlas is registered for '{}'", image_id));
  }
  std::string path;
  for (const std::string& file : output->files) {
    if (!file.ends_with(kHelpAtlasSuffix)) continue;
    if (!path.empty()) {
      return std::unexpected(
          std::format("{} lists multiple help atlases", image_id));
    }
    path = file;
  }
  if (path.empty()) {
    return std::unexpected(
        std::format("{} lists no help atlas metadata", image_id));
  }
  const ImageFileReader read = DirectoryFileReader(root);
  auto bytes = read(path);
  if (!bytes) {
    return std::unexpected(std::format("{}: cannot read {}", image_id, path));
  }
  auto atlas = ReadHelpAtlas(std::as_bytes(std::span(*bytes)), path);
  if (!atlas) return atlas;
  const bool context_dependency = std::ranges::any_of(
      output->dependencies, [&](const SourceDependency& dependency) {
        return dependency.source == atlas->context.source &&
               dependency.source_sha256 == atlas->context.source_sha256;
      });
  if (atlas->image_id != output->id || atlas->source.source != output->source ||
      atlas->source.source_sha256 != output->source_sha256 ||
      !context_dependency) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", path));
  }
  return atlas;
}

std::expected<HelpAtlasAssets, std::string> LoadHelpAtlasAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view image_id) {
  auto atlas = LoadHelpAtlas(root, manifest, image_id);
  if (!atlas) return std::unexpected(atlas.error());
  auto image = LoadConvertedImageById(root, manifest, atlas->image_id);
  if (!image) return std::unexpected(image.error());
  if (auto valid = ValidateHelpAtlasImage(*atlas, *image); !valid) {
    return std::unexpected(valid.error());
  }
  return HelpAtlasAssets{.atlas = std::move(*atlas),
                         .image = std::move(*image)};
}

}  // namespace VS::Content
