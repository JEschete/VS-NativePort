#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/DataStore.hpp"
#include "Content/MenuImages.hpp"
#include "Content/NativeImage.hpp"
#include "Extract/MenuImageConversion.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace fs = std::filesystem;
using VS::test_support::ReadTestFile;
using VS::test_support::ScratchDataRoot;

constexpr std::size_t kGameOverColorsAt = 0x8130;
constexpr std::size_t kGameOverPaletteBytes = 128;
constexpr std::size_t kGameOverPixels = 6144;
constexpr std::size_t kMapPaletteBytes = 512;
constexpr std::size_t kMapBytes = kMapPaletteBytes + 320 * 240;

void WriteImageSources(const ScratchDataRoot& data) {
  std::string map(kMapBytes, '\0');
  map[3] = static_cast<char>(0x80);
  map[kMapPaletteBytes] = 1;
  map.back() = 2;
  std::string menu(kGameOverColorsAt + kGameOverPaletteBytes, '\0');
  for (std::size_t i = 0; i < kGameOverPaletteBytes / 2; ++i) {
    menu[kGameOverColorsAt + i * 2] = static_cast<char>(i);
    menu[kGameOverColorsAt + i * 2 + 1] = static_cast<char>(0x80);
  }
  data.Write("disc/MENU/MAPBG.BIN", map);
  data.Write("disc/MENU/MENU7.PRG", menu);
  data.Write("disc/MENU/GAMEOVER.BIN", std::string(kGameOverPixels, '\x21'));
  data.Write(content::DataStore::ManifestName,
             std::format("lba\tsize\tform\tpath\n"
                         "100\t{}\traw\tMENU/MAPBG.BIN\n"
                         "150\t{}\traw\tMENU/MENU7.PRG\n"
                         "180\t{}\traw\tMENU/GAMEOVER.BIN\n",
                         map.size(), menu.size(), kGameOverPixels));
}

content::NativeImage ReadMenuImage(const fs::path& root,
                                   const content::MenuImage& spec) {
  const auto manifest = content::LoadConversionManifest(root);
  if (!manifest) FAIL(manifest.error());
  if (!*manifest) FAIL("missing menu image registration");
  auto image = content::LoadMenuImage(root, **manifest, spec);
  if (!image) FAIL(image.error());
  return std::move(*image);
}

bool SameBytes(std::span<const std::uint16_t> words, std::string_view source) {
  return std::ranges::equal(std::as_bytes(words),
                            std::as_bytes(std::span(source)));
}
}  // namespace

TEST_CASE("Map and Game Over images retain index order and palette ownership",
          "[menu-images]") {
  const ScratchDataRoot data("test-menu-images");
  WriteImageSources(data);
  const auto first = extract::ConvertDiscMenuImages(data.Root(), false);
  if (!first) FAIL(first.error());
  CHECK(first->converted == 2);
  const auto map = ReadMenuImage(data.Root(), content::kAreaMapImage);
  CHECK(map.indices.front() == 1);
  CHECK(map.indices.back() == 2);
  CHECK(map.palettes.front().at(1) == 0x8000);
  const auto choices = ReadMenuImage(data.Root(), content::kGameOverImage);
  CHECK(choices.indices.front() == 1);
  CHECK(choices.indices.back() == 2);
  CHECK(choices.palettes.at(3).at(15) == 0x803F);
  const auto second = extract::ConvertDiscMenuImages(data.Root(), false);
  if (!second) FAIL(second.error());
  CHECK(second->unchanged == 2);
}

TEST_CASE("Map background conversion rejects truncation and disc padding",
          "[menu-images]") {
  const auto length =
      GENERATE(kMapBytes - 1, kMapBytes + 1, std::size_t{77824});
  extract::SourceFile source{.path = std::string(content::kAreaMapImage.source),
                             .bytes = {}};
  source.bytes.resize(length);
  const auto converted = extract::ConvertMapBackground(source);
  REQUIRE_FALSE(converted);
  CHECK(converted.error().contains(content::kAreaMapImage.source));
}

TEST_CASE(
    "Game Over conversion rejects short labels and truncated palette input",
    "[menu-images]") {
  extract::SourceFile image{.path = std::string(content::kGameOverImage.source),
                            .bytes = {}};
  image.bytes.resize(kGameOverPixels);
  extract::SourceFile colors{
      .path = std::string(content::kGameOverPaletteSource), .bytes = {}};
  colors.bytes.resize(kGameOverColorsAt + kGameOverPaletteBytes);
  SECTION("one missing four-bit pair") { image.bytes.pop_back(); }
  SECTION("one missing palette byte") { colors.bytes.pop_back(); }
  SECTION("wrong program") { colors.path = "MENU/MENU5.PRG"; }
  CHECK_FALSE(extract::ConvertGameOverImage(image, colors));
}

TEST_CASE("An obsolete Game Over palette cannot overwrite native edits",
          "[menu-images]") {
  const ScratchDataRoot data("test-menu-images");
  WriteImageSources(data);
  REQUIRE(extract::ConvertDiscMenuImages(data.Root(), false));
  const auto path =
      data.Root() / "textures" / "ui" / "game-over-choices.palettes.png";
  const auto previous = ReadTestFile(path);
  const auto registration =
      ReadTestFile(data.Root() / content::kConversionManifestName);
  auto program =
      ReadTestFile(data.Root() / "disc" / content::kGameOverPaletteSource);
  program[kGameOverColorsAt + 2] = 23;
  data.Write("disc/MENU/MENU7.PRG", program);
  CHECK_FALSE(extract::ConvertDiscMenuImages(data.Root(), false));
  CHECK(ReadTestFile(path) == previous);
  CHECK(ReadTestFile(data.Root() / content::kConversionManifestName) ==
        registration);
  REQUIRE(extract::ConvertDiscMenuImages(data.Root(), true));
  CHECK(ReadMenuImage(data.Root(), content::kGameOverImage)
            .palettes.front()
            .at(1) == 0x8017);
}

TEST_CASE("Extracted area map background retains every index and color",
          "[menu-images][extract]") {
  const fs::path root = fs::path("Native") / "data";
  const auto path = root / "disc" / content::kAreaMapImage.source;
  if (!fs::exists(path)) SKIP("No extracted map background");
  const auto source = ReadTestFile(path);
  REQUIRE(source.size() == kMapBytes);
  const auto image = ReadMenuImage(root, content::kAreaMapImage);
  CHECK(SameBytes(content::PaletteWords(image),
                  std::string_view(source).substr(0, kMapPaletteBytes)));
  CHECK(SameBytes(content::PackedWords(image),
                  std::string_view(source).substr(kMapPaletteBytes)));
}

TEST_CASE(
    "Extracted Game Over art retains every four-bit pixel and MENU7 palette",
    "[menu-images][extract]") {
  const fs::path root = fs::path("Native") / "data";
  const auto path = root / "disc" / content::kGameOverImage.source;
  if (!fs::exists(path)) SKIP("No extracted Game Over image");
  const auto source = ReadTestFile(path);
  const auto program =
      ReadTestFile(root / "disc" / content::kGameOverPaletteSource);
  const auto image = ReadMenuImage(root, content::kGameOverImage);
  CHECK(SameBytes(content::PackedWords(image), source));
  CHECK(SameBytes(content::PaletteWords(image),
                  std::string_view(program).substr(kGameOverColorsAt,
                                                   kGameOverPaletteBytes)));
}
