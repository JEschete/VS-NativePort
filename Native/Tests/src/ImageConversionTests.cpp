#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingArt.hpp"
#include "Content/GimComposition.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/HelpIllustrations.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeImage.hpp"
#include "Content/ResultImages.hpp"
#include "Content/TimFile.hpp"
#include "Core/Sha256.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/DisConversion.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "Extract/EndingArtConversion.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/EventScriptConversion.hpp"
#include "Extract/GimConversion.hpp"
#include "Extract/HelpAtlasConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/PuzzleChallengeConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "Menu/HelpArtStore.hpp"
#include "TestSupport/AudioConversionFixture.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"

namespace {
namespace Content = VS::Content;
namespace Extract = VS::Extract;
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;
using DataFiles = std::map<std::string, Bytes, std::less<>>;
constexpr std::size_t kFbcPaletteEntries = 256;
constexpr std::size_t kFbcRowBytes = kFbcPaletteEntries * sizeof(std::uint16_t);

void Put16(Bytes& bytes, std::uint16_t value) {
  bytes.push_back(static_cast<std::byte>(value & 0xFFU));
  bytes.push_back(static_cast<std::byte>(value >> 8U));
}

void Put32(Bytes& bytes, std::uint32_t value) {
  Put16(bytes, static_cast<std::uint16_t>(value & 0xFFFFU));
  Put16(bytes, static_cast<std::uint16_t>(value >> 16U));
}

void Put16At(Bytes& bytes, std::size_t offset, std::uint16_t value) {
  bytes.at(offset) = static_cast<std::byte>(value & 0xFFU);
  bytes.at(offset + 1) = static_cast<std::byte>(value >> 8U);
}

Bytes GimBytes(std::uint16_t palette_mode) {
  constexpr std::size_t kPaletteOffsetWords = 6;
  constexpr std::size_t kOwnedPaletteOffsetWords = 320;
  constexpr std::size_t kStripWords = std::size_t{64} * 15;
  const bool owned_palette = palette_mode == 2;
  const std::size_t strip_block_words = owned_palette ? 36 * 16 : 20 * 16;
  const std::size_t strips_offset_words =
      kPaletteOffsetWords + strip_block_words;
  Bytes bytes(4096, std::byte{});
  Put16At(bytes, 0, 0x0101);
  Put16At(bytes, 2,
          static_cast<std::uint16_t>(((strip_block_words / 16) << 8U) | 1U));
  Put16At(bytes, 4, palette_mode);
  Put16At(bytes, 6, 0);
  Put16At(bytes, 8, 0x0200);
  for (std::size_t index = 0; index < 64 + 256; ++index) {
    Put16At(bytes, (kPaletteOffsetWords + index) * 2,
            static_cast<std::uint16_t>(index));
  }
  if (owned_palette) {
    for (std::size_t index = 0; index < 256; ++index) {
      Put16At(bytes,
              (kPaletteOffsetWords + kOwnedPaletteOffsetWords + index) * 2,
              static_cast<std::uint16_t>(0x8000U | index));
    }
  }
  for (std::size_t index = 0; index < kStripWords; ++index) {
    Put16At(bytes, (strips_offset_words + index) * 2,
            static_cast<std::uint16_t>(index));
  }
  return bytes;
}

std::uint16_t Read16(std::span<const std::byte> bytes, std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<std::uint32_t>(bytes[offset]) |
      (std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8U));
}

std::uint32_t Read32(std::span<const std::byte> bytes, std::size_t offset) {
  return std::to_integer<std::uint32_t>(bytes[offset]) |
         (std::to_integer<std::uint32_t>(bytes[offset + 1]) << 8U) |
         (std::to_integer<std::uint32_t>(bytes[offset + 2]) << 16U) |
         (std::to_integer<std::uint32_t>(bytes[offset + 3]) << 24U);
}

Bytes TimBytes() {
  Bytes bytes;
  Put32(bytes, 0x10);
  Put32(bytes, 0x9);
  Put32(bytes, 12 + (256 * 2));
  Put16(bytes, 0);
  Put16(bytes, 480);
  Put16(bytes, 256);
  Put16(bytes, 1);
  for (std::uint16_t word = 0; word < 256; ++word) Put16(bytes, word);
  Put32(bytes, 12 + (4 * 2));
  Put16(bytes, 512);
  Put16(bytes, 0);
  Put16(bytes, 4);
  Put16(bytes, 1);
  for (std::uint16_t word = 0; word < 4; ++word) Put16(bytes, word);
  return bytes;
}

Bytes FbcBytes(std::size_t rows) {
  Bytes bytes;
  for (std::size_t index = 0; index < rows * kFbcPaletteEntries; ++index) {
    std::uint16_t word = static_cast<std::uint16_t>(index * 37U);
    if (index == 0) word = 0x0000;
    if (index == 1) word = 0x8000;
    if (index == 2) word = 0x8001;
    if (index == 3) word = 0x7FFF;
    Put16(bytes, word);
  }
  return bytes;
}

Bytes LayoutBytes(std::uint8_t depth_code = 1, std::uint16_t tile_height = 1,
                  std::uint32_t unknown = 0) {
  Bytes bytes;
  Put32(bytes, 1);
  Put32(bytes, 1);
  Put32(bytes, unknown);
  bytes.resize(36);
  bytes[16] = std::byte{1};
  bytes[18] = static_cast<std::byte>(tile_height & 0xFFU);
  bytes[19] = static_cast<std::byte>(tile_height >> 8U);
  bytes[27] = static_cast<std::byte>(depth_code);
  return bytes;
}

auto ConvertBackgroundTim(const Bytes& tim, const Bytes& layout) {
  return Extract::ConvertTim(
      {.tim = {.path = "BG/001OP01A.TIM", .bytes = tim},
       .layout =
           Extract::SourceFile{.path = "BG/001OP01A.FAR", .bytes = layout},
       .material =
           Content::ImageMaterial{
               .zero_word = Content::ZeroWord::kTransparent,
               .semi_transparency = Content::SemiTransparency::kOff},
       .unreferenced = false,
       .note = {}});
}

Bytes LayoutWithSkippedTile() {
  Bytes bytes = LayoutBytes(0, 0);
  bytes[0] = std::byte{2};
  std::ranges::fill(bytes.begin() + 16, bytes.begin() + 20, std::byte{});
  bytes.insert(bytes.end(), 24, std::byte{});
  bytes[36 + 4] = std::byte{1};
  bytes[36 + 6] = std::byte{1};
  bytes[36 + 15] = std::byte{1};
  return bytes;
}

Bytes Direct24TimBytes() {
  Bytes bytes;
  Put32(bytes, 0x10);
  Put32(bytes, 3);
  Put32(bytes, 16);
  Put16(bytes, 0);
  Put16(bytes, 0);
  Put16(bytes, 2);
  Put16(bytes, 1);
  Put16(bytes, 0x1234);
  Put16(bytes, 0x5678);
  return bytes;
}

class TemporaryData {
 public:
  TemporaryData() {
    // The sequence keeps roots made within one clock tick apart.
    static unsigned sequence = 0;
    root_ = fs::temp_directory_path() /
            ("vs-image-conversion-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence++));
    fs::create_directories(root_ / "disc");
  }

  // NOLINTNEXTLINE(bugprone-exception-escape): errors use the error_code API.
  ~TemporaryData() {
    std::error_code error;
    fs::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "image conversion fixture left files: %s\n",
                   error.message().c_str());
    }
  }

  TemporaryData(const TemporaryData&) = delete;
  TemporaryData& operator=(const TemporaryData&) = delete;

  const fs::path& Root() const { return root_; }

  void Write(std::string_view path, std::span<const std::byte> bytes) const {
    const fs::path file = root_ / "disc" / fs::path(path);
    fs::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    REQUIRE(output.good());
  }

  void WriteManifest(const DataFiles& files) const {
    std::ofstream output(root_ / Content::DataStore::ManifestName);
    output << "lba\tsize\tform\tpath\n";
    std::uint32_t lba = 100;
    for (const auto& [path, bytes] : files) {
      output << lba << '\t' << bytes.size() << "\traw\t" << path << '\n';
      lba += static_cast<std::uint32_t>((bytes.size() + 2047) / 2048);
      Write(path, bytes);
    }
    REQUIRE(output.good());
  }

 private:
  fs::path root_;
};

Bytes ReadBytes(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  const std::vector<char> chars{std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>()};
  Bytes bytes(chars.size());
  for (std::size_t index = 0; index < chars.size(); ++index) {
    bytes[index] =
        static_cast<std::byte>(static_cast<unsigned char>(chars[index]));
  }
  return bytes;
}

Content::ConversionManifest RequiredManifest(const fs::path& root) {
  auto manifest = Content::LoadConversionManifest(root);
  REQUIRE(manifest.has_value());
  REQUIRE(manifest->has_value());
  return std::move(**manifest);
}

DataFiles BackgroundTimFiles() {
  return {{"BG/001OP01A.FAR", LayoutBytes()}, {"BG/001OP01A.TIM", TimBytes()}};
}

const Content::DataStore::Entry* EntryForSector(
    const std::vector<Content::DataStore::Entry>& entries,
    std::uint32_t sector) {
  const auto found = std::ranges::find_if(entries, [sector](const auto& entry) {
    return entry.ContainsSector(sector);
  });
  return found == entries.end() ? nullptr : &*found;
}

struct BackgroundSectors {
  std::uint32_t tim;
  std::uint32_t layout;
};

std::optional<BackgroundSectors> BackgroundSectorsIn(const Bytes& mpd) {
  constexpr std::size_t kRoomSectionLengthsBytes = 0x60;
  constexpr std::size_t kTiledBackgroundSection = 15;
  constexpr std::size_t kTiledTextureFileAt = 0x40;
  constexpr std::size_t kTiledLayoutFileAt = 0x84;
  constexpr std::size_t kTiledSectionBytes = kTiledLayoutFileAt + 8;
  REQUIRE(mpd.size() >= 4);
  const std::uint32_t room_offset = Read32(mpd, 0);
  if (room_offset == 0) return std::nullopt;
  REQUIRE(room_offset <= mpd.size());
  REQUIRE(mpd.size() - room_offset >= kRoomSectionLengthsBytes);
  std::array<std::uint32_t, 24> lengths{};
  for (std::size_t index = 0; index < lengths.size(); ++index) {
    lengths[index] = Read32(mpd, room_offset + (index * sizeof(std::uint32_t)));
  }
  if (lengths[kTiledBackgroundSection] == 0) return std::nullopt;
  std::uint64_t tiled_offset = room_offset + kRoomSectionLengthsBytes;
  for (std::size_t index = 0; index < kTiledBackgroundSection; ++index) {
    tiled_offset += lengths[index];
  }
  REQUIRE(tiled_offset <= mpd.size());
  REQUIRE(mpd.size() - tiled_offset >= kTiledSectionBytes);
  return BackgroundSectors{
      .tim = Read32(mpd, tiled_offset + kTiledTextureFileAt),
      .layout = Read32(mpd, tiled_offset + kTiledLayoutFileAt)};
}

std::set<std::string> ReferencedBackgroundTims(
    const fs::path& source_root,
    const std::vector<Content::DataStore::Entry>& entries,
    const Content::ConversionManifest& manifest) {
  std::set<std::string> referenced;
  for (const auto& entry : entries) {
    if (entry.form != "raw" || !entry.path.ends_with(".MPD")) continue;
    const Bytes mpd = ReadBytes(source_root / "disc" / fs::path(entry.path));
    const auto sectors = BackgroundSectorsIn(mpd);
    if (!sectors) continue;
    const auto* tim = EntryForSector(entries, sectors->tim);
    const auto* layout = EntryForSector(entries, sectors->layout);
    REQUIRE(tim != nullptr);
    REQUIRE(layout != nullptr);
    REQUIRE(tim->path.ends_with(".TIM"));
    REQUIRE(layout->path.ends_with(".FAR"));
    const std::string expected_layout =
        tim->path.substr(0, tim->path.size() - 3) + "FAR";
    CHECK(layout->path == expected_layout);
    auto image_id = Extract::ImageIdForDiscPath(tim->path);
    REQUIRE(image_id.has_value());
    CHECK(manifest.Find(*image_id) != nullptr);
    referenced.insert(tim->path);
  }
  return referenced;
}

DataFiles TimCorpusInputs(
    const fs::path& source_root,
    const std::vector<Content::DataStore::Entry>& entries) {
  DataFiles input_files;
  for (const auto& entry : entries) {
    if (entry.form != "raw" || !entry.path.ends_with(".TIM")) continue;
    const Bytes tim = ReadBytes(source_root / "disc" / fs::path(entry.path));
    if (tim.empty()) SKIP("An extracted TIM source file is unavailable");
    input_files.emplace(entry.path, tim);
    if (!entry.path.starts_with("BG/")) continue;
    const std::string layout_path =
        entry.path.substr(0, entry.path.size() - 3) + "FAR";
    const Bytes layout =
        ReadBytes(source_root / "disc" / fs::path(layout_path));
    if (layout.empty()) SKIP("An extracted background layout is unavailable");
    input_files.emplace(layout_path, layout);
  }
  if (input_files.empty()) SKIP("The extracted data has no standalone TIMs");
  return input_files;
}

DataFiles GimCorpusInputs(
    const fs::path& source_root,
    const std::vector<Content::DataStore::Entry>& entries) {
  DataFiles input_files;
  for (const auto& entry : entries) {
    if (entry.form != "raw" || !entry.path.starts_with("GIM/") ||
        !entry.path.ends_with(".GIM")) {
      continue;
    }
    const Bytes gim = ReadBytes(source_root / "disc" / fs::path(entry.path));
    if (gim.empty()) SKIP("An extracted GIM source file is unavailable");
    input_files.emplace(entry.path, gim);
  }
  if (input_files.empty()) SKIP("The extracted data has no GIM files");
  return input_files;
}

std::vector<std::byte> RebuildHelpTileBytes(const Content::NativeImage& image,
                                            std::uint32_t tile_count) {
  const bool four_bit = image.depth == Content::ImageDepth::kIndexed4;
  const std::size_t tile_width = four_bit ? 16 : 8;
  std::vector<std::byte> bytes;
  bytes.reserve(static_cast<std::size_t>(tile_count) *
                Content::kHelpSpriteTileBytes);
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

DataFiles::const_iterator FirstBackgroundTim(const DataFiles& input_files) {
  return std::ranges::find_if(input_files, [](const auto& item) {
    return item.first.starts_with("BG/") && item.first.ends_with(".TIM");
  });
}

std::uint64_t RoundedSizeOf(const Content::DataStore::Entry& entry) {
  return static_cast<std::uint64_t>(entry.SectorCount()) *
         Content::DataStore::kDataSectorBytes;
}

void VerifyCorpusTimRoundTrips(const fs::path& converted_root,
                               const DataFiles& input_files,
                               const Content::ConversionManifest& manifest) {
  for (const auto& [path, source] : input_files) {
    if (!path.ends_with(".TIM")) continue;
    const auto location = Extract::ImageLocationForDiscPath(path);
    REQUIRE(location.has_value());
    auto image = Content::LoadImageFiles(converted_root / location->directory,
                                         location->stem);
    REQUIRE(image.has_value());
    REQUIRE(image->provenance.tim.has_value());
    auto tim = VS::Content::TimFromImage(image->image, *image->provenance.tim);
    REQUIRE(tim.has_value());
    auto rebuilt = VS::Content::EncodeTim(*tim);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == source);
    CHECK(manifest.Find(image->id) != nullptr);
  }
}

std::uint16_t EditAuthoredPalette(const fs::path& directory,
                                  std::string_view stem) {
  auto authored = Content::LoadImageFiles(directory, stem);
  REQUIRE(authored.has_value());
  REQUIRE_FALSE(authored->image.palettes.empty());
  REQUIRE_FALSE(authored->image.palettes.front().empty());
  const std::uint16_t edited_word = static_cast<std::uint16_t>(
      authored->image.palettes.front().front() ^ std::uint16_t{1});
  authored->image.palettes.front().front() = edited_word;
  auto files = Extract::EncodeImageFiles(*authored, stem);
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(directory, *files).has_value());
  return edited_word;
}

struct BackgroundRead {
  const Content::DataStore& store;
  Content::ConvertedRead request;
  Content::ConvertedSource source;
};

BackgroundRead BackgroundReadOf(const Content::DataStore::Entry& entry) {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) {
    throw std::logic_error("fixture data store is not open");
  }
  const Content::ConvertedRead read{.lba = entry.lba,
                                    .rounded_size = RoundedSizeOf(entry),
                                    .extension = ".TIM",
                                    .converter = "tim-png"};
  auto source = Content::FindConvertedSource(*store, read);
  if (!source) throw std::logic_error(source.error());
  return {.store = *store, .request = read, .source = *source};
}

void RejectUnroundedBackgroundRead(const BackgroundRead& read,
                                   std::uint32_t source_size) {
  auto wrong_size = read.request;
  wrong_size.rounded_size = source_size;
  auto rejected = Content::FindConvertedSource(read.store, wrong_size);
  REQUIRE_FALSE(rejected.has_value());
  CHECK(rejected.error().find("sector-rounded size") != std::string::npos);
}

void VerifyBackgroundPaletteReload(const fs::path& source_root,
                                   const fs::path& converted_root,
                                   const DataFiles::value_type& background,
                                   const Content::DataStore::Entry& entry) {
  const auto read = BackgroundReadOf(entry);
  auto texture = Content::LoadConvertedImage(read.store, read.source);
  REQUIRE(texture.has_value());
  CHECK(Content::PackedWords(texture->image).size() ==
        static_cast<std::size_t>(texture->image.width) * texture->image.height /
            2);
  CHECK(texture->image.PaletteEntries() == 256);
  const auto location = Extract::ImageLocationForDiscPath(background.first);
  REQUIRE(location.has_value());
  const fs::path directory = converted_root / location->directory;
  const std::uint16_t edited_word =
      EditAuthoredPalette(directory, location->stem);
  auto reloaded = Content::LoadConvertedImage(read.store, read.source);
  REQUIRE(reloaded.has_value());
  CHECK(reloaded->image.palettes.front().front() == edited_word);
  CHECK(ReadBytes(source_root / "disc" / fs::path(background.first)) ==
        background.second);
  RejectUnroundedBackgroundRead(read, entry.size);
}

void VerifyBackgroundTextureEdit(const fs::path& source_root,
                                 const TemporaryData& converted_data,
                                 const DataFiles& input_files) {
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::Open(converted_data.Root()).has_value());
  REQUIRE(Content::DataStore::Get() != nullptr);
  CHECK(Content::DataStore::Get()->RequireConversions().has_value());
  const auto background = FirstBackgroundTim(input_files);
  REQUIRE(background != input_files.end());
  const Content::DataStore::Entry* const entry =
      Content::DataStore::Get()->Find(background->first);
  REQUIRE(entry != nullptr);
  VerifyBackgroundPaletteReload(source_root, converted_data.Root(), *background,
                                *entry);
}

void VerifyStaleDependency(TemporaryData& converted_data,
                           const std::string& layout_path,
                           const Bytes& original_layout) {
  Bytes changed_layout = original_layout;
  changed_layout.front() ^= std::byte{1};
  converted_data.Write(layout_path, changed_layout);
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::Open(converted_data.Root()).has_value());
  const auto required = Content::DataStore::Get()->RequireConversions();
  REQUIRE_FALSE(required.has_value());
  CHECK(required.error().find("stale tim-png dependency") != std::string::npos);
}

void VerifyMissingConvertedOutput(const TemporaryData& converted_data,
                                  const Content::ConversionManifest& manifest) {
  REQUIRE_FALSE(manifest.outputs.empty());
  const auto* files = manifest.FilesOf(manifest.outputs.front());
  REQUIRE(files != nullptr);
  REQUIRE_FALSE(files->files.empty());
  fs::remove(converted_data.Root() / fs::path(files->files.front()));
  Content::DataStore::ScopedOverride restore;
  REQUIRE(Content::DataStore::Open(converted_data.Root()).has_value());
  const auto required = Content::DataStore::Get()->RequireConversions();
  REQUIRE_FALSE(required.has_value());
  INFO(required.error());
  CHECK(required.error().find("missing tim-png output") != std::string::npos);
}

void VerifyDependencyInvalidation(TemporaryData& converted_data,
                                  const DataFiles& input_files,
                                  const Content::ConversionManifest& manifest) {
  const auto background = FirstBackgroundTim(input_files);
  REQUIRE(background != input_files.end());
  const std::string layout_path =
      background->first.substr(0, background->first.size() - 3) + "FAR";
  const auto layout = input_files.find(layout_path);
  REQUIRE(layout != input_files.end());
  VerifyStaleDependency(converted_data, layout_path, layout->second);
  converted_data.Write(layout_path, layout->second);
  VerifyMissingConvertedOutput(converted_data, manifest);
}

Content::ImageFileReader ReaderFor(
    const std::vector<Content::ImageFile>& files) {
  return [&files](const std::string& name) {
    const auto found =
        std::ranges::find(files, name, &Content::ImageFile::name);
    return found == files.end() ? Content::ImageFileBytes{}
                                : Content::ImageFileBytes{found->bytes};
  };
}

void OverwriteFile(const fs::path& path, const Bytes& bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  REQUIRE(output.good());
}

void RequiredActorConversions(const fs::path& root, bool force) {
  const auto models = Extract::ConvertDiscModels(root, force);
  INFO((models ? std::string{} : models.error()));
  REQUIRE(models.has_value());
  const auto weapons = Extract::ConvertDiscWeapons(root, force);
  INFO((weapons ? std::string{} : weapons.error()));
  REQUIRE(weapons.has_value());
  const auto sets = Extract::ConvertDiscAnimationSets(root, force);
  INFO((sets ? std::string{} : sets.error()));
  REQUIRE(sets.has_value());
  const auto textures = Extract::ConvertDiscActorTextures(root, force);
  INFO((textures ? std::string{} : textures.error()));
  REQUIRE(textures.has_value());
  const auto archetypes = Extract::ConvertDiscArchetypes(root, force);
  INFO((archetypes ? std::string{} : archetypes.error()));
  REQUIRE(archetypes.has_value());
}

template <typename Result>
void RequireConverted(const Result& result) {
  INFO((result ? std::string{} : result.error()));
  REQUIRE(result.has_value());
}

// Converts root's images and records its workshop recipe tables, character
// models, weapons, animation sets, actor textures, archetypes, sound banks, XA
// tracks and movies (none in these stores), so the store's conversion check
// has every required converter for the fixture's sources.
Extract::ImageConversionReport RequiredConversion(const fs::path& root,
                                                  bool force) {
  auto report = Extract::ConvertDiscImages(root, force);
  REQUIRE(report.has_value());
  RequireConverted(Extract::ConvertDiscTables(root, force));
  RequiredActorConversions(root, force);
  RequireConverted(Extract::ConvertDiscZones(root, force));
  RequireConverted(Extract::ConvertDiscRooms(root, force));
  RequireConverted(Extract::ConvertDiscPuzzleChallenges(root, force));
  RequireConverted(Extract::ConvertDiscEvents(root, force));
  RequireConverted(Extract::ConvertDiscAreaMaps(root, force));
  RequireConverted(Extract::ConvertDiscEffects(root, force));
  VS::test_support::RecordAudioConversions(root);
  return *report;
}

// The little-endian halfwords of an FBC or FBT file.
std::vector<std::uint16_t> WordsOf(const Bytes& source) {
  std::vector<std::uint16_t> words;
  for (std::size_t offset = 0; offset + 1 < source.size();
       offset += sizeof(std::uint16_t)) {
    words.push_back(Read16(source, offset));
  }
  return words;
}

// A converted FBC palette is one 256-entry direct-colour row per source row,
// holding exactly the source's colour words.
void CheckFbcImage(const Content::ImageDocument& decoded, const Bytes& source) {
  CHECK(decoded.image.depth == Content::ImageDepth::kDirect16);
  CHECK(decoded.image.width == kFbcPaletteEntries);
  CHECK(decoded.image.height == source.size() / kFbcRowBytes);
  CHECK(Content::PackedWords(decoded.image) == WordsOf(source));
}

DataFiles FbcCorpusInputs(
    const fs::path& source_root,
    const std::vector<Content::DataStore::Entry>& entries) {
  DataFiles inputs;
  for (const Content::DataStore::Entry& entry : entries) {
    if (entry.form != "raw" || !entry.path.ends_with(".FBC")) continue;
    const Bytes bytes = ReadBytes(source_root / "disc" / fs::path(entry.path));
    REQUIRE(bytes.size() == entry.size);
    inputs.emplace(entry.path, bytes);
  }
  return inputs;
}

void VerifyFbcCorpusOutput(const fs::path& converted_root,
                           const Content::ConversionManifest& manifest,
                           const std::string& path, const Bytes& source) {
  INFO(path);
  const auto id = Extract::ImageIdForDiscPath(path);
  REQUIRE(id.has_value());
  const auto* output = manifest.Find(*id + ".palette");
  REQUIRE(output != nullptr);
  CHECK(output->converter == Extract::kFbcPaletteConverterName);
  const auto location = Extract::ImageLocationForDiscPath(path);
  REQUIRE(location.has_value());
  const auto decoded = Content::LoadImageFiles(
      converted_root / "textures" / "effect" / "palettes", location->stem);
  REQUIRE(decoded.has_value());
  CHECK(decoded->provenance.source == path);
  CheckFbcImage(*decoded, source);
}

TEST_CASE("TIM image identifiers and paths are stable", "[content-images]") {
  CHECK(Extract::ImageIdForDiscPath("BG/001OP01A.TIM") ==
        "image.bg.castle-silhouette");
  CHECK(Extract::ImageIdForDiscPath("DBGFNT.TIM") == "image.root.dbgfnt");
  const Extract::ImageLocation expected_location{.directory = "textures/bg",
                                                 .stem = "castle-silhouette"};
  CHECK(Extract::ImageLocationForDiscPath("BG/001OP01A.TIM") ==
        expected_location);
  CHECK_FALSE(Extract::ImageIdForDiscPath("../bad.TIM").has_value());
  CHECK_FALSE(Extract::ImageLocationForDiscPath("BG/../bad.TIM").has_value());
}

void CheckGimConversionOutputs(
    const std::vector<Extract::ConvertedImage>& converted,
    const std::vector<Content::ConversionOutput>& expected,
    std::uint16_t palette_mode) {
  CHECK(converted.at(0).output.id == expected.at(1).id);
  CHECK(converted.at(1).output.id == expected.at(2).id);
  CHECK(converted.at(2).output.id == expected.at(0).id);
  CHECK(converted.at(0).output.converter ==
        Content::kGimCompositionConverter.name);
  CHECK(std::ranges::is_sorted(converted.at(0).output.files));
  CHECK(std::ranges::is_sorted(converted.at(1).output.files));
  CHECK(converted.at(0).files.size() == 3);
  CHECK(converted.at(1).files.size() == (palette_mode == 2 ? 3 : 2));
  CHECK(converted.at(2).output.files ==
        std::vector<std::string>{"textures/gim/test.composition.json"});
}

void CheckGimCompositionOutput(const Extract::ConvertedImage& converted,
                               std::uint16_t palette_mode) {
  const auto composition_file =
      std::ranges::find_if(converted.files, [](const Content::ImageFile& file) {
        return file.name.ends_with(Content::kGimCompositionSuffix);
      });
  REQUIRE(composition_file != converted.files.end());
  const auto composition = Content::ReadGimComposition(composition_file->bytes,
                                                       composition_file->name);
  REQUIRE(composition.has_value());
  REQUIRE(composition->layers.size() == 1);
  CHECK(composition->layers.front().palette_mode ==
        (palette_mode == 2 ? Content::GimPaletteMode::kIndexed8Owned
                           : Content::GimPaletteMode::kIndexed8Shared));
  CHECK(composition->layers.front().source_palette_mode ==
        composition->layers.front().palette_mode);
  CHECK(composition->layers.front().cells.front().source_word == 0x0200);
  CHECK(composition->layers.front().cells.front().page_offset == 0);
}

TEST_CASE("GIM conversion writes editable atlases and a readable composition",
          "[content-gim][content-images]") {
  for (const std::uint16_t palette_mode : {1, 2}) {
    CAPTURE(palette_mode);
    const Extract::SourceFile source{.path = "GIM/TEST.GIM",
                                     .bytes = GimBytes(palette_mode)};
    const auto expected = Extract::GimOutputsOf(source);
    REQUIRE(expected.has_value());
    REQUIRE(expected->size() == 3);

    const auto converted = Extract::ConvertGimFile(source);
    REQUIRE(converted.has_value());
    REQUIRE(converted->size() == 3);
    CheckGimConversionOutputs(*converted, *expected, palette_mode);
    CheckGimCompositionOutput(converted->at(2), palette_mode);
  }
}

TEST_CASE("GIM conversion rejects tile references beyond the source pages",
          "[content-gim][content-images]") {
  Bytes bytes = GimBytes(1);
  Put16At(bytes, 8, 0x0300);
  const auto converted = Extract::ConvertGimFile(
      {.path = "GIM/TEST.GIM", .bytes = std::move(bytes)});
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("outside 0..0") != std::string::npos);
}

void CheckGimManifestComposition(const fs::path& root,
                                 const Content::ConversionManifest& manifest) {
  const auto resources = Content::DataStore::LoadResources(root);
  REQUIRE(resources.has_value());
  CHECK((*resources)
            ->RequireConversion("asset.gim.test.gim",
                                Content::kGimCompositionConverter)
            .has_value());
  const auto assets =
      Content::LoadGimCompositionAssets(root, manifest, "asset.gim.test.gim");
  REQUIRE(assets.has_value());
  CHECK(assets->composition.layers.size() == 1);
  CHECK(assets->composition.source == "GIM/TEST.GIM");
  CHECK(assets->indexed4.id == "image.gim.test.indexed4");
  CHECK(assets->indexed4.image.width == 256);
  CHECK(assets->indexed8.id == "image.gim.test.indexed8");
  CHECK(assets->indexed8.image.width == 128);
}

template <typename Resources>
void CheckGimSourceInvalidation(const TemporaryData& data,
                                Resources& resources) {
  Bytes edited_source = GimBytes(2);
  Put16At(edited_source, 10, 0x7FFF);
  data.Write("GIM/TEST.GIM", edited_source);
  CHECK_FALSE(resources
                  ->RequireConversion("asset.gim.test.gim",
                                      Content::kGimCompositionConverter)
                  .has_value());
}

void CheckGimConversionReuse(const TemporaryData& data) {
  const auto first = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(first.has_value());
  CHECK(first->converted == 3);
  CHECK(first->unchanged == 0);
  const Content::ConversionManifest manifest = RequiredManifest(data.Root());
  const auto converter =
      manifest.converters.find(Content::kGimCompositionConverter.name);
  REQUIRE(converter != manifest.converters.end());
  CHECK(converter->second == Content::kGimCompositionConverter.version);
  CheckGimManifestComposition(data.Root(), manifest);

  const auto second = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(second.has_value());
  CHECK(second->converted == 0);
  CHECK(second->unchanged == 3);

  const auto resources = Content::DataStore::LoadResources(data.Root());
  REQUIRE(resources.has_value());
  CheckGimSourceInvalidation(data, *resources);
}

TEST_CASE("GIM conversion registers and reuses manifest-backed compositions",
          "[content-gim][content-images]") {
  TemporaryData data;
  data.WriteManifest({{"GIM/TEST.GIM", GimBytes(2)}});
  CheckGimConversionReuse(data);
}

TEST_CASE("GIM semantic identities retain source aliases and distinct variants",
          "[content-gim][content-images]") {
  TemporaryData data;
  data.WriteManifest({{"GIM/ENKEI.GIM", GimBytes(2)},
                      {"GIM/EPILOGUE.GIM", GimBytes(1)},
                      {"GIM/EPI_E01B.GIM", GimBytes(1)}});
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  const auto manifest = RequiredManifest(data.Root());
  const auto legacy = Content::LoadGimCompositionAssets(data.Root(), manifest,
                                                        "asset.gim.enkei.gim");
  if (!legacy) FAIL(legacy.error());
  CHECK(legacy->composition.id == "asset.gim.manor-fire");
  CHECK(legacy->composition.display_name ==
        "Duke Bardorba's manor in firelight");
  CHECK(legacy->indexed8.id == "image.gim.manor-fire.indexed8");
  CHECK(legacy->composition.source == "GIM/ENKEI.GIM");
  CHECK(manifest.Find("asset.gim.wanderer-caption") != nullptr);
  CHECK(manifest.Find("asset.gim.wanderer-caption-alternate") != nullptr);
}

void WriteLegacyAuthoredGim(const fs::path& root,
                            Content::GimCompositionAssets assets,
                            Content::ConversionManifest manifest) {
  assets.composition.id = "asset.gim.enkei.gim";
  assets.composition.display_name = "Authored manor artwork";
  assets.composition.indexed4_image_id = "image.gim.enkei.indexed4";
  assets.composition.indexed8_image_id = "image.gim.enkei.indexed8";
  auto& layer = assets.composition.layers.front();
  layer.image_id = assets.composition.indexed8_image_id;
  layer.columns = 251;
  layer.cells.resize(251);
  assets.indexed4.id = assets.composition.indexed4_image_id;
  assets.indexed8.id = assets.composition.indexed8_image_id;
  assets.indexed8.image.palettes.at(1).at(1) = 0x3456;
  for (const auto* image : {&assets.indexed4, &assets.indexed8}) {
    const bool indexed4 = image == &assets.indexed4;
    const auto files = Extract::EncodeImageFiles(
        *image, indexed4 ? "manor-fire.indexed4" : "manor-fire.indexed8");
    if (!files) FAIL(files.error());
    REQUIRE(Extract::WriteImageFiles(root / "textures" / "gim", *files));
  }
  const auto text = Content::WriteGimComposition(assets.composition);
  if (!text) FAIL(text.error());
  const auto bytes = std::as_bytes(std::span(*text));
  const std::vector<Content::ImageFile> files{
      {.name = "manor-fire.composition.json",
       .bytes = {bytes.begin(), bytes.end()}}};
  REQUIRE(Extract::WriteImageFiles(root / "textures" / "gim", files));
  manifest.converters.at(std::string(Content::kGimCompositionConverter.name)) =
      2;
  for (auto& output : manifest.outputs) {
    if (output.id.starts_with("asset.gim.")) {
      output.id = assets.composition.id;
    } else if (output.id.ends_with(".indexed4")) {
      output.id = assets.indexed4.id;
    } else {
      output.id = assets.indexed8.id;
    }
  }
  REQUIRE(Extract::WriteConversionManifest(root, manifest));
}

void CheckAuthoredGimUpgrade(const fs::path& root) {
  const auto upgraded = Content::LoadGimCompositionAssets(
      root, RequiredManifest(root), "asset.gim.manor-fire");
  if (!upgraded) FAIL(upgraded.error());
  CHECK(upgraded->composition.display_name == "Authored manor artwork");
  CHECK(upgraded->composition.layers.front().cells.size() == 251);
  CHECK(upgraded->indexed8.image.palettes.at(1).at(1) == 0x3456);
}

TEST_CASE("GIM identity upgrades preserve authored layouts and atlas colours",
          "[content-gim][content-images]") {
  TemporaryData data;
  data.WriteManifest({{"GIM/ENKEI.GIM", GimBytes(2)}});
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  const auto manifest = RequiredManifest(data.Root());
  auto assets = Content::LoadGimCompositionAssets(data.Root(), manifest,
                                                  "asset.gim.manor-fire");
  if (!assets) FAIL(assets.error());
  WriteLegacyAuthoredGim(data.Root(), std::move(*assets), manifest);
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  CheckAuthoredGimUpgrade(data.Root());
  const auto again = Extract::ConvertDiscImages(data.Root(), false);
  if (!again) FAIL(again.error());
  CHECK(again->converted == 0);
  CHECK(again->unchanged == 3);
}

TEST_CASE("GIM loading refuses a deleted atlas palette",
          "[content-gim][content-images]") {
  TemporaryData data;
  data.WriteManifest({{"GIM/TEST.GIM", GimBytes(2)}});
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  const auto manifest = RequiredManifest(data.Root());
  REQUIRE(fs::remove(data.Root() / "textures" / "gim" /
                     "test.indexed8.palettes.png"));
  const auto assets = Content::LoadGimCompositionAssets(data.Root(), manifest,
                                                        "asset.gim.test.gim");
  REQUIRE_FALSE(assets.has_value());
  CHECK(assets.error().find("palettes.png") != std::string::npos);
}

TEST_CASE("GIM conversion rejects unsupported and incomplete source tables",
          "[content-gim][content-images]") {
  const auto [offset, value] =
      GENERATE(std::pair<std::size_t, std::uint16_t>{0, 0},
               std::pair<std::size_t, std::uint16_t>{4, 3},
               std::pair<std::size_t, std::uint16_t>{6, 3},
               std::pair<std::size_t, std::uint16_t>{2, 0xFF01});
  Bytes bytes = GimBytes(2);
  Put16At(bytes, offset, value);
  const auto converted =
      Extract::ConvertGimFile({.path = "GIM/TEST.GIM", .bytes = bytes});
  REQUIRE_FALSE(converted.has_value());
  CHECK(converted.error().find("GIM/TEST.GIM") != std::string::npos);
}

TEST_CASE("background layout depth follows the rendered tiles",
          "[content-images]") {
  CHECK(Extract::BackgroundLayoutDepth(LayoutBytes()) ==
        Content::ImageDepth::kIndexed8);
  CHECK(Extract::BackgroundLayoutDepth(LayoutWithSkippedTile()) ==
        Content::ImageDepth::kIndexed8);
}

TEST_CASE("background layout rejects unsupported depth codes",
          "[content-images]") {
  CHECK_FALSE(Extract::BackgroundLayoutDepth(LayoutBytes(0)).has_value());
  CHECK_FALSE(Extract::BackgroundLayoutDepth(LayoutBytes(2)).has_value());
}

TEST_CASE("background layout rejects malformed extents", "[content-images]") {
  Bytes zero_width = LayoutBytes();
  std::ranges::fill(zero_width.begin(), zero_width.begin() + 4, std::byte{});
  CHECK_FALSE(Extract::BackgroundLayoutDepth(zero_width).has_value());
  Bytes zero_height = LayoutBytes();
  std::ranges::fill(zero_height.begin() + 4, zero_height.begin() + 8,
                    std::byte{});
  CHECK_FALSE(Extract::BackgroundLayoutDepth(zero_height).has_value());
  Bytes short_header(11);
  CHECK_FALSE(Extract::BackgroundLayoutDepth(short_header).has_value());
  Bytes no_draw = LayoutBytes(1, 0);
  no_draw[16] = std::byte{0};
  no_draw[17] = std::byte{0};
  CHECK_FALSE(Extract::BackgroundLayoutDepth(no_draw).has_value());
  Bytes wrong_size = LayoutBytes();
  wrong_size.push_back(std::byte{});
  CHECK_FALSE(Extract::BackgroundLayoutDepth(wrong_size).has_value());
}

TEST_CASE("TIM conversion records source and layout provenance",
          "[content-images]") {
  const Bytes tim = TimBytes();
  const Bytes layout = LayoutBytes();
  const std::string tim_hash = VS::Core::Sha256Hex(tim);
  const std::string layout_hash = VS::Core::Sha256Hex(layout);
  auto converted = ConvertBackgroundTim(tim, layout);
  REQUIRE(converted.has_value());
  CHECK(converted->output.id == "image.bg.castle-silhouette");
  CHECK(converted->output.source_sha256 == tim_hash);
  REQUIRE(converted->output.dependencies.size() == 1);
  CHECK(converted->output.dependencies[0].source == "BG/001OP01A.FAR");
  CHECK(converted->output.dependencies[0].source_sha256 == layout_hash);
  const std::vector<std::string> expected_files{
      "textures/bg/castle-silhouette.png",
      "textures/bg/castle-silhouette.image.json"};
  CHECK(converted->output.files == expected_files);
}

TEST_CASE("TIM conversion emits native indexed image files",
          "[content-images]") {
  const Bytes tim = TimBytes();
  const Bytes layout = LayoutBytes();
  auto converted = ConvertBackgroundTim(tim, layout);
  REQUIRE(converted.has_value());
  auto image = Content::DecodeImageFiles(
      "castle-silhouette",
      [&converted](const std::string& name) -> std::optional<Bytes> {
        for (const auto& file : converted->files) {
          if (file.name == name) return file.bytes;
        }
        return std::nullopt;
      });
  REQUIRE(image.has_value());
  CHECK(image->image.depth == Content::ImageDepth::kIndexed8);
  CHECK(image->image.width == 8);
  const Content::ImageMaterial expected_material{
      .zero_word = Content::ZeroWord::kTransparent,
      .semi_transparency = Content::SemiTransparency::kOff};
  CHECK(image->material == expected_material);
}

TEST_CASE("TIM conversion rejects trailing and unsupported source data",
          "[content-images]") {
  Bytes trailing = TimBytes();
  const Bytes layout = LayoutBytes();
  trailing.push_back(std::byte{});
  auto trailing_result = Extract::ConvertTim(
      {.tim = {.path = "BG/001OP01A.TIM", .bytes = std::move(trailing)},
       .layout =
           Extract::SourceFile{.path = "BG/001OP01A.FAR", .bytes = layout},
       .material = std::nullopt,
       .unreferenced = false,
       .note = {}});
  CHECK_FALSE(trailing_result.has_value());
  auto direct24 = Extract::ConvertTim(
      {.tim = {.path = "ROOT/24BIT.TIM", .bytes = Direct24TimBytes()},
       .layout = std::nullopt,
       .material = std::nullopt,
       .unreferenced = false,
       .note = {}});
  CHECK_FALSE(direct24.has_value());
}

TEST_CASE("conversion manifests are strict and deterministic",
          "[content-images][conversion]") {
  const std::string hash(64, 'a');
  Content::ConversionManifest manifest;
  manifest.converters["tim-png"] = 1;
  manifest.outputs.push_back({.id = "image.test",
                              .source = "TEST/IMAGE.TIM",
                              .source_sha256 = hash,
                              .converter = "tim-png",
                              .files = {"textures/test/IMAGE.png"},
                              .dependencies = {},
                              .unreferenced = false,
                              .note = {},
                              .alias_of = {}});
  const auto encoded = Extract::FormatConversionManifest(manifest);
  REQUIRE(encoded.has_value());
  const auto parsed = Content::ParseConversionManifest(
      std::as_bytes(std::span(encoded->data(), encoded->size())),
      "manifest.json");
  REQUIRE(parsed.has_value());
  CHECK(Extract::FormatConversionManifest(*parsed) == *encoded);

  std::string unknown = *encoded;
  unknown.insert(unknown.find('{') + 1, "\"unknown\":true,");
  CHECK_FALSE(Content::ParseConversionManifest(
                  std::as_bytes(std::span(unknown.data(), unknown.size())),
                  "manifest.json")
                  .has_value());
  std::string traversal = *encoded;
  traversal.replace(traversal.find("textures/test/IMAGE.png"),
                    std::string("textures/test/IMAGE.png").size(),
                    "../IMAGE.png");
  CHECK_FALSE(Content::ParseConversionManifest(
                  std::as_bytes(std::span(traversal.data(), traversal.size())),
                  "manifest.json")
                  .has_value());
  const auto with_schema = [&encoded](std::string_view version) {
    std::string text = *encoded;
    const std::string current = "\"schema_version\": 2";
    text.replace(text.find(current), current.size(),
                 std::format("\"schema_version\": {}", version));
    return text;
  };
  // Schema 1 manifests have no aliases and still load; later ones do not.
  const std::string older = with_schema("1");
  CHECK(
      Content::ParseConversionManifest(
          std::as_bytes(std::span(older.data(), older.size())), "manifest.json")
          .has_value());
  const std::string future = with_schema("3");
  CHECK_FALSE(Content::ParseConversionManifest(
                  std::as_bytes(std::span(future.data(), future.size())),
                  "manifest.json")
                  .has_value());
}

TEST_CASE("conversion manifests reject invalid dependencies and hashes",
          "[content-images][conversion]") {
  const std::string hash(64, 'a');
  Content::ConversionManifest manifest;
  manifest.converters["tim-png"] = 1;
  manifest.outputs.push_back({.id = "image.test",
                              .source = "TEST/IMAGE.TIM",
                              .source_sha256 = hash,
                              .converter = "tim-png",
                              .files = {"textures/test/IMAGE.png"},
                              .dependencies = {},
                              .unreferenced = false,
                              .note = {},
                              .alias_of = {}});
  manifest.outputs[0].dependencies = {
      {.source = "Z/FAR", .source_sha256 = hash},
      {.source = "A/FAR", .source_sha256 = hash}};
  CHECK_FALSE(Content::ValidateConversionManifest(manifest).has_value());
  manifest.outputs[0].dependencies.clear();
  manifest.outputs[0].source_sha256 = std::string(64, 'A');
  CHECK_FALSE(Content::ValidateConversionManifest(manifest).has_value());
}

TEST_CASE("required converter versions gate the loaded manifest",
          "[content-images][conversion]") {
  const std::array required{
      Content::ConverterVersion{.name = "tim-png", .version = 1}};
  Content::ConversionManifest manifest;
  CHECK_FALSE(Content::CheckRequiredConverters(manifest, required).has_value());
  manifest.converters["tim-png"] = 0;
  CHECK_FALSE(Content::CheckRequiredConverters(manifest, required).has_value());
  manifest.converters["tim-png"] = 1;
  CHECK(Content::CheckRequiredConverters(manifest, required).has_value());

  manifest.converters["other"] = 1;
  Extract::ReplaceConverterOutputs(manifest, "tim-png", 2,
                                   {{.id = "image.test",
                                     .source = "TEST/IMAGE.TIM",
                                     .source_sha256 = std::string(64, 'a'),
                                     .converter = "tim-png",
                                     .files = {"textures/test/IMAGE.png"},
                                     .dependencies = {},
                                     .unreferenced = false,
                                     .note = {},
                                     .alias_of = {}}});
  CHECK(manifest.converters["tim-png"] == 2);
  CHECK(manifest.converters.contains("other"));
  CHECK(manifest.outputs.size() == 1);
}

TEST_CASE("TIM conversion reuses unchanged outputs", "[content-images]") {
  TemporaryData data;
  const DataFiles files = BackgroundTimFiles();
  data.WriteManifest(files);

  const auto first = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(first.has_value());
  CHECK(first->converted == 1);
  CHECK(first->unchanged == 0);
  const fs::path png =
      data.Root() / "textures" / "bg" / "castle-silhouette.png";
  const Bytes generated = ReadBytes(png);
  REQUIRE_FALSE(generated.empty());

  const auto second = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(second.has_value());
  CHECK(second->converted == 0);
  CHECK(second->unchanged == 1);
}

TEST_CASE("FBC palettes round-trip as editable native images",
          "[content-images]") {
  const Bytes source = FbcBytes(2);
  const auto converted = Extract::ConvertFbcPalette(
      {.path = "EFFECT/E001_1.FBC", .bytes = source});
  REQUIRE(converted.has_value());
  CHECK(converted->output.id == "image.effect.e001_1.palette");
  CHECK(converted->output.converter == Extract::kFbcPaletteConverterName);
  CHECK(converted->location.directory == "textures/effect/palettes");
  CHECK(converted->location.stem == "E001_1");
  CHECK(std::ranges::find(converted->files, "E001_1.stp.png",
                          &Content::ImageFile::name) != converted->files.end());

  const auto decoded =
      Content::DecodeImageFiles("E001_1", ReaderFor(converted->files));
  REQUIRE(decoded.has_value());
  CHECK(decoded->provenance.source == "EFFECT/E001_1.FBC");
  CheckFbcImage(*decoded, source);
}

TEST_CASE("FBC conversion round-trips every 16-bit colour word",
          "[content-images]") {
  constexpr std::size_t kWordsPerFile = 5 * kFbcPaletteEntries;
  for (std::size_t first = 0; first <= 0xFFFFU; first += kWordsPerFile) {
    INFO("first word " << first);
    Bytes source;
    for (std::size_t index = 0; index < kWordsPerFile; ++index) {
      Put16(source, static_cast<std::uint16_t>((first + index) & 0xFFFFU));
    }
    const auto converted = Extract::ConvertFbcPalette(
        {.path = "EFFECT/E001_1.FBC", .bytes = source});
    REQUIRE(converted.has_value());
    const auto decoded =
        Content::DecodeImageFiles("E001_1", ReaderFor(converted->files));
    REQUIRE(decoded.has_value());
    REQUIRE(Content::PackedWords(decoded->image) == WordsOf(source));
  }
}

// Whether converting `source` as an FBC fails with an error naming `reason`.
bool FbcRejected(const Bytes& source, std::string_view reason) {
  const auto converted = Extract::ConvertFbcPalette(
      {.path = "EFFECT/E001_1.FBC", .bytes = source});
  return !converted.has_value() &&
         converted.error().find(reason) != std::string::npos;
}

TEST_CASE("FBC palette conversion rejects incomplete or oversized rows",
          "[content-images]") {
  SECTION("partial row") {
    CHECK(FbcRejected(Bytes(kFbcRowBytes - 1, std::byte{0}),
                      "whole 512-byte rows"));
  }
  SECTION("empty") {
    CHECK(FbcRejected({}, "whole 512-byte rows; it has 0 bytes"));
  }
  SECTION("truncated second row") {
    CHECK(FbcRejected(Bytes(kFbcRowBytes + kFbcRowBytes / 2, std::byte{0}),
                      "it has 768 bytes"));
  }
  SECTION("too many rows") { CHECK(FbcRejected(FbcBytes(6), "at most 5")); }
}

TEST_CASE("FBC conversion keeps unchanged palettes and edits until forced",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest({{"EFFECT/E001_1.FBC", FbcBytes(2)}});
  CHECK(RequiredConversion(data.Root(), false).converted == 1);
  const fs::path palette =
      data.Root() / "textures" / "effect" / "palettes" / "E001_1.png";
  const Bytes generated = ReadBytes(palette);
  REQUIRE_FALSE(generated.empty());
  const auto second = RequiredConversion(data.Root(), false);
  CHECK(second.converted == 0);
  CHECK(second.unchanged == 1);

  const Bytes edited{std::byte{0x01}, std::byte{0x02}};
  OverwriteFile(palette, edited);
  CHECK(RequiredConversion(data.Root(), false).unchanged == 1);
  CHECK(ReadBytes(palette) == edited);
  CHECK(RequiredConversion(data.Root(), true).converted == 1);
  CHECK(ReadBytes(palette) == generated);
}

TEST_CASE("FBC conversion removes the files of deleted sources",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest({{"EFFECT/E001_1.FBC", FbcBytes(2)}});
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  const auto manifest = RequiredManifest(data.Root());
  const auto* output = manifest.Find("image.effect.e001_1.palette");
  REQUIRE(output != nullptr);
  const fs::path palette =
      data.Root() / "textures" / "effect" / "palettes" / "E001_1.png";
  REQUIRE(fs::exists(palette));

  data.WriteManifest({});
  const auto removed = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(removed.has_value());
  CHECK(removed->removed == output->files.size());
  CHECK_FALSE(fs::exists(palette));
}

// The startup conversion check on `data`'s store: empty, or its error.
std::string ConversionError(const TemporaryData& data) {
  Content::DataStore::ScopedOverride restore;
  const auto opened = Content::DataStore::Open(data.Root());
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened.has_value());
  const auto required = Content::DataStore::Get()->RequireConversions();
  return required ? std::string{} : required.error();
}

TEST_CASE("Data stores require each FBC's current converted palette",
          "[content-images]") {
  TemporaryData data;
  const Bytes fbc = FbcBytes(2);
  data.WriteManifest({{"EFFECT/E001_1.FBC", fbc}});
  REQUIRE(RequiredConversion(data.Root(), false).converted == 1);
  CHECK(ConversionError(data).empty());

  SECTION("a missing palette image") {
    fs::remove(data.Root() / "textures" / "effect" / "palettes" / "E001_1.png");
    CHECK(ConversionError(data).find("missing fbc-palette-png output") !=
          std::string::npos);
  }
  SECTION("a changed source") {
    Bytes changed = fbc;
    changed.front() ^= std::byte{1};
    data.Write("EFFECT/E001_1.FBC", changed);
    CHECK(ConversionError(data).find(
              "stale fbc-palette-png source hash for EFFECT/E001_1.FBC") !=
          std::string::npos);
  }
  SECTION("a source without a palette") {
    data.WriteManifest(
        {{"EFFECT/E001_1.FBC", fbc}, {"EFFECT/E002_1.FBC", fbc}});
    CHECK(ConversionError(data).find(
              "no fbc-palette-png output for EFFECT/E002_1.FBC") !=
          std::string::npos);
  }
}

// The same two FBC files, converted into two separate data roots.
struct TwinFbcRoots {
  DataFiles files{{"EFFECT/E001_1.FBC", FbcBytes(2)},
                  {"EFFECT/E002_1.FBC", FbcBytes(1)}};
  TemporaryData first;
  TemporaryData second;

  TwinFbcRoots() {
    first.WriteManifest(files);
    second.WriteManifest(files);
    REQUIRE(RequiredConversion(first.Root(), false).converted == 2);
    REQUIRE(RequiredConversion(second.Root(), false).converted == 2);
  }
};

TEST_CASE("FBC conversion writes identical bytes in every data root",
          "[content-images]") {
  const TwinFbcRoots roots;
  CHECK(ReadBytes(roots.first.Root() / "manifest.json") ==
        ReadBytes(roots.second.Root() / "manifest.json"));
  for (const auto& output : RequiredManifest(roots.first.Root()).outputs) {
    for (const std::string& file : output.files) {
      INFO(file);
      const Bytes bytes = ReadBytes(roots.first.Root() / fs::path(file));
      REQUIRE_FALSE(bytes.empty());
      CHECK(bytes == ReadBytes(roots.second.Root() / fs::path(file)));
    }
  }
}

TEST_CASE("A changed FBC reconverts its own palette and no other",
          "[content-images]") {
  TwinFbcRoots roots;
  DataFiles changed = roots.files;
  changed["EFFECT/E001_1.FBC"].front() ^= std::byte{1};
  roots.first.WriteManifest(changed);
  const auto report = RequiredConversion(roots.first.Root(), false);
  CHECK(report.converted == 1);
  CHECK(report.unchanged == 1);
  const fs::path palettes = fs::path("textures") / "effect" / "palettes";
  CHECK(ReadBytes(roots.first.Root() / palettes / "E001_1.png") !=
        ReadBytes(roots.second.Root() / palettes / "E001_1.png"));
  CHECK(ReadBytes(roots.first.Root() / palettes / "E002_1.png") ==
        ReadBytes(roots.second.Root() / palettes / "E002_1.png"));
}

TEST_CASE("A malformed FBC fails the run before any palette publishes",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest({{"EFFECT/E001_1.FBC", FbcBytes(2)}});
  REQUIRE(RequiredConversion(data.Root(), false).converted == 1);
  const fs::path manifest = data.Root() / "manifest.json";
  const fs::path palettes = data.Root() / "textures" / "effect" / "palettes";
  const Bytes published = ReadBytes(manifest);
  const Bytes palette = ReadBytes(palettes / "E001_1.png");
  REQUIRE_FALSE(published.empty());

  Bytes changed = FbcBytes(2);
  changed.front() ^= std::byte{1};
  data.WriteManifest(
      {{"EFFECT/E001_1.FBC", changed},
       {"EFFECT/E002_1.FBC", Bytes(kFbcRowBytes - 1, std::byte{0})}});
  const auto failed = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE_FALSE(failed.has_value());
  CHECK(failed.error().find("EFFECT/E002_1.FBC") != std::string::npos);
  // The changed palette converted in memory only: nothing was written.
  CHECK(ReadBytes(manifest) == published);
  CHECK(ReadBytes(palettes / "E001_1.png") == palette);
  CHECK_FALSE(fs::exists(palettes / "E002_1.png"));
  // The store then refuses the stale palette instead of loading it.
  CHECK(ConversionError(data).find(
            "stale fbc-palette-png source hash for EFFECT/E001_1.FBC") !=
        std::string::npos);
}

// `data` with E001_1.FBC and its converted palette, opened.
struct ConvertedFbcStore {
  TemporaryData data;
  Bytes fbc = FbcBytes(2);
  Content::DataStore::ScopedOverride restore;

  ConvertedFbcStore() {
    data.WriteManifest({{"EFFECT/E001_1.FBC", fbc}});
    REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
    REQUIRE(Content::DataStore::Open(data.Root()).has_value());
  }
};

constexpr std::string_view kConvertedFbcPalette = "image.effect.e001_1.palette";

TEST_CASE("Live effect palettes load the converted rows by image id",
          "[content-images]") {
  {
    Content::DataStore::ScopedOverride none;
    const auto unopened =
        VS::Effects::LoadLiveEffectPalette(kConvertedFbcPalette);
    REQUIRE_FALSE(unopened.has_value());
    CHECK(unopened.error().find("no extracted-data store") !=
          std::string::npos);
  }
  ConvertedFbcStore store;
  const auto loaded = VS::Effects::LoadLiveEffectPalette(kConvertedFbcPalette);
  INFO((loaded ? std::string{} : loaded.error()));
  REQUIRE(loaded.has_value());
  CHECK(*loaded == WordsOf(store.fbc));

  // Another effect's palette, the FBC's own id and no id convert nothing.
  CHECK_FALSE(VS::Effects::LoadLiveEffectPalette("image.effect.e002_1.palette")
                  .has_value());
  CHECK_FALSE(
      VS::Effects::LoadLiveEffectPalette("image.effect.e001_1").has_value());
  CHECK_FALSE(VS::Effects::LoadLiveEffectPalette("").has_value());
}

TEST_CASE("Live effect palettes load edits to the converted image",
          "[content-images]") {
  ConvertedFbcStore store;
  const fs::path directory =
      store.data.Root() / "textures" / "effect" / "palettes";
  auto authored = Content::LoadImageFiles(directory, "E001_1");
  REQUIRE(authored.has_value());
  REQUIRE_FALSE(authored->image.texels.empty());
  authored->image.texels.front() = 0x7C1F;
  auto files = Extract::EncodeImageFiles(*authored, "E001_1");
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(directory, *files).has_value());
  const auto edited = VS::Effects::LoadLiveEffectPalette(kConvertedFbcPalette);
  REQUIRE(edited.has_value());
  CHECK(edited->front() == 0x7C1F);
  CHECK(ReadBytes(store.data.Root() / "disc" / "EFFECT" / "E001_1.FBC") ==
        store.fbc);
}

TEST_CASE("Live effect palettes refuse an edit that is not 256 entries wide",
          "[content-images]") {
  ConvertedFbcStore store;
  const fs::path directory =
      store.data.Root() / "textures" / "effect" / "palettes";
  auto authored = Content::LoadImageFiles(directory, "E001_1");
  REQUIRE(authored.has_value());
  // The same 512 colours, as four 128-entry rows.
  authored->image.width /= 2;
  authored->image.height *= 2;
  auto files = Extract::EncodeImageFiles(*authored, "E001_1");
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(directory, *files).has_value());
  const auto refused = VS::Effects::LoadLiveEffectPalette(kConvertedFbcPalette);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("is not a 256-entry effect palette") !=
        std::string::npos);
}

// A synthetic effect disc for the fbt-texture-png converter: EFFPURGE.BIN's
// tables at their file offsets (EffectTextureConversion.cpp), and per effect
// a package, a two-row FBC in palette slot 0 and texture pages.
constexpr std::size_t kEffPurgeBytes = 17264;
constexpr std::size_t kPurgeClutRows = 0x164C;
constexpr std::size_t kPurgePaletteFiles = 0x196C;
constexpr std::size_t kPurgeTextureCounts = 0x1FAC;
constexpr std::size_t kPurgeTextureSlots = 0x213C;
constexpr std::size_t kPurgeTextureFiles = 0x2430;
constexpr std::size_t kPurgePackageFiles = 0x2FFC;
constexpr std::size_t kPurgeEntryPointIndices = 0x363C;
constexpr std::size_t kPurgeEffectCount = 400;
// Every effect's entry points start past the table's 343: none runs a
// renderer, so no PLG module is needed.
constexpr std::uint32_t kPurgeEntryPointCount = 343;
constexpr std::size_t kPurgeExtentBytes = 4;
constexpr std::string_view kPurgePath = "EFFECT/EFFPURGE.BIN";
constexpr std::size_t kFbtBytes = std::size_t{64} * 256 * sizeof(std::uint16_t);
constexpr std::uint32_t kFirstTestLba = 100;  // TemporaryData::WriteManifest
// The v byte of a package's first descriptor, which no converter reads.
constexpr std::size_t kFirstDescriptorV = 13;

std::uint32_t SectorsOf(std::size_t bytes) {
  return static_cast<std::uint32_t>((bytes + 2047) / 2048);
}

// The files.tsv entries TemporaryData::WriteManifest lists for `files`.
std::vector<Content::DataStore::Entry> EntriesOf(const DataFiles& files) {
  std::vector<Content::DataStore::Entry> entries;
  std::uint32_t lba = kFirstTestLba;
  for (const auto& [path, bytes] : files) {
    entries.push_back({.path = path,
                       .lba = lba,
                       .size = static_cast<std::uint32_t>(bytes.size()),
                       .form = "raw"});
    lba += SectorsOf(bytes.size());
  }
  return entries;
}

std::uint32_t LbaOf(const DataFiles& files, std::string_view path) {
  const auto entries = EntriesOf(files);
  const auto found =
      std::ranges::find(entries, path, &Content::DataStore::Entry::path);
  REQUIRE(found != entries.end());
  return found->lba;
}

void Poke16(Bytes& bytes, std::size_t offset, std::uint32_t value) {
  bytes[offset] = static_cast<std::byte>(value & 0xFFU);
  bytes[offset + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
}

// A texture descriptor reading `width` texels from `u` of VRAM page 24 at
// `depth_code` (0 4-bit, 1 8-bit, 2 direct colour), with its CLUT at `entry`
// of the effect FBC's `row`.
struct FbtSample {
  std::uint32_t depth_code = 0;
  std::uint32_t row = 0;
  std::uint32_t entry = 0;
  std::uint32_t u = 0;
  std::uint32_t width = 0;
};

FbtSample Sample(std::uint32_t depth_code, std::uint32_t row = 0,
                 std::uint32_t entry = 0) {
  return {.depth_code = depth_code,
          .row = row,
          .entry = entry,
          .u = 0,
          .width = 16};
}

// A package whose texture block holds `samples`' descriptors and no frame
// channels, then its end block.
Bytes PackageBytes(std::span<const FbtSample> samples) {
  constexpr std::size_t kDescriptorBytes = 0x18;
  constexpr std::uint32_t kPage24 = 0x18;  // column 8 of the second row
  Bytes block;
  Put16(block, 0);  // frame channel count
  Put16(block, 4);  // where the descriptors start
  for (const FbtSample& sample : samples) {
    const std::size_t start = block.size();
    Put16(block, static_cast<std::uint16_t>(((240 + sample.row) << 6U) |
                                            ((768 + sample.entry) / 16)));
    Put16(block,
          static_cast<std::uint16_t>(kPage24 | (sample.depth_code << 7U)));
    block.push_back(static_cast<std::byte>(sample.u));
    block.push_back(std::byte{0});  // v
    block.push_back(static_cast<std::byte>(sample.width));
    block.resize(start + kDescriptorBytes);
  }
  Bytes package;
  Put32(package, static_cast<std::uint32_t>(block.size() + 4) | (1U << 16U));
  package.insert(package.end(), block.begin(), block.end());
  Put32(package, 0);  // the end block
  return package;
}

Bytes PackageBytes(std::initializer_list<FbtSample> samples) {
  return PackageBytes(std::span(samples.begin(), samples.size()));
}

// A 64 x 256-halfword effect texture page whose bytes start at `seed`.
Bytes FbtBytes(std::uint8_t seed = 0) {
  Bytes bytes(kFbtBytes);
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    bytes[index] = static_cast<std::byte>(((index * 7U) + seed) & 0xFFU);
  }
  return bytes;
}

struct FbtPage {
  std::uint32_t slot = 0;
  Bytes bytes;
};

struct FbtEffect {
  std::uint32_t effect = 0;
  std::vector<FbtSample> samples;
  std::vector<FbtPage> pages;
};

// `effect` loading one page into slot 0, which `samples` read.
FbtEffect Effect(std::uint32_t effect, std::vector<FbtSample> samples,
                 Bytes page = FbtBytes()) {
  return {.effect = effect,
          .samples = std::move(samples),
          .pages = {{.slot = 0, .bytes = std::move(page)}}};
}

std::string EffectPath(std::uint32_t effect, std::string_view suffix) {
  return std::format("EFFECT/E{:03}{}", effect, suffix);
}

std::string PagePath(std::uint32_t effect, const FbtPage& page) {
  return EffectPath(effect, std::format("_{}.FBT", page.slot));
}

// EFFPURGE.BIN binding `effects` (in ascending order) to their files, by
// sectors from E000.P's.
Bytes PurgeBytes(const DataFiles& files, std::span<const FbtEffect> effects) {
  const std::uint32_t base = LbaOf(files, "EFFECT/E000.P");
  Bytes purge(kEffPurgeBytes);
  for (std::size_t effect = 0; effect < kPurgeEffectCount; ++effect) {
    Poke16(purge, kPurgeEntryPointIndices + (effect * 2),
           kPurgeEntryPointCount);
  }
  const auto put_extent = [&](std::size_t offset, const std::string& path) {
    Poke16(purge, offset, LbaOf(files, path) - base);
    Poke16(purge, offset + 2, SectorsOf(files.at(path).size()) * 2048);
  };
  std::size_t texture = 0;
  for (const FbtEffect& effect : effects) {
    const std::size_t index = effect.effect;
    purge[kPurgeClutRows + index] = std::byte{2};
    put_extent(kPurgePaletteFiles + (index * kPurgeExtentBytes),
               EffectPath(effect.effect, "_0.FBC"));
    put_extent(kPurgePackageFiles + (index * kPurgeExtentBytes),
               EffectPath(effect.effect, ".P"));
    purge[kPurgeTextureCounts + index] =
        static_cast<std::byte>(effect.pages.size());
    for (const FbtPage& page : effect.pages) {
      purge[kPurgeTextureSlots + texture] = static_cast<std::byte>(page.slot);
      put_extent(kPurgeTextureFiles + (texture * kPurgeExtentBytes),
                 PagePath(effect.effect, page));
      ++texture;
    }
  }
  return purge;
}

// A disc of `effects`' files and the EFFPURGE.BIN binding them.
DataFiles FbtDiscFiles(const std::vector<FbtEffect>& effects) {
  DataFiles files;
  for (const FbtEffect& effect : effects) {
    files.emplace(EffectPath(effect.effect, ".P"),
                  PackageBytes(effect.samples));
    files.emplace(EffectPath(effect.effect, "_0.FBC"), FbcBytes(2));
    for (const FbtPage& page : effect.pages) {
      files.emplace(PagePath(effect.effect, page), page.bytes);
    }
  }
  files.emplace(std::string(kPurgePath), PurgeBytes(files, effects));
  return files;
}

Extract::SourceReader ReaderOf(const DataFiles& files) {
  return [&files](std::string_view path)
             -> std::expected<Extract::SourceFile, std::string> {
    const auto found = files.find(path);
    if (found == files.end()) {
      return std::unexpected(std::format("{} is not on the disc", path));
    }
    return Extract::SourceFile{.path = found->first, .bytes = found->second};
  };
}

std::expected<Extract::FbtConversionPlan, std::string> PlanFbt(
    const DataFiles& files) {
  return Extract::PlanFbtConversions(EntriesOf(files), ReaderOf(files));
}

std::string FbtPlanError(const DataFiles& files) {
  const auto plan = PlanFbt(files);
  return plan ? std::string{} : plan.error();
}

Extract::FbtConversion RequiredFbtConversion(const DataFiles& files) {
  auto plan = PlanFbt(files);
  INFO((plan ? std::string{} : plan.error()));
  REQUIRE(plan.has_value());
  REQUIRE(plan->conversions.size() == 1);
  return std::move(plan->conversions.front());
}

// `count` colours of FbcBytes(2) from `entry` of `row`.
std::vector<std::uint16_t> PreviewWords(std::uint32_t row, std::uint32_t entry,
                                        std::size_t count) {
  const std::vector<std::uint16_t> words = WordsOf(FbcBytes(2));
  const auto first = words.begin() + static_cast<std::ptrdiff_t>(
                                         (row * kFbcPaletteEntries) + entry);
  return {first, first + static_cast<std::ptrdiff_t>(count)};
}

struct FbtDepthCase {
  std::uint32_t code = 0;
  Content::ImageDepth depth = Content::ImageDepth::kIndexed4;
  std::uint32_t entry = 0;
  std::uint32_t width = 0;
  std::size_t colours = 0;
};

void CheckFbtDepthBinding(const FbtDepthCase& depth,
                          const Extract::FbtConversion& conversion) {
  CHECK(conversion.texture.path == "EFFECT/E000_0.FBT");
  CHECK(conversion.depth == depth.depth);
  CHECK(conversion.palette.path == "EFFECT/E000_0.FBC");
  CHECK(conversion.palette_row == 1);
  CHECK(conversion.palette_entry == depth.entry);
}

void CheckFbtDepthProvenance(const Content::ImageDocument& decoded,
                             const FbtDepthCase& depth) {
  const Content::ImageProvenance& provenance = decoded.provenance;
  const Content::TexturePagePlacement placement{
      .effect = 0, .slot = 0, .page = 24, .vram = Content::TexturePageRect(24)};
  CHECK(provenance.texture_page == placement);
  const Content::PreviewPalette preview{
      .image = "image.effect.e000_0.palette", .row = 1, .entry = depth.entry};
  CHECK(provenance.preview_palette == preview);
  CHECK(provenance.note.empty());
  std::vector<std::string> dependencies;
  for (const Content::ImageDependency& dependency : provenance.dependencies) {
    dependencies.push_back(dependency.source + " " + dependency.role);
  }
  CHECK(dependencies ==
        std::vector<std::string>{"EFFECT/E000.P sampler",
                                 "EFFECT/E000_0.FBC preview palette",
                                 "EFFECT/EFFPURGE.BIN binding"});
}

void CheckFbtDepthPixels(const FbtDepthCase& depth, const DataFiles& files,
                         const Content::ImageDocument& decoded) {
  CHECK(decoded.image.depth == depth.depth);
  CHECK(decoded.image.width == depth.width);
  CHECK(decoded.image.height == 256);
  CHECK(Content::PackedWords(decoded.image) ==
        WordsOf(files.at("EFFECT/E000_0.FBT")));
  REQUIRE(decoded.image.palettes.size() == 1);
  CHECK(decoded.image.palettes.front() ==
        PreviewWords(1, depth.entry, depth.colours));
}

void CheckFbtDepthImage(const FbtDepthCase& depth, const DataFiles& files,
                        const Extract::FbtConversion& conversion) {
  const auto converted = Extract::ConvertFbtTexture(conversion);
  REQUIRE(converted.has_value());
  CHECK(converted->output.id == "image.effect.e000_0");
  CHECK(converted->output.converter == Extract::kFbtTextureConverterName);
  CHECK(converted->location.directory == "textures/effect");
  const auto decoded =
      Content::DecodeImageFiles("E000_0", ReaderFor(converted->files));
  REQUIRE(decoded.has_value());
  CheckFbtDepthPixels(depth, files, *decoded);
  CheckFbtDepthProvenance(*decoded, depth);
}

void CheckFbtDepthCase(const FbtDepthCase& depth) {
  INFO("depth code " << depth.code);
  const DataFiles files = FbtDiscFiles(
      {Effect(0, {Sample(depth.code), Sample(depth.code, 1, depth.entry),
                  Sample(depth.code, 1, depth.entry)})});
  const Extract::FbtConversion conversion = RequiredFbtConversion(files);
  CheckFbtDepthBinding(depth, conversion);
  CheckFbtDepthImage(depth, files, conversion);
}

TEST_CASE("FBT pages convert at the depth their effect samples",
          "[content-images]") {
  CheckFbtDepthCase({.code = 0,
                     .depth = Content::ImageDepth::kIndexed4,
                     .entry = 16,
                     .width = 256,
                     .colours = 16});
  CheckFbtDepthCase({.code = 1,
                     .depth = Content::ImageDepth::kIndexed8,
                     .entry = 0,
                     .width = 128,
                     .colours = 256});
}

TEST_CASE("An FBT page no descriptor samples converts at 8 bits with a note",
          "[content-images]") {
  const DataFiles files = FbtDiscFiles({Effect(0, {})});
  const Extract::FbtConversion conversion = RequiredFbtConversion(files);
  CHECK_FALSE(conversion.depth.has_value());
  const auto converted = Extract::ConvertFbtTexture(conversion);
  REQUIRE(converted.has_value());
  CHECK(converted->output.note.find("converts at 8 bits") != std::string::npos);
  const auto decoded =
      Content::DecodeImageFiles("E000_0", ReaderFor(converted->files));
  REQUIRE(decoded.has_value());
  CHECK(decoded->image.depth == Content::ImageDepth::kIndexed8);
  CHECK(decoded->provenance.note == converted->output.note);
  CHECK(Content::PackedWords(decoded->image) ==
        WordsOf(files.at("EFFECT/E000_0.FBT")));
}

void CheckFbtAlias(const Content::ConversionOutput& alias) {
  CHECK(alias.id == "image.effect.e001_0");
  CHECK(alias.source == "EFFECT/E001_0.FBT");
  CHECK(alias.converter == Extract::kFbtTextureConverterName);
  CHECK(alias.alias_of == "image.effect.e000_0");
  CHECK(alias.files.empty());
  REQUIRE_FALSE(alias.dependencies.empty());
  CHECK(alias.dependencies.front().source == "EFFECT/E001.P");
}

TEST_CASE("Identical FBT pages at one depth alias the later page",
          "[content-images]") {
  const auto plan =
      PlanFbt(FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(0)})}));
  REQUIRE(plan.has_value());
  REQUIRE(plan->conversions.size() == 1);
  CHECK(plan->conversions.front().texture.path == "EFFECT/E000_0.FBT");
  REQUIRE(plan->aliases.size() == 1);
  CheckFbtAlias(plan->aliases.front());
}

TEST_CASE("Identical FBT pages at different depths do not alias",
          "[content-images]") {
  const auto plan =
      PlanFbt(FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(1)})}));
  REQUIRE(plan.has_value());
  CHECK(plan->conversions.size() == 2);
  CHECK(plan->aliases.empty());
}

TEST_CASE("FBT planning rejects pages it cannot place or sample",
          "[content-images]") {
  DataFiles files = FbtDiscFiles({Effect(0, {Sample(0)})});
  Bytes& purge = files.at(std::string(kPurgePath));
  Bytes& package = files.at("EFFECT/E000.P");
  std::string reason;
  SECTION("purge tables of another size") {
    purge.pop_back();
    reason = "the purge tables take 17264 bytes; it has 17263";
  }
  SECTION("no FBC palette") {
    purge[kPurgeClutRows] = std::byte{0};
    reason = "effect 0 lists texture pages but loads no FBC palette";
  }
  SECTION("an extent that names no file") {
    Poke16(purge, kPurgePaletteFiles + 2, 4096);
    reason = "names no listed .FBC file";
  }
  SECTION("a slot past the effect pages") {
    purge[kPurgeTextureSlots] = std::byte{8};
    reason = "slots are 0-7";
  }
  SECTION("a page no effect loads") {
    files.emplace("EFFECT/E000_7.FBT", FbtBytes());
    reason =
        "EFFECT/E000_7.FBT: no effect in EFFECT/EFFPURGE.BIN loads this "
        "texture page";
  }
  SECTION("a package without its end block") {
    package.resize(package.size() - 4);
    reason = "without its end block";
  }
  SECTION("texels past the page") {
    FbtSample past = Sample(0);
    past.u = 250;
    package = PackageBytes({past});
    reason = "reads texels 250-265, past its page's 256";
  }
  SECTION("two depths for one page") {
    package = PackageBytes({Sample(0), Sample(1)});
    reason = "an earlier one reads it at";
  }
  SECTION("direct colour") {
    package = PackageBytes({Sample(2)});
    reason = "as direct colour; effect pages hold palette indices";
  }
  SECTION("a CLUT row the FBC lacks") {
    package = PackageBytes({Sample(0, 2)});
    reason = "which EFFECT/E000_0.FBC's 2 rows at row 240 do not hold";
  }
  const std::string error = FbtPlanError(files);
  INFO(error);
  CHECK(error.find(reason) != std::string::npos);
}

TEST_CASE("FBT planning rejects a page two effects or none can load",
          "[content-images]") {
  DataFiles files =
      FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(0)})});
  Bytes& purge = files.at(std::string(kPurgePath));
  std::string reason;
  SECTION("a page two effects load") {
    const auto at = static_cast<std::ptrdiff_t>(kPurgeTextureFiles);
    const auto extent = static_cast<std::ptrdiff_t>(kPurgeExtentBytes);
    std::copy_n(purge.begin() + at, extent, purge.begin() + at + extent);
    reason = "EFFECT/E000_0.FBT is loaded by effects 0 and 1";
  }
  SECTION("an effect without its package") {
    Poke16(purge, kPurgePackageFiles + kPurgeExtentBytes, 0);
    reason = "effect 1 lists texture pages but has no package";
  }
  const std::string error = FbtPlanError(files);
  INFO(error);
  CHECK(error.find(reason) != std::string::npos);
}

TEST_CASE("FBT conversion rejects a page it cannot rebuild",
          "[content-images]") {
  Extract::FbtConversion conversion =
      RequiredFbtConversion(FbtDiscFiles({Effect(0, {Sample(0)})}));
  std::string reason;
  SECTION("a short page") {
    conversion.texture.bytes.pop_back();
    reason = "is a 32768-byte .FBT file; it has 32767 bytes";
  }
  SECTION("a slot past the effect pages") {
    conversion.slot = 8;
    reason = "slot 8 is not one of 0-7";
  }
  SECTION("a preview row the FBC lacks") {
    conversion.palette_row = 2;
    reason = "has no 16-entry palette at row 2, entry 0";
  }
  SECTION("an 8-bit preview past the row's end") {
    conversion.depth = Content::ImageDepth::kIndexed8;
    conversion.palette_entry = 16;
    reason = "has no 256-entry palette at row 0, entry 16";
  }
  const auto converted = Extract::ConvertFbtTexture(conversion);
  REQUIRE_FALSE(converted.has_value());
  INFO(converted.error());
  CHECK(converted.error().find(reason) != std::string::npos);
}

TEST_CASE("FBT conversion keeps unchanged pages and edits until forced",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest(FbtDiscFiles({Effect(0, {Sample(0)})}));
  CHECK(RequiredConversion(data.Root(), false).converted == 2);
  const fs::path page = data.Root() / "textures" / "effect" / "E000_0.png";
  const Bytes generated = ReadBytes(page);
  REQUIRE_FALSE(generated.empty());
  const auto second = RequiredConversion(data.Root(), false);
  CHECK(second.converted == 0);
  CHECK(second.unchanged == 2);

  const Bytes edited{std::byte{0x01}, std::byte{0x02}};
  OverwriteFile(page, edited);
  CHECK(RequiredConversion(data.Root(), false).unchanged == 2);
  CHECK(ReadBytes(page) == edited);
  CHECK(RequiredConversion(data.Root(), true).converted == 2);
  CHECK(ReadBytes(page) == generated);
}

TEST_CASE("A changed package, palette or binding reconverts its FBT pages",
          "[content-images]") {
  TemporaryData data;
  DataFiles files = FbtDiscFiles({Effect(0, {Sample(0)})});
  data.WriteManifest(files);
  REQUIRE(RequiredConversion(data.Root(), false).converted == 2);
  std::string stale;
  std::size_t reconverted = 1;
  bool effect_changed = false;
  SECTION("the package") {
    files.at("EFFECT/E000.P")[kFirstDescriptorV] ^= std::byte{1};
    stale =
        "stale fbt-texture-png dependency EFFECT/E000.P for "
        "EFFECT/E000_0.FBT";
    effect_changed = true;
  }
  SECTION("the palette") {
    files.at("EFFECT/E000_0.FBC").front() ^= std::byte{1};
    stale = "stale fbc-palette-png source hash for EFFECT/E000_0.FBC";
    reconverted = 2;  // the palette and the page that previews it
  }
  SECTION("the binding") {
    files.at(std::string(kPurgePath)).back() ^= std::byte{1};
    stale =
        "stale fbt-texture-png dependency EFFECT/EFFPURGE.BIN for "
        "EFFECT/E000_0.FBT";
  }
  data.WriteManifest(files);
  const std::string error = ConversionError(data);
  INFO(error);
  CHECK(error.find(stale) != std::string::npos);
  if (effect_changed) {
    // The package's effect document changes too, and only --force replaces
    // an effect document whose source changed.
    const auto effects = Extract::ConvertDiscEffects(data.Root(), true);
    INFO((effects ? std::string{} : effects.error()));
    REQUIRE(effects.has_value());
  }
  CHECK(RequiredConversion(data.Root(), false).converted == reconverted);
  CHECK(ConversionError(data).empty());
}

// `data` with effect 0's page and its converted image, opened.
struct ConvertedFbtStore {
  TemporaryData data;
  DataFiles files = FbtDiscFiles({Effect(0, {Sample(0)})});
  std::string image = "image.effect.e000_0";
  Content::DataStore::ScopedOverride restore;

  ConvertedFbtStore() {
    data.WriteManifest(files);
    REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
    REQUIRE(Content::DataStore::Open(data.Root()).has_value());
  }

  fs::path Directory() const { return data.Root() / "textures" / "effect"; }
};

TEST_CASE("Live effect textures load the converted page by image id",
          "[content-images]") {
  {
    Content::DataStore::ScopedOverride none;
    const auto unopened =
        VS::Effects::LoadLiveEffectTexture("image.effect.e000_0");
    REQUIRE_FALSE(unopened.has_value());
    CHECK(unopened.error().find("no extracted-data store") !=
          std::string::npos);
  }
  const ConvertedFbtStore store;
  const auto loaded = VS::Effects::LoadLiveEffectTexture(store.image);
  INFO((loaded ? std::string{} : loaded.error()));
  REQUIRE(loaded.has_value());
  CHECK(Content::PackedWords(*loaded) ==
        WordsOf(store.files.at("EFFECT/E000_0.FBT")));
  // A page the store lacks, and the effect's palette, are no texture page.
  CHECK_FALSE(
      VS::Effects::LoadLiveEffectTexture("image.effect.e000_1").has_value());
  const auto palette =
      VS::Effects::LoadLiveEffectTexture("image.effect.e000_0.palette");
  REQUIRE_FALSE(palette.has_value());
  CHECK(palette.error().find("is not an indexed 64x256-word") !=
        std::string::npos);
}

TEST_CASE("Live effect textures load edits to the converted page",
          "[content-images]") {
  const ConvertedFbtStore store;
  auto authored = Content::LoadImageFiles(store.Directory(), "E000_0");
  REQUIRE(authored.has_value());
  REQUIRE_FALSE(authored->image.indices.empty());
  authored->image.indices.front() ^= 0x0FU;
  auto files = Extract::EncodeImageFiles(*authored, "E000_0");
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(store.Directory(), *files).has_value());
  const Bytes& source = store.files.at("EFFECT/E000_0.FBT");
  const auto edited = VS::Effects::LoadLiveEffectTexture(store.image);
  REQUIRE(edited.has_value());
  CHECK(*edited == authored->image);
  CHECK(Content::PackedWords(*edited) != WordsOf(source));
  CHECK(ReadBytes(store.data.Root() / "disc" / "EFFECT" / "E000_0.FBT") ==
        source);
}

TEST_CASE("Live effect textures refuse an edit that is not one page",
          "[content-images]") {
  const ConvertedFbtStore store;
  auto authored = Content::LoadImageFiles(store.Directory(), "E000_0");
  REQUIRE(authored.has_value());
  // The same indices, as a 512 x 128 image.
  authored->image.width *= 2;
  authored->image.height /= 2;
  auto files = Extract::EncodeImageFiles(*authored, "E000_0");
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(store.Directory(), *files).has_value());
  const auto refused = VS::Effects::LoadLiveEffectTexture(store.image);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find(
            "is not an indexed 64x256-word effect texture page") !=
        std::string::npos);
}

TEST_CASE("Live effect textures load an aliased page from its target",
          "[content-images]") {
  TemporaryData data;
  DataFiles files =
      FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(0)})});
  data.WriteManifest(files);
  const auto report = RequiredConversion(data.Root(), false);
  CHECK(report.converted == 3);  // two palettes and one page
  CHECK(report.aliased == 1);
  const fs::path copy = data.Root() / "textures" / "effect" / "E001_0.png";
  CHECK_FALSE(fs::exists(copy));
  CHECK(ConversionError(data).empty());
  {
    Content::DataStore::ScopedOverride restore;
    REQUIRE(Content::DataStore::Open(data.Root()).has_value());
    const auto loaded =
        VS::Effects::LoadLiveEffectTexture("image.effect.e001_0");
    INFO((loaded ? std::string{} : loaded.error()));
    REQUIRE(loaded.has_value());
    CHECK(Content::PackedWords(*loaded) ==
          WordsOf(files.at("EFFECT/E001_0.FBT")));
  }
}

TEST_CASE("A changed FBT alias refuses stale output until converted",
          "[content-images]") {
  TemporaryData data;
  const fs::path copy = data.Root() / "textures" / "effect" / "E001_0.png";
  DataFiles files =
      FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(0)})});
  data.WriteManifest(files);
  const auto initial = RequiredConversion(data.Root(), false);
  CHECK(initial.aliased == 1);
  files.at("EFFECT/E001_0.FBT") = FbtBytes(1);
  data.WriteManifest(files);
  CHECK(ConversionError(data).find(
            "stale fbt-texture-png source hash for EFFECT/E001_0.FBT") !=
        std::string::npos);
  const auto split = RequiredConversion(data.Root(), false);
  CHECK(split.converted == 1);
  CHECK(split.aliased == 0);
  CHECK(fs::exists(copy));
  CHECK(ConversionError(data).empty());
}

TEST_CASE("TIM conversion preserves edits until a forced rebuild",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest(BackgroundTimFiles());
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  const fs::path png =
      data.Root() / "textures" / "bg" / "castle-silhouette.png";
  const Bytes generated = ReadBytes(png);
  REQUIRE_FALSE(generated.empty());
  const Bytes edited{std::byte{0x01}, std::byte{0x02}};
  {
    std::ofstream output(png, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(edited.data()),
                 static_cast<std::streamsize>(edited.size()));
    REQUIRE(output.good());
  }
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  CHECK(ReadBytes(png) == edited);
  REQUIRE(Extract::ConvertDiscImages(data.Root(), true).has_value());
  CHECK(ReadBytes(png) == generated);
}

TEST_CASE(
    "TIM conversion rebuilds changed dependencies and removes stale files",
    "[content-images]") {
  TemporaryData data;
  DataFiles files = BackgroundTimFiles();
  data.WriteManifest(files);
  REQUIRE(Extract::ConvertDiscImages(data.Root(), false).has_value());
  auto manifest = RequiredManifest(data.Root());
  for (auto& output : manifest.outputs) {
    if (output.id == "image.bg.castle-silhouette") {
      output.files.push_back("textures/bg/obsolete.png");
    }
  }
  REQUIRE(Extract::WriteConversionManifest(data.Root(), manifest).has_value());
  const Bytes stale{std::byte{0x01}};
  {
    std::ofstream output(data.Root() / "textures" / "bg" / "obsolete.png",
                         std::ios::binary);
    output.write(reinterpret_cast<const char*>(stale.data()), 1);
    REQUIRE(output.good());
  }
  files["BG/001OP01A.FAR"] = LayoutBytes(1, 1, 1);
  data.WriteManifest(files);
  const auto changed = Extract::ConvertDiscImages(data.Root(), false);
  REQUIRE(changed.has_value());
  CHECK(changed->converted == 1);
  CHECK(changed->removed == 1);
  CHECK_FALSE(fs::exists(data.Root() / "textures" / "bg" / "obsolete.png"));
}

TEST_CASE("A converted background refuses its deleted layout",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest(BackgroundTimFiles());
  REQUIRE(RequiredConversion(data.Root(), false).converted == 1);
  CHECK(ConversionError(data).empty());
  data.WriteManifest({{"BG/001OP01A.TIM", TimBytes()}});
  CHECK(ConversionError(data).find(
            "missing tim-png dependency BG/001OP01A.FAR") != std::string::npos);
  CHECK_FALSE(Extract::ConvertDiscImages(data.Root(), false).has_value());
}

TEST_CASE("Image source aliases retain their own dependency checks",
          "[content-images][far-authoring]") {
  TemporaryData data;
  data.WriteManifest(BackgroundTimFiles());
  REQUIRE(RequiredConversion(data.Root(), false).converted == 1);
  auto manifest = RequiredManifest(data.Root());
  for (auto& output : manifest.outputs) {
    if (output.id == "image.bg.001op01a") {
      output.dependencies.push_back(
          {.source = "BG/MISSING.FAR", .source_sha256 = std::string(64, 'a')});
    }
  }
  REQUIRE(Extract::WriteConversionManifest(data.Root(), manifest).has_value());
  CHECK(ConversionError(data).find(
            "missing tim-png dependency BG/MISSING.FAR") != std::string::npos);
}

TEST_CASE("unsupported TIM inputs fail before publishing converted outputs",
          "[content-images]") {
  SECTION("unknown standalone image") {
    TemporaryData data;
    const DataFiles files{{"OTHER/UNKNOWN.TIM", TimBytes()}};
    data.WriteManifest(files);
    CHECK_FALSE(Extract::ConvertDiscImages(data.Root(), false).has_value());
    CHECK_FALSE(fs::exists(data.Root() / "manifest.json"));
    CHECK_FALSE(fs::exists(data.Root() / "textures"));
  }
  SECTION("background without its layout") {
    TemporaryData data;
    const DataFiles files{{"BG/001OP01A.TIM", TimBytes()}};
    data.WriteManifest(files);
    CHECK_FALSE(Extract::ConvertDiscImages(data.Root(), false).has_value());
    CHECK_FALSE(fs::exists(data.Root() / "manifest.json"));
    CHECK_FALSE(fs::exists(data.Root() / "textures"));
  }
}

TEST_CASE("extracted TIM corpus converts without changing its source bytes",
          "[content-images][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const DataFiles input_files = TimCorpusInputs(source_root, *entries);

  TemporaryData converted_data;
  converted_data.WriteManifest(input_files);
  const auto report = RequiredConversion(converted_data.Root(), false);
  const auto tim_count = std::ranges::count_if(
      input_files,
      [](const auto& item) { return item.first.ends_with(".TIM"); });
  CHECK(std::cmp_equal(report.converted, tim_count));

  const auto manifest = RequiredManifest(converted_data.Root());
  VerifyCorpusTimRoundTrips(converted_data.Root(), input_files, manifest);

  const auto referenced =
      ReferencedBackgroundTims(source_root, *entries, manifest);
  for (const auto& [path, source] : input_files) {
    (void)source;
    if (path.starts_with("BG/") && path.ends_with(".TIM")) {
      CHECK(referenced.contains(path));
    }
  }

  VerifyBackgroundTextureEdit(source_root, converted_data, input_files);
  VerifyDependencyInvalidation(converted_data, input_files, manifest);
}

void CheckGimCorpusOutputFiles(
    const fs::path& converted_root, const Content::ConversionOutput& output,
    const Content::GimCompositionDocument& expected_composition,
    const std::string& path, const Bytes& source_bytes) {
  const auto converted =
      Extract::ConvertGimFile({.path = path, .bytes = source_bytes});
  REQUIRE(converted.has_value());
  bool found_composition = false;
  for (const Extract::ConvertedImage& image : *converted) {
    for (const Content::ImageFile& file : image.files) {
      CHECK(ReadBytes(converted_root / image.location.directory /
                      fs::path(file.name)) == file.bytes);
    }
    if (image.output.id != output.id) continue;
    const auto composition_file =
        std::ranges::find_if(image.files, [](const Content::ImageFile& file) {
          return file.name.ends_with(Content::kGimCompositionSuffix);
        });
    REQUIRE(composition_file != image.files.end());
    const auto decoded = Content::ReadGimComposition(composition_file->bytes,
                                                     composition_file->name);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == expected_composition);
    found_composition = true;
  }
  CHECK(found_composition);
}

void CheckGimCorpusAssets(const fs::path& converted_root,
                          const Content::ConversionManifest& manifest,
                          const std::string& path, const Bytes& source_bytes) {
  CAPTURE(path);
  const auto output = std::ranges::find_if(
      manifest.outputs, [&path](const Content::ConversionOutput& candidate) {
        return candidate.source == path &&
               candidate.converter == Content::kGimCompositionConverter.name &&
               candidate.id.starts_with("asset.gim.");
      });
  REQUIRE(output != manifest.outputs.end());
  const auto assets =
      Content::LoadGimCompositionAssets(converted_root, manifest, output->id);
  REQUIRE(assets.has_value());
  CHECK(assets->composition.source == path);
  CHECK(assets->composition.source_bytes == source_bytes.size());
  CHECK(assets->composition.source_sha256 == output->source_sha256);
  CHECK(assets->composition.source_sha256 == VS::Core::Sha256Hex(source_bytes));
  CHECK(assets->indexed4.provenance.source == path);
  CHECK(assets->indexed8.provenance.source == path);
  CHECK(Content::ValidateGimCompositionImages(
            assets->composition, assets->indexed4, assets->indexed8)
            .has_value());
  CheckGimCorpusOutputFiles(converted_root, *output, assets->composition, path,
                            source_bytes);
}

void CheckGimCorpusConversion(const DataFiles& input_files) {
  TemporaryData converted_data;
  converted_data.WriteManifest(input_files);
  const auto first = RequiredConversion(converted_data.Root(), false);
  CHECK(first.converted == input_files.size() * 3);
  CHECK(first.unchanged == 0);

  const Content::ConversionManifest manifest =
      RequiredManifest(converted_data.Root());
  const auto converter =
      manifest.converters.find(Content::kGimCompositionConverter.name);
  REQUIRE(converter != manifest.converters.end());
  CHECK(converter->second == Content::kGimCompositionConverter.version);
  for (const auto& [path, source_bytes] : input_files) {
    CheckGimCorpusAssets(converted_data.Root(), manifest, path, source_bytes);
  }

  const auto second = RequiredConversion(converted_data.Root(), false);
  CHECK(second.converted == 0);
  CHECK(second.unchanged == input_files.size() * 3);
}

std::vector<Extract::HelpAtlasSource> HelpAtlasCorpusSources(
    const fs::path& root,
    const std::vector<Content::DataStore::Entry>& entries) {
  auto sources = Extract::PlanHelpAtlasConversions(
      entries, [&root](std::string_view path) {
        return Extract::ReadSource(root, path);
      });
  INFO((sources ? std::string{} : sources.error()));
  REQUIRE(sources.has_value());
  return std::move(*sources);
}

std::vector<const Content::ConversionOutput*> HelpAtlasOutputs(
    const Content::ConversionManifest& manifest) {
  std::vector<const Content::ConversionOutput*> outputs;
  for (const Content::ConversionOutput& output : manifest.outputs) {
    if (output.converter == Content::kHelpAtlasConverter.name) {
      outputs.push_back(&output);
    }
  }
  return outputs;
}

void CheckHelpAtlasOutputStability(
    const fs::path& first_root, const fs::path& second_root,
    const Content::ConversionManifest& second_manifest,
    const std::vector<const Content::ConversionOutput*>& first_outputs) {
  for (const Content::ConversionOutput* output : first_outputs) {
    const Content::ConversionOutput* const matching =
        second_manifest.Find(output->id);
    REQUIRE(matching != nullptr);
    CHECK(matching->files == output->files);
    for (const std::string& file : output->files) {
      CHECK(ReadBytes(first_root / fs::path(file)) ==
            ReadBytes(second_root / fs::path(file)));
    }
  }
}

struct ValidatedHelpSource {
  Content::HelpAsset asset;
  Content::HelpPageArtContext context;
};

ValidatedHelpSource CheckHelpAtlasSourceContext(
    const Extract::HelpAtlasSource& source) {
  auto asset = Content::DecodeHelpAsset(source.assets.bytes);
  INFO((asset ? std::string{} : asset.error()));
  REQUIRE(asset.has_value());
  auto context = Content::DecodeHelpPageArtContext(source.page.bytes);
  INFO((context ? std::string{} : context.error()));
  REQUIRE(context.has_value());
  REQUIRE(Content::ValidateHelpAssetContext(*asset, *context).has_value());
  return {.asset = std::move(*asset), .context = std::move(*context)};
}

void CheckHelpAtlasReloadedOutput(const fs::path& root,
                                  const Content::ConversionManifest& manifest,
                                  const Extract::HelpAtlasSource& source,
                                  const Content::HelpAsset& asset,
                                  const Content::ConversionOutput& output) {
  REQUIRE(output.dependencies.size() == 1);
  CHECK(output.dependencies.front().source == source.page.path);
  const auto loaded = Content::LoadHelpAtlasAssets(root, manifest, output.id);
  INFO((loaded ? std::string{} : loaded.error()));
  REQUIRE(loaded.has_value());
  CHECK(loaded->atlas.source.source == source.assets.path);
  CHECK(loaded->atlas.context.source == source.page.path);
  CHECK(Content::ValidateHelpAtlasImage(loaded->atlas, loaded->image)
            .has_value());
  CHECK(RebuildHelpTileBytes(loaded->image.image, asset.sprite_tile_count) ==
        asset.sprite_tile_bytes);
  CHECK(Content::PaletteWords(loaded->image.image) == asset.clut_words);
}

void CheckEmptyHelpAtlasSource(const ValidatedHelpSource& source) {
  CHECK(source.asset.sprite_tile_count == 0);
  CHECK(source.asset.clut_count == 0);
  CHECK(source.context.illustrations.empty());
}

void CheckHelpAtlasSourceReload(
    const fs::path& root, const Content::ConversionManifest& manifest,
    const std::vector<Extract::HelpAtlasSource>& sources,
    const std::vector<const Content::ConversionOutput*>& outputs) {
  for (const Extract::HelpAtlasSource& source : sources) {
    CAPTURE(source.assets.path);
    const auto decoded = CheckHelpAtlasSourceContext(source);
    std::size_t source_outputs = 0;
    for (const Content::ConversionOutput* output : outputs) {
      if (output->source != source.assets.path) continue;
      ++source_outputs;
      CheckHelpAtlasReloadedOutput(root, manifest, source, decoded.asset,
                                   *output);
    }
    if (source_outputs == 0) CheckEmptyHelpAtlasSource(decoded);
  }
}

const Extract::HelpAtlasSource& HelpAtlasSourceWithArtwork(
    const std::vector<Extract::HelpAtlasSource>& sources) {
  const auto found =
      std::ranges::find_if(sources, [](const Extract::HelpAtlasSource& source) {
        const auto context =
            Content::DecodeHelpPageArtContext(source.page.bytes);
        return context && !context->illustrations.empty();
      });
  REQUIRE(found != sources.end());
  return *found;
}

Bytes ChangedHelpAtlasPage(const Extract::HelpAtlasSource& source) {
  const auto context = Content::DecodeHelpPageArtContext(source.page.bytes);
  REQUIRE(context.has_value());
  Bytes changed_page = source.page.bytes;
  const auto& illustration = context->illustrations.front();
  Put16At(changed_page, illustration.record_byte_offset + 16,
          illustration.x == 0 ? 1 : 0);
  return changed_page;
}

std::size_t HelpAtlasOutputsForSource(
    const std::vector<const Content::ConversionOutput*>& outputs,
    std::string_view source_path) {
  return static_cast<std::size_t>(
      std::ranges::count_if(outputs, [source_path](const auto* output) {
        return output->source == source_path;
      }));
}

void CheckHelpAtlasUpdatedDependencyHash(const fs::path& root,
                                         const Extract::HelpAtlasSource& source,
                                         const Bytes& changed_page) {
  const Content::ConversionManifest updated_manifest = RequiredManifest(root);
  for (const Content::ConversionOutput& output : updated_manifest.outputs) {
    if (output.source != source.assets.path ||
        output.converter != Content::kHelpAtlasConverter.name) {
      continue;
    }
    REQUIRE(output.dependencies.size() == 1);
    CHECK(output.dependencies.front().source_sha256 ==
          Extract::HashOf({.path = source.page.path, .bytes = changed_page}));
  }
}

void CheckHelpAtlasDependencyInvalidation(
    const std::vector<Extract::HelpAtlasSource>& sources,
    const std::vector<const Content::ConversionOutput*>& outputs,
    TemporaryData& data) {
  const auto& changed_source = HelpAtlasSourceWithArtwork(sources);
  const Bytes changed_page = ChangedHelpAtlasPage(changed_source);
  data.Write(changed_source.page.path, changed_page);
  const std::size_t invalidated =
      HelpAtlasOutputsForSource(outputs, changed_source.assets.path);
  REQUIRE(invalidated > 0);
  const auto dependency_change = Extract::ConvertDiscImages(data.Root(), false);
  INFO((dependency_change ? std::string{} : dependency_change.error()));
  REQUIRE(dependency_change.has_value());
  CHECK(dependency_change->converted == invalidated);
  CHECK(dependency_change->unchanged == outputs.size() - invalidated);
  CheckHelpAtlasUpdatedDependencyHash(data.Root(), changed_source,
                                      changed_page);
}

DataFiles HelpAtlasCorpusInputs(
    const std::vector<Extract::HelpAtlasSource>& sources) {
  DataFiles inputs;
  for (const Extract::HelpAtlasSource& source : sources) {
    inputs.emplace(source.assets.path, source.assets.bytes);
    inputs.emplace(source.page.path, source.page.bytes);
  }
  return inputs;
}

auto ConvertHelpAtlasData(const fs::path& root) {
  auto report = Extract::ConvertDiscImages(root, false);
  INFO((report ? std::string{} : report.error()));
  REQUIRE(report.has_value());
  return *report;
}

std::size_t ConvertHelpAtlasPair(const fs::path& first_root,
                                 const fs::path& second_root) {
  const auto first_report = ConvertHelpAtlasData(first_root);
  const auto second_report = ConvertHelpAtlasData(second_root);
  CHECK(first_report.unchanged == 0);
  CHECK(second_report.converted == first_report.converted);
  return first_report.converted;
}

std::vector<const Content::ConversionOutput*> CheckHelpAtlasConvertedOutputs(
    const fs::path& first_root, const fs::path& second_root,
    const Content::ConversionManifest& first_manifest,
    const Content::ConversionManifest& second_manifest) {
  const auto first_outputs = HelpAtlasOutputs(first_manifest);
  const auto second_outputs = HelpAtlasOutputs(second_manifest);
  REQUIRE_FALSE(first_outputs.empty());
  REQUIRE(first_outputs.size() == second_outputs.size());
  CheckHelpAtlasOutputStability(first_root, second_root, second_manifest,
                                first_outputs);
  return first_outputs;
}

void CheckHelpAtlasUnchangedRun(
    const fs::path& root,
    const std::vector<const Content::ConversionOutput*>& outputs) {
  const auto report = ConvertHelpAtlasData(root);
  CHECK(report.converted == 0);
  CHECK(report.unchanged == outputs.size());
}

TEST_CASE("extracted HELP corpus converts and reloads exact HF1 atlases",
          "[content-images][help-atlas][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const auto sources = HelpAtlasCorpusSources(source_root, *entries);
  REQUIRE(sources.size() == 14);
  const DataFiles input_files = HelpAtlasCorpusInputs(sources);
  CHECK(input_files.size() == 28);

  TemporaryData first;
  TemporaryData second;
  first.WriteManifest(input_files);
  second.WriteManifest(input_files);
  const std::size_t converted =
      ConvertHelpAtlasPair(first.Root(), second.Root());
  const Content::ConversionManifest first_manifest =
      RequiredManifest(first.Root());
  const Content::ConversionManifest second_manifest =
      RequiredManifest(second.Root());
  const auto first_outputs = CheckHelpAtlasConvertedOutputs(
      first.Root(), second.Root(), first_manifest, second_manifest);
  CHECK(converted == first_outputs.size());
  CheckHelpAtlasSourceReload(first.Root(), first_manifest, sources,
                             first_outputs);
  CheckHelpAtlasUnchangedRun(first.Root(), first_outputs);
  CheckHelpAtlasDependencyInvalidation(sources, first_outputs, first);
}

TEST_CASE("extracted GIM corpus converts and reloads every composition",
          "[content-images][content-gim][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const DataFiles input_files = GimCorpusInputs(source_root, *entries);
  CHECK(input_files.size() == 49);
  CheckGimCorpusConversion(input_files);
}

// The containers whose TIMs other converters will own (#203 zones, #211 DIS,
// #498 the ending program), keyed by the tally name.
std::optional<std::string_view> EmbeddedTimContainer(std::string_view path) {
  if (path.starts_with("MAP/") && path.ends_with(".ZND")) return "MAP";
  if (path.starts_with("SMALL/") && path.ends_with(".DIS")) return "SMALL";
  if (path == "ENDING/ENDING.PRG") return "ENDING";
  return std::nullopt;
}

// Each strict TIM starting at a 4-byte-aligned word of `bytes`, by offset; a
// scan resumes after each TIM it finds.
std::vector<std::pair<std::size_t, Content::DecodedTim>> EmbeddedTims(
    std::span<const std::byte> bytes) {
  constexpr std::size_t kWord = 4;
  std::vector<std::pair<std::size_t, Content::DecodedTim>> tims;
  std::size_t at = 0;
  while (at + kWord <= bytes.size()) {
    if (Read32(bytes, at) == Content::kTimMagic) {
      auto decoded = Content::DecodeTim(bytes.subspan(at));
      if (decoded) {
        const std::size_t length = decoded->bytes;
        tims.emplace_back(at, std::move(*decoded));
        at += length;
        continue;
      }
    }
    at += kWord;
  }
  return tims;
}

// The TIM count the zone's first texture table declares (RoomLoading.cpp
// UploadZoneTextures), so the scan cannot miss or invent zone TIMs.
std::size_t ZoneTextureCount(std::span<const std::byte> zone) {
  constexpr std::size_t kTexturesOffsetAt = 0x10;
  constexpr std::size_t kTablesAt = 16;
  if (zone.size() < kTexturesOffsetAt + 4) return 0;
  const std::size_t section = Read32(zone, kTexturesOffsetAt);
  if (section > zone.size() || zone.size() - section < kTablesAt + 4) return 0;
  if (static_cast<std::int32_t>(Read32(zone, section)) <= 0) return 0;
  return Read32(zone, section + kTablesAt);
}

std::string EmbeddedTimTally(std::string_view container,
                             const Content::TimFile& tim) {
  const auto mode = tim.Mode();
  if (mode == Content::TimPixelMode::kDirect15) {
    return std::format("{} 16-bit", container);
  }
  const auto depth = mode == Content::TimPixelMode::kIndexed4
                         ? Content::ImageDepth::kIndexed4
                         : Content::ImageDepth::kIndexed8;
  const std::size_t entries = tim.clut ? tim.clut->words.size() : 0;
  return std::format("{} {}-bit x{} palettes", container,
                     Content::BitsPerPixel(depth),
                     entries / Content::PaletteCapacity(depth));
}

TEST_CASE("embedded TIM payloads convert and rebuild their exact bytes",
          "[content-images][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  std::map<std::string, std::size_t, std::less<>> tallies;
  for (const Content::DataStore::Entry& entry : *entries) {
    const auto container = EmbeddedTimContainer(entry.path);
    if (entry.form != "raw" || !container) continue;
    CAPTURE(entry.path);
    const Bytes bytes = ReadBytes(source_root / "disc" / fs::path(entry.path));
    REQUIRE_FALSE(bytes.empty());
    const auto tims = EmbeddedTims(bytes);
    if (*container == "MAP") CHECK(tims.size() == ZoneTextureCount(bytes));
    const std::string_view stem =
        std::string_view(entry.path).substr(0, entry.path.rfind('.'));
    for (const auto& [offset, decoded] : tims) {
      const auto slice = std::span(bytes).subspan(offset, decoded.bytes);
      Extract::TimConversion conversion{
          .tim = {.path = std::format("{}_{:06X}.TIM", stem, offset),
                  .bytes = Bytes(slice.begin(), slice.end())},
          .layout = std::nullopt,
          .material = std::nullopt,
          .unreferenced = false,
          .note = {}};
      const auto converted = Extract::ConvertTim(conversion);
      INFO((converted ? std::string{} : converted.error()));
      CHECK(converted.has_value());
      ++tallies[EmbeddedTimTally(*container, decoded.tim)];
    }
  }
  if (tallies.empty()) SKIP("Extracted Native/data has no TIM containers");
  const std::map<std::string, std::size_t, std::less<>> expected{
      {"ENDING 4-bit x1 palettes", 6},
      {"ENDING 4-bit x2 palettes", 1},
      {"ENDING 8-bit x1 palettes", 5},
      {"MAP 16-bit", 782},
      {"SMALL 16-bit", 16},
      {"SMALL 4-bit x16 palettes", 12}};
  CHECK(tallies == expected);
}

TEST_CASE("extracted FBC palette corpus converts and reloads exact words",
          "[content-images][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const DataFiles input_files = FbcCorpusInputs(source_root, *entries);
  if (input_files.empty()) SKIP("Extracted Native/data has no FBC files");

  TemporaryData converted_data;
  converted_data.WriteManifest(input_files);
  const auto report = Extract::ConvertDiscImages(converted_data.Root(), false);
  REQUIRE(report.has_value());
  CHECK(report->converted == input_files.size());
  CHECK(report->unchanged == 0);
  const auto manifest = RequiredManifest(converted_data.Root());
  CHECK(manifest.converters.contains(
      std::string(Extract::kFbcPaletteConverterName)));
  for (const auto& [path, source] : input_files) {
    VerifyFbcCorpusOutput(converted_data.Root(), manifest, path, source);
  }
}

Extract::FbtConversionPlan ExtractedFbtPlan() {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const auto listed = std::ranges::count_if(
      *entries, [](const Content::DataStore::Entry& entry) {
        return entry.form == "raw" && entry.path.ends_with(".FBT");
      });
  if (listed == 0) SKIP("Extracted Native/data has no FBT files");
  const Extract::SourceReader read = [&source_root](std::string_view path)
      -> std::expected<Extract::SourceFile, std::string> {
    Bytes bytes = ReadBytes(source_root / "disc" / fs::path(path));
    if (bytes.empty()) {
      return std::unexpected(std::format("cannot read {}", path));
    }
    return Extract::SourceFile{.path = std::string(path),
                               .bytes = std::move(bytes)};
  };
  const auto plan = Extract::PlanFbtConversions(*entries, read);
  INFO((plan ? std::string{} : plan.error()));
  REQUIRE(plan.has_value());
  CHECK(plan->conversions.size() + plan->aliases.size() ==
        static_cast<std::size_t>(listed));
  return std::move(*plan);
}

void CheckExtractedFbtPlan(const Extract::FbtConversionPlan& plan) {
  std::map<std::string, std::string, std::less<>> hashes;  // id -> source
  for (const Extract::FbtConversion& conversion : plan.conversions) {
    const auto converted = Extract::ConvertFbtTexture(conversion);
    INFO((converted ? std::string{} : converted.error()));
    REQUIRE(converted.has_value());
    hashes.emplace(converted->output.id, converted->output.source_sha256);
  }
  for (const Content::ConversionOutput& alias : plan.aliases) {
    INFO(alias.source);
    const auto target = hashes.find(alias.alias_of);
    REQUIRE(target != hashes.end());
    CHECK(target->second == alias.source_sha256);
    CHECK(alias.files.empty());
  }
}

TEST_CASE("extracted FBT corpus binds every page and converts it exactly",
          "[content-images][extract]") {
  const auto plan = ExtractedFbtPlan();
  CheckExtractedFbtPlan(plan);
}

// DIS files (dis-png). Small TIMs stand in for the source images.
constexpr std::uint16_t kResultsClutRows = 2;
constexpr std::uint16_t kResultsClutColors = 16;
constexpr std::size_t kTimDataOffset = 20;  // the header and a block header
constexpr std::size_t kIqRecordBytes = std::size_t{64} * 8;

// A 4-bit TIM: two 16-colour CLUT rows counting up from `seed`, then a 2x2
// halfword image.
Bytes Indexed4TimBytes(std::uint16_t seed) {
  Bytes bytes;
  Put32(bytes, 0x10);
  Put32(bytes, 0x8);
  Put32(bytes, 12U + (kResultsClutRows * kResultsClutColors * 2U));
  Put16(bytes, 0);
  Put16(bytes, 480);
  Put16(bytes, kResultsClutColors);
  Put16(bytes, kResultsClutRows);
  for (unsigned word = 0; word < kResultsClutRows * kResultsClutColors;
       ++word) {
    Put16(bytes, static_cast<std::uint16_t>(seed + word));
  }
  Put32(bytes, 12 + (2 * 2 * 2));
  Put16(bytes, 768);
  Put16(bytes, 0);
  Put16(bytes, 2);
  Put16(bytes, 2);
  for (unsigned word = 1; word <= 4; ++word) {
    Put16(bytes, static_cast<std::uint16_t>(0x1234U * word));
  }
  return bytes;
}

// An 8-bit TIM with one 256-colour CLUT and a 2x2-halfword image.
Bytes Indexed8TimBytes(std::uint16_t seed) {
  constexpr std::uint16_t kPaletteColors = 256;
  Bytes bytes;
  Put32(bytes, 0x10);
  Put32(bytes, 0x9);
  Put32(bytes, 12 + (kPaletteColors * 2));
  Put16(bytes, 0);
  Put16(bytes, 480);
  Put16(bytes, kPaletteColors);
  Put16(bytes, 1);
  for (std::uint16_t word = 0; word < kPaletteColors; ++word) {
    Put16(bytes, static_cast<std::uint16_t>(seed + word));
  }
  Put32(bytes, 12 + (2 * 2 * 2));
  Put16(bytes, 768);
  Put16(bytes, 0);
  Put16(bytes, 2);
  Put16(bytes, 2);
  for (std::uint16_t word = 0; word < 4; ++word) {
    Put16(bytes, static_cast<std::uint16_t>(seed + word));
  }
  return bytes;
}

// A 16-bit TIM of 3x2 pixels counting up from `seed`.
Bytes Direct16TimBytes(std::uint16_t seed) {
  Bytes bytes;
  Put32(bytes, 0x10);
  Put32(bytes, 0x2);
  Put32(bytes, 12 + (3 * 2 * 2));
  Put16(bytes, 0);
  Put16(bytes, 0);
  Put16(bytes, 3);
  Put16(bytes, 2);
  for (unsigned word = 0; word < 6; ++word) {
    Put16(bytes, static_cast<std::uint16_t>(seed + word));
  }
  return bytes;
}

// END.DIS: `tims` 4-bit TIMs back to back.
Bytes EndDisBytes(std::size_t tims = 3) {
  Bytes bytes;
  for (std::size_t tim = 1; tim <= tims; ++tim) {
    const Bytes page =
        Indexed4TimBytes(static_cast<std::uint16_t>(0x100 * tim));
    bytes.insert(bytes.end(), page.begin(), page.end());
  }
  return bytes;
}

DataFiles ResultsDisFiles() {
  return {{"SMALL/END.DIS", EndDisBytes()},
          {"SMALL/ENDSCR03.DIS", Direct16TimBytes(0x4000)}};
}

Bytes IqDisBytes() {
  Bytes bytes;
  for (const std::uint16_t seed : {0x100, 0x200}) {
    const Bytes tim = Indexed8TimBytes(seed);
    bytes.insert(bytes.end(), tim.begin(), tim.end());
  }
  for (std::size_t index = 0; index < kIqRecordBytes; ++index) {
    bytes.push_back(static_cast<std::byte>((index * 37 + 11) & 0xFF));
  }
  return bytes;
}

std::string DisError(std::string_view path, const Bytes& bytes) {
  const auto converted =
      Extract::ConvertDisFile({.path = std::string(path), .bytes = bytes});
  return converted ? std::string{} : converted.error();
}

Content::ImageDocument RequiredImage(
    const fs::path& root, const Content::ConversionManifest& manifest,
    std::string_view id) {
  INFO(id);
  auto image = Content::LoadConvertedImageById(root, manifest, id);
  INFO((image ? std::string{} : image.error()));
  REQUIRE(image.has_value());
  return std::move(*image);
}

DataFiles ImageTree(const fs::path& root) {
  DataFiles tree;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) continue;
    auto bytes = Extract::ReadFileBytes(entry.path());
    if (!bytes) FAIL(bytes.error());
    tree.emplace(entry.path().lexically_relative(root).generic_string(),
                 std::move(*bytes));
  }
  return tree;
}

void CheckImageRecovery(const fs::path& root, bool force,
                        const DataFiles& expected) {
  RequireConverted(Extract::ConvertDiscImages(root, force));
  CHECK((ImageTree(root) == expected));
  const auto repeat = Extract::ConvertDiscImages(root, false);
  RequireConverted(repeat);
  CHECK(repeat->converted == 0);
  CHECK((ImageTree(root) == expected));
}

void CheckImageRefusal(const fs::path& root, const DataFiles& pristine,
                       std::string_view edited, std::string_view missing) {
  CAPTURE(edited, missing);
  REQUIRE(fs::remove(root / missing));
  const auto before = ImageTree(root);
  REQUIRE(before.at(std::string(edited)) != pristine.at(std::string(edited)));
  const auto refused = Extract::ConvertDiscImages(root, false);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(edited));
  CHECK(refused.error().contains("--force"));
  CHECK((ImageTree(root) == before));
  CheckImageRecovery(root, true, pristine);
}

// Write just the chosen member: re-encoding the whole image would also
// replace the authored display name, or the PNG's preview palette.
std::string EditImageMember(const fs::path& root, const std::string& stem,
                            std::string_view suffix) {
  const std::string path = stem + std::string(suffix);
  const auto directory = (root / stem).parent_path();
  const auto name = fs::path(stem).filename().string();
  if (suffix == Content::kHelpAtlasSuffix) {
    auto atlas = Content::ReadHelpAtlas(ReadBytes(root / path), path);
    RequireConverted(atlas);
    atlas->sprites.front().tile_ids.front() = atlas->tiles.back().id;
    const auto text = Content::WriteHelpAtlas(*atlas);
    RequireConverted(text);
    const auto bytes = std::as_bytes(std::span(*text));
    OverwriteFile(root / path, Bytes(bytes.begin(), bytes.end()));
  } else {
    auto document = Content::LoadImageFiles(directory, name);
    RequireConverted(document);
    auto& image = document->image;
    if (suffix == Content::kImagePngSuffix) {
      if (Content::IsIndexed(image.depth)) {
        image.indices.front() ^= 1U;
      } else {
        image.texels.at(2) ^= 2U;
      }
    } else if (suffix == Content::kImagePalettesSuffix) {
      image.palettes.at(1).at(1) ^= 1U;
    }
    auto files = Extract::EncodeImageFiles(*document, name);
    RequireConverted(files);
    if (suffix == Content::kImageSidecarSuffix) {
      RequireConverted(Extract::NameImageSidecar(*files, "Authored artwork"));
    }
    const auto file = std::ranges::find(*files, name + std::string(suffix),
                                        &Content::ImageFile::name);
    REQUIRE(file != files->end());
    OverwriteFile(root / path, file->bytes);
  }
  RequireConverted(Content::LoadImageFiles(directory, name));
  return path;
}

constexpr auto kHelpStem = "textures/ui/help/help-basic-controls-indexed4";

DataFiles HelpRepairSources(bool mixed_depth = false) {
  DataFiles files;
  auto sprite = help_art_tests::TextTopicSprite();
  sprite.four_bit = true;
  sprite.tiles = {0};
  Content::HelpPage page{
      .lines = {}, .illustrations = {sprite}, .diagram_lines = {}};
  if (mixed_depth) {
    page.illustrations.push_back(help_art_tests::TextTopicSprite());
  }
  files["SMALL/HELP01.HF0"] = help_art_tests::HelpPageHf0(page);
  constexpr std::uint32_t kEightBitCluts = 16;
  files["SMALL/HELP01.HF1"] = help_art_tests::HelpAssetBytes(2, kEightBitCluts);
  for (std::uint32_t topic = 2; topic <= Content::kHelpTopicCount; ++topic) {
    files[std::format("SMALL/HELP{:02}.HF0", topic)] =
        help_art_tests::EmptyHelpPageBytes();
    files[std::format("SMALL/HELP{:02}.HF1", topic)] =
        help_art_tests::HelpAssetBytes(0, 0);
  }
  const auto [assets, context] = help_art_tests::EightBitTopic(2);
  files["SMALL/HELP02.HF0"] = context;
  files["SMALL/HELP02.HF1"] = assets;
  return files;
}

TEST_CASE("HF1 repair protects each independently edited atlas member",
          "[content-images][help-atlas][image-repair]") {
  const auto edit =
      GENERATE(Content::kImagePngSuffix, Content::kImageSidecarSuffix,
               Content::kImagePalettesSuffix, Content::kHelpAtlasSuffix);
  for (const auto missing :
       {Content::kImagePngSuffix, Content::kImageSidecarSuffix,
        Content::kImagePalettesSuffix, Content::kHelpAtlasSuffix}) {
    if (missing == edit) continue;
    DYNAMIC_SECTION("edit " << edit << ", remove " << missing) {
      TemporaryData data;
      const auto& root = data.Root();
      data.WriteManifest(HelpRepairSources());
      RequireConverted(Extract::ConvertDiscImages(root, false));
      const auto pristine = ImageTree(root);
      const auto edited = EditImageMember(root, kHelpStem, edit);
      RequireConverted(Content::LoadHelpAtlasAssets(
          root, RequiredManifest(root),
          "image.ui.help.basic-controls.indexed4"));
      CheckImageRefusal(root, pristine, edited,
                        kHelpStem + std::string(missing));
    }
  }
}

TEST_CASE("HF1 repair keeps the other depth and repairs only missing files",
          "[content-images][help-atlas][image-repair]") {
  const auto missing =
      GENERATE(Content::kImagePngSuffix, Content::kImageSidecarSuffix,
               Content::kImagePalettesSuffix, Content::kHelpAtlasSuffix);
  CAPTURE(missing);
  TemporaryData data;
  const auto& root = data.Root();
  data.WriteManifest(HelpRepairSources(true));
  RequireConverted(Extract::ConvertDiscImages(root, false));
  EditImageMember(root, "textures/ui/help/help-basic-controls-indexed8",
                  Content::kImageSidecarSuffix);
  const auto expected = ImageTree(root);
  const auto retained = root / std::format("{}{}", kHelpStem,
                                           missing == Content::kImagePngSuffix
                                               ? Content::kImageSidecarSuffix
                                               : Content::kImagePngSuffix);
  const auto stamp = fs::last_write_time(retained);
  REQUIRE(fs::remove(root / (kHelpStem + std::string(missing))));
  CheckImageRecovery(root, false, expected);
  CHECK(fs::last_write_time(retained) == stamp);
}

TEST_CASE("Image repair respects unregistered files and foreign co-owners",
          "[content-images][image-repair]") {
  TemporaryData data;
  const auto& root = data.Root();
  data.WriteManifest(HelpRepairSources());
  RequireConverted(Extract::ConvertDiscImages(root, false));
  const auto png = EditImageMember(root, kHelpStem, Content::kImagePngSuffix);
  auto manifest = RequiredManifest(root);
  SECTION("unregistered survivor") {
    for (auto& output : manifest.outputs) {
      std::erase(output.files, png);
    }
  }
  SECTION("registered by another converter too") {
    auto owner = manifest.outputs.front();
    owner.id = "image.custom.manual";
    owner.converter = "custom-image";
    owner.files = {png};
    manifest.converters[owner.converter] = 1;
    manifest.outputs.push_back(std::move(owner));
  }
  REQUIRE(Extract::WriteConversionManifest(root, manifest));
  REQUIRE(fs::remove(root / std::format("{}.atlas.json", kHelpStem)));
  const auto before = ImageTree(root);
  for (const bool force : {false, true}) {
    CAPTURE(force);
    const auto refused = Extract::ConvertDiscImages(root, force);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().contains(png));
    CHECK((ImageTree(root) == before));
  }
}

TEST_CASE("Image publication rolls back a locked second file or manifest",
          "[content-images][image-repair][converter-publication]") {
  const auto blocked = GENERATE(std::format("{}.image.json", kHelpStem),
                                std::string("manifest.json"));
  CAPTURE(blocked);
  TemporaryData data;
  const auto& root = data.Root();
  data.WriteManifest(HelpRepairSources());
  RequireConverted(Extract::ConvertDiscImages(root, false));
  const auto pristine = ImageTree(root);
  EditImageMember(root, kHelpStem, Content::kImagePngSuffix);
  REQUIRE(fs::remove(root / std::format("{}.palettes.png", kHelpStem)));
  const auto before = ImageTree(root);
  const auto path = root / blocked;
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto failed = Extract::ConvertDiscImages(root, true);
  CloseHandle(lock);
  REQUIRE_FALSE(failed.has_value());
  CHECK(failed.error().contains(path.filename().string()));
  CHECK((ImageTree(root) == before));
  CheckImageRecovery(root, true, pristine);
}

void CheckImageGroupRepair(const DataFiles& sources, std::string_view source,
                           const std::string& stem, std::string_view alias) {
  TemporaryData data;
  const auto& root = data.Root();
  data.WriteManifest(sources);
  RequireConverted(Extract::ConvertDiscImages(root, false));
  const auto pristine = ImageTree(root);
  const auto manifest = RequiredManifest(root);
  REQUIRE(pristine.contains(stem + ".png"));
  if (!alias.empty()) {
    const auto* copy = manifest.Find(alias);
    REQUIRE(copy != nullptr);
    REQUIRE_FALSE(copy->alias_of.empty());
    const auto* owner = manifest.FilesOf(*copy);
    REQUIRE(owner != nullptr);
    REQUIRE(std::ranges::contains(owner->files, stem + ".png"));
  }
  for (const auto& output : manifest.outputs) {
    if (output.source != source) continue;
    for (const auto& missing : output.files) {
      DYNAMIC_SECTION("remove " << missing) {
        const auto edited = EditImageMember(root, stem,
                                            missing == stem + ".png"
                                                ? Content::kImageSidecarSuffix
                                                : Content::kImagePngSuffix);
        CheckImageRefusal(root, pristine, edited, missing);
      }
    }
  }
}

TEST_CASE("Shared image repair preserves edited siblings and alias owners",
          "[content-images][image-repair]") {
  SECTION("TIM and its legacy alias") {
    CheckImageGroupRepair(BackgroundTimFiles(), "BG/001OP01A.TIM",
                          "textures/bg/castle-silhouette", "image.bg.001op01a");
  }
  SECTION("FBT page shared by two packages") {
    CheckImageGroupRepair(
        FbtDiscFiles({Effect(0, {Sample(0)}), Effect(1, {Sample(0)})}),
        "EFFECT/E000_0.FBT", "textures/effect/E000_0", "image.effect.e001_0");
  }
  SECTION("FBC colour and STP files") {
    CheckImageGroupRepair({{"EFFECT/E000_0.FBC", FbcBytes(1)}},
                          "EFFECT/E000_0.FBC",
                          "textures/effect/palettes/E000_0", {});
  }
  SECTION("DIS images in the same module") {
    CheckImageGroupRepair(ResultsDisFiles(), "SMALL/END.DIS",
                          "textures/dis/labels", {});
  }
}

TEST_CASE("A missing GIM palette cannot replace an authored companion atlas",
          "[content-images][content-gim][image-repair]") {
  TemporaryData data;
  const auto& root = data.Root();
  data.WriteManifest({{"GIM/ENKEI.GIM", GimBytes(2)}});
  RequireConverted(Extract::ConvertDiscImages(root, false));
  const auto pristine = ImageTree(root);
  EditImageMember(root, "textures/gim/manor-fire.indexed4",
                  Content::kImagePalettesSuffix);
  RequireConverted(Content::LoadGimCompositionAssets(
      root, RequiredManifest(root), "asset.gim.manor-fire"));
  REQUIRE(fs::remove(root / "textures/gim/manor-fire.indexed8.palettes.png"));
  const auto before = ImageTree(root);
  const auto refused = Extract::ConvertDiscImages(root, false);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("palettes.png"));
  CHECK(refused.error().contains("--force"));
  CHECK((ImageTree(root) == before));
  CheckImageRecovery(root, true, pristine);
}

Bytes MenuBackgroundBytes() {
  Bytes bytes;
  for (std::uint16_t color = 0; color < 256; ++color) {
    Put16(bytes, color == 1 ? 0x8000 : color);
  }
  Put16(bytes, 1);
  Put16(bytes, 1);
  Put32(bytes, 0xFF020100);
  Put16(bytes, 11518);
  Put16(bytes, 0);
  return bytes;
}

TEST_CASE("Menu image import rejects malformed zero and literal runs",
          "[menu-background][image-conversion]") {
  auto bytes = MenuBackgroundBytes();
  SECTION("truncated palette") { bytes.resize(511); }
  SECTION("partial run word") { bytes.pop_back(); }
  SECTION("literal past end") { Put16At(bytes, 514, 3); }
  SECTION("decoded overflow") { Put16At(bytes, 520, 11519); }
  SECTION("decoded underflow") { Put16At(bytes, 520, 11517); }
  SECTION("trailing empty run") { Put32(bytes, 0); }
  auto converted = Extract::ConvertMenuBackground(
      {.path = std::string(Content::kMainMenuImage.source),
       .bytes = std::move(bytes)});
  REQUIRE_FALSE(converted);
  CHECK(converted.error().contains("MENU/MENUBG.BIN"));
}

void CheckMenuBackground(const Content::NativeImage& image,
                         const Bytes& bytes) {
  CHECK(image.palettes.front() ==
        WordsOf(Bytes(bytes.begin(), bytes.begin() + 512)));
  std::vector<std::uint8_t> expected(std::size_t{192} * 240);
  expected[5] = 1;
  expected[6] = 2;
  expected[7] = 255;
  CHECK(image.indices == expected);
}

void WriteMenuEdit(const TemporaryData& data,
                   const Content::ImageDocument& document) {
  const auto edited = Extract::EncodeImageFiles(document, "menu-background");
  if (!edited) FAIL(edited.error());
  REQUIRE(Extract::WriteImageFiles(data.Root() / "textures" / "ui", *edited));
}

TEST_CASE("Menu image reimport preserves palette bits and native pixel edits",
          "[menu-background][image-conversion]") {
  TemporaryData data;
  const auto bytes = MenuBackgroundBytes();
  data.WriteManifest({{std::string(Content::kMainMenuImage.source), bytes}});
  auto report = Extract::ConvertDiscImages(data.Root(), false);
  if (!report) FAIL(report.error());
  const auto manifest = RequiredManifest(data.Root());
  auto document =
      RequiredImage(data.Root(), manifest, Content::kMainMenuImage.id);
  CheckMenuBackground(document.image, bytes);
  document.image.indices[0] = 42;
  WriteMenuEdit(data, document);
  report = Extract::ConvertDiscMenuImages(data.Root(), false);
  if (!report) FAIL(report.error());
  CHECK(report->unchanged == 1);
  CHECK(RequiredManifest(data.Root()) == manifest);
  const auto loaded =
      Content::LoadMenuImage(data.Root(), manifest, Content::kMainMenuImage);
  if (!loaded) FAIL(loaded.error());
  CHECK(*loaded == document.image);
}

TEST_CASE(
    "Menu reimport refuses damaged pairs and changed source data before "
    "writing",
    "[menu-background][image-conversion]") {
  TemporaryData data;
  auto bytes = MenuBackgroundBytes();
  data.WriteManifest({{std::string(Content::kMainMenuImage.source), bytes}});
  REQUIRE(Extract::ConvertDiscMenuImages(data.Root(), false));
  const auto dir = data.Root() / "textures" / "ui";
  const auto png = dir / "menu-background.png";
  const auto sidecar = dir / "menu-background.image.json";
  SECTION("partially missing output") { REQUIRE(fs::remove(sidecar)); }
  SECTION("bad authored PNG") { std::ofstream(png) << "edited"; }
  SECTION("changed original palette") {
    bytes.front() = std::byte{7};
    data.Write(Content::kMainMenuImage.source, bytes);
  }
  const auto original = RequiredManifest(data.Root());
  const auto pixels = ReadBytes(png);
  const auto metadata = ReadBytes(sidecar);
  REQUIRE_FALSE(Extract::ConvertDiscMenuImages(data.Root(), false));
  CHECK(RequiredManifest(data.Root()) == original);
  CHECK(ReadBytes(png) == pixels);
  CHECK(ReadBytes(sidecar) == metadata);
}

TEST_CASE("Menu image import never overwrites a foreign PNG",
          "[menu-background][image-conversion]") {
  TemporaryData data;
  data.WriteManifest(
      {{std::string(Content::kMainMenuImage.source), MenuBackgroundBytes()}});
  const auto directory = data.Root() / "textures" / "ui";
  fs::create_directories(directory);
  const auto png = directory / "menu-background.png";
  std::ofstream(png) << "unowned";
  const auto before = ReadBytes(png);
  const auto converted = Extract::ConvertDiscMenuImages(data.Root(), true);
  REQUIRE_FALSE(converted);
  CHECK(converted.error().contains("foreign"));
  CHECK(ReadBytes(png) == before);
  CHECK_FALSE(fs::exists(directory / "menu-background.image.json"));
}

TEST_CASE("Extracted menu background converts to the exact indexed image",
          "[menu-background][image-conversion][extract]") {
  const fs::path root = fs::path("Native") / "data";
  const auto source = root / "disc" / Content::kMainMenuImage.source;
  if (!fs::exists(source)) SKIP("No extracted menu image");
  const auto bytes = ReadBytes(source);
  const auto converted = Extract::ConvertMenuBackground(
      {.path = std::string(Content::kMainMenuImage.source), .bytes = bytes});
  if (!converted) FAIL(converted.error());
  const auto image = Content::LoadMenuImage(root, RequiredManifest(root),
                                            Content::kMainMenuImage);
  if (!image) FAIL(image.error());
  CHECK(image->palettes.front() ==
        WordsOf(Bytes(bytes.begin(), bytes.begin() + 512)));
  std::vector<std::uint16_t> indices;
  for (std::size_t at = 512; at < bytes.size();) {
    const std::size_t zeros = Read16(bytes, at);
    const std::size_t copies = Read16(bytes, at + 2);
    at += 4;
    indices.insert(indices.end(), 2U * zeros, 0);
    const auto words = WordsOf(
        Bytes(bytes.begin() + static_cast<std::ptrdiff_t>(at),
              bytes.begin() + static_cast<std::ptrdiff_t>(at + 4U * copies)));
    indices.insert(indices.end(), words.begin(), words.end());
    at += 4U * copies;
  }
  CHECK(Content::PackedWords(*image) == indices);
}

Bytes Slice(const Bytes& bytes, std::size_t offset, std::size_t count) {
  REQUIRE(offset + count <= bytes.size());
  const auto first = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
  return {first, first + static_cast<std::ptrdiff_t>(count)};
}

void CheckResultsSidecar(const fs::path& root, std::string_view stem,
                         std::string_view display_name) {
  const std::string name = std::format("{}.image.json", stem);
  const auto json =
      Content::ParseJsonText(ReadBytes(root / "textures" / "dis" / name), name);
  INFO((json ? std::string{} : json.error()));
  REQUIRE(json.has_value());
  CHECK(json->value(std::string(Content::kDisplayName), std::string{}) ==
        display_name);
}

TEST_CASE("Results DIS files convert to named images that rebuild them",
          "[content-images]") {
  TemporaryData data;
  const DataFiles files = ResultsDisFiles();
  data.WriteManifest(files);
  CHECK(RequiredConversion(data.Root(), false).converted == 4);
  CHECK(ConversionError(data).empty());
  const auto manifest = RequiredManifest(data.Root());

  const auto labels =
      RequiredImage(data.Root(), manifest, "image.results.labels");
  CHECK(labels.image.depth == Content::ImageDepth::kIndexed4);
  CHECK((labels.image.width == 8 && labels.image.height == 2));
  CHECK(Content::PaletteWords(labels.image) ==
        WordsOf(Slice(files.at("SMALL/END.DIS"), kTimDataOffset,
                      std::size_t{kResultsClutRows} * kResultsClutColors * 2)));
  const auto titles =
      RequiredImage(data.Root(), manifest, "image.results.rank-titles-2");
  CHECK(titles.provenance.offset == 2 * Indexed4TimBytes(0).size());
  const auto screen =
      RequiredImage(data.Root(), manifest, "image.results.rank-screen-03");
  CHECK(screen.image.depth == Content::ImageDepth::kDirect16);
  CHECK(Content::PackedWords(screen.image) ==
        WordsOf(Slice(files.at("SMALL/ENDSCR03.DIS"), kTimDataOffset, 12)));
}

TEST_CASE("Results DIS images carry their names and convert stably",
          "[content-images]") {
  TemporaryData data;
  data.WriteManifest(ResultsDisFiles());
  REQUIRE(RequiredConversion(data.Root(), false).converted == 4);
  CheckResultsSidecar(data.Root(), "labels", "Results labels and digits");
  CheckResultsSidecar(data.Root(), "rank-screen-03",
                      "Results background of rank 3");

  const fs::path manifest_path = data.Root() / "manifest.json";
  const Bytes published = ReadBytes(manifest_path);
  const auto second = RequiredConversion(data.Root(), false);
  CHECK((second.converted == 0 && second.unchanged == 4));
  CHECK(RequiredConversion(data.Root(), true).converted == 4);
  CHECK(ReadBytes(manifest_path) == published);
}

TEST_CASE("IQ DIS images rebuild their trailing 64-record payload",
          "[content-images]") {
  const Bytes bytes = IqDisBytes();
  const auto converted =
      Extract::ConvertDisFile({.path = "SMALL/IQ.DIS", .bytes = bytes});
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted.has_value());
  REQUIRE(converted->size() == 2);
  CHECK(converted->at(0).output.id == "image.cube-puzzle.labels");
  CHECK(converted->at(1).output.id == "image.cube-puzzle.rank-titles");
  CHECK(converted->at(0).output.source_sha256 ==
        converted->at(1).output.source_sha256);
  CHECK(converted->at(0).location.directory == "textures/dis");
  CHECK(converted->at(0).location.stem == "cube-puzzle-labels");
}

TEST_CASE("Results DIS conversion rejects files it cannot rebuild exactly",
          "[content-images]") {
  SECTION("bytes after the TIMs") {
    Bytes bytes = EndDisBytes();
    bytes.push_back(std::byte{0});
    CHECK(DisError("SMALL/END.DIS", bytes) ==
          std::format("SMALL/END.DIS: its 3 TIMs end at byte {} of {}",
                      bytes.size() - 1, bytes.size()));
  }
  SECTION("too few TIMs") {
    CHECK(DisError("SMALL/END.DIS", EndDisBytes(2)) ==
          "SMALL/END.DIS: it holds 2 TIMs; the DIS image registry names 3");
  }
  SECTION("a TIM that does not decode") {
    Bytes bytes = EndDisBytes();
    bytes.at(Indexed4TimBytes(0).size()) = std::byte{0x11};
    CHECK(DisError("SMALL/END.DIS", bytes)
              .starts_with(std::format("SMALL/END.DIS: TIM 1 at byte {}: ",
                                       Indexed4TimBytes(0).size())));
  }
  SECTION("a 24-bit TIM") {
    CHECK(DisError("SMALL/ENDSCR00.DIS", Direct24TimBytes()) ==
          "SMALL/ENDSCR00.DIS: TIM 0: 24-bit TIMs have no native image depth");
  }
  SECTION("an IQ.DIS image run with bytes after its two TIMs") {
    Bytes bytes = IqDisBytes();
    bytes.push_back(std::byte{0});
    CHECK(DisError("SMALL/IQ.DIS", bytes)
              .starts_with("SMALL/IQ.DIS: its 2 TIMs end at byte "));
  }
  SECTION("a file the DIS image registry does not name") {
    CHECK(DisError("SMALL/UNUSED.DIS", Direct16TimBytes(0)) ==
          "SMALL/UNUSED.DIS: the DIS image registry names no TIM of this file");
  }
}

TEST_CASE("DIS planning takes raw files the registry names",
          "[content-images]") {
  DataFiles files = ResultsDisFiles();
  files.emplace("SMALL/RANK.DIS", Direct16TimBytes(0));
  const auto plan =
      Extract::PlanDisConversions(EntriesOf(files), ReaderOf(files));
  REQUIRE(plan.has_value());
  CHECK(plan->size() == 3);

  auto packed = EntriesOf(files);
  packed.front().form = "mode2";
  const auto refused = Extract::PlanDisConversions(packed, ReaderOf(files));
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error() ==
        "SMALL/END.DIS: a DIS file must be listed raw, not mode2");

  files.emplace("SMALL/UNUSED.DIS", Direct16TimBytes(0));
  const auto unnamed =
      Extract::PlanDisConversions(EntriesOf(files), ReaderOf(files));
  REQUIRE_FALSE(unnamed.has_value());
  CHECK(unnamed.error() ==
        "SMALL/UNUSED.DIS: the DIS image registry names no TIM of this file");
}

TEST_CASE("Data stores require every image output of a DIS source",
          "[content-images]") {
  TemporaryData data;
  DataFiles files = ResultsDisFiles();
  data.WriteManifest(files);
  REQUIRE(RequiredConversion(data.Root(), false).converted == 4);
  const fs::path path = data.Root() / "manifest.json";
  auto json = Content::ParseJsonText(ReadBytes(path), "manifest.json");
  REQUIRE(json.has_value());
  auto& outputs = (*json)["outputs"];
  const auto removed =
      std::find_if(outputs.begin(), outputs.end(), [](const auto& output) {
        return output["id"] == "image.results.labels";
      });
  REQUIRE(removed != outputs.end());
  outputs.erase(removed);
  const std::string text = Content::FormatJsonText(*json) + "\n";
  const auto bytes = std::as_bytes(std::span(text));
  OverwriteFile(path, Bytes(bytes.begin(), bytes.end()));
  const std::string error = ConversionError(data);
  INFO(error);
  CHECK(error.find("SMALL/END.DIS has 2 dis-png outputs; 3 expected") !=
        std::string::npos);
}

DataFiles ResultsCorpusInputs(
    const fs::path& root, std::span<const Content::DataStore::Entry> entries) {
  DataFiles files;
  for (const Content::DataStore::Entry& entry : entries) {
    if (entry.form == "raw" &&
        entry.path.starts_with(Content::kDisSourcePrefix) &&
        entry.path.ends_with(Content::kDisSourceExtension)) {
      files.emplace(entry.path,
                    ReadBytes(root / "disc" / fs::path(entry.path)));
    }
  }
  return files;
}

// The atlas pages are 4-bit 256x256 images and the rank screens 16-bit
// 320x224 ones.
void CheckResultsCorpusImages(const fs::path& root,
                              const Content::ConversionManifest& manifest) {
  for (const Content::ResultsImageIdentity& identity :
       Content::ResultsImages()) {
    const auto document = RequiredImage(root, manifest, identity.id);
    const bool page = identity.source == "SMALL/END.DIS";
    CHECK(document.image.depth == (page ? Content::ImageDepth::kIndexed4
                                        : Content::ImageDepth::kDirect16));
    CHECK(document.image.width == (page ? 256U : 320U));
    CHECK(document.image.height == (page ? 256U : 224U));
  }
}

void CheckDisCorpusImages(const fs::path& root,
                          const Content::ConversionManifest& manifest) {
  for (const Content::DisImageIdentity& identity : Content::DisImages()) {
    const auto document = RequiredImage(root, manifest, identity.id);
    const auto* const output = manifest.Find(identity.id);
    REQUIRE(output != nullptr);
    const auto* const files = manifest.FilesOf(*output);
    REQUIRE(files != nullptr);
    REQUIRE(files->files.size() >= 2);
    CHECK(std::ranges::all_of(files->files, [](const std::string& file) {
      return file.starts_with("textures/dis/");
    }));
    CHECK(document.image.width > 0);
    CHECK(document.image.height > 0);
  }
}

// The results screen uploads the labels page's first 128 colours as the atlas
// palette.
void CheckResultsLabelsPalette(const fs::path& root,
                               const Content::ConversionManifest& manifest,
                               const Bytes& end_dis) {
  const auto labels = RequiredImage(root, manifest, "image.results.labels");
  const auto palette = Content::PaletteWords(labels.image);
  REQUIRE(palette.size() >= 0x80);
  CHECK(std::vector(palette.begin(), palette.begin() + 0x80) ==
        WordsOf(Slice(end_dis, kTimDataOffset, 0x100)));
}

TEST_CASE("extracted results DIS corpus converts to the named images",
          "[content-images][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  const DataFiles input_files = ResultsCorpusInputs(source_root, *entries);
  REQUIRE(input_files.size() == Content::kDisSourceCount);

  TemporaryData converted;
  converted.WriteManifest(input_files);
  const auto report = Extract::ConvertDiscImages(converted.Root(), false);
  INFO((report ? std::string{} : report.error()));
  REQUIRE(report.has_value());
  CHECK(report->converted == Content::DisImages().size());
  const auto manifest = RequiredManifest(converted.Root());
  CheckDisCorpusImages(converted.Root(), manifest);
  CheckResultsCorpusImages(converted.Root(), manifest);
  const auto second = Extract::ConvertDiscImages(converted.Root(), false);
  INFO((second ? std::string{} : second.error()));
  REQUIRE(second.has_value());
  CHECK(second->converted == 0);
  CHECK(second->removed == 0);
  CheckResultsLabelsPalette(converted.Root(), manifest,
                            input_files.at("SMALL/END.DIS"));

  // The extracted data root holds the same images.
  CheckDisCorpusImages(source_root, RequiredManifest(source_root));
  CheckResultsCorpusImages(source_root, RequiredManifest(source_root));
}

// Staff-roll art (ending-art-png, ending-illust-png). The synthetic sources
// carry the registry's TIM headers with counting palettes and pixels.
constexpr std::size_t kEndingProgramBytes = 0x73000;
// The illustration codec's longest literal run.
constexpr std::size_t kLiteralRunBytes = 124;

// A TIM with `origin`'s header and rectangles: palette words counting up from
// `seed`, pixel words from `seed * 3`.
Bytes EndingTimBytes(const Content::TimOrigin& origin, std::uint16_t seed) {
  Bytes bytes;
  Put32(bytes, origin.id);
  Put32(bytes, origin.flags);
  const Content::TimRect& clut = *origin.clut;
  const unsigned colors = unsigned{clut.width} * clut.height;
  Put32(bytes, 12 + (colors * 2));
  Put16(bytes, static_cast<std::uint16_t>(clut.x));
  Put16(bytes, static_cast<std::uint16_t>(clut.y));
  Put16(bytes, clut.width);
  Put16(bytes, clut.height);
  for (unsigned word = 0; word < colors; ++word) {
    Put16(bytes, static_cast<std::uint16_t>(seed + word));
  }
  const Content::TimRect& image = origin.image;
  const unsigned words = unsigned{image.width} * image.height;
  Put32(bytes, 12 + (words * 2));
  Put16(bytes, static_cast<std::uint16_t>(image.x));
  Put16(bytes, static_cast<std::uint16_t>(image.y));
  Put16(bytes, image.width);
  Put16(bytes, image.height);
  for (unsigned word = 0; word < words; ++word) {
    Put16(bytes, static_cast<std::uint16_t>((seed * 3U) + (word * 0x0101U)));
  }
  return bytes;
}

// ENDING.PRG: zeros holding each registered TIM at its offset.
Bytes EndingProgramBytes() {
  Bytes bytes(kEndingProgramBytes);
  std::uint16_t seed = 1;
  for (const auto& art : Content::EndingArtImages()) {
    if (art.source != Content::kEndingArtSource) continue;
    const Bytes tim = EndingTimBytes(art.origin, seed++);
    REQUIRE(art.offset + tim.size() <= bytes.size());
    std::ranges::copy(tim,
                      bytes.begin() + static_cast<std::ptrdiff_t>(art.offset));
  }
  return bytes;
}

// `bytes` in the illustration codec: literal runs, then the end code and
// `padding` zero bytes.
Bytes EncodeIllustration(const Bytes& bytes, std::size_t padding = 0) {
  Bytes encoded;
  for (std::size_t at = 0; at < bytes.size(); at += kLiteralRunBytes) {
    const std::size_t run = std::min(kLiteralRunBytes, bytes.size() - at);
    encoded.push_back(static_cast<std::byte>(run - 1));
    encoded.insert(encoded.end(),
                   bytes.begin() + static_cast<std::ptrdiff_t>(at),
                   bytes.begin() + static_cast<std::ptrdiff_t>(at + run));
  }
  encoded.push_back(std::byte{0x7F});
  encoded.insert(encoded.end(), padding, std::byte{});
  return encoded;
}

// Illustration `index`'s decoded TIM.
Bytes IllustrationTimBytes(std::size_t index) {
  return EndingTimBytes(Content::EndingIllustration(index)->origin,
                        static_cast<std::uint16_t>(0x100 * index));
}

DataFiles EndingArtFiles() {
  return {
      {"ENDING/ENDING.PRG", EndingProgramBytes()},
      {"ENDING/ILLUST06.BIN", EncodeIllustration(IllustrationTimBytes(5), 3)},
      {"ENDING/ILLUST16.BIN", EncodeIllustration(IllustrationTimBytes(15))}};
}

Extract::ImageConversionReport RequiredImageConversion(const fs::path& root,
                                                       bool force) {
  auto report = Extract::ConvertDiscImages(root, force);
  INFO((report ? std::string{} : report.error()));
  REQUIRE(report.has_value());
  return *report;
}

std::string EndingArtError(std::string_view path, const Bytes& bytes) {
  const auto converted = Extract::ConvertEndingArtFile(
      {.path = std::string(path), .bytes = bytes});
  return converted ? std::string{} : converted.error();
}

std::string DecodeError(const Bytes& input) {
  const auto decoded = Content::DecodeEndingIllustration(input, 16);
  return decoded ? std::string{} : decoded.error();
}

// The staff roll's host around the upload: images by id, nothing else.
class ArtUploadHost final : public VS::test_support::EndingDisplayRecorder<
                                VS::Ending::Credits::StaffRollHost> {
 public:
  std::map<std::string, Content::NativeImage, std::less<>> images;

  void BeginRippleProjection(int /*depth*/) override {}
  [[nodiscard]] std::array<VS::Ending::ScreenPoint, VS::Ending::kQuadCorners>
  ProjectQuad(
      const std::array<VS::Ending::Credits::ModelVertex,
                       VS::Ending::kQuadCorners>& /*vertices*/) override {
    return {};
  }
  void StartEndingMusic(const VS::Audio::XaStreamRequest& /*music*/) override {}
  void StopMusic() override {}
  void LoadStaffRollImages() override {}
  [[nodiscard]] const Content::NativeImage* StaffRollImage(
      std::string_view id) const override {
    const auto found = images.find(id);
    return found != images.end() ? &found->second : nullptr;
  }
  void ReleaseStaffRollImages() override { images.clear(); }
  [[nodiscard]] const Content::CreditsTimeline* Timeline() override {
    return nullptr;
  }
  [[nodiscard]] const Content::CreditsFont* Font() override { return nullptr; }
  [[nodiscard]] bool UpdateClearProgress() override { return false; }
  void ShowClearResults() override {}
};

TEST_CASE("The illustration codec expands literals, fills and back-references",
          "[content-images][ending-art]") {
  // "abc", three x, "pq" twice, then "qpq" copied from three back and
  // repeated.
  const Bytes input{std::byte{2},   std::byte{'a'},  std::byte{'b'},
                    std::byte{'c'}, std::byte{0x7D}, std::byte{2},
                    std::byte{'x'}, std::byte{0x7E}, std::byte{1},
                    std::byte{'p'}, std::byte{'q'},  std::byte{0x80},
                    std::byte{2},   std::byte{0x7C}, std::byte{0x7F}};
  const auto decoded = Content::DecodeEndingIllustration(input, 16);
  REQUIRE(decoded.has_value());
  const std::string_view text = "abcxxxpqpqqpqqpq";
  CHECK(decoded->bytes == Bytes(std::as_bytes(std::span(text)).begin(),
                                std::as_bytes(std::span(text)).end()));
  CHECK(decoded->consumed == input.size());
}

TEST_CASE("The illustration codec refuses runs that leave the input or output",
          "[content-images][ending-art]") {
  const auto bytes = [](std::initializer_list<int> values) {
    Bytes out;
    for (const int value : values) out.push_back(static_cast<std::byte>(value));
    return out;
  };
  CHECK(DecodeError(bytes({3, 'a'})) ==
        "a literal run ends early (input 2 of 2, output 1 of 16)");
  CHECK(DecodeError(bytes({0x80, 5})) ==
        "a back-reference leaves the output (input 2 of 2, output 0 of 16)");
  CHECK(DecodeError({}) ==
        "its input ends without an end code (input 0 of 0, output 0 of 16)");
  CHECK(DecodeError(bytes({0x7D, 20, 'x'})) ==
        "a fill run passes the output (input 3 of 3, output 16 of 16)");
  CHECK(DecodeError(bytes({0x7D, 1})) ==
        "a fill run ends early (input 2 of 2, output 0 of 16)");
  CHECK(DecodeError(bytes({0x81})) ==
        "a back-reference ends early (input 1 of 1, output 0 of 16)");
}

// Lists `files` in `data` and converts their staff-roll art.
void ConvertEndingArt(const TemporaryData& data, const DataFiles& files) {
  data.WriteManifest(files);
  REQUIRE(RequiredImageConversion(data.Root(), false).converted == 14);
}

TEST_CASE("Staff-roll art converts to named images that rebuild it",
          "[content-images][ending-art]") {
  TemporaryData data;
  const DataFiles files = EndingArtFiles();
  ConvertEndingArt(data, files);
  const auto manifest = RequiredManifest(data.Root());

  const auto font =
      RequiredImage(data.Root(), manifest, "image.ending.credits-font");
  CHECK(font.image.depth == Content::ImageDepth::kIndexed4);
  CHECK((font.image.width == 256 && font.image.height == 224));
  CHECK(font.provenance.offset == 0x785C);
  CHECK(font.provenance.tim ==
        Content::EndingArtById("image.ending.credits-font")->origin);
  const Bytes& program = files.at("ENDING/ENDING.PRG");
  CHECK(Content::PaletteWords(font.image) ==
        WordsOf(Slice(program, 0x785C + kTimDataOffset, 32)));
  CHECK(Content::PackedWords(font.image) ==
        WordsOf(Slice(program, 0x785C + kTimDataOffset + 32 + 12,
                      std::size_t{64} * 224 * 2)));
}

TEST_CASE(
    "Staff-roll art converts the title logo and first illustration from the "
    "program",
    "[content-images][ending-art]") {
  TemporaryData data;
  ConvertEndingArt(data, EndingArtFiles());
  const auto manifest = RequiredManifest(data.Root());
  const auto logo =
      RequiredImage(data.Root(), manifest, "image.ending.title-logo");
  CHECK(logo.image.palettes.size() == 2);
  const auto first =
      RequiredImage(data.Root(), manifest, "image.ending.clawed-hand");
  CHECK(first.provenance.source == "ENDING/ENDING.PRG");
  CHECK((first.image.depth == Content::ImageDepth::kIndexed8 &&
         first.image.width == 320 && first.image.height == 224));
}

TEST_CASE("Staff-roll art converts a coded illustration file to its TIM",
          "[content-images][ending-art]") {
  TemporaryData data;
  const DataFiles files = EndingArtFiles();
  ConvertEndingArt(data, files);
  const auto manifest = RequiredManifest(data.Root());
  const auto sixth =
      RequiredImage(data.Root(), manifest, "image.ending.armored-giant");
  const Bytes tim = IllustrationTimBytes(5);
  CHECK(sixth.provenance.source == "ENDING/ILLUST06.BIN");
  CHECK(sixth.provenance.note ==
        std::format("Decoded with the ILLUST codec from {} of {} bytes; 3 "
                    "zero bytes follow the end code.",
                    files.at("ENDING/ILLUST06.BIN").size() - 3,
                    files.at("ENDING/ILLUST06.BIN").size()));
  CHECK(Content::PaletteWords(sixth.image) ==
        WordsOf(Slice(tim, kTimDataOffset, 512)));
  CHECK(Content::PackedWords(sixth.image) ==
        WordsOf(
            Slice(tim, kTimDataOffset + 512 + 12, std::size_t{160} * 224 * 2)));
  const auto name =
      Content::ParseJsonText(ReadBytes(data.Root() / "textures" / "ending" /
                                       "armored-giant.image.json"),
                             "armored-giant.image.json");
  REQUIRE(name.has_value());
  CHECK(name->value(std::string(Content::kDisplayName), std::string{}) ==
        "A figure facing an armored giant");
}

TEST_CASE("Staff-roll art converts stably and keeps unchanged sources",
          "[content-images][ending-art]") {
  TemporaryData data;
  data.WriteManifest(EndingArtFiles());
  REQUIRE(RequiredImageConversion(data.Root(), false).converted == 14);
  const fs::path manifest_path = data.Root() / "manifest.json";
  const fs::path png =
      data.Root() / "textures" / "ending" / "phantom-pain-title.png";
  const Bytes published = ReadBytes(manifest_path);
  const Bytes image = ReadBytes(png);
  const auto second = RequiredImageConversion(data.Root(), false);
  CHECK((second.converted == 0 && second.unchanged == 14));
  CHECK(RequiredImageConversion(data.Root(), true).converted == 14);
  CHECK(ReadBytes(manifest_path) == published);
  CHECK(ReadBytes(png) == image);
}

void EditCreditsFont(const fs::path& directory) {
  auto art = Content::LoadImageFiles(directory, "credits-font");
  if (!art) FAIL(art.error());
  art->image.indices.front() ^= 1;
  auto files = Extract::EncodeImageFiles(*art, "credits-font");
  if (!files) FAIL(files.error());
  REQUIRE(Extract::WriteImageFiles(directory, *files));
}

TEST_CASE("A missing staff-roll image cannot erase an authored sibling",
          "[ending-art][ui-image-upgrade]") {
  TemporaryData data;
  ConvertEndingArt(data, EndingArtFiles());
  const auto directory = data.Root() / "textures" / "ending";
  EditCreditsFont(directory);
  const auto saved = ReadBytes(directory / "credits-font.png");
  const auto manifest = ReadBytes(data.Root() / "manifest.json");
  REQUIRE(fs::remove(directory / "title-logo.png"));
  CHECK_FALSE(Extract::ConvertDiscImages(data.Root(), false));
  CHECK(ReadBytes(directory / "credits-font.png") == saved);
  CHECK(ReadBytes(data.Root() / "manifest.json") == manifest);
  CHECK(RequiredImageConversion(data.Root(), true).converted == 14);
  CHECK(ReadBytes(directory / "credits-font.png") != saved);
}

TEST_CASE("Staff-roll art conversion refuses sources it cannot rebuild",
          "[content-images][ending-art]") {
  SECTION("a registered TIM that does not decode") {
    Bytes program = EndingProgramBytes();
    program.at(0x6F77C) = std::byte{0x11};
    CHECK(EndingArtError("ENDING/ENDING.PRG", program)
              .starts_with("ENDING/ENDING.PRG: image.ending.copyright at "
                           "byte 456572: "));
  }
  SECTION("a TIM elsewhere in VRAM") {
    Bytes program = EndingProgramBytes();
    program.at(0x6F77C + 8 + 12 + 32 + 4) = std::byte{0x40};
    CHECK(EndingArtError("ENDING/ENDING.PRG", program) ==
          "ENDING/ENDING.PRG: image.ending.copyright: its TIM header "
          "disagrees with the staff roll's placement");
  }
  SECTION("an illustration without an end code") {
    Bytes encoded = EncodeIllustration(IllustrationTimBytes(6));
    encoded.pop_back();
    CHECK(EndingArtError("ENDING/ILLUST07.BIN", encoded) ==
          std::format("ENDING/ILLUST07.BIN: image.ending.arched-passage: "
                      "decode refused: its input ends without an end code "
                      "(input {0} of {0}, output 72224 of 72224)",
                      encoded.size()));
  }
  SECTION("data after an illustration's end code") {
    Bytes encoded = EncodeIllustration(IllustrationTimBytes(6), 2);
    encoded.back() = std::byte{1};
    CHECK(EndingArtError("ENDING/ILLUST07.BIN", encoded) ==
          std::format("ENDING/ILLUST07.BIN: image.ending.arched-passage: "
                      "non-zero bytes follow the end code at byte {}",
                      encoded.size() - 2));
  }
  SECTION("an illustration shorter than its TIM") {
    Bytes tim = IllustrationTimBytes(6);
    tim.resize(tim.size() - 2);
    CHECK(
        EndingArtError("ENDING/ILLUST07.BIN", EncodeIllustration(tim))
            .starts_with("ENDING/ILLUST07.BIN: image.ending.arched-passage: "));
  }
  SECTION("an illustration the staff roll does not name") {
    CHECK(EndingArtError("ENDING/ILLUST17.BIN",
                         EncodeIllustration(IllustrationTimBytes(6))) ==
          "ENDING/ILLUST17.BIN: the staff roll names no image of this file");
  }
}

TEST_CASE("Staff-roll art planning takes the raw files the registry names",
          "[content-images][ending-art]") {
  DataFiles files = EndingArtFiles();
  const auto art = Extract::PlanEndingArtConversions(EntriesOf(files),
                                                     ReaderOf(files), false);
  REQUIRE(art.has_value());
  CHECK(art->size() == 1);
  const auto illustrations = Extract::PlanEndingArtConversions(
      EntriesOf(files), ReaderOf(files), true);
  REQUIRE(illustrations.has_value());
  CHECK(illustrations->size() == 2);

  auto packed = EntriesOf(files);
  packed.front().form = "mode2";
  const auto refused =
      Extract::PlanEndingArtConversions(packed, ReaderOf(files), false);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error() ==
        "ENDING/ENDING.PRG: a staff-roll image source must be listed raw, not "
        "mode2");

  files.emplace("ENDING/ILLUST05.BIN", Bytes{std::byte{0x7F}});
  const auto unnamed = Extract::PlanEndingArtConversions(EntriesOf(files),
                                                         ReaderOf(files), true);
  REQUIRE_FALSE(unnamed.has_value());
  CHECK(unnamed.error() ==
        "ENDING/ILLUST05.BIN: the staff roll names no image of this file");
}

TEST_CASE("Data stores require the converted image of an illustration file",
          "[content-images][ending-art]") {
  TemporaryData data;
  data.WriteManifest(
      {{"ENDING/ILLUST09.BIN", EncodeIllustration(IllustrationTimBytes(8))}});
  REQUIRE(RequiredConversion(data.Root(), false).converted == 1);
  CHECK(ConversionError(data).empty());
  const fs::path path = data.Root() / "manifest.json";
  auto json = Content::ParseJsonText(ReadBytes(path), "manifest.json");
  REQUIRE(json.has_value());
  auto& outputs = (*json)["outputs"];
  const auto removed =
      std::find_if(outputs.begin(), outputs.end(), [](const auto& output) {
        return output["id"] == "image.ending.staring-face";
      });
  REQUIRE(removed != outputs.end());
  outputs.erase(removed);
  const std::string text = Content::FormatJsonText(*json) + "\n";
  const auto bytes = std::as_bytes(std::span(text));
  OverwriteFile(path, Bytes(bytes.begin(), bytes.end()));
  const std::string error = ConversionError(data);
  INFO(error);
  CHECK(error.find("ENDING/ILLUST09.BIN") != std::string::npos);
  CHECK(error.find("ending-illust-png") != std::string::npos);
}

// Converts the staff-roll art in `data`, then authors illustration 6 over the
// converted files (pixels reversed, first color changed) and returns it.
Content::NativeImage AuthorIllustration(const TemporaryData& data) {
  ConvertEndingArt(data, EndingArtFiles());
  const fs::path directory = data.Root() / "textures" / "ending";
  auto authored = Content::LoadImageFiles(directory, "armored-giant");
  REQUIRE(authored.has_value());
  std::ranges::reverse(authored->image.indices);
  authored->image.palettes.front().front() = 0x7C1F;
  auto files = Extract::EncodeImageFiles(*authored, "armored-giant");
  REQUIRE(files.has_value());
  REQUIRE(Extract::WriteImageFiles(directory, *files).has_value());
  return authored->image;
}

Content::NativeImage LegacyIllustration(const TemporaryData& data) {
  const std::string source = "ENDING/ILLUST06.BIN";
  const auto encoded = EncodeIllustration(IllustrationTimBytes(5));
  data.WriteManifest({{source, encoded}});
  const auto converted = Extract::ConvertEndingArtFile({source, encoded});
  if (!converted) FAIL(converted.error());
  const auto& imported = converted->front();
  auto art = Content::DecodeImageFiles(imported.location.stem,
                                       Content::FileListReader(imported.files));
  if (!art) FAIL(art.error());
  art->id = "image.ending.illustration-06";
  art->image.palettes.front().front() ^= 0x8000;
  auto files = Extract::EncodeImageFiles(*art, "illustration-06");
  if (!files) FAIL(files.error());
  REQUIRE(Extract::NameImageSidecar(*files, "My giant"));
  REQUIRE(
      Extract::WriteImageFiles(data.Root() / "textures" / "ending", *files));
  auto owner = imported.output;
  owner.id = art->id;
  owner.files.clear();
  for (const auto& file : *files) {
    owner.files.push_back("textures/ending/" + file.name);
  }
  Content::ConversionManifest manifest;
  manifest.converters[owner.converter] = 1;
  manifest.outputs.push_back(std::move(owner));
  REQUIRE(Extract::WriteConversionManifest(data.Root(), manifest));
  return art->image;
}

void CheckAuthoredGiant(const fs::path& root,
                        const Content::NativeImage& authored) {
  const auto manifest = RequiredManifest(root);
  CHECK(RequiredImage(root, manifest, "image.ending.armored-giant").image ==
        authored);
  auto sidecar = Content::ParseJsonText(
      ReadBytes(root / "textures" / "ending" / "armored-giant.image.json"),
      "art");
  if (!sidecar) FAIL(sidecar.error());
  CHECK(sidecar->at("display_name") == "My giant");
  CHECK(RequiredImageConversion(root, false).unchanged == 1);
}

TEST_CASE("Artwork identity upgrades preserve authored pixels and names",
          "[ending-art][ui-image-upgrade]") {
  TemporaryData data;
  const auto authored = LegacyIllustration(data);
  const auto dir = data.Root() / "textures" / "ending";
  const auto old = dir / "illustration-06.png";
  const auto target = dir / "armored-giant.png";
  const auto bytes = ReadBytes(old);
  SECTION("a foreign semantic path blocks publication") {
    const auto manifest = ReadBytes(data.Root() / "manifest.json");
    OverwriteFile(target, {std::byte{1}});
    CHECK_FALSE(Extract::UpgradeUiImageAuthoring(data.Root()));
    CHECK(ReadBytes(data.Root() / "manifest.json") == manifest);
    CHECK(ReadBytes(old) == bytes);
    CHECK(ReadBytes(target) == Bytes{std::byte{1}});
  }
  SECTION("unforced import rebinds the files and preserves the label") {
    auto upgraded = Extract::ConvertDiscImages(data.Root(), false);
    if (!upgraded) FAIL(upgraded.error());
    CHECK_FALSE(fs::exists(old));
    CHECK(ReadBytes(target) == bytes);
    CheckAuthoredGiant(data.Root(), authored);
  }
}

TEST_CASE("An authored staff-roll illustration loads back as authored",
          "[content-images][ending-art]") {
  TemporaryData data;
  const Content::NativeImage authored = AuthorIllustration(data);
  const auto manifest = RequiredManifest(data.Root());
  CHECK(RequiredImage(data.Root(), manifest, "image.ending.armored-giant")
            .image == authored);
}

TEST_CASE("An authored staff-roll illustration reaches the staff roll's upload",
          "[content-images][ending-art]") {
  TemporaryData data;
  const Content::NativeImage authored = AuthorIllustration(data);
  const auto manifest = RequiredManifest(data.Root());
  ArtUploadHost host;
  host.images.emplace(
      "image.ending.armored-giant",
      RequiredImage(data.Root(), manifest, "image.ending.armored-giant").image);
  CHECK(VS::Ending::Credits::UploadTexture("image.ending.armored-giant", host));
  REQUIRE(host.loaded_pixels.size() == 2);
  const auto colors = Content::PaletteWords(authored);
  const auto words = Content::PackedWords(authored);
  CHECK(host.loaded_pixels[0] == Bytes(std::as_bytes(std::span(colors)).begin(),
                                       std::as_bytes(std::span(colors)).end()));
  CHECK(host.loaded_pixels[1] == Bytes(std::as_bytes(std::span(words)).begin(),
                                       std::as_bytes(std::span(words)).end()));
  const Bytes tim = IllustrationTimBytes(5);
  CHECK(host.loaded_pixels[1] !=
        Slice(tim, kTimDataOffset + 512 + 12, std::size_t{160} * 224 * 2));
}

TEST_CASE("extracted staff-roll art corpus converts to the named images",
          "[content-images][ending-art][extract]") {
  const fs::path source_root = "Native/data";
  auto entries = Content::DataStore::LoadManifest(source_root);
  if (!entries) SKIP("Extracted Native/data is unavailable");
  DataFiles input_files;
  for (const Content::DataStore::Entry& entry : *entries) {
    if (entry.form == "raw" && Content::EndingArtCount(entry.path) != 0) {
      input_files.emplace(
          entry.path, ReadBytes(source_root / "disc" / fs::path(entry.path)));
    }
  }
  REQUIRE(input_files.size() == 12);

  TemporaryData converted;
  converted.WriteManifest(input_files);
  CHECK(RequiredImageConversion(converted.Root(), false).converted ==
        Content::kEndingArtCount);
  const auto manifest = RequiredManifest(converted.Root());
  const auto source_manifest = RequiredManifest(source_root);
  for (const auto& art : Content::EndingArtImages()) {
    INFO(art.id);
    const auto document = RequiredImage(converted.Root(), manifest, art.id);
    CHECK(document.image.depth == art.depth);
    CHECK(document.provenance.tim == art.origin);
    // The extracted data root holds the same image.
    CHECK(RequiredImage(source_root, source_manifest, art.id).image ==
          document.image);
  }
}

}  // namespace
