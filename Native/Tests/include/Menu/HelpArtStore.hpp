#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/HelpArt.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/HelpIllustrations.hpp"
#include "Content/HelpPage.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/HelpAtlasConversion.hpp"
#include "Extract/HelpPageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"

// Synthetic HELPnn.HF1/HF0 files and a temporary data store holding their
// converted native help atlases and pages.
namespace help_art_tests {
using Bytes = std::vector<std::byte>;

inline void Put16(Bytes& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::byte>(value & 0xFFU));
  bytes.push_back(static_cast<std::byte>(value >> 8U));
}

inline void Put32(Bytes& bytes, std::uint32_t value) {
  Put16(bytes, static_cast<std::uint16_t>(value & 0xFFFFU));
  Put16(bytes, static_cast<std::uint16_t>(value >> 16U));
}

// An HF1 file: its counts, `tiles` tiles whose bytes count up from 1 and
// `cluts` CLUTs whose colours count up from 0x8000.
inline Bytes HelpAssetBytes(std::uint32_t tiles, std::uint32_t cluts) {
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

// An HF0 page with no text and one illustration record of `colors` colours
// at CLUT `palette`, drawn from `tiles`.
inline Bytes HelpPageBytes(std::int16_t colors, std::int16_t palette,
                           std::span<const std::uint16_t> tiles,
                           std::int16_t width, std::int16_t height) {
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

// An HF0 page with neither text nor illustrations, as the placeholder
// topics have.
inline Bytes EmptyHelpPageBytes() {
  Bytes bytes;
  Put32(bytes, 0);
  Put32(bytes, 4);
  Put32(bytes, 0);
  Put32(bytes, 0);
  Put16(bytes, 0);
  Put32(bytes, 0);
  return bytes;
}

// The art an HF1 file holds, read straight from its bytes as the HF1 upload
// did: two counts, then 128-byte tiles of little-endian halfwords and
// 16-colour CLUTs, each in slot order. Empty when the file is too short.
inline VS::Content::HelpArt Hf1Art(std::span<const std::byte> bytes) {
  const auto read16 = [&](std::size_t at) {
    return static_cast<std::uint16_t>(
        std::to_integer<std::uint16_t>(bytes[at]) |
        static_cast<std::uint16_t>(std::to_integer<std::uint16_t>(bytes[at + 1])
                                   << 8U));
  };
  const auto read32 = [&](std::size_t at) {
    return static_cast<std::uint32_t>(read16(at)) |
           (static_cast<std::uint32_t>(read16(at + 2)) << 16U);
  };
  VS::Content::HelpArt art;
  if (bytes.size() < 8) return art;
  const std::size_t tiles = read32(0);
  const std::size_t cluts = read32(4);
  const std::size_t tile_bytes = VS::Content::kHelpArtTileHalfwords * 2;
  const std::size_t clut_bytes = VS::Content::kHelpArtClutColors * 2;
  if (bytes.size() < 8 + (tiles * tile_bytes) + (cluts * clut_bytes)) {
    return art;
  }
  std::size_t at = 8;
  for (std::size_t slot = 0; slot < tiles; ++slot) {
    VS::Content::HelpArtTile& tile = art.tiles.emplace_back();
    tile.slot = static_cast<std::uint32_t>(slot);
    for (std::uint16_t& word : tile.words) {
      word = read16(at);
      at += 2;
    }
  }
  for (std::size_t slot = 0; slot < cluts; ++slot) {
    VS::Content::HelpArtClut& clut = art.cluts.emplace_back();
    clut.slot = static_cast<std::uint32_t>(slot);
    for (std::uint16_t& color : clut.colors) {
      color = read16(at);
      at += 2;
    }
  }
  return art;
}

// An HF1 file of `tiles` 8-bit tiles and one 256-colour palette, and the HF0
// page whose one illustration draws all of them.
inline std::pair<Bytes, Bytes> EightBitTopic(std::uint16_t tiles) {
  std::vector<std::uint16_t> indices(tiles);
  for (std::uint16_t index = 0; index < tiles; ++index) indices[index] = index;
  return {HelpAssetBytes(tiles, 16), HelpPageBytes(256, 0, indices, 16, 16)};
}

inline VS::Content::NativeText HelpLine(std::string_view text) {
  auto line = VS::Content::ParseNativeText(text, "help line");
  if (!line) throw std::runtime_error(line.error());
  return std::move(*line);
}

// The HF0 file of `page`; empty when HF0 cannot hold it.
inline Bytes HelpPageHf0(const VS::Content::HelpPage& page) {
  auto bytes = VS::Extract::EncodeHelpPageHf0(page);
  return bytes ? *std::move(bytes) : Bytes{};
}

// The one 16 x 16 8-bit illustration TextTopic draws from tiles 0 and 1.
inline VS::Content::HelpPageSprite TextTopicSprite() {
  return {.at = {.x = 5, .y = 7},
          .width = 16,
          .height = 16,
          .four_bit = false,
          .clut = 0,
          .tiles = {0, 1},
          .blink = std::nullopt};
}

// An HF1 file of two 8-bit tiles and one 256-colour palette, and the HF0
// page of `lines` whose one illustration (TextTopicSprite) draws both.
inline std::pair<Bytes, Bytes> TextTopic(
    std::span<const std::string_view> lines) {
  VS::Content::HelpPage page{
      .lines = {}, .illustrations = {TextTopicSprite()}, .diagram_lines = {}};
  for (const std::string_view line : lines) {
    page.lines.push_back(HelpLine(line));
  }
  return {HelpAssetBytes(2, 16), HelpPageHf0(page)};
}

// A temporary store whose topics' help atlases, and on request pages, are
// converted from synthetic HF1/HF0 sources; it is the current store while
// open.
class HelpArtStore {
 public:
  HelpArtStore()
      : root_(
            std::filesystem::temp_directory_path() /
            std::format(
                "vs-nativeport-help-art-{}",
                std::chrono::steady_clock::now().time_since_epoch().count())) {}
  // NOLINTNEXTLINE(bugprone-exception-escape): cleanup uses the error_code API.
  ~HelpArtStore() {
    override_.Restore();
    std::error_code error;
    std::filesystem::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "help art fixture left files: %s\n",
                   error.message().c_str());
    }
  }
  HelpArtStore(const HelpArtStore&) = delete;
  HelpArtStore& operator=(const HelpArtStore&) = delete;
  HelpArtStore(HelpArtStore&&) = delete;
  HelpArtStore& operator=(HelpArtStore&&) = delete;

  // Topic 1 to 14's HF1 and HF0 sources.
  void AddTopic(std::uint32_t topic, Bytes assets, Bytes page) {
    sources_.push_back({.path = std::format("SMALL/HELP{:02}.HF1", topic),
                        .bytes = std::move(assets)});
    sources_.push_back({.path = std::format("SMALL/HELP{:02}.HF0", topic),
                        .bytes = std::move(page)});
  }

  // The save text sources whose shared text catalog the help pages extend:
  // ConvertHelpPages runs the save text converter first.
  void AddSaveTextSources() {
    if (!save_text_.empty()) return;
    Bytes mcman(1600);
    for (const auto& [offset, label] :
         {std::pair{1558, "YES"}, std::pair{1564, "NO"}}) {
      const auto encoded = VS::Content::EncodeGameText(label, "save choice");
      if (!encoded) throw std::runtime_error(encoded.error());
      std::ranges::copy(*encoded, mcman.begin() + offset);
    }
    save_text_.push_back({.path = "MENU/MCMAN.BIN", .bytes = std::move(mcman)});
    save_text_.push_back({.path = "TITLE/TITLE.PRG", .bytes = Bytes(0x54B68)});
  }

  // Converts the topics' pages as VS.Extract help-pages does and reopens the
  // store; the atlases must be converted already (Open).
  [[nodiscard]] std::expected<VS::Extract::TableConversionReport, std::string>
  ConvertPages(bool force = false) {
    auto converted = VS::Extract::ConvertHelpPages(root_, force);
    if (!converted) return std::unexpected(converted.error());
    if (auto opened = VS::Content::DataStore::Open(root_); !opened) {
      return std::unexpected(opened.error());
    }
    return converted;
  }

  // Open, then ConvertPages.
  [[nodiscard]] std::expected<void, std::string> OpenWithPages() {
    AddSaveTextSources();
    if (auto opened = Open(); !opened) {
      return opened;
    }
    if (auto converted = ConvertPages(); !converted) {
      return std::unexpected(converted.error());
    }
    return {};
  }

  // Lists the sources and opens the store without converting them, as
  // before VS.Extract images has run.
  [[nodiscard]] std::expected<void, std::string> OpenSourcesOnly() {
    WriteSources();
    return VS::Content::DataStore::Open(root_);
  }

  // Converts the topics, records `converter_version` for the help atlas
  // converter and opens the store.
  [[nodiscard]] std::expected<void, std::string> Open(
      std::uint32_t converter_version =
          VS::Content::kHelpAtlasConverter.version) {
    WriteSources();
    VS::Content::ConversionManifest manifest;
    manifest.converters.emplace(
        std::string(VS::Content::kHelpAtlasConverter.name), converter_version);
    for (std::size_t pair = 0; pair + 1 < sources_.size(); pair += 2) {
      auto converted = VS::Extract::ConvertHelpAtlas(
          {.assets = sources_[pair], .page = sources_[pair + 1]});
      if (!converted) return std::unexpected(converted.error());
      for (auto& image : *converted) {
        if (auto written = VS::Extract::WriteImageFiles(
                root_ / image.location.directory, image.files);
            !written) {
          return std::unexpected(written.error());
        }
        manifest.outputs.push_back(std::move(image.output));
      }
    }
    std::ranges::sort(manifest.outputs, {}, &VS::Content::ConversionOutput::id);
    if (auto written = VS::Extract::WriteConversionManifest(root_, manifest);
        !written) {
      return std::unexpected(written.error());
    }
    return VS::Content::DataStore::Open(root_);
  }

  // Rewrites the native files of a converted atlas, as an author editing
  // them would, and reopens the store; the HF1/HF0 sources stay as they are.
  [[nodiscard]] std::expected<void, std::string> EditAtlas(
      std::uint32_t topic, VS::Content::ImageDepth depth,
      const std::function<void(VS::Content::HelpAtlasAssets&)>& edit) {
    const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
    if (store == nullptr || store->Conversions() == nullptr) {
      return std::unexpected("the help art store is not open");
    }
    const std::string id = VS::Content::HelpAtlasImageId(topic, depth);
    const VS::Content::ConversionOutput* const output =
        store->Conversions()->Find(id);
    auto assets =
        VS::Content::LoadHelpAtlasAssets(root_, *store->Conversions(), id);
    if (output == nullptr || !assets) {
      return std::unexpected(assets ? id + " is not registered"
                                    : assets.error());
    }
    const auto atlas_file =
        std::ranges::find_if(output->files, [](const std::string& file) {
          return file.ends_with(VS::Content::kHelpAtlasSuffix);
        });
    if (atlas_file == output->files.end()) {
      return std::unexpected(id + " lists no atlas");
    }
    edit(*assets);
    auto atlas_text = VS::Content::WriteHelpAtlas(assets->atlas);
    if (!atlas_text) return std::unexpected(atlas_text.error());
    const std::filesystem::path atlas_path = root_ / *atlas_file;
    std::string stem = atlas_path.filename().string();
    stem.resize(stem.size() - VS::Content::kHelpAtlasSuffix.size());
    auto image_files = VS::Extract::EncodeImageFiles(assets->image, stem);
    if (!image_files) return std::unexpected(image_files.error());
    if (auto written = VS::Extract::WriteImageFiles(atlas_path.parent_path(),
                                                    *image_files);
        !written) {
      return std::unexpected(written.error());
    }
    WriteFile(atlas_path,
              std::as_bytes(std::span(atlas_text->data(), atlas_text->size())));
    return VS::Content::DataStore::Open(root_);
  }

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }

 private:
  static constexpr std::uint32_t kFirstLba = 1000;
  static constexpr std::uint32_t kLbaStride = 100;
  static constexpr std::string_view kTitleAsset = "asset.title.title.prg";

  void WriteSources() const {
    std::string files = "lba\tsize\tform\tpath\n";
    VS::Content::JsonDocument assets{
        {"schema", "vs.assets"},
        {"schema_version", 1},
        {"assets", VS::Content::JsonDocument::array()}};
    std::uint32_t lba = kFirstLba;
    for (const auto* list : {&sources_, &save_text_}) {
      for (const VS::Extract::SourceFile& source : *list) {
        WriteFile(root_ / "disc" / source.path, source.bytes);
        files += std::format("{}\t{}\traw\t{}\n", lba, source.bytes.size(),
                             source.path);
        assets["assets"].push_back(
            {{"id", VS::Content::AssetIdForDiscPath(source.path).value_or("")},
             {"file", "disc/" + source.path},
             {"bytes", source.bytes.size()},
             {"provenance", {{"disc_path", source.path}, {"lba", lba}}}});
        lba += kLbaStride;
      }
    }
    WriteText(root_ / VS::Content::DataStore::ManifestName, files);
    // The save text converter's sources must be cataloged assets.
    if (!save_text_.empty()) {
      WriteText(root_ / "catalogs" / "assets.json",
                VS::Content::FormatJsonText(assets));
      WriteText(root_ / "catalogs" / "audio.json",
                VS::Content::FormatJsonText(AudioCatalog()));
    }
  }

  // An audio catalog whose every table names TITLE.PRG, as the asset catalog
  // requires one beside it.
  static VS::Content::JsonDocument AudioCatalog() {
    const auto table = [](int count) {
      auto rows = VS::Content::JsonDocument::array();
      for (int index = 0; index < count; ++index) {
        rows.push_back({{"legacyId", index}, {"asset", kTitleAsset}});
      }
      return rows;
    };
    return {{"schema", "vs.audio"},
            {"schema_version", 1},
            {"music", table(200)},
            {"sfx_banks", table(100)},
            {"wave_banks", table(100)},
            {"menu",
             {{"sample_banks", {kTitleAsset, kTitleAsset}},
              {"effect_sample_bank", kTitleAsset},
              {"effect_programs", kTitleAsset}}}};
  }

  static void WriteText(const std::filesystem::path& path,
                        std::string_view text) {
    WriteFile(path, std::as_bytes(std::span(text.data(), text.size())));
  }

  static void WriteFile(const std::filesystem::path& path,
                        std::span<const std::byte> bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  }

  VS::Content::DataStore::ScopedOverride override_;
  std::filesystem::path root_;
  std::vector<VS::Extract::SourceFile> sources_;
  std::vector<VS::Extract::SourceFile> save_text_;
};

// The atlas grown to `tiles` tiles: each new tile's texels are its index's
// low byte. Its sprites and palettes stay as they are.
inline void GrowAtlas(VS::Content::HelpAtlasAssets& assets, std::uint32_t tiles,
                      std::uint32_t topic) {
  VS::Content::HelpAtlasDocument& atlas = assets.atlas;
  VS::Content::NativeImage& image = assets.image.image;
  const std::uint32_t old_tiles =
      static_cast<std::uint32_t>(atlas.tiles.size());
  const std::uint32_t rows = (tiles + atlas.columns - 1) / atlas.columns;
  atlas.height = rows * atlas.tile_height;
  image.height = atlas.height;
  image.indices.resize(static_cast<std::size_t>(image.width) * image.height);
  for (std::uint32_t index = old_tiles; index < tiles; ++index) {
    const std::uint32_t u0 = (index % atlas.columns) * atlas.tile_width;
    const std::uint32_t v0 = (index / atlas.columns) * atlas.tile_height;
    atlas.tiles.push_back(
        {.id = VS::Content::HelpAtlasTileId(topic, atlas.depth, index),
         .source_index = index,
         .uv_rect = {.u0 = u0,
                     .v0 = v0,
                     .u1 = u0 + atlas.tile_width,
                     .v1 = v0 + atlas.tile_height}});
    for (std::uint32_t y = v0; y < v0 + atlas.tile_height; ++y) {
      for (std::uint32_t x = u0; x < u0 + atlas.tile_width; ++x) {
        image.indices.at((static_cast<std::size_t>(y) * image.width) + x) =
            static_cast<std::uint8_t>(index & 0xFFU);
      }
    }
  }
}
}  // namespace help_art_tests
