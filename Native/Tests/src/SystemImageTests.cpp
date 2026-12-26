#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "CombatLab/Canvas.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/SystemImages.hpp"
#include "Extract/CompactFontConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/SystemImageConversion.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace fs = std::filesystem;
using enum content::SystemImage;
using VS::test_support::ReadTestFile;
using VS::test_support::ScratchDataRoot;

template <typename T>
T RequireImage(std::expected<T, std::string> result) {
  if (!result) FAIL(result.error());
  return std::move(*result);
}

template <typename T, std::size_t N>
void Store(std::string& file, std::size_t offset,
           const std::array<T, N>& values) {
  std::memcpy(file.data() + offset, values.data(), sizeof(values));
}

std::string BattleFile() {
  std::string bytes(186736, '\0');
  using Rect = std::array<std::uint16_t, 4>;
  using Size = std::array<std::uint16_t, 2>;
  Store(bytes, 0,
        std::array<std::uint32_t, 8>{32, 28712, 59440, 59476, 67676, 75876,
                                     108652, 109168});
  Store(bytes, 32, Rect{768, 0, 64, 224});
  Store(bytes, 28712, Rect{448, 256, 64, 240});
  Store(bytes, 59440, Size{128, 1});
  Store(bytes, 59476, Rect{32, 256, 32, 128});
  Store(bytes, 67676, Rect{160, 256, 32, 128});
  Store(bytes, 75876, Rect{512, 256, 64, 256});
  Store(bytes, 108652, Size{256, 1});
  Store(bytes, 59484, Size{0x4321, 0x8000});
  Store(bytes, 67684, Size{0x4321, 0x8000});
  Store(bytes, 137776, Size{0, 0x8000});
  Store(bytes, 166384, Size{0, 0x9234});
  Store(bytes, 108656, Size{0, 0xFFFF});
  return bytes;
}

std::string LoadingFile() {
  std::string bytes(0x3AD04, '\0');
  Store(bytes, 0x39950, std::array<std::uint16_t, 2>{126, 20});
  Store(bytes, 0x39954,
        std::array<std::uint16_t, 4>{0, 0x8000, 0x7777, 0xFA01});
  return bytes;
}

void WriteSources(const ScratchDataRoot& root, const std::string& battle,
                  const std::string& loading, std::string_view program = {}) {
  root.Write("disc/BATTLE/SYSTEM.DAT", battle);
  root.Write("disc/SLUS_010.40", loading);
  auto entries = std::format(
      "lba\tsize\tform\tpath\n"
      "100\t{}\traw\tBATTLE/SYSTEM.DAT\n"
      "250\t{}\traw\tSLUS_010.40\n",
      battle.size(), loading.size());
  if (!program.empty()) {
    root.Write("disc/BATTLE/BATTLE.PRG", program);
    entries += std::format("500\t{}\traw\tBATTLE/BATTLE.PRG\n", program.size());
  }
  root.Write(content::DataStore::ManifestName, entries);
}

content::ConversionManifest Manifest(const fs::path& root) {
  auto manifest = RequireImage(content::LoadConversionManifest(root));
  if (!manifest) FAIL("missing system image manifest");
  return std::move(*manifest);
}

bool Matches(const content::NativeImage& image, std::string_view source,
             std::size_t offset, std::size_t size) {
  auto words = content::PackedWords(image);
  if (image.palettes.size() > 1) {
    const auto palettes = content::PaletteWords(image);
    words.insert(words.end(), palettes.begin(), palettes.end());
  }
  return std::ranges::equal(
      std::as_bytes(std::span(words)),
      std::as_bytes(std::span(source.substr(offset, size))));
}
}  // namespace

TEST_CASE(
    "System art keeps the overlapping palette transfer and grid independent",
    "[system-images]") {
  const ScratchDataRoot data("test-system-images");
  WriteSources(data, BattleFile(), LoadingFile());
  const auto& root = data.Root();
  CHECK(RequireImage(extract::ConvertDiscSystemImages(root, false)).converted ==
        11);
  const auto manifest = Manifest(root);
  const auto images = RequireImage(content::LoadBattleImages(root, manifest));
  const auto& palette = images.Get(kInterfacePalette).texels;
  CHECK(palette.at(16) == 32);
  CHECK(palette.at(20) == 0x4321);
  CHECK(images.Get(kLeftGrid) == images.Get(kRightGrid));
  CHECK(images.Get(kHud).palettes.front().at(1) == 0x8000);
  CHECK(images.Get(kMenu).palettes.front().at(1) == 0x9234);
  CHECK(images.Get(kEffects).palettes.front().at(1) == 0xFFFF);
}

TEST_CASE(
    "System reimport keeps authored pixels without changing adjacent images",
    "[system-images]") {
  const ScratchDataRoot data("test-system-images");
  WriteSources(data, BattleFile(), LoadingFile());
  const auto& root = data.Root();
  RequireImage(extract::ConvertDiscSystemImages(root, false));
  const auto manifest = Manifest(root);
  auto left = RequireImage(content::LoadConvertedImageById(
      root, manifest, "image.system.left-grid"));
  left.image.indices.front() = 15;
  const auto files = RequireImage(extract::EncodeImageFiles(left, "left-grid"));
  REQUIRE(extract::WriteImageFiles(root / "textures" / "system", files));
  CHECK(RequireImage(extract::ConvertDiscSystemImages(root, false)).unchanged ==
        11);
  const auto images =
      RequireImage(content::LoadBattleImages(root, Manifest(root)));
  CHECK(images.Get(kLeftGrid).indices.front() == 15);
  CHECK(images.Get(kRightGrid).indices.front() == 1);
  CHECK(images.Get(kInterfacePalette).texels.at(20) == 0x4321);
}

TEST_CASE(
    "System conversion rejects damaged headers and truncated art before "
    "publication",
    "[system-images]") {
  const ScratchDataRoot data("test-system-images");
  auto system = BattleFile();
  auto loading = LoadingFile();
  SECTION("short debug font") { system.pop_back(); }
  SECTION("overlapping directory") { system[4] = 32; }
  SECTION("misplaced row") { system[59476] = 0; }
  SECTION("short palette claim") { system[59440] = 16; }
  SECTION("bad loading header") { loading[0x39950] = 1; }
  SECTION("short loading strip") { loading.pop_back(); }
  WriteSources(data, system, loading);
  CHECK_FALSE(extract::ConvertDiscSystemImages(data.Root(), false));
  CHECK_FALSE(fs::exists(data.Root() / "textures"));
  CHECK_FALSE(fs::exists(data.Root() / content::kConversionManifestName));
}

TEST_CASE(
    "Combat Lab uses the authored compact palette rather than a PNG preview",
    "[system-images][combat-lab][font]") {
  const ScratchDataRoot data("test-system-images");
  auto system = BattleFile();
  constexpr std::size_t kGlyph = 'A' - ' ';
  std::fill_n(system.begin() + 40 + 76 * 128, 20 * 128, '\x11');
  std::string program(
      extract::kCompactMetricsOffset + extract::kCompactMetricsBytes, '\0');
  program.at(extract::kCompactMetricsOffset + 172 + kGlyph / 2) = 0x10;
  WriteSources(data, system, LoadingFile(), program);
  const auto& root = data.Root();
  RequireImage(extract::ConvertDiscSystemImages(root, false));
  REQUIRE(extract::ConvertCompactFont(root, false));
  auto primary = RequireImage(content::LoadConvertedImageById(
      root, Manifest(root), "image.system.primary-font"));
  primary.image.palettes.at(14).at(1) = 0x7FFF;
  const auto files =
      RequireImage(extract::EncodeImageFiles(primary, "primary-font"));
  REQUIRE(extract::WriteImageFiles(root / "textures" / "system", files));
  data.Open();
  VS::combat_lab::Canvas canvas;
  canvas.Clear();
  canvas.Text(0, 0, "A", 0xFFFFFFFF);
  CHECK(canvas.Pixels()[0] == 0xFFFFFFFF);
}

TEST_CASE("A foreign loading strip prevents publication even with force",
          "[system-images]") {
  const ScratchDataRoot data("test-system-images");
  WriteSources(data, BattleFile(), LoadingFile());
  data.Write("textures/ui/loading.png", "user");
  CHECK_FALSE(extract::ConvertDiscSystemImages(data.Root(), true));
  CHECK(ReadTestFile(data.Root() / "textures" / "ui" / "loading.png") ==
        "user");
  CHECK_FALSE(fs::exists(data.Root() / "textures" / "system"));
}

TEST_CASE(
    "Now Loading preserves both black words and rejects stale registration",
    "[system-images]") {
  const ScratchDataRoot data("test-system-images");
  auto loading = LoadingFile();
  WriteSources(data, BattleFile(), loading);
  const auto& root = data.Root();
  RequireImage(extract::ConvertDiscSystemImages(root, false));
  const auto manifest = Manifest(root);
  const auto spec =
      content::SystemImageSpecs(content::kLoadingArtSource).front();
  const auto image =
      RequireImage(content::LoadSystemImage(root, manifest, spec));
  CHECK(Matches(image, loading, 0x39954, 5040));
  loading.back() = 1;
  data.Write("disc/SLUS_010.40", loading);
  CHECK_FALSE(extract::ConvertDiscSystemImages(root, false));
  CHECK(RequireImage(content::LoadSystemImage(root, manifest, spec)) == image);
}

TEST_CASE("Five seeded system edits survive reimport and independent reloads",
          "[system-images][extract]") {
  const auto disc = fs::path("Native") / "data" / "disc";
  if (!fs::exists(disc / content::kSystemArtSource))
    SKIP("No extracted SYSTEM.DAT");
  const ScratchDataRoot data("test-system-cold-read");
  WriteSources(data, ReadTestFile(disc / content::kSystemArtSource),
               ReadTestFile(disc / content::kLoadingArtSource));
  const auto& root = data.Root();
  RequireImage(extract::ConvertDiscSystemImages(root, false));
  const auto manifest = Manifest(root);
  // random.Random("498:system-images:1").sample(sorted(ids), 5).
  const auto edit = [&](std::string_view id, std::string_view stem,
                        std::size_t pixel, std::uint16_t mask) {
    auto doc =
        RequireImage(content::LoadConvertedImageById(root, manifest, id));
    auto& image = doc.image;
    if (content::IsIndexed(image.depth)) {
      image.indices.at(pixel) ^= static_cast<std::uint8_t>(mask);
    } else {
      image.texels.at(pixel) ^= mask;
    }
    const auto files = RequireImage(extract::EncodeImageFiles(doc, stem));
    const auto directory = id.starts_with("image.ui.") ? "ui" : "system";
    REQUIRE(extract::WriteImageFiles(root / "textures" / directory, files));
    return std::move(doc.image);
  };
  const auto right = edit("image.system.right-grid", "right-grid", 1, 1);
  const auto palette =
      edit("image.system.effect-palette", "effect-palette", 8, 31);
  const auto left = edit("image.system.left-grid", "left-grid", 2, 2);
  const auto effects =
      edit("image.system.effects", "effects", 72 * 256 + 104, 4);
  const auto loading = edit("image.ui.loading", "loading", 10 * 126 + 63, 31);
  CHECK(RequireImage(extract::ConvertDiscSystemImages(root, false)).unchanged ==
        11);
  const auto current = Manifest(root);
  for (int entry = 0; entry < 2; ++entry) {
    const auto images = RequireImage(content::LoadBattleImages(root, current));
    CHECK(images.Get(kRightGrid) == right);
    CHECK(images.Get(kEffectPalette) == palette);
    CHECK(images.Get(kLeftGrid) == left);
    CHECK(images.Get(kEffects) == effects);
    const auto spec =
        content::SystemImageSpecs(content::kLoadingArtSource).front();
    CHECK(RequireImage(content::LoadSystemImage(root, current, spec)) ==
          loading);
  }
}

TEST_CASE("Extracted system art retains every original upload and palette word",
          "[system-images][extract]") {
  const auto root = fs::path("Native") / "data";
  const auto path = root / "disc" / content::kSystemArtSource;
  if (!fs::exists(path)) SKIP("No extracted SYSTEM.DAT");
  const auto bytes = ReadTestFile(path);
  const auto images =
      RequireImage(content::LoadBattleImages(root, Manifest(root)));
  struct Transfer {
    content::SystemImage role;
    std::size_t start;
    std::size_t count;
  };
  constexpr std::array transfers{Transfer{kHud, 40, 28672},
                                 Transfer{kMenu, 28720, 30720},
                                 Transfer{kInterfacePalette, 59444, 256},
                                 Transfer{kLeftGrid, 59484, 8192},
                                 Transfer{kRightGrid, 67684, 8192},
                                 Transfer{kEffects, 75884, 32768},
                                 Transfer{kEffectPalette, 108656, 512},
                                 Transfer{kPrimaryFont, 109168, 28672},
                                 Transfer{kSecondaryFont, 137840, 28672},
                                 Transfer{kDebugFont, 166512, 20224}};
  for (const auto& [role, start, count] : transfers) {
    CAPTURE(start, count);
    CHECK(Matches(images.Get(role), bytes, start, count));
  }
}

TEST_CASE("Extracted Now Loading pixels match the original display strip",
          "[system-images][extract]") {
  const auto root = fs::path("Native") / "data";
  const auto path = root / "disc" / content::kLoadingArtSource;
  if (!fs::exists(path)) SKIP("No extracted executable");
  const auto bytes = ReadTestFile(path);
  const auto spec =
      content::SystemImageSpecs(content::kLoadingArtSource).front();
  const auto image =
      RequireImage(content::LoadSystemImage(root, Manifest(root), spec));
  CHECK(Matches(image, bytes, 0x39954, 5040));
}
