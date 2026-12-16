#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/HelpIllustrations.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Extract/HelpAtlasConversion.hpp"

namespace {
using Bytes = std::vector<std::byte>;

void Put16(Bytes& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::byte>(value & 0xFFU));
  bytes.push_back(static_cast<std::byte>(value >> 8U));
}

void Put32(Bytes& bytes, std::uint32_t value) {
  Put16(bytes, static_cast<std::uint16_t>(value & 0xFFFFU));
  Put16(bytes, static_cast<std::uint16_t>(value >> 16U));
}

std::uint16_t Read16(std::span<const std::uint8_t> bytes, std::size_t offset) {
  return static_cast<std::uint16_t>(
      bytes[offset] | (static_cast<std::uint16_t>(bytes[offset + 1]) << 8U));
}

void CheckSaveTextPaletteRows(const VS::Content::DataStore& store) {
  const auto native_text = VS::Content::LoadSaveTextAssets(store);
  INFO((native_text ? std::string{} : native_text.error()));
  REQUIRE(native_text);
  REQUIRE(native_text->atlas.image.palettes.size() == 8);

  const auto* title_entry = store.Find("TITLE/TITLE.PRG");
  REQUIRE(title_entry != nullptr);
  const auto title = store.ReadAll(*title_entry);
  REQUIRE(title);
  constexpr std::size_t kFontPaletteOffset = 0x54A68;
  for (std::size_t row = 0; row < 8; ++row) {
    for (std::size_t color = 0; color < 16; ++color) {
      const std::size_t at = kFontPaletteOffset + (row * 16 + color) * 2;
      CHECK(native_text->atlas.image.palettes[row][color] ==
            Read16(*title, at));
    }
  }
}

void CheckHelpTextLine(std::span<const std::uint8_t> bytes, int page,
                       std::size_t line, std::array<bool, 4>& palette_slots) {
  const std::size_t table_at = 18 + line * 2;
  const std::size_t text_at = 16 + std::size_t{Read16(bytes, table_at)} * 2;
  REQUIRE(text_at < bytes.size());
  const auto id =
      std::format("text.ui.help.topic-{:02}.line-{:03}", page, line);
  const auto encoded_source = std::as_bytes(bytes.subspan(text_at));
  const auto decoded = VS::Content::DecodeGameText(encoded_source, id);
  INFO(id);
  REQUIRE(decoded);
  const auto rebuilt = VS::Content::EncodeGameText(*decoded, id);
  REQUIRE(rebuilt);
  REQUIRE(rebuilt->size() == decoded->consumed);
  CHECK(std::equal(rebuilt->begin(), rebuilt->end(), encoded_source.begin()));

  const auto native = VS::Content::ParseNativeText(decoded->markup, id);
  INFO(decoded->markup);
  REQUIRE(native);
  for (const auto& token : *native) {
    if (token.kind != VS::Content::TextTokenKind::kPalette) continue;
    REQUIRE(token.palette < palette_slots.size());
    palette_slots[token.palette] = true;
  }
}

std::size_t CheckHelpPageText(const VS::Content::DataStore& store, int page,
                              std::array<bool, 4>& palette_slots) {
  const auto path = std::format("SMALL/HELP{:02}.HF0", page);
  const auto* entry = store.Find(path);
  REQUIRE(entry != nullptr);
  const auto source = store.ReadAll(*entry);
  REQUIRE(source);
  const std::span<const std::uint8_t> bytes(*source);
  REQUIRE(bytes.size() >= 18);
  const std::uint16_t line_count = Read16(bytes, 16);
  REQUIRE(bytes.size() >= 18 + std::size_t{line_count} * 2);
  for (std::size_t line = 0; line < line_count; ++line) {
    CheckHelpTextLine(bytes, page, line, palette_slots);
  }
  return line_count;
}

Bytes HelpAssetBytes(std::uint32_t tiles, std::uint32_t cluts) {
  Bytes bytes;
  Put32(bytes, tiles);
  Put32(bytes, cluts);
  for (std::size_t index = 0; index < static_cast<std::size_t>(tiles) *
                                          VS::Content::kHelpSpriteTileBytes;
       ++index) {
    bytes.push_back(static_cast<std::byte>((index + 1U) & 0xFFU));
  }
  for (std::size_t index = 0; index < static_cast<std::size_t>(cluts) * 16;
       ++index) {
    Put16(bytes, static_cast<std::uint16_t>(0x8000U | index));
  }
  return bytes;
}

Bytes HelpPageBytes(std::int16_t colors, std::int16_t palette,
                    std::span<const std::uint16_t> tiles, std::int16_t width,
                    std::int16_t height) {
  Bytes record;
  for (std::size_t index = 0;
       index < VS::Content::kHelpIllustrationAnimationHalfwords; ++index) {
    Put16(record, 0);
  }
  for (const std::int16_t field :
       {std::int16_t{5}, std::int16_t{7}, width, height,
        static_cast<std::int16_t>(tiles.size()), colors, palette}) {
    Put16(record, static_cast<std::uint16_t>(field));
  }
  for (const std::uint16_t tile : tiles) Put16(record, tile);

  Bytes illustration_section;
  Put16(illustration_section, 1);
  Put16(illustration_section, 2);
  illustration_section.insert(illustration_section.end(), record.begin(),
                              record.end());
  while (illustration_section.size() % 4 != 0) {
    illustration_section.push_back(std::byte{0});
  }

  Bytes bytes;
  Put32(bytes, 0);
  Put32(bytes, static_cast<std::uint32_t>(illustration_section.size()));
  Put32(bytes, 0);
  Put32(bytes, 0);
  bytes.insert(bytes.end(), illustration_section.begin(),
               illustration_section.end());
  Put32(bytes, 0);
  return bytes;
}

Bytes EmptyHelpPageBytes() {
  Bytes bytes;
  Put32(bytes, 0);
  Put32(bytes, 4);
  Put32(bytes, 0);
  Put32(bytes, 0);
  Put16(bytes, 0);
  Put32(bytes, 0);
  return bytes;
}

VS::Extract::HelpAtlasSource HelpSource(Bytes assets, Bytes page) {
  return {.assets = {.path = "SMALL/HELP01.HF1", .bytes = std::move(assets)},
          .page = {.path = "SMALL/HELP01.HF0", .bytes = std::move(page)}};
}

std::vector<std::byte> RebuildTileBytes(const VS::Content::NativeImage& image,
                                        std::uint32_t tile_count) {
  const bool four_bit = image.depth == VS::Content::ImageDepth::kIndexed4;
  const std::size_t tile_width = four_bit ? 16 : 8;
  std::vector<std::byte> bytes;
  bytes.reserve(static_cast<std::size_t>(tile_count) * 128);
  for (std::size_t tile = 0; tile < tile_count; ++tile) {
    const std::size_t x = (tile % 48) * tile_width;
    const std::size_t y = (tile / 48) * 16;
    for (std::size_t row = 0; row < 16; ++row) {
      for (std::size_t column = 0; column < tile_width;
           column += (four_bit ? 2 : 1)) {
        const std::size_t offset = (y + row) * image.width + x + column;
        const std::uint8_t first = image.indices[offset];
        if (four_bit) {
          const std::uint8_t second = image.indices[offset + 1];
          bytes.push_back(static_cast<std::byte>((first & 0x0FU) |
                                                 ((second & 0x0FU) << 4U)));
        } else {
          bytes.push_back(static_cast<std::byte>(first));
        }
      }
    }
  }
  return bytes;
}

VS::Content::ImageDocument DecodedImage(
    const VS::Extract::ConvertedImage& converted) {
  const auto decoded = VS::Content::DecodeImageFiles(
      converted.location.stem, VS::Content::FileListReader(converted.files));
  INFO((decoded ? std::string{} : decoded.error()));
  REQUIRE(decoded.has_value());
  return *decoded;
}

void CheckAtlasOutput(const VS::Extract::ConvertedImage& converted,
                      std::string_view expected_id) {
  CHECK(converted.output.id == expected_id);
  CHECK(converted.output.source == "SMALL/HELP01.HF1");
  REQUIRE(converted.output.dependencies.size() == 1);
  CHECK(converted.output.dependencies.front().source == "SMALL/HELP01.HF0");
  CHECK(converted.location.directory == "textures/ui/help");
}

void CheckAtlasDimensions(const VS::Content::NativeImage& image,
                          VS::Content::ImageDepth depth, std::uint32_t width,
                          std::uint32_t height) {
  CHECK(image.depth == depth);
  CHECK(image.width == width);
  CHECK(image.height == height);
}

void CheckIndexed8Pixels(const VS::Content::NativeImage& image,
                         const Bytes& assets) {
  CHECK(image.indices[0] == 1);
  CHECK(image.indices[7] == 8);
  CHECK(image.indices[8] == 129);
  CHECK(image.indices[15] == 136);
  CHECK(RebuildTileBytes(image, 2) ==
        std::vector<std::byte>(assets.begin() + 8, assets.begin() + 264));
}

void CheckIndexed4Pixels(const VS::Content::NativeImage& image,
                         const Bytes& assets) {
  CHECK(image.indices[0] == 1);
  CHECK(image.indices[1] == 0);
  CHECK(RebuildTileBytes(image, 1) ==
        std::vector<std::byte>(assets.begin() + 8, assets.begin() + 136));
}

void CheckPaletteWords(const VS::Content::NativeImage& image,
                       std::size_t count) {
  std::vector<std::uint16_t> expected_palette;
  for (std::size_t index = 0; index < count; ++index) {
    expected_palette.push_back(static_cast<std::uint16_t>(0x8000U | index));
  }
  CHECK(VS::Content::PaletteWords(image) == expected_palette);
}

void CheckIndexed8Atlas() {
  const Bytes assets = HelpAssetBytes(2, 16);
  const std::array<std::uint16_t, 2> tile_indices{0, 1};
  const auto converted = VS::Extract::ConvertHelpAtlas(
      HelpSource(assets, HelpPageBytes(256, 0, tile_indices, 16, 16)));
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted.has_value());
  REQUIRE(converted->size() == 1);
  CheckAtlasOutput(converted->front(), "image.ui.help.topic-01.indexed8");
  const auto decoded = DecodedImage(converted->front());
  CheckAtlasDimensions(decoded.image, VS::Content::ImageDepth::kIndexed8, 384,
                       16);
  CheckIndexed8Pixels(decoded.image, assets);
  CheckPaletteWords(decoded.image, 256);
}

void CheckIndexed4Atlas() {
  const Bytes assets = HelpAssetBytes(1, 1);
  const std::array<std::uint16_t, 1> tile_indices{0};
  const auto converted = VS::Extract::ConvertHelpAtlas(
      HelpSource(assets, HelpPageBytes(16, 0, tile_indices, 16, 16)));
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted.has_value());
  REQUIRE(converted->size() == 1);
  const auto decoded = DecodedImage(converted->front());
  CheckAtlasDimensions(decoded.image, VS::Content::ImageDepth::kIndexed4, 768,
                       16);
  CheckIndexed4Pixels(decoded.image, assets);
  CheckPaletteWords(decoded.image, 16);
}
}  // namespace

TEST_CASE("HF1 atlases preserve indices and palette rows using HF0 context",
          "[content-images][help-atlas]") {
  SECTION("8-bit atlas and grouped 256-colour palettes") {
    CheckIndexed8Atlas();
  }
  SECTION("4-bit atlas retains nibble order and each 16-colour CLUT") {
    CheckIndexed4Atlas();
  }
}

TEST_CASE("HF0 text lines decode exactly and parse as native text",
          "[extract][help-text]") {
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) SKIP("Extracted Native data is unavailable");
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  CheckSaveTextPaletteRows(*store);

  std::array<bool, 4> palette_slots{};
  std::size_t total_lines = 0;
  for (int page = 1; page <= 14; ++page) {
    total_lines += CheckHelpPageText(*store, page, palette_slots);
  }
  CHECK(total_lines == 1650);
  CHECK(palette_slots[0]);
  CHECK(palette_slots[1]);
  CHECK(palette_slots[2]);
  CHECK_FALSE(palette_slots[3]);
}

TEST_CASE("HF1 rejects paired HF0 references past the tile bank",
          "[content-images][help-atlas]") {
  const Bytes assets = HelpAssetBytes(2, 16);
  const std::array<std::uint16_t, 2> tile_indices{0, 2};
  const auto converted = VS::Extract::ConvertHelpAtlas(
      HelpSource(assets, HelpPageBytes(256, 0, tile_indices, 16, 16)));
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("references tile 2") != std::string::npos);
}

TEST_CASE("HF1 rejects unaligned 8-bit palette references",
          "[content-images][help-atlas]") {
  const Bytes assets = HelpAssetBytes(2, 16);
  const std::array<std::uint16_t, 2> tile_indices{0, 1};
  const auto converted = VS::Extract::ConvertHelpAtlas(
      HelpSource(assets, HelpPageBytes(256, 1, tile_indices, 16, 16)));
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("incomplete 8-bit palette") !=
        std::string::npos);
}

TEST_CASE("HF1 rejects a truncated tile bank", "[content-images][help-atlas]") {
  Bytes assets = HelpAssetBytes(2, 16);
  assets.pop_back();
  const std::array<std::uint16_t, 2> tile_indices{0, 1};
  const auto converted = VS::Extract::ConvertHelpAtlas(HelpSource(
      std::move(assets), HelpPageBytes(256, 0, tile_indices, 16, 16)));
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("HF1 has") != std::string::npos);
}

TEST_CASE("HF1 rejects an illustration table past the HF0 section",
          "[content-images][help-atlas]") {
  const Bytes assets = HelpAssetBytes(2, 16);
  const std::array<std::uint16_t, 2> tile_indices{0, 1};
  Bytes page = HelpPageBytes(256, 0, tile_indices, 16, 16);
  page[4] = std::byte{2};
  page[5] = std::byte{0};
  page[6] = std::byte{0};
  page[7] = std::byte{0};
  const auto converted =
      VS::Extract::ConvertHelpAtlas(HelpSource(assets, std::move(page)));
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("offset table exceeds") != std::string::npos);
}

TEST_CASE("Empty HF1 placeholders require empty paired HF0 art references",
          "[content-images][help-atlas]") {
  auto empty = VS::Extract::ConvertHelpAtlas(
      HelpSource(HelpAssetBytes(0, 0), EmptyHelpPageBytes()));
  REQUIRE(empty.has_value());
  CHECK(empty->empty());
}

TEST_CASE("HF1 artwork is refused when paired HF0 art references are missing",
          "[content-images][help-atlas]") {
  auto nonempty = VS::Extract::ConvertHelpAtlas(
      HelpSource(HelpAssetBytes(1, 16), EmptyHelpPageBytes()));
  REQUIRE_FALSE(nonempty.has_value());
  CHECK(nonempty.error().find("HF1 contains artwork") != std::string::npos);
}

TEST_CASE("HF1 artwork is refused when no HF0 sprite references it",
          "[content-images][help-atlas]") {
  const std::array<std::uint16_t, 0> no_tiles{};
  auto unreferenced = VS::Extract::ConvertHelpAtlas(
      HelpSource(HelpAssetBytes(1, 16), HelpPageBytes(256, 0, no_tiles, 0, 0)));
  REQUIRE_FALSE(unreferenced.has_value());
  CHECK(unreferenced.error().find("HF1 contains artwork") != std::string::npos);
}

namespace {
const auto& HelpAtlasMetadataFile(const VS::Extract::ConvertedImage& image) {
  const auto file = std::find_if(
      image.files.begin(), image.files.end(), [](const auto& candidate) {
        return candidate.name.ends_with(VS::Content::kHelpAtlasSuffix);
      });
  REQUIRE(file != image.files.end());
  return *file;
}

VS::Content::HelpAtlasDocument ReadAtlasMetadata(const auto& file) {
  const auto metadata = VS::Content::ReadHelpAtlas(file.bytes, file.name);
  INFO((metadata ? std::string{} : metadata.error()));
  REQUIRE(metadata.has_value());
  return *metadata;
}

void CheckAtlasIdentity(const VS::Content::HelpAtlasDocument& metadata) {
  CHECK(metadata.id == "atlas.ui.help.topic-01.indexed8");
  CHECK(metadata.image_id == "image.ui.help.topic-01.indexed8");
  CHECK(metadata.source.source == "SMALL/HELP01.HF1");
  CHECK(metadata.context.source == "SMALL/HELP01.HF0");
}

void CheckAtlasTilesAndPalettes(
    const VS::Content::HelpAtlasDocument& metadata) {
  REQUIRE(metadata.tiles.size() == 2);
  CHECK(metadata.tiles[1].source_index == 1);
  CHECK(metadata.tiles[1].uv_rect ==
        (VS::Content::HelpAtlasUvRect{.u0 = 8, .v0 = 0, .u1 = 16, .v1 = 16}));
  REQUIRE(metadata.palettes.size() == 2);
  CHECK(metadata.palettes[0].source_clut_start == 0);
  CHECK(metadata.palettes[0].source_clut_count == 16);
  CHECK(metadata.palettes[1].row == 1);
  CHECK(metadata.palettes[1].source_clut_start == 16);
  CHECK(metadata.palettes[1].entries == 256);
}

void CheckAtlasSprite(const VS::Content::HelpAtlasDocument& metadata) {
  REQUIRE(metadata.sprites.size() == 1);
  CHECK(metadata.sprites[0].source_record_index == 0);
  CHECK(metadata.sprites[0].source_record_byte_offset == 20);
  CHECK(metadata.sprites[0].tile_ids ==
        std::vector<std::string>{"tile.ui.help.topic-01.indexed8.source-000",
                                 "tile.ui.help.topic-01.indexed8.source-001"});
}

void CheckMissingTileRejection(const VS::Content::HelpAtlasDocument& metadata) {
  auto missing_tile = metadata;
  missing_tile.sprites[0].tile_ids.back() =
      "tile.ui.help.topic-01.indexed8.source-999";
  const auto invalid = VS::Content::ValidateHelpAtlas(missing_tile);
  REQUIRE_FALSE(invalid.has_value());
  CHECK(invalid.error().find("references missing tile") != std::string::npos);
}

void CheckMissingTileJsonRejection(const auto& metadata_file) {
  std::string atlas_json;
  for (const std::byte byte : metadata_file.bytes) {
    atlas_json.push_back(
        static_cast<char>(std::to_integer<unsigned char>(byte)));
  }
  const std::string tile_reference =
      "tile.ui.help.topic-01.indexed8.source-001";
  const std::size_t reference_offset = atlas_json.rfind(tile_reference);
  REQUIRE(reference_offset != std::string::npos);
  atlas_json.replace(reference_offset, tile_reference.size(),
                     "tile.ui.help.topic-01.indexed8.source-999");
  const auto invalid_json = VS::Content::ReadHelpAtlas(
      std::as_bytes(std::span(atlas_json.data(), atlas_json.size())),
      metadata_file.name);
  REQUIRE_FALSE(invalid_json.has_value());
  CHECK(invalid_json.error().find("references missing tile") !=
        std::string::npos);
}
}  // namespace

TEST_CASE("HF1 atlas metadata preserves tile, sprite and palette references",
          "[content-images][help-atlas]") {
  const Bytes assets = HelpAssetBytes(2, 32);
  const std::array<std::uint16_t, 2> tile_indices{0, 1};
  const auto converted = VS::Extract::ConvertHelpAtlas(
      HelpSource(assets, HelpPageBytes(256, 16, tile_indices, 16, 16)));
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted.has_value());
  REQUIRE(converted->size() == 1);

  const auto& image = converted->front();
  const auto& metadata_file = HelpAtlasMetadataFile(image);
  const auto metadata = ReadAtlasMetadata(metadata_file);
  CheckAtlasIdentity(metadata);
  CheckAtlasTilesAndPalettes(metadata);
  CheckAtlasSprite(metadata);
  const auto decoded = DecodedImage(image);
  CHECK(VS::Content::ValidateHelpAtlasImage(metadata, decoded).has_value());
  CheckMissingTileRejection(metadata);
  CheckMissingTileJsonRejection(metadata_file);
}
