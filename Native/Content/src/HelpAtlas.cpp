#include "Content/HelpAtlas.hpp"

#include <algorithm>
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

#include "Content/ConvertedImages.hpp"
#include "Content/NativeImage.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kHelpPrefix = "SMALL/HELP";
constexpr auto kContextRole = "HF0 sprite references and palette bindings";
constexpr std::uint32_t kHelpTopicCount = 14;
constexpr std::uint32_t kHelpClutLimit = 256;
constexpr std::uint32_t kHelpFourBitTileWidth = 16;
constexpr std::uint32_t kHelpEightBitTileWidth = 8;
constexpr std::uint32_t kHelpAssetHeaderBytes = 8;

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

std::string AtlasId(std::uint32_t topic, ImageDepth depth) {
  return std::format("atlas.ui.help.topic-{:02}.{}", topic,
                     HelpAtlasDepthName(depth));
}

std::string ImageId(std::uint32_t topic, ImageDepth depth) {
  return std::format("image.ui.help.topic-{:02}.{}", topic,
                     HelpAtlasDepthName(depth));
}

std::string TileId(std::uint32_t topic, ImageDepth depth, std::uint32_t index) {
  return std::format("tile.ui.help.topic-{:02}.{}.source-{:03}", topic,
                     HelpAtlasDepthName(depth), index);
}

std::string PaletteId(std::uint32_t topic, ImageDepth depth,
                      std::uint32_t source_clut) {
  return std::format("palette.ui.help.topic-{:02}.{}.clut-{:03}", topic,
                     HelpAtlasDepthName(depth), source_clut);
}

std::string SpriteId(std::uint32_t topic, std::uint32_t index) {
  return std::format("sprite.ui.help.topic-{:02}.illustration-{:03}", topic,
                     index);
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
  auto source_count = members.Unsigned("source_clut_count", 16);
  auto entries = members.Unsigned("entries", 256);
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
  auto record_index = members.Unsigned("source_record_index", 32767);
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
}  // namespace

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

std::expected<void, std::string> ValidateHelpAtlas(
    const HelpAtlasDocument& atlas) {
  auto topic = TopicOf(atlas.source.source, ".HF1");
  if (!topic) return std::unexpected(topic.error());
  const std::string expected_context =
      std::format("SMALL/HELP{:02}.HF0", *topic);
  if (!IsContentId(atlas.id) || !IsContentId(atlas.image_id) ||
      atlas.id != AtlasId(*topic, atlas.depth) ||
      atlas.image_id != ImageId(*topic, atlas.depth)) {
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

  for (std::size_t index = 0; index < atlas.tiles.size(); ++index) {
    const HelpAtlasTile& tile = atlas.tiles.at(index);
    const std::uint32_t source_index = static_cast<std::uint32_t>(index);
    const std::uint32_t u0 = (source_index % atlas.columns) * atlas.tile_width;
    const std::uint32_t v0 = (source_index / atlas.columns) * atlas.tile_height;
    if (tile.id != TileId(*topic, atlas.depth, source_index) ||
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

  if (atlas.palettes.empty() || atlas.palettes.size() > kHelpClutLimit) {
    return std::unexpected(atlas.id + ": invalid palette row count");
  }
  const std::uint32_t cluts_per_palette = four_bit ? 1 : 16;
  const std::uint32_t entries = four_bit ? 16 : 256;
  const std::uint32_t max_palette_rows =
      four_bit ? kHelpClutLimit : kHelpClutLimit / 16;
  if (atlas.palettes.size() > max_palette_rows) {
    return std::unexpected(atlas.id + ": palette row count exceeds its depth");
  }
  for (std::size_t row = 0; row < atlas.palettes.size(); ++row) {
    const HelpAtlasPalette& palette = atlas.palettes.at(row);
    const std::uint32_t source_start =
        static_cast<std::uint32_t>(row) * cluts_per_palette;
    if (palette.id != PaletteId(*topic, atlas.depth, source_start) ||
        palette.row != row || palette.source_clut_start != source_start ||
        palette.source_clut_count != cluts_per_palette ||
        palette.entries != entries) {
      return std::unexpected(
          std::format("{}: palette row {} has an invalid source CLUT binding",
                      atlas.id, row));
    }
  }

  std::uint32_t previous_record = 0;
  bool first_record = true;
  for (const HelpAtlasSpriteReference& sprite : atlas.sprites) {
    if (!IsContentId(sprite.id) ||
        sprite.id != SpriteId(*topic, sprite.source_record_index) ||
        sprite.source_record_byte_offset < 16 ||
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
  if (atlas.sprites.empty()) {
    return std::unexpected(atlas.id + ": atlas has no HF0 sprite references");
  }
  return {};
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
  const std::uint32_t entries = atlas.depth == ImageDepth::kIndexed4 ? 16 : 256;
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
  auto source_json = members.Get("source");
  auto context_json = members.Get("context");
  auto depth_name = members.String("depth");
  auto layout_json = members.Get("layout");
  auto tiles_json = members.Get("tiles");
  auto palettes_json = members.Get("palettes");
  auto sprites_json = members.Get("sprites");
  if (!id) return std::unexpected(id.error());
  if (!image_id) return std::unexpected(image_id.error());
  if (!source_json) return std::unexpected(source_json.error());
  if (!context_json) return std::unexpected(context_json.error());
  if (!depth_name) return std::unexpected(depth_name.error());
  if (!layout_json) return std::unexpected(layout_json.error());
  if (!tiles_json) return std::unexpected(tiles_json.error());
  if (!palettes_json) return std::unexpected(palettes_json.error());
  if (!sprites_json) return std::unexpected(sprites_json.error());
  auto source = ReadSource(**source_json, members.Where("source"));
  if (!source) return std::unexpected(source.error());
  auto context = ReadSource(**context_json, members.Where("context"));
  if (!context) return std::unexpected(context.error());
  auto depth = ParseDepth(*depth_name);
  if (!depth) return std::unexpected(depth.error());

  const JsonMembers layout(**layout_json, members.Where("layout"));
  if (auto valid = layout.Only(
          {"width", "height", "tile_width", "tile_height", "columns"});
      !valid) {
    return std::unexpected(valid.error());
  }
  auto width = layout.Unsigned("width", 768);
  auto height = layout.Unsigned("height", 256);
  auto tile_width = layout.Unsigned("tile_width", 16);
  auto tile_height = layout.Unsigned("tile_height", 16);
  auto columns = layout.Unsigned("columns", kHelpAtlasTilesPerRow);
  if (!width) return std::unexpected(width.error());
  if (!height) return std::unexpected(height.error());
  if (!tile_width) return std::unexpected(tile_width.error());
  if (!tile_height) return std::unexpected(tile_height.error());
  if (!columns) return std::unexpected(columns.error());

  if (!(**tiles_json).is_array() || (**tiles_json).empty() ||
      (**tiles_json).size() > kHelpAtlasTileLimit) {
    return std::unexpected(members.Where("tiles") +
                           ": expected one to 768 tile records");
  }
  if (!(**palettes_json).is_array() || (**palettes_json).empty() ||
      (**palettes_json).size() > kHelpClutLimit) {
    return std::unexpected(members.Where("palettes") +
                           ": expected one to 256 palette rows");
  }
  if (!(**sprites_json).is_array() || (**sprites_json).empty()) {
    return std::unexpected(members.Where("sprites") +
                           ": expected at least one sprite reference");
  }
  HelpAtlasDocument atlas{
      .id = std::move(*id),
      .image_id = std::move(*image_id),
      .source = std::move(*source),
      .context = std::move(*context),
      .depth = *depth,
      .width = static_cast<std::uint32_t>(*width),
      .height = static_cast<std::uint32_t>(*height),
      .tile_width = static_cast<std::uint32_t>(*tile_width),
      .tile_height = static_cast<std::uint32_t>(*tile_height),
      .columns = static_cast<std::uint32_t>(*columns),
      .tiles = {},
      .palettes = {},
      .sprites = {}};
  atlas.tiles.reserve((**tiles_json).size());
  for (std::size_t index = 0; index < (**tiles_json).size(); ++index) {
    auto tile = ReadTile((**tiles_json).at(index),
                         std::format("{}[{}]", members.Where("tiles"), index));
    if (!tile) return std::unexpected(tile.error());
    atlas.tiles.push_back(std::move(*tile));
  }
  atlas.palettes.reserve((**palettes_json).size());
  for (std::size_t index = 0; index < (**palettes_json).size(); ++index) {
    auto palette =
        ReadPalette((**palettes_json).at(index),
                    std::format("{}[{}]", members.Where("palettes"), index));
    if (!palette) return std::unexpected(palette.error());
    atlas.palettes.push_back(std::move(*palette));
  }
  atlas.sprites.reserve((**sprites_json).size());
  for (std::size_t index = 0; index < (**sprites_json).size(); ++index) {
    auto sprite =
        ReadSprite((**sprites_json).at(index),
                   std::format("{}[{}]", members.Where("sprites"), index));
    if (!sprite) return std::unexpected(sprite.error());
    atlas.sprites.push_back(std::move(*sprite));
  }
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
