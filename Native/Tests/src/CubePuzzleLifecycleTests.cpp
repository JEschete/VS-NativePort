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
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/StatusEffects.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/NativeImage.hpp"
#include "Content/PuzzleChallengeCatalog.hpp"
#include "Content/ResultImages.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/DisConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/PuzzleChallengeConversion.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Results/CubePuzzleLifecycle.hpp"
#include "Menu/Results/CubePuzzleLifecycleLive.hpp"
#include "Menu/Results/CubePuzzleText.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawing.hpp"
#include "Menu/Results/ResultsPalette.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/TexturePagesLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::StoreImage;

namespace {
namespace r = VS::Menu::Results;
namespace render = VS::Render;
namespace content = VS::Content;
namespace extract = VS::Extract;

using Clut = std::array<std::uint16_t, r::kResultsClutWords>;

void WriteText(const std::filesystem::path& path, std::string_view text) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary);
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void WriteBytes(const std::filesystem::path& path,
                std::span<const std::byte> bytes) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
}

struct PuzzleChallengeTables {
  std::string zones;
  std::string rooms;
};

PuzzleChallengeTables ChallengeTables() {
  const auto& zones_spec = content::ZoneTableSpec(content::ZoneTable::kZones);
  const std::array<std::vector<std::string>, 1> zone_rows{{
      {"zone.test", "4", "no", "0", "", "", "12"},
  }};
  const auto& rooms_spec = content::ZoneTableSpec(content::ZoneTable::kRooms);
  const std::array<std::vector<std::string>, 1> room_rows{{
      {"zone.test", "11", "room.test"},
  }};
  return {.zones = content::FormatTable(zones_spec, zone_rows),
          .rooms = content::FormatTable(rooms_spec, room_rows)};
}

std::string ReadTextFile(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

[[nodiscard]] std::vector<std::byte> IqAsset();
[[nodiscard]] std::vector<std::byte> EscAsset();

class PuzzleChallengeStore {
 public:
  PuzzleChallengeStore()
      : root_(
            std::filesystem::temp_directory_path() /
            std::format(
                "vs-nativeport-cube-challenge-{}",
                std::chrono::steady_clock::now().time_since_epoch().count())) {}
  // NOLINTNEXTLINE(bugprone-exception-escape): cleanup uses the error_code API.
  ~PuzzleChallengeStore() {
    override_.Restore();
    std::error_code error;
    std::filesystem::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "puzzle challenge fixture left files: %s\n",
                   error.message().c_str());
    }
  }
  PuzzleChallengeStore(const PuzzleChallengeStore&) = delete;
  PuzzleChallengeStore& operator=(const PuzzleChallengeStore&) = delete;

  [[nodiscard]] std::expected<void, std::string> Open() {
    std::vector<std::byte> iq_source = IqAsset();
    iq_source.resize(iq_source.size() + 512);
    std::vector<std::byte> escape_source = EscAsset();
    const std::string iq_hash = VS::Core::Sha256Hex(iq_source);
    WriteBytes(root_ / "disc" / "SMALL" / "IQ.DIS", iq_source);
    WriteBytes(root_ / "disc" / "SMALL" / "ESC.DIS", escape_source);

    const auto write_table =
        [&](std::string_view path, const content::TableSpec& spec,
            std::span<const std::vector<std::string>> rows) {
          WriteText(root_ / std::filesystem::path(std::string(path)),
                    content::FormatTable(spec, rows));
          auto schema_path = std::filesystem::path(std::string(path));
          schema_path.replace_extension(
              std::string(content::kTableSchemaSuffix));
          WriteText(root_ / schema_path, content::FormatTableSchema(spec));
        };

    const auto& zones_spec = content::ZoneTableSpec(content::ZoneTable::kZones);
    const std::array<std::vector<std::string>, 1> zones{{
        {"zone.test", "4", "no", "0", "", "", "12"},
    }};
    write_table(content::ZoneTablePath(content::ZoneTable::kZones), zones_spec,
                zones);
    const auto& rooms_spec = content::ZoneTableSpec(content::ZoneTable::kRooms);
    const std::array<std::vector<std::string>, 1> rooms{{
        {"zone.test", "11", "room.test"},
    }};
    write_table(content::ZoneTablePath(content::ZoneTable::kRooms), rooms_spec,
                rooms);
    const auto& challenge_spec = content::PuzzleChallengesSpec();
    const std::array<std::vector<std::string>, 1> challenges{{
        {"challenge.test.test", "zone.test", "room.test", "45", "3"},
    }};
    write_table(content::kPuzzleChallengePath, challenge_spec, challenges);
    extract::PuzzleChallengeProvenance provenance{.source_sha256 = iq_hash,
                                                  .records = {}};
    WriteText(root_ / std::filesystem::path(
                          std::string(extract::kPuzzleChallengeImportPath)),
              extract::FormatPuzzleChallengeProvenance(provenance));
    WriteText(root_ / content::DataStore::ManifestName,
              std::format("lba\tsize\tform\tpath\n"
                          "100\t{}\traw\tSMALL/IQ.DIS\n"
                          "200\t{}\traw\tSMALL/ESC.DIS\n",
                          iq_source.size(), escape_source.size()));

    content::ConversionManifest manifest;
    manifest.converters.emplace(
        std::string(content::kPuzzleChallengeConverter.name),
        content::kPuzzleChallengeConverter.version);
    manifest.converters.emplace(std::string(content::kDisImageConverterName),
                                content::kDisImageConverterVersion);
    for (auto [path, bytes] :
         {std::pair{"SMALL/IQ.DIS", std::move(iq_source)},
          std::pair{"SMALL/ESC.DIS", std::move(escape_source)}}) {
      auto converted =
          extract::ConvertDisFile({.path = path, .bytes = std::move(bytes)});
      if (!converted) return std::unexpected(converted.error());
      for (auto& image : *converted) {
        if (auto written = extract::WriteImageFiles(root_ / "textures" / "dis",
                                                    image.files);
            !written) {
          return std::unexpected(written.error());
        }
        manifest.outputs.push_back(std::move(image.output));
      }
    }
    manifest.outputs.push_back(
        {.id = std::string(content::kPuzzleChallengeOutputId),
         .source = std::string(content::kPuzzleChallengeSource),
         .source_sha256 = iq_hash,
         .converter = std::string(content::kPuzzleChallengeConverter.name),
         .files = {std::string(content::kPuzzleChallengePath),
                   "catalogs/world/puzzle-challenges.schema.json",
                   std::string(extract::kPuzzleChallengeImportPath)},
         .dependencies = {},
         .note = {},
         .alias_of = {}});
    if (auto written = extract::WriteConversionManifest(root_, manifest);
        !written) {
      return std::unexpected(written.error());
    }
    return content::DataStore::Open(root_);
  }

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }

  void WriteAuthoredChallenge(std::int16_t par_seconds,
                              std::int16_t rank_cap) const {
    WriteText(root_ / std::filesystem::path(content::kPuzzleChallengePath),
              std::format("id,zone,room,par_seconds,rank_cap\n"
                          "challenge.test.test,zone.test,room.test,{},{}\n",
                          par_seconds, rank_cap));
  }

  void WriteChallengeRows(std::string_view rows) const {
    WriteText(root_ / std::filesystem::path(content::kPuzzleChallengePath),
              std::format("id,zone,room,par_seconds,rank_cap\n{}\n", rows));
  }

  // Gives zone.test `count` rooms in slots 0 onwards, each with a challenge
  // whose par is 100 seconds plus its slot and whose rank cap is 2.
  void WriteChallengePerRoom(std::size_t count) const {
    const std::array<std::vector<std::string>, 1> zones{{
        {"zone.test", "4", "no", "0", "", "", std::to_string(count)},
    }};
    std::vector<std::vector<std::string>> rooms;
    std::vector<std::vector<std::string>> challenges;
    for (std::size_t slot = 0; slot < count; ++slot) {
      const std::string room = std::format("room.test-{:03}", slot);
      rooms.push_back({"zone.test", std::to_string(slot), room});
      challenges.push_back({content::PuzzleChallengeIdentity("zone.test", room),
                            "zone.test", room, std::to_string(100 + slot),
                            "2"});
    }
    const auto write = [this](std::string_view path,
                              const content::TableSpec& spec,
                              std::span<const std::vector<std::string>> rows) {
      WriteText(root_ / std::filesystem::path(std::string(path)),
                content::FormatTable(spec, rows));
    };
    write(content::ZoneTablePath(content::ZoneTable::kZones),
          content::ZoneTableSpec(content::ZoneTable::kZones), zones);
    write(content::ZoneTablePath(content::ZoneTable::kRooms),
          content::ZoneTableSpec(content::ZoneTable::kRooms), rooms);
    write(content::kPuzzleChallengePath, content::PuzzleChallengesSpec(),
          challenges);
  }

 private:
  content::DataStore::ScopedOverride override_;
  std::filesystem::path root_;
};

// A TIM shaped like IQ.DIS's and ESC.DIS's: mode 8, a 16 x 16 palette at
// (0, 480) and a `width` x 256 image at (0, 0). Its colors and pixels count
// up from `seed`.
constexpr std::size_t kTimRows = 256;
constexpr std::size_t kTimPaletteColors = 256;
constexpr std::size_t kTimStride =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    8 + 12 + kTimPaletteColors * 2 + 12 + kTimRows * 64 * 2;

void PutWord(std::vector<std::byte>& bytes, std::size_t offset,
             std::uint32_t value) {
  for (std::size_t i = 0; i < 4; ++i) {
    bytes.at(offset + i) = static_cast<std::byte>((value >> (8 * i)) & 0xFF);
  }
}

void PutHalf(std::vector<std::byte>& bytes, std::size_t offset,
             std::uint16_t value) {
  bytes.at(offset) = static_cast<std::byte>(value & 0xFF);
  bytes.at(offset + 1) = static_cast<std::byte>(value >> 8);
}

void PutTim(std::vector<std::byte>& bytes, std::size_t at, std::uint16_t width,
            std::uint16_t seed) {
  PutWord(bytes, at, 0x10);
  PutWord(bytes, at + 4, 8);
  const std::size_t clut = at + 8;
  PutWord(bytes, clut, static_cast<std::uint32_t>(12 + kTimPaletteColors * 2));
  PutHalf(bytes, clut + 4, 0);
  PutHalf(bytes, clut + 6, 480);
  PutHalf(bytes, clut + 8, 16);
  PutHalf(bytes, clut + 10, 16);
  for (std::size_t i = 0; i < kTimPaletteColors; ++i) {
    PutHalf(bytes, clut + 12 + (i * 2), static_cast<std::uint16_t>(seed + i));
  }
  const std::size_t image = clut + 12 + (kTimPaletteColors * 2);
  const std::size_t pixel_bytes = std::size_t{width} * 2 * kTimRows;
  PutWord(bytes, image, static_cast<std::uint32_t>(12 + pixel_bytes));
  PutHalf(bytes, image + 4, 0);
  PutHalf(bytes, image + 6, 0);
  PutHalf(bytes, image + 8, width);
  PutHalf(bytes, image + 10, kTimRows);
  for (std::size_t i = 0; i < pixel_bytes; ++i) {
    bytes.at(image + 12 + i) = static_cast<std::byte>((seed + i) & 0xFF);
  }
}

// The two 64-wide TIMs at their IQ.DIS offsets.
[[nodiscard]] std::vector<std::byte> IqAsset() {
  std::vector<std::byte> bytes(kTimStride * 2);
  PutTim(bytes, 0, 64, 0x100);
  PutTim(bytes, kTimStride, 64, 0x2000);
  return bytes;
}

[[nodiscard]] std::vector<std::byte> EscAsset() {
  std::vector<std::byte> bytes(kTimStride);
  PutTim(bytes, 0, 64, 0x300);
  return bytes;
}

class PuzzleChallengeConversionFixture {
 public:
  PuzzleChallengeConversionFixture()
      : root_(
            std::filesystem::temp_directory_path() /
            std::format(
                "vs-nativeport-puzzle-conversion-{}",
                std::chrono::steady_clock::now().time_since_epoch().count())) {}
  // NOLINTNEXTLINE(bugprone-exception-escape): cleanup uses the error_code API.
  ~PuzzleChallengeConversionFixture() {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "puzzle conversion fixture left files: %s\n",
                   error.message().c_str());
    }
  }
  PuzzleChallengeConversionFixture(const PuzzleChallengeConversionFixture&) =
      delete;
  PuzzleChallengeConversionFixture& operator=(
      const PuzzleChallengeConversionFixture&) = delete;

  [[nodiscard]] const std::filesystem::path& Root() const { return root_; }

  [[nodiscard]] std::expected<void, std::string> Create() {
    std::vector<std::byte> iq = IqAsset();
    iq.resize(extract::kPuzzleChallengeSourceOffset +
              extract::kPuzzleChallengeSourceBytes);
    PutHalf(iq, extract::kPuzzleChallengeSourceOffset, 4);
    PutHalf(iq, extract::kPuzzleChallengeSourceOffset + 2, 12);
    PutHalf(iq, extract::kPuzzleChallengeSourceOffset + 4, 45);
    PutHalf(iq, extract::kPuzzleChallengeSourceOffset + 6, 3);
    const std::vector<std::byte> zone_source{std::byte{1}, std::byte{2}};
    const std::vector<std::byte> dependency{std::byte{3}, std::byte{4}};
    WriteBytes(root_ / "disc" / "SMALL" / "IQ.DIS", iq);
    WriteBytes(root_ / "disc" / "MAP" / "ZONE004.ZND", zone_source);
    WriteBytes(root_ / "disc" / "MAP" / "ZONES.BIN", dependency);

    const auto& zones_spec = content::ZoneTableSpec(content::ZoneTable::kZones);
    const std::array<std::vector<std::string>, 1> zones{{
        {"zone.test", "4", "no", "0", "", "", "12"},
    }};
    const std::string zones_text = content::FormatTable(zones_spec, zones);
    WriteText(root_ / content::ZoneTablePath(content::ZoneTable::kZones),
              zones_text);
    const auto& rooms_spec = content::ZoneTableSpec(content::ZoneTable::kRooms);
    const std::array<std::vector<std::string>, 1> rooms{{
        {"zone.test", "11", "room.test"},
    }};
    WriteText(root_ / content::ZoneTablePath(content::ZoneTable::kRooms),
              content::FormatTable(rooms_spec, rooms));

    WriteText(root_ / "files.tsv",
              "lba\tsize\tform\tpath\n"
              "100\t67136\traw\tSMALL/IQ.DIS\n"
              "200\t2\traw\tMAP/ZONE004.ZND\n"
              "300\t2\traw\tMAP/ZONES.BIN\n");
    content::ConversionManifest manifest;
    const auto znd_converter = std::ranges::find(
        content::kRequiredConverters, content::kZndTableConverterName,
        &content::ConverterVersion::name);
    if (znd_converter == content::kRequiredConverters.end()) {
      return std::unexpected("znd-tables is not a required converter");
    }
    manifest.converters.emplace(std::string(znd_converter->name),
                                znd_converter->version);
    manifest.outputs.push_back(
        {.id = "zone.map.zone004",
         .source = "MAP/ZONE004.ZND",
         .source_sha256 = VS::Core::Sha256Hex(zone_source),
         .converter = std::string(content::kZndTableConverterName),
         .files = {content::ZoneTablePath(content::ZoneTable::kZones)},
         .dependencies = {{.source = "MAP/ZONES.BIN",
                           .source_sha256 = VS::Core::Sha256Hex(dependency)}},
         .note = {},
         .alias_of = {}});
    return extract::WriteConversionManifest(root_, manifest);
  }

 private:
  std::filesystem::path root_;
};

std::expected<extract::TableConversionReport, std::string>
CreateAndConvertPuzzleFixture(PuzzleChallengeConversionFixture& fixture) {
  const auto created = fixture.Create();
  if (!created) return std::unexpected(created.error());
  return extract::ConvertDiscPuzzleChallenges(fixture.Root(), false);
}

std::expected<content::ConversionManifest, std::string> LoadFixtureManifest(
    const std::filesystem::path& root) {
  auto loaded = content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  if (!loaded.value()) {
    return std::unexpected("conversion manifest was not published");
  }
  return std::move(loaded.value().value());
}

using PuzzleChallengeOutputText = std::array<std::string, 3>;

PuzzleChallengeOutputText ReadPuzzleChallengeOutputs(
    const std::filesystem::path& root) {
  return {
      ReadTextFile(root / std::filesystem::path(content::kPuzzleChallengePath)),
      ReadTextFile(root /
                   std::filesystem::path(extract::kPuzzleChallengeSchemaPath)),
      ReadTextFile(root /
                   std::filesystem::path(extract::kPuzzleChallengeImportPath))};
}

void CheckPuzzleChallengeConverterRegistered(
    const std::filesystem::path& root) {
  auto manifest = LoadFixtureManifest(root);
  REQUIRE(manifest.has_value());
  CHECK(manifest->converters.contains(content::kPuzzleChallengeConverter.name));
  CHECK(manifest->converters.at(
            std::string(content::kPuzzleChallengeConverter.name)) ==
        content::kPuzzleChallengeConverter.version);
  REQUIRE(manifest->Find(content::kPuzzleChallengeOutputId) != nullptr);
}

std::expected<void, std::string> ChangePuzzleZoneDependency(
    const std::filesystem::path& root) {
  auto loaded = LoadFixtureManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  auto& manifest = loaded.value();
  auto zone_output =
      std::ranges::find(manifest.outputs, content::kZndTableConverterName,
                        &content::ConversionOutput::converter);
  if (zone_output == manifest.outputs.end()) {
    return std::unexpected("zone table converter output is missing");
  }
  if (zone_output->dependencies.size() != 1) {
    return std::unexpected("zone table output must have one dependency");
  }
  const std::vector<std::byte> changed{std::byte{5}, std::byte{6}};
  WriteBytes(root / "disc" / "MAP" / "ZONES.BIN", changed);
  zone_output->dependencies.front().source_sha256 =
      VS::Core::Sha256Hex(changed);
  return extract::WriteConversionManifest(root, manifest);
}

[[nodiscard]] content::NativeImage PuzzleImage(std::uint16_t seed) {
  content::NativeImage image;
  image.depth = content::ImageDepth::kIndexed4;
  image.width = 256;
  image.height = 256;
  image.indices.resize(static_cast<std::size_t>(image.width) * image.height);
  for (std::size_t i = 0; i < image.indices.size(); ++i) {
    const unsigned shift = static_cast<unsigned>((i % 2) * 4);
    image.indices[i] =
        static_cast<std::uint8_t>(((seed + (i / 2)) >> shift) & 0x0F);
  }
  image.palettes.resize(16, std::vector<std::uint16_t>(16));
  for (std::size_t i = 0; i < kTimPaletteColors; ++i) {
    image.palettes[i / 16][i % 16] = static_cast<std::uint16_t>(seed + i);
  }
  return image;
}

struct Upload {
  render::ScreenRect area;
  std::vector<std::uint16_t> pixels;
};

class FakeLoad final : public r::CubePuzzleLoadHost {
 public:
  std::vector<std::string> calls;
  std::vector<Upload> uploads;
  std::vector<r::CubePuzzleRefusal> refusals;
  std::vector<content::NativeImage> images;
  bool ready = false;
  std::optional<r::CubePuzzleRoom> room;
  std::optional<r::CubePuzzleRating> room_rating;

  void ReserveTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                           std::int32_t owner) override {
    calls.push_back(
        std::format("reserve {} {} {}", first_page, page_count, owner));
  }
  void BeginAssetLoad(r::CubePuzzleAsset read) override {
    calls.push_back(read == r::CubePuzzleAsset::kIq ? "load iq" : "load esc");
  }
  bool AssetLoadReady() override {
    calls.emplace_back("poll");
    return ready;
  }
  std::span<const content::NativeImage> LoadedImages() override {
    return images;
  }
  void UploadImage(const render::ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    calls.push_back(std::format("upload {} {} {} {}", area.x, area.y,
                                area.width, area.height));
    uploads.push_back({.area = area, .pixels = {pixels.begin(), pixels.end()}});
  }
  std::optional<r::CubePuzzleRoom> CurrentRoom() override {
    calls.emplace_back("room");
    return room;
  }
  std::optional<r::CubePuzzleRating> RatingForRoom(r::CubePuzzleRoom) override {
    calls.emplace_back("rating");
    return room_rating;
  }
  void ReleaseAssetLoad() override { calls.emplace_back("release"); }
  void Refuse(r::CubePuzzleRefusal refusal) override {
    refusals.push_back(refusal);
  }
};

class FakeScreen final : public r::CubePuzzleScreenHost {
 public:
  std::vector<std::string> calls;

  void PlaySfx(std::int32_t group, std::int32_t effect) override {
    calls.push_back(std::format("play {:x} {:x}", group, effect));
  }
  void StopSfx(std::int32_t group, std::int32_t effect) override {
    calls.push_back(std::format("stop {:x} {:x}", group, effect));
  }
  void RetireTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                          std::int32_t owner) override {
    calls.push_back(
        std::format("retire {} {} {}", first_page, page_count, owner));
  }
  void PulsePalette(std::int32_t blend_weight) override {
    calls.push_back(std::format("pulse {}", blend_weight));
  }
  void DrawMessage(r::CubePuzzleMessage message, r::ResultsPoint origin,
                   std::int32_t timer) override {
    calls.push_back(std::format("message {} {} {} {}",
                                static_cast<int>(message), origin.x, origin.y,
                                timer));
  }
  void DrawRank(r::ResultsPoint origin, std::int32_t timer,
                std::int32_t rank) override {
    calls.push_back(
        std::format("rank {} {} {} {}", origin.x, origin.y, timer, rank));
  }
  void DrawPrompt(r::ResultsPoint origin, std::int32_t slide_timer,
                  std::int32_t bounce_timer) override {
    calls.push_back(std::format("prompt {} {} {} {}", origin.x, origin.y,
                                slide_timer, bounce_timer));
  }
  [[nodiscard]] bool Has(const std::string& call) const {
    return std::ranges::find(calls, call) != calls.end();
  }
  [[nodiscard]] std::size_t Count(std::string_view prefix) const {
    return static_cast<std::size_t>(
        std::ranges::count_if(calls, [prefix](const std::string& call) {
          return call.starts_with(prefix);
        }));
  }
};

class RecordClut final : public r::ResultsClutTarget {
 public:
  std::vector<render::ScreenRect> areas;
  std::vector<std::uint16_t> colors;
  void Upload(const render::ScreenRect& area,
              std::span<const std::uint16_t> uploaded) override {
    areas.push_back(area);
    colors.assign(uploaded.begin(), uploaded.end());
  }
};

[[nodiscard]] Clut PulseClut() {
  Clut clut{};
  for (std::size_t i = 0; i < clut.size(); ++i) {
    clut.at(i) = static_cast<std::uint16_t>((0x1357 * (i % 11)) + (i * 3));
  }
  return clut;
}

[[nodiscard]] std::int32_t Mix(std::uint16_t weighted, std::uint16_t other,
                               std::int32_t weight, std::int32_t mask) {
  const std::int32_t a = weighted & mask;
  const std::int32_t b = other & mask;
  return (((a * weight) + (b * (16 - weight))) / 16) & mask;
}

[[nodiscard]] bool SameArea(const render::ScreenRect& area, std::int16_t x,
                            std::int16_t y, std::int16_t width,
                            std::int16_t height) {
  return area.x == x && area.y == y && area.width == width &&
         area.height == height;
}

// Both converted IQ images upload 255 rows; the first palette is copied to
// the CLUT with its first two entries cleared.
void CheckIqUploads(const FakeLoad& host,
                    std::span<const content::NativeImage> images,
                    const Clut& clut) {
  REQUIRE(host.uploads.size() == 3);
  const std::size_t image_words = std::size_t{64} * r::kCubePuzzleImageRows;
  const auto first = content::PackedWords(images[0]);
  const auto second = content::PackedWords(images[1]);
  CHECK(std::ranges::equal(host.uploads[0].pixels,
                           std::span(first).first(image_words)));
  CHECK(std::ranges::equal(host.uploads[2].pixels,
                           std::span(second).first(image_words)));
  std::vector<std::uint16_t> palette = content::PaletteWords(images[0]);
  std::ranges::fill_n(palette.begin(), r::kCubePuzzleClearedColors, 0);
  CHECK(std::ranges::equal(host.uploads[1].pixels,
                           std::span(palette).first(r::kResultsClutWords)));
  CHECK(
      std::ranges::equal(clut, std::span(palette).first(r::kResultsClutWords)));
  CHECK(clut[2] == 0x102);
  CHECK(clut[159] == 0x100 + 159);
}

// Every screen field the last initializer step clears.
void CheckScreenCleared(const r::CubePuzzleScreen& screen) {
  CHECK(screen.load_step == 0);
  CHECK(screen.timer == 0);
  CHECK(screen.screen_state == 0);
  CHECK(screen.animation == 0);
  CHECK(screen.on_screen_map_completion == 0);
  CHECK(screen.on_screen_score == 0);
  CHECK(screen.buff_reel_selection == 0);
}

TEST_CASE("puzzle challenge records preserve signed values",
          "[puzzle-challenges]") {
  const PuzzleChallengeTables tables = ChallengeTables();
  std::vector<std::byte> bytes(extract::kPuzzleChallengeSourceBytes);
  constexpr std::size_t kRecord = 7;
  const std::size_t offset = kRecord * extract::kPuzzleChallengeRecordBytes;
  PutHalf(bytes, offset, 4);
  PutHalf(bytes, offset + 2, 12);
  PutHalf(bytes, offset + 4, static_cast<std::uint16_t>(-45));
  PutHalf(bytes, offset + 6, static_cast<std::uint16_t>(-3));

  auto decoded =
      extract::DecodePuzzleChallengeRecords(bytes, tables.zones, tables.rooms);
  REQUIRE(decoded.has_value());
  REQUIRE(decoded->catalog.challenges.size() == 1);
  const auto& challenge = decoded->catalog.challenges.front();
  CHECK(challenge.id == "challenge.test.test");
  CHECK(challenge.legacy_zone == 4);
  CHECK(challenge.legacy_map_id == 12);
  CHECK(challenge.par_seconds == -45);
  CHECK(challenge.rank_cap == -3);
  CHECK(extract::ReconstructPuzzleChallengeRecords(decoded->provenance) ==
        bytes);
}

TEST_CASE("puzzle challenge provenance round-trips record identity",
          "[puzzle-challenges]") {
  constexpr std::size_t kRecord = 7;
  extract::PuzzleChallengeProvenance provenance{
      .source_sha256 = std::string(64, 'a'), .records = {}};
  auto& record = provenance.records[kRecord];
  record.legacy_zone = 4;
  record.legacy_map_id = 12;
  record.par_seconds = -45;
  record.rank_cap = -3;
  record.placeholder = false;
  record.zone = "zone.test";
  record.room = "room.test";
  record.challenge = "challenge.test.test";

  const std::string text = extract::FormatPuzzleChallengeProvenance(provenance);
  const auto parsed =
      extract::ParsePuzzleChallengeProvenance(std::as_bytes(std::span(text)));
  REQUIRE(parsed.has_value());
  CHECK(*parsed == provenance);
  CHECK(parsed->records[0].placeholder);
  CHECK(parsed->records[kRecord].challenge == "challenge.test.test");
}

TEST_CASE("puzzle challenge importer refuses incomplete and unknown records",
          "[puzzle-challenges]") {
  const PuzzleChallengeTables tables = ChallengeTables();
  SECTION("short record block") {
    const std::vector<std::byte> bytes(extract::kPuzzleChallengeSourceBytes -
                                       1);
    auto refused = extract::DecodePuzzleChallengeRecords(bytes, tables.zones,
                                                         tables.rooms);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().find("expected 512 bytes") != std::string::npos);
  }
  SECTION("unknown zone") {
    std::vector<std::byte> bytes(extract::kPuzzleChallengeSourceBytes);
    PutHalf(bytes, 0, 9);
    PutHalf(bytes, 2, 12);
    auto refused = extract::DecodePuzzleChallengeRecords(bytes, tables.zones,
                                                         tables.rooms);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().find("names unknown zone 9") != std::string::npos);
  }
  SECTION("unknown room") {
    std::vector<std::byte> bytes(extract::kPuzzleChallengeSourceBytes);
    PutHalf(bytes, 0, 4);
    PutHalf(bytes, 2, 1);
    auto refused = extract::DecodePuzzleChallengeRecords(bytes, tables.zones,
                                                         tables.rooms);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().find("names no room at zone 4 map 1") !=
          std::string::npos);
  }
}

TEST_CASE("puzzle challenge conversion is stable", "[puzzle-challenges]") {
  PuzzleChallengeConversionFixture fixture;
  auto first = CreateAndConvertPuzzleFixture(fixture);
  REQUIRE(first.has_value());
  CHECK(first->converted == 1);
  CHECK(first->unchanged == 0);

  CheckPuzzleChallengeConverterRegistered(fixture.Root());
  const PuzzleChallengeOutputText before =
      ReadPuzzleChallengeOutputs(fixture.Root());
  for (const std::string& output : before) REQUIRE_FALSE(output.empty());
  auto repeated = extract::ConvertDiscPuzzleChallenges(fixture.Root(), false);
  REQUIRE(repeated.has_value());
  CHECK(repeated->converted == 0);
  CHECK(repeated->unchanged == 1);
  CHECK(ReadPuzzleChallengeOutputs(fixture.Root()) == before);
}

TEST_CASE("puzzle challenge conversion preserves authored data",
          "[puzzle-challenges]") {
  PuzzleChallengeConversionFixture fixture;
  auto first = CreateAndConvertPuzzleFixture(fixture);
  REQUIRE(first.has_value());
  CHECK(first->converted == 1);

  const std::string authored =
      "id,zone,room,par_seconds,rank_cap\n"
      "challenge.test.test,zone.test,room.test,77,5\n";
  WriteText(
      fixture.Root() / std::filesystem::path(content::kPuzzleChallengePath),
      authored);
  auto preserved = extract::ConvertDiscPuzzleChallenges(fixture.Root(), false);
  REQUIRE(preserved.has_value());
  CHECK(preserved->unchanged == 1);
  CHECK(ReadTextFile(fixture.Root() /
                     std::filesystem::path(content::kPuzzleChallengePath)) ==
        authored);
}

TEST_CASE("puzzle challenge conversion rejects stale dependencies",
          "[puzzle-challenges]") {
  PuzzleChallengeConversionFixture fixture;
  auto first = CreateAndConvertPuzzleFixture(fixture);
  REQUIRE(first.has_value());
  CHECK(first->converted == 1);
  const std::string original_csv = ReadTextFile(
      fixture.Root() / std::filesystem::path(content::kPuzzleChallengePath));

  const auto manifest_written = ChangePuzzleZoneDependency(fixture.Root());
  if (!manifest_written) FAIL(manifest_written.error());
  REQUIRE(manifest_written.has_value());
  const std::string changed_manifest = ReadTextFile(
      fixture.Root() / std::filesystem::path(content::kConversionManifestName));

  auto stale = extract::ConvertDiscPuzzleChallenges(fixture.Root(), false);
  REQUIRE_FALSE(stale.has_value());
  CHECK(stale.error().find("source or dependencies changed") !=
        std::string::npos);
  CHECK(ReadTextFile(fixture.Root() /
                     std::filesystem::path(content::kPuzzleChallengePath)) ==
        original_csv);
  CHECK(ReadTextFile(fixture.Root() /
                     std::filesystem::path(content::kConversionManifestName)) ==
        changed_manifest);
}

// The conversion removed the challenge outputs and kept its converter entry.
void CheckPuzzleOutputsRetired(const std::filesystem::path& root) {
  const auto manifest = LoadFixtureManifest(root);
  REQUIRE(manifest.has_value());
  CHECK(manifest->converters.contains(
      std::string(content::kPuzzleChallengeConverter.name)));
  CHECK(manifest->Find(content::kPuzzleChallengeOutputId) == nullptr);
  CHECK_FALSE(std::filesystem::exists(root / content::kPuzzleChallengePath));
  CHECK_FALSE(std::filesystem::exists(
      root / "catalogs/world/puzzle-challenges.schema.json"));
  CHECK_FALSE(
      std::filesystem::exists(root / extract::kPuzzleChallengeImportPath));
}

TEST_CASE("puzzle challenge conversion retires output when source is absent",
          "[puzzle-challenges]") {
  PuzzleChallengeConversionFixture fixture;
  auto first = CreateAndConvertPuzzleFixture(fixture);
  REQUIRE(first.has_value());
  CHECK(first->converted == 1);

  REQUIRE(
      std::filesystem::remove(fixture.Root() / "disc" / "SMALL" / "IQ.DIS"));
  WriteText(fixture.Root() / content::DataStore::ManifestName,
            "lba\tsize\tform\tpath\n"
            "200\t2\traw\tMAP/ZONE004.ZND\n"
            "300\t2\traw\tMAP/ZONES.BIN\n");
  auto retired = extract::ConvertDiscPuzzleChallenges(fixture.Root(), false);
  REQUIRE(retired.has_value());
  CHECK(retired->converted == 0);
  CHECK(retired->removed == 3);
  CheckPuzzleOutputsRetired(fixture.Root());
}

// The converted provenance of the store's IQ.DIS records rebuilds their
// source bytes.
std::optional<extract::PuzzleChallengeProvenance> SourceProvenance(
    const content::DataStore& store) {
  const auto* const source_entry = store.Find(content::kPuzzleChallengeSource);
  REQUIRE(source_entry != nullptr);
  const auto source = store.ReadAll(*source_entry);
  REQUIRE(source.has_value());
  const auto source_bytes = std::as_bytes(std::span(*source));
  REQUIRE(source_bytes.size() >= extract::kPuzzleChallengeSourceOffset +
                                     extract::kPuzzleChallengeSourceBytes);
  const auto source_records =
      source_bytes.subspan(extract::kPuzzleChallengeSourceOffset,
                           extract::kPuzzleChallengeSourceBytes);

  const std::string provenance_text =
      ReadTextFile(store.Root() /
                   std::filesystem::path(extract::kPuzzleChallengeImportPath));
  auto provenance = extract::ParsePuzzleChallengeProvenance(
      std::as_bytes(std::span(provenance_text)));
  REQUIRE(provenance.has_value());
  if (!provenance) return std::nullopt;
  const content::ConversionManifest* const manifest = store.Conversions();
  REQUIRE(manifest != nullptr);
  const auto* const output = manifest->Find(content::kPuzzleChallengeOutputId);
  REQUIRE(output != nullptr);
  CHECK(provenance->source_sha256 == output->source_sha256);
  CHECK(std::ranges::equal(
      extract::ReconstructPuzzleChallengeRecords(*provenance), source_records));
  return std::move(*provenance);
}

r::CubePuzzleClock ClockAt(std::int32_t hundredths) {
  return r::CubePuzzleClock{
      .minutes = static_cast<std::uint8_t>(hundredths / 6000),
      .seconds = static_cast<std::uint8_t>((hundredths % 6000) / 100),
      .hundredths = static_cast<std::uint8_t>(hundredths % 100)};
}

// The challenge keeps its source record's mapping and ranks one hundredth
// below, at and above its par time as the original comparison does.
void CheckChallengeMatchesSource(
    const content::PuzzleChallenge& challenge,
    const extract::PuzzleChallengeSourceRecord& source_record) {
  CHECK(challenge.id == source_record.challenge);
  CHECK(challenge.zone == source_record.zone);
  CHECK(challenge.room == source_record.room);
  CHECK(challenge.par_seconds == source_record.par_seconds);
  CHECK(challenge.rank_cap == source_record.rank_cap);

  const std::int32_t par_hundredths =
      static_cast<std::int32_t>(challenge.par_seconds) * 100;
  REQUIRE(par_hundredths > 0);
  const r::CubePuzzleRating rating{.par_seconds = challenge.par_seconds,
                                   .rank_cap = challenge.rank_cap};
  const std::int32_t at_par_rank = 15 - challenge.rank_cap;
  CHECK(r::CubePuzzleRank(ClockAt(par_hundredths - 1), rating) == at_par_rank);
  CHECK(r::CubePuzzleRank(ClockAt(par_hundredths), rating) == at_par_rank);
  CHECK(r::CubePuzzleRank(ClockAt(par_hundredths + 1), rating) ==
        std::clamp(at_par_rank - 1, 0, 15));
}

TEST_CASE("configured IQ challenges preserve mappings and rank boundaries",
          "[puzzle-challenges][extract]") {
  const auto opened = content::DataStore::OpenShared("Native\\data");
  if (!opened) SKIP("Extracted Native/data is unavailable");
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const content::PuzzleChallengeCatalog* const catalog =
      store->PuzzleChallenges();
  REQUIRE(catalog != nullptr);
  REQUIRE(store->RequireConversion(content::kPuzzleChallengeOutputId,
                                   content::kPuzzleChallengeConverter));
  const auto provenance = SourceProvenance(*store);
  REQUIRE(provenance.has_value());
  if (!provenance) return;

  std::size_t active_records = 0;
  for (const auto& source_record : provenance->records) {
    if (source_record.placeholder) continue;
    ++active_records;
    const content::PuzzleChallenge* const challenge =
        catalog->Find(source_record.legacy_zone, source_record.legacy_map_id);
    REQUIRE(challenge != nullptr);
    if (challenge == nullptr) continue;
    CheckChallengeMatchesSource(*challenge, source_record);
  }
  CHECK(active_records == catalog->challenges.size());
}

// ----- F03024 -----

TEST_CASE("F03024 pulse mixes the fourth row over the third into the fifth",
          "[cube-lifecycle]") {
  Clut clut = PulseClut();
  const Clut before = clut;
  RecordClut target;
  r::PulseCubePuzzleClut(clut, 5, target);
  for (std::size_t i = 0; i < 32; ++i) {
    const std::uint16_t weighted = before.at(96 + i);
    const std::uint16_t other = before.at(64 + i);
    const std::int32_t expected =
        Mix(weighted, other, 5, 0x1F) | Mix(weighted, other, 5, 0x3E0) |
        Mix(weighted, other, 5, 0x7C00) | (weighted & 0x8000);
    CHECK(clut.at(128 + i) == expected);
  }
  CHECK(std::ranges::equal(std::span(clut).first(128),
                           std::span(before).first(128)));
  REQUIRE(target.areas.size() == 1);
  CHECK(SameArea(target.areas[0], 768, 511, 160, 1));
  CHECK(std::ranges::equal(target.colors, clut));
}

TEST_CASE("F03024 pulse at full and zero weight keeps the fourth row's mask",
          "[cube-lifecycle]") {
  Clut clut = PulseClut();
  const Clut before = clut;
  RecordClut target;
  r::PulseCubePuzzleClut(clut, 16, target);
  for (std::size_t i = 0; i < 32; ++i) {
    CHECK(clut.at(128 + i) == before.at(96 + i));
  }
  r::PulseCubePuzzleClut(clut, 0, target);
  for (std::size_t i = 0; i < 32; ++i) {
    CHECK(clut.at(128 + i) ==
          ((before.at(64 + i) & 0x7FFF) | (before.at(96 + i) & 0x8000)));
  }
  CHECK(target.areas.size() == 2);
}

TEST_CASE("F03024 shared pulse refuses rows outside the palette",
          "[cube-lifecycle]") {
  Clut clut = PulseClut();
  const Clut before = clut;
  RecordClut target;
  CHECK_FALSE(r::PulseResultsClut(
      clut, {.weighted = 96, .complement = 64, .target = 129}, 8, target));
  CHECK_FALSE(r::PulseResultsClut(
      clut, {.weighted = 200, .complement = 64, .target = 128}, 8, target));
  CHECK(clut == before);
  CHECK(target.areas.empty());
}

// Restores the results palette row in VRAM.
struct LiveClutFixture {
  Clut saved_vram{};
  RECT area{768, 511, 160, 1};
  LiveClutFixture() {
    StoreImage(&area, reinterpret_cast<std::uint32_t*>(saved_vram.data()));
  }
  ~LiveClutFixture() {
    LoadImage(&area, reinterpret_cast<std::uint32_t*>(saved_vram.data()));
  }
  LiveClutFixture(const LiveClutFixture&) = delete;
  LiveClutFixture& operator=(const LiveClutFixture&) = delete;
  LiveClutFixture(LiveClutFixture&&) = delete;
  LiveClutFixture& operator=(LiveClutFixture&&) = delete;
  [[nodiscard]] Clut Vram() {
    Clut vram{};
    StoreImage(&area, reinterpret_cast<std::uint32_t*>(vram.data()));
    return vram;
  }
};

// ----- F03046 -----

TEST_CASE("F03046 first step reserves two pages and starts loading IQ images",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 9};
  r::CubePuzzleRating rating{.par_seconds = 3, .rank_cap = 4};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"reserve 29 2 5", "load iq"});
  CHECK(screen.load_step == 1);
  CHECK(screen.timer == 9);
  // Still loading: nothing more happens.
  host.calls.clear();
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"poll"});
  CHECK(screen.load_step == 1);
  CHECK(rating.par_seconds == 3);
}

TEST_CASE("F03046 loaded native IQ images use the typed room rating",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 1};
  r::CubePuzzleRating rating{};
  Clut clut{};
  FakeLoad host;
  host.images = {PuzzleImage(0x100), PuzzleImage(0x2000)};
  host.ready = true;
  host.room = r::CubePuzzleRoom{.zone_id = 4, .map_id = 12};
  host.room_rating = r::CubePuzzleRating{.par_seconds = 45, .rank_cap = -3};
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"poll", "upload 832 256 64 255",
                                               "upload 768 511 160 1",
                                               "upload 896 256 64 255", "room",
                                               "rating", "release"});
  CHECK(host.refusals.empty());
  CheckIqUploads(host, host.images, clut);
  CHECK(rating.par_seconds == 45);
  CHECK(rating.rank_cap == -3);
  CHECK(screen.load_step == 2);
}

TEST_CASE("F03046 keeps the default rating without a record for the room",
          "[cube-lifecycle]") {
  Clut clut{};
  r::CubePuzzleScreen screen{.load_step = 1};
  r::CubePuzzleRating rating{.par_seconds = 5, .rank_cap = 9};
  FakeLoad host;
  host.images = {PuzzleImage(0x100), PuzzleImage(0x2000)};
  host.ready = true;
  host.room = r::CubePuzzleRoom{.zone_id = 1, .map_id = 1};
  (void)r::InitializeCubePuzzleStart(screen, rating, clut, host);
  CHECK(rating.par_seconds == 600);
  CHECK(rating.rank_cap == 1);
  CHECK(host.refusals.empty());
}

TEST_CASE("F03046 refuses the record lookup without a room",
          "[cube-lifecycle]") {
  Clut clut{};
  r::CubePuzzleScreen screen{.load_step = 1};
  r::CubePuzzleRating rating{.par_seconds = 5, .rank_cap = 9};
  FakeLoad host;
  host.images = {PuzzleImage(0x100), PuzzleImage(0x2000)};
  host.ready = true;
  (void)r::InitializeCubePuzzleStart(screen, rating, clut, host);
  CHECK(rating.par_seconds == 600);
  CHECK(host.refusals ==
        std::vector<r::CubePuzzleRefusal>{r::CubePuzzleRefusal::kRoom});
}

TEST_CASE("F03046 refuses the second image when the converted group is short",
          "[cube-lifecycle]") {
  Clut clut{};
  r::CubePuzzleScreen screen{.load_step = 1};
  r::CubePuzzleRating rating{.par_seconds = 5, .rank_cap = 9};
  FakeLoad host;
  host.images = {PuzzleImage(0x100)};
  host.ready = true;
  host.room = r::CubePuzzleRoom{};
  (void)r::InitializeCubePuzzleStart(screen, rating, clut, host);
  CHECK(host.uploads.size() == 2);
  CHECK(host.refusals ==
        std::vector<r::CubePuzzleRefusal>{r::CubePuzzleRefusal::kImage});
  CHECK(rating.par_seconds == 600);
  CHECK(rating.rank_cap == 1);
  CHECK(host.calls.back() == "release");
  CHECK(screen.load_step == 2);
}

TEST_CASE("F03046 last step releases native images, clears and restarts",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 2,
                             .timer = 5,
                             .screen_state = 3,
                             .animation = 77,
                             .on_screen_map_completion = 8,
                             .on_screen_score = 9,
                             .buff_reel_selection = 10};
  r::CubePuzzleRating rating{.par_seconds = 45, .rank_cap = 2};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kFinished);
  CHECK(host.calls == std::vector<std::string>{"release"});
  CheckScreenCleared(screen);
  CHECK(rating.par_seconds == 45);
  // Entering again starts a new load.
  host.calls.clear();
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"reserve 29 2 5", "load iq"});
  // Any step past the first two releases, as the original's else branch did.
  screen.load_step = -4;
  host.calls.clear();
  CHECK(r::InitializeCubePuzzleStart(screen, rating, clut, host) ==
        r::CubePuzzleLoad::kFinished);
  CHECK(host.calls == std::vector<std::string>{"release"});
}

// Owns the results screen the Live initializers and updates run on and
// restores the globals they use.
struct LiveScreenFixture {
  int saved_step = VS::Battle::submenuState;
  VS::State::StateFlags saved_flags = VS::State::stateFlags;
  std::uint32_t saved_misc = VS::State::scoreData.misc_score;
  LiveClutFixture clut;
  r::ResultsScreen owned{};

  LiveScreenFixture() = default;
  ~LiveScreenFixture() {
    VS::Battle::submenuState = saved_step;
    VS::State::stateFlags = saved_flags;
    VS::State::scoreData.misc_score = saved_misc;
  }
  LiveScreenFixture(const LiveScreenFixture&) = delete;
  LiveScreenFixture& operator=(const LiveScreenFixture&) = delete;
  LiveScreenFixture(LiveScreenFixture&&) = delete;
  LiveScreenFixture& operator=(LiveScreenFixture&&) = delete;
};

TEST_CASE(
    "F03046 live poll without a read keeps the default rating and finishes",
    "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  VS::Battle::submenuState = 1;
  fixture.owned.record.par_seconds = 12;
  fixture.owned.record.rank_cap = 13;
  fixture.owned.record.screen.timer = 44;
  CHECK(r::LiveInitializeCubePuzzleStartFor(fixture.owned) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CHECK(fixture.owned.record.par_seconds == 600);
  CHECK(fixture.owned.record.rank_cap == 1);
  CHECK(r::LiveInitializeCubePuzzleStartFor(fixture.owned) == 1);
  CHECK(VS::Battle::submenuState == 0);
  CHECK(fixture.owned.record.screen.timer == 0);
}

constexpr std::int16_t kImageAreaWidth = 128;
constexpr std::size_t kImageAreaColumns{kImageAreaWidth};
constexpr std::size_t kImageRows{r::kCubePuzzleImageRows};
constexpr std::size_t kImageAreaPixels = kImageAreaColumns * kImageRows;

// Swaps in fresh texture pages and a room whose minimap names only itself;
// restores them and the image VRAM.
struct LiveReadFixture {
  render::TexturePageTable saved_pages = render::LiveTexturePages();
  RECT images{r::kCubePuzzleImageX, r::kCubePuzzleImageY, kImageAreaWidth,
              r::kCubePuzzleImageRows};
  std::vector<std::uint16_t> saved_vram =
      std::vector<std::uint16_t>(kImageAreaPixels);
  std::optional<VS::test_support::ScopedRoomInstance> room;

  LiveReadFixture() {
    render::InitializeLiveTexturePages();
    StoreImage(&images, reinterpret_cast<std::uint32_t*>(saved_vram.data()));
  }
  ~LiveReadFixture() {
    LoadImage(&images, reinterpret_cast<std::uint32_t*>(saved_vram.data()));
    render::LiveTexturePages() = saved_pages;
  }
  LiveReadFixture(const LiveReadFixture&) = delete;
  LiveReadFixture& operator=(const LiveReadFixture&) = delete;
  LiveReadFixture(LiveReadFixture&&) = delete;
  LiveReadFixture& operator=(LiveReadFixture&&) = delete;

  VS::test_support::ScopedRoomInstance& UseRoom(std::uint32_t zone_id,
                                                std::int32_t map_id) {
    return room.emplace(VS::test_support::MinimapRoomAt(zone_id, map_id - 1));
  }
  [[nodiscard]] std::vector<std::uint16_t> ImageRow(std::int16_t x) const {
    RECT row{x, r::kCubePuzzleImageY, 64, 1};
    std::vector<std::uint16_t> pixels(64);
    StoreImage(&row, reinterpret_cast<std::uint32_t*>(pixels.data()));
    return pixels;
  }
};

// The record and image VRAM hold the converted palette and both native images.
void CheckLiveIqUploads(LiveScreenFixture& screen,
                        const LiveReadFixture& read) {
  const Clut& clut = screen.owned.record.clut;
  CHECK(clut[0] == 0);
  CHECK(clut[1] == 0);
  CHECK(clut[2] == 0x102);
  CHECK(clut[159] == 0x100 + 159);
  CHECK(screen.clut.Vram() == clut);
  const auto& art = screen.owned.resources.iq.art;
  REQUIRE(art.sheets.size() == 2);
  for (const auto& sheet : art.sheets) {
    CHECK(std::ranges::equal(content::PaletteWords(sheet->Image()), clut));
  }
  const std::vector<std::uint16_t> first =
      content::PackedWords(PuzzleImage(0x100));
  const std::vector<std::uint16_t> second =
      content::PackedWords(PuzzleImage(0x2000));
  CHECK(read.ImageRow(r::kCubePuzzleImageX) ==
        std::vector<std::uint16_t>(first.begin(), first.begin() + 64));
  CHECK(read.ImageRow(r::kCubePuzzleImageX + r::kCubePuzzleImageStep) ==
        std::vector<std::uint16_t>(second.begin(), second.begin() + 64));
}

void StartLiveCubePuzzle(LiveScreenFixture& screen, LiveReadFixture& read,
                         std::int32_t map_id = 12) {
  read.UseRoom(4, map_id);
  VS::Battle::submenuState = 0;
  screen.owned.record.screen.timer = 7;
  REQUIRE(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  REQUIRE(VS::Battle::submenuState == 1);
  REQUIRE(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  REQUIRE(VS::Battle::submenuState == 2);
}

TEST_CASE("F03046 live start uploads native images and uses the room rating",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  LiveScreenFixture screen;
  LiveReadFixture read;
  StartLiveCubePuzzle(screen, read);
  CHECK(screen.owned.record.par_seconds == 45);
  CHECK(screen.owned.record.rank_cap == 3);
  CheckLiveIqUploads(screen, read);
  CHECK(screen.owned.record.screen.timer == 7);
}

// The rating a live start reads for the fixture's room.
r::CubePuzzleRating StartedRating() {
  LiveScreenFixture screen;
  LiveReadFixture read;
  StartLiveCubePuzzle(screen, read);
  return {.par_seconds = screen.owned.record.par_seconds,
          .rank_cap = screen.owned.record.rank_cap};
}

// A 1'17"00 result under the edited 77 s / cap 5 rating lands on rank 10.
void CheckEditedChallengeResult(const r::CubePuzzleRating& rating) {
  const r::CubePuzzleClock clock{.minutes = 1, .seconds = 17, .hundredths = 0};
  CHECK(r::CubePuzzleRank(clock, rating) == 10);
  FakeScreen result_host;
  std::uint32_t score = 50;
  r::CubePuzzleScreen result_screen{.timer = r::kCubePuzzleResultsEnd - 1};
  CHECK(r::UpdateCubePuzzleResults(result_screen, rating, clock, true, score,
                                   result_host) ==
        r::CubePuzzleScreenStep::kFinished);
  CHECK(result_host.Has("rank 160 124 47 10"));
  CHECK(score ==
        50 + r::kCubePuzzleRankPoints.at(static_cast<std::size_t>(10)));
}

TEST_CASE(
    "F03046 live results honor an authored challenge edit without changing "
    "IQ.DIS",
    "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  const std::filesystem::path source_path =
      store.Root() / "disc" / "SMALL" / "IQ.DIS";
  const std::string source_before = ReadTextFile(source_path);

  store.WriteAuthoredChallenge(77, 5);
  const auto reopened = content::DataStore::Open(store.Root());
  if (!reopened) FAIL(reopened.error());
  REQUIRE(reopened.has_value());

  const r::CubePuzzleRating rating = StartedRating();
  CHECK(rating.par_seconds == 77);
  CHECK(rating.rank_cap == 5);
  CheckEditedChallengeResult(rating);
  CHECK(ReadTextFile(source_path) == source_before);
}

TEST_CASE("F03046 live start rates a challenge past IQ.DIS's 64 records",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  constexpr std::size_t kRooms = (extract::kPuzzleChallengeSourceBytes /
                                  extract::kPuzzleChallengeRecordBytes) +
                                 1;
  store.WriteChallengePerRoom(kRooms);
  const auto reopened = content::DataStore::Open(store.Root());
  if (!reopened) FAIL(reopened.error());
  REQUIRE(reopened.has_value());

  LiveScreenFixture screen;
  LiveReadFixture read;
  StartLiveCubePuzzle(screen, read, static_cast<std::int32_t>(kRooms));
  CHECK(screen.owned.record.par_seconds ==
        static_cast<std::int16_t>(100 + kRooms - 1));
  CHECK(screen.owned.record.rank_cap == 2);
}

// Each edited challenge table is refused when the store reopens.
void CheckChallengeEditsRefused(const PuzzleChallengeStore& store) {
  const auto refusal = [&store](std::string_view rows) {
    store.WriteChallengeRows(rows);
    const auto reopened = content::DataStore::Open(store.Root());
    return reopened ? std::string{} : reopened.error();
  };
  CHECK(refusal("challenge.test.test,zone.test,room.test,40000,3")
            .contains("par_seconds"));
  CHECK(refusal("challenge.test.test,zone.test,room.test,45,-40000")
            .contains("rank_cap"));
  CHECK(refusal("challenge.test.other,zone.test,room.test,45,3")
            .contains("must be the stable identity 'challenge.test.test'"));
  CHECK(refusal("challenge.lost.test,zone.lost,room.test,45,3")
            .contains("'zone.lost' names no row of zones"));
  CHECK(refusal("challenge.test.lost,zone.test,room.lost,45,3")
            .contains("room.lost is not in zone.test's room table"));
  CHECK_FALSE(refusal("challenge.test.test,zone.test,room.test,45,3\n"
                      "challenge.test.test,zone.test,room.test,50,3")
                  .empty());
}

TEST_CASE("F03046 refused challenge edits keep the published rating",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  CheckChallengeEditsRefused(store);
  const r::CubePuzzleRating rating = StartedRating();
  CHECK(rating.par_seconds == 45);
  CHECK(rating.rank_cap == 3);
}

TEST_CASE("F03046 live start releases converted data on completion",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  LiveScreenFixture screen;
  LiveReadFixture read;
  StartLiveCubePuzzle(screen, read);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 1);
  CHECK(VS::Battle::submenuState == 0);
  CHECK(screen.owned.record.screen.timer == 0);
}

TEST_CASE("F03046 live start reloads converted data on reentry",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  LiveScreenFixture screen;
  LiveReadFixture read;
  StartLiveCubePuzzle(screen, read);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 1);
  render::InitializeLiveTexturePages();
  // Reentry loads the converted images again without a disc read.
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 1);
}

TEST_CASE(
    "F03046 live start refuses the record lookup without a minimap "
    "room",
    "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  const auto opened = store.Open();
  if (!opened) FAIL(opened.error());
  REQUIRE(opened.has_value());
  LiveScreenFixture screen;
  LiveReadFixture read;
  read.UseRoom(4, 12).Minimap().clear();
  VS::Battle::submenuState = 0;
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  screen.owned.record.par_seconds = 12;
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  CHECK(screen.owned.record.par_seconds == 600);
  CHECK(screen.owned.record.rank_cap == 1);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 1);
}

TEST_CASE("F03046 live converted images do not need game heap or disc queue",
          "[cube-lifecycle-live]") {
  PuzzleChallengeStore store;
  REQUIRE(store.Open().has_value());
  LiveScreenFixture screen;
  LiveReadFixture read;
  read.UseRoom(4, 12);
  alignas(16) std::array<std::byte, 4096> arena{};
  const VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Battle::submenuState = 0;
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  CHECK(r::LiveInitializeCubePuzzleStartFor(screen.owned) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CHECK(screen.owned.record.par_seconds == 45);
  CheckLiveIqUploads(screen, read);
}

// ----- F03047 -----

TEST_CASE("F03047 results set the maximum clock and clear the flag first",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{};
  r::CubePuzzleRating rating{};
  r::CubePuzzleTimer timer{
      .clock = {.minutes = 3, .seconds = 4, .hundredths = 5},
      .show_maximum = 1};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleResults(screen, rating, timer, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(timer.clock.minutes == 59);
  CHECK(timer.clock.seconds == 59);
  CHECK(timer.clock.hundredths == 99);
  CHECK(timer.show_maximum == 0);
  CHECK(host.calls == std::vector<std::string>{"reserve 29 2 5", "load iq"});
}

TEST_CASE("F03047 results keep the clock while the flag is clear",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 1};
  r::CubePuzzleRating rating{};
  r::CubePuzzleTimer timer{
      .clock = {.minutes = 3, .seconds = 4, .hundredths = 5}};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleResults(screen, rating, timer, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(timer.clock.minutes == 3);
  CHECK(timer.clock.seconds == 4);
  CHECK(timer.clock.hundredths == 5);
  CHECK(host.calls == std::vector<std::string>{"poll"});
}

TEST_CASE("F03047 results apply the flag at every step", "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 2, .timer = 7};
  r::CubePuzzleRating rating{};
  r::CubePuzzleTimer timer{.clock = {}, .show_maximum = 0xFF};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleResults(screen, rating, timer, clut, host) ==
        r::CubePuzzleLoad::kFinished);
  CHECK(timer.clock.minutes == 59);
  CHECK(timer.show_maximum == 0);
  CHECK(host.calls == std::vector<std::string>{"release"});
  CHECK(screen.timer == 0);
}

TEST_CASE("F03047 live results write the maximum clock to the state flags",
          "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  VS::Battle::submenuState = 2;
  VS::State::stateFlags.puzzle_timer_minutes = 1;
  VS::State::stateFlags.puzzle_timer_seconds = 2;
  VS::State::stateFlags.puzzle_timer_hundredths = 3;
  VS::State::stateFlags.puzzle_set_max_timer = 1;
  CHECK(r::LiveInitializeCubePuzzleResultsFor(fixture.owned) == 1);
  CHECK(VS::State::stateFlags.puzzle_timer_minutes == 59);
  CHECK(VS::State::stateFlags.puzzle_timer_seconds == 59);
  CHECK(VS::State::stateFlags.puzzle_timer_hundredths == 99);
  CHECK(VS::State::stateFlags.puzzle_set_max_timer == 0);
  CHECK(VS::Battle::submenuState == 0);
}

// ----- F03048 -----

TEST_CASE("F03048 quit reserves one page and loads the escape image",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleQuit(screen, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"reserve 29 1 5", "load esc"});
  CHECK(screen.load_step == 1);
}

TEST_CASE("F03048 loaded escape image uploads pixels and palette",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 1};
  Clut clut{};
  FakeLoad host;
  host.images = {PuzzleImage(0x300)};
  host.ready = true;
  CHECK(r::InitializeCubePuzzleQuit(screen, clut, host) ==
        r::CubePuzzleLoad::kLoading);
  CHECK(host.calls == std::vector<std::string>{"poll", "upload 832 256 64 255",
                                               "upload 768 511 160 1",
                                               "release"});
  CHECK(host.refusals.empty());
  CHECK(clut[1] == 0);
  CHECK(clut[2] == 0x302);
  CHECK(screen.load_step == 2);
}

TEST_CASE("F03048 quit refuses a short palette and invalid image data",
          "[cube-lifecycle]") {
  Clut clut{};
  SECTION("short palette") {
    r::CubePuzzleScreen screen{.load_step = 1};
    FakeLoad host;
    content::NativeImage image = PuzzleImage(0x300);
    std::ranges::fill(image.indices, std::uint8_t{1});
    image.palettes.resize(9);
    host.images = {std::move(image)};
    host.ready = true;
    (void)r::InitializeCubePuzzleQuit(screen, clut, host);
    CHECK(host.refusals ==
          std::vector<r::CubePuzzleRefusal>{r::CubePuzzleRefusal::kPalette});
    CHECK(host.uploads.size() == 1);
    CHECK(clut == Clut{});
  }
  SECTION("unparsable image") {
    r::CubePuzzleScreen screen{.load_step = 1};
    FakeLoad host;
    content::NativeImage image = PuzzleImage(0x300);
    image.indices.clear();
    host.images = {std::move(image)};
    host.ready = true;
    (void)r::InitializeCubePuzzleQuit(screen, clut, host);
    CHECK(host.refusals ==
          std::vector<r::CubePuzzleRefusal>{r::CubePuzzleRefusal::kImage});
    CHECK(host.uploads.empty());
    CHECK(screen.load_step == 2);
  }
}

TEST_CASE("F03048 quit last step releases its image and clears the screen",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.load_step = 2, .timer = 3, .animation = 4};
  Clut clut{};
  FakeLoad host;
  CHECK(r::InitializeCubePuzzleQuit(screen, clut, host) ==
        r::CubePuzzleLoad::kFinished);
  CHECK(host.calls == std::vector<std::string>{"release"});
  CHECK(screen.timer == 0);
  CHECK(screen.animation == 0);
}

TEST_CASE("F03048 live quit without a read leaves the rating",
          "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  VS::Battle::submenuState = 1;
  fixture.owned.record.par_seconds = 12;
  CHECK(r::LiveInitializeCubePuzzleQuitFor(fixture.owned) == 0);
  CHECK(VS::Battle::submenuState == 2);
  CHECK(fixture.owned.record.par_seconds == 12);
  CHECK(r::LiveInitializeCubePuzzleQuitFor(fixture.owned) == 1);
  CHECK(VS::Battle::submenuState == 0);
}

// ----- F03049 -----

TEST_CASE("F03049 start waits while the screen state is set",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 0, .screen_state = 1};
  FakeScreen host;
  CHECK(r::UpdateCubePuzzleStart(screen, true, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(host.calls.empty());
  CHECK(screen.timer == 0);
}

TEST_CASE("F03049 start reveals its messages and sounds on schedule",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{};
  FakeScreen host;
  (void)r::UpdateCubePuzzleStart(screen, false, host);
  CHECK(host.calls == std::vector<std::string>{
                          "play 7e 7d", "message 0 160 64 0",
                          "message 1 128 116 -15", "message 2 192 144 -30",
                          "prompt 214 187 -30 0"});
  CHECK(screen.timer == 1);
  for (int frame = 1; frame < 31; ++frame) {
    (void)r::UpdateCubePuzzleStart(screen, false, host);
  }
  CHECK(host.Count("play") == 2);
  CHECK(host.Has("prompt 214 187 0 30"));
  screen.timer = 0x7FFF;
  (void)r::UpdateCubePuzzleStart(screen, false, host);
  CHECK(screen.timer == 0x7FFF);
}

TEST_CASE("F03049 start skips to its end on Circle then finishes",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 40};
  FakeScreen host;
  CHECK(r::UpdateCubePuzzleStart(screen, true, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(screen.timer == 78);
  CHECK(host.calls.back() == "stop 7e 0");
  host.calls.clear();
  screen.timer = 77;
  CHECK(r::UpdateCubePuzzleStart(screen, true, host) ==
        r::CubePuzzleScreenStep::kFinished);
  CHECK(host.calls.back() == "retire 29 2 5");
  CHECK(host.Count("stop 7e 0") == 1);
}

TEST_CASE("F03049 live start waits while the screen state is set",
          "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  fixture.owned.record.screen.phase = 2;
  fixture.owned.record.screen.timer = 12;
  CHECK(r::LiveUpdateCubePuzzleStartFor(fixture.owned) == 0);
  CHECK(fixture.owned.record.screen.timer == 12);
}

// ----- F03050 -----

TEST_CASE("F03050 rank counts started two-second steps over par",
          "[cube-lifecycle]") {
  const r::CubePuzzleRating rating{.par_seconds = 30, .rank_cap = 2};
  CHECK(r::CubePuzzleRank({.minutes = 0, .seconds = 30, .hundredths = 0},
                          rating) == 13);
  CHECK(r::CubePuzzleRank({.minutes = 0, .seconds = 30, .hundredths = 1},
                          rating) == 12);
  CHECK(r::CubePuzzleRank({.minutes = 0, .seconds = 32, .hundredths = 0},
                          rating) == 12);
  CHECK(r::CubePuzzleRank({.minutes = 0, .seconds = 32, .hundredths = 1},
                          rating) == 11);
  CHECK(r::CubePuzzleRank({.minutes = 59, .seconds = 59, .hundredths = 99},
                          rating) == 0);
  // Over par the rank stays within the table; at par it does not.
  CHECK(r::CubePuzzleRank({.minutes = 0, .seconds = 31, .hundredths = 0},
                          {.par_seconds = 30, .rank_cap = -9}) == 15);
  CHECK(r::CubePuzzleRank({}, {.par_seconds = 30, .rank_cap = 20}) == -5);
  CHECK(r::CubePuzzleRank({}, {.par_seconds = 30, .rank_cap = -2}) == 17);
}

TEST_CASE("F03050 results pulse the palette before the screen-state wait",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 5, .screen_state = 1, .animation = 0xFE0};
  FakeScreen host;
  std::uint32_t score = 7;
  CHECK(r::UpdateCubePuzzleResults(screen, {}, {}, true, score, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(host.calls ==
        std::vector<std::string>{
            std::format("pulse {}", (VS::Core::Math::Sine(0xFE0) / 512) + 8)});
  CHECK(screen.animation == 0x20);
  CHECK(screen.timer == 5);
  CHECK(score == 7);
  CHECK(r::CubePuzzlePulseWeight(1024) == 16);
  CHECK(r::CubePuzzlePulseWeight(3072) == 0);
  CHECK(r::CubePuzzlePulseWeight(0) == 8);
}

TEST_CASE("F03050 results play the counting sounds on schedule",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{};
  FakeScreen host;
  std::uint32_t score = 0;
  const r::CubePuzzleClock clock{.minutes = 1, .seconds = 2, .hundredths = 3};
  for (int frame = 0; frame <= 91; ++frame) {
    (void)r::UpdateCubePuzzleResults(screen, {}, clock, false, score, host);
  }
  std::vector<std::string> sounds;
  std::ranges::copy_if(
      host.calls, std::back_inserter(sounds), [](const std::string& call) {
        return call.starts_with("play") || call.starts_with("stop");
      });
  CHECK(sounds == std::vector<std::string>{"play 7e 72", "stop 7e 72",
                                           "play 7e 73", "play 7e 7d",
                                           "play 7e 7d", "play 7e 7d"});
  // Rank 14 at par 600 seconds, cap 1.
  CHECK(host.Has("rank 160 124 0 14"));
  CHECK(host.Has("message 3 88 64 90"));
  CHECK(host.Has("message 4 160 100 15"));
  CHECK(host.Has("prompt 214 187 0 90"));
}

TEST_CASE("F03050 results add the rank's points when Circle finishes",
          "[cube-lifecycle]") {
  FakeScreen host;
  std::uint32_t score = 0xFFFFFFF0U;
  r::CubePuzzleScreen screen{.timer = 100};
  const r::CubePuzzleRating rating{.par_seconds = 30, .rank_cap = 0};
  CHECK(r::UpdateCubePuzzleResults(screen, rating, {}, true, score, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(screen.timer == 138);
  CHECK(score == 0xFFFFFFF0U);
  host.calls.clear();
  CHECK(r::UpdateCubePuzzleResults(screen, rating, {}, true, score, host) ==
        r::CubePuzzleScreenStep::kFinished);
  // 20000 points for rank 15, wrapping as the original word did.
  CHECK(score == 20000U - 16U);
  CHECK(host.calls.back() == "retire 29 2 5");
}

// Issue #409: at or under par the original indexes the 16-entry points table
// with 15 - cap unclamped; over par it clamps. Native refuses the at-par
// rank outside the table and awards nothing.
constexpr std::array<std::int16_t, 4> kOffTableCaps{{16, -1, 0x7FFF, -0x8000}};

TEST_CASE("F03050 results refuse at-par ranks outside the table",
          "[cube-lifecycle]") {
  for (const std::int16_t cap : kOffTableCaps) {
    CAPTURE(cap);
    FakeScreen host;
    std::uint32_t score = 50;
    r::CubePuzzleScreen screen{.timer = 140};
    CHECK(r::UpdateCubePuzzleResults(
              screen, {.par_seconds = 30, .rank_cap = cap}, {}, true, score,
              host) == r::CubePuzzleScreenStep::kFinishedRankOutsideTable);
    CHECK(host.Has(std::format("rank 160 124 50 {}", 15 - cap)));
    CHECK(host.calls.back() == "retire 29 2 5");
    CHECK(score == 50);
  }
}

TEST_CASE(
    "F03050 live results pulse the screen's palette while the screen state is "
    "set",
    "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  Clut expected = PulseClut();
  std::ranges::copy(expected, fixture.owned.record.clut.begin());
  fixture.owned.record.screen.phase = 1;
  fixture.owned.record.screen.timer = 140;
  fixture.owned.record.screen.reel.speed = 0x400;
  VS::State::scoreData.misc_score = 3;
  auto& art = fixture.owned.resources.iq.art;
  REQUIRE(art.Bind(std::array{PuzzleImage(0x100), PuzzleImage(0x2000)},
                   r::kResultsClutWords));
  CHECK(r::LiveUpdateCubePuzzleResultsFor(fixture.owned) == 0);
  RecordClut target;
  r::PulseCubePuzzleClut(expected, 16, target);
  CHECK(std::ranges::equal(fixture.owned.record.clut, expected));
  CHECK(fixture.clut.Vram() == expected);
  for (const auto& sheet : art.sheets) {
    CHECK(std::ranges::equal(content::PaletteWords(sheet->Image()), expected));
  }
  CHECK(fixture.owned.record.screen.reel.speed == 0x440);
  CHECK(fixture.owned.record.screen.timer == 140);
  CHECK(VS::State::scoreData.misc_score == 3);
}

// ----- F03051 -----

TEST_CASE("F03051 quit pulses then waits while the screen state is set",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 0, .screen_state = 4, .animation = 0xC00};
  FakeScreen host;
  CHECK(r::UpdateCubePuzzleQuit(screen, true, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(host.calls == std::vector<std::string>{"pulse 0"});
  CHECK(screen.animation == 0xC40);
  CHECK(screen.timer == 0);
}

TEST_CASE("F03051 quit reveals giving up and chicken on schedule",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{};
  FakeScreen host;
  (void)r::UpdateCubePuzzleQuit(screen, false, host);
  CHECK(host.calls == std::vector<std::string>{
                          "pulse 8", "play 7e 7a", "message 5 0 64 0",
                          "message 6 0 100 -15", "prompt 214 187 -15 0"});
  for (int frame = 1; frame < 16; ++frame) {
    (void)r::UpdateCubePuzzleQuit(screen, false, host);
  }
  CHECK(host.Count("play 7e 7a") == 2);
  CHECK(screen.timer == 16);
}

TEST_CASE("F03051 quit skips to its end on Circle then finishes",
          "[cube-lifecycle]") {
  r::CubePuzzleScreen screen{.timer = 10};
  FakeScreen host;
  CHECK(r::UpdateCubePuzzleQuit(screen, true, host) ==
        r::CubePuzzleScreenStep::kShowing);
  CHECK(screen.timer == 63);
  CHECK(host.calls.back() == "stop 7e 0");
  host.calls.clear();
  screen.timer = 62;
  CHECK(r::UpdateCubePuzzleQuit(screen, true, host) ==
        r::CubePuzzleScreenStep::kFinished);
  CHECK(host.calls.back() == "retire 29 1 5");
}

TEST_CASE(
    "F03051 live quit pulses the screen's palette while the screen state is "
    "set",
    "[cube-lifecycle-live]") {
  LiveScreenFixture fixture;
  Clut expected = PulseClut();
  std::ranges::copy(expected, fixture.owned.record.clut.begin());
  fixture.owned.record.screen.phase = 1;
  fixture.owned.record.screen.timer = 9;
  fixture.owned.record.screen.reel.speed = 0xFFF;
  auto& art = fixture.owned.resources.esc.art;
  REQUIRE(art.Bind(std::array{PuzzleImage(0x300)}, r::kResultsClutWords));
  CHECK(r::LiveUpdateCubePuzzleQuitFor(fixture.owned) == 0);
  RecordClut target;
  r::PulseCubePuzzleClut(expected, r::CubePuzzlePulseWeight(0xFFF), target);
  CHECK(std::ranges::equal(fixture.owned.record.clut, expected));
  CHECK(std::ranges::equal(content::PaletteWords(art.sheets.front()->Image()),
                           expected));
  CHECK(fixture.owned.record.screen.reel.speed == 0x3F);
  CHECK(fixture.owned.record.screen.timer == 9);
}

TEST_CASE("F03050 results clamp over-par ranks for caps outside the table",
          "[cube-lifecycle]") {
  const r::CubePuzzleClock late{.minutes = 0, .seconds = 31, .hundredths = 0};
  for (const std::int16_t cap : kOffTableCaps) {
    CAPTURE(cap);
    const r::CubePuzzleRating rating{.par_seconds = 30, .rank_cap = cap};
    const std::int32_t rank = r::CubePuzzleRank(late, rating);
    REQUIRE(rank >= 0);
    REQUIRE(std::cmp_less(rank, r::kCubePuzzleRankPoints.size()));
    FakeScreen host;
    std::uint32_t score = 50;
    r::CubePuzzleScreen screen{.timer = 140};
    CHECK(r::UpdateCubePuzzleResults(screen, rating, late, true, score, host) ==
          r::CubePuzzleScreenStep::kFinished);
    CHECK(score ==
          50 + r::kCubePuzzleRankPoints.at(static_cast<std::size_t>(rank)));
  }
}
}  // namespace
