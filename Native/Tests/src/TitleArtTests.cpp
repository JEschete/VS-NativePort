#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TitleImages.hpp"
#include "TestSupport/TitleArtFixture.hpp"
#include "Title/TitleArt.hpp"
#include "Title/TitleMenu.hpp"

namespace {
namespace Content = VS::Content;
namespace title = VS::Title;
using Catch::Matchers::ContainsSubstring;
using VS::Render::ScreenRect;
using VS::test_support::ConvertTitleArt;
using VS::test_support::ModuleHalfwords;
using VS::test_support::SyntheticTitleModule;

// The halfwords the module holds for `identity`: its source span, or its
// part of the decoded background run.
std::vector<std::uint16_t> SourceWords(
    const Content::TitleImageIdentity& identity,
    std::span<const std::byte> module) {
  const std::size_t count = Content::TitleImageSourceHalfwords(identity);
  if (identity.layout != Content::TitleImageLayout::kEncodedDirect) {
    return ModuleHalfwords(module, identity.offset, count);
  }
  auto decoded = Content::DecodeTitleBackgroundOf(module);
  if (!decoded) FAIL(decoded.error());
  REQUIRE(identity.decoded_start + count <= decoded->size());
  const auto first =
      decoded->begin() + static_cast<std::ptrdiff_t>(identity.decoded_start);
  return {first, first + static_cast<std::ptrdiff_t>(count)};
}

std::vector<std::byte> ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  const std::vector<char> chars{std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>()};
  std::vector<std::byte> bytes(chars.size());
  for (std::size_t index = 0; index < chars.size(); ++index) {
    bytes[index] =
        static_cast<std::byte>(static_cast<unsigned char>(chars[index]));
  }
  return bytes;
}
}  // namespace

TEST_CASE("Title background decoding expands zero and literal runs",
          "[title][title-art]") {
  constexpr std::uint16_t kUntouched = 0x7777;
  constexpr std::size_t kOutputSize = 12;
  const std::vector<std::uint32_t> encoded{0x00020001, 0xBBBBAAAA, 0xDDDDCCCC,
                                           0x00000002};
  std::vector<std::uint16_t> out(kOutputSize, kUntouched);
  CHECK(Content::DecodeTitleBackground(encoded, out) ==
        std::optional<std::size_t>{10});
  CHECK(out == std::vector<std::uint16_t>{0, 0, 0xAAAA, 0xBBBB, 0xCCCC, 0xDDDD,
                                          0, 0, 0, 0, kUntouched, kUntouched});

  std::vector<std::uint16_t> small(8);
  CHECK_FALSE(Content::DecodeTitleBackground(encoded, small).has_value());
  const std::vector<std::uint32_t> truncated{0x00030000, 1};
  CHECK_FALSE(Content::DecodeTitleBackground(truncated, out).has_value());
  CHECK(Content::DecodeTitleBackground({}, out) ==
        std::optional<std::size_t>{0});
}

TEST_CASE("Title background run must fill the 544x576 image exactly",
          "[title][title-art]") {
  auto module = SyntheticTitleModule();
  const auto decoded = Content::DecodeTitleBackgroundOf(module);
  REQUIRE(decoded.has_value());
  CHECK(decoded->size() == Content::kTitleBackgroundDecodedHalfwords);
  CHECK((*decoded)[2] == 0xAAAA);
  CHECK((*decoded)[5] == 0xDDDD);

  // One word short of the fill.
  module[Content::kTitleBackgroundOffset + 20] = std::byte{0xFE};
  CHECK_THAT(Content::DecodeTitleBackgroundOf(module).error(),
             ContainsSubstring("decodes to 313342 halfwords"));
  // One word past it.
  module[Content::kTitleBackgroundOffset + 20] = std::byte{0x00};
  module[Content::kTitleBackgroundOffset + 21] = std::byte{0x64};
  CHECK_THAT(Content::DecodeTitleBackgroundOf(module).error(),
             ContainsSubstring("overruns"));
  CHECK_FALSE(Content::DecodeTitleBackgroundOf(
                  std::span(module).first(Content::kTitleBackgroundOffset))
                  .has_value());
}

namespace {
// Synthetic title art loaded through its manifest.
struct LoadedTitleArt {
  std::vector<std::byte> module = SyntheticTitleModule();
  VS::test_support::TitleArtFiles art = ConvertTitleArt(module);
  title::TitleArt loaded{
      title::ManifestTitleImageLoader(art.manifest, art.Reader())};
};

// `image` one pixel row short of its 256x48 size.
Content::NativeImage OneRowShort(const Content::NativeImage& image) {
  Content::NativeImage shorter = image;
  shorter.height = 47;
  shorter.indices.resize(std::size_t{256} * 47);
  return shorter;
}
}  // namespace

TEST_CASE("Title art round-trips every title image through its files",
          "[title][title-art][content-images]") {
  const auto module = SyntheticTitleModule();
  const auto art = ConvertTitleArt(module);
  REQUIRE(art.manifest.outputs.size() == Content::TitleImages().size());
  for (const auto& identity : Content::TitleImages()) {
    INFO(identity.id);
    const auto document = art.Load(identity.id);
    CHECK(document.id == identity.id);
    CHECK(document.provenance.source == Content::kTitleImageSource);
    REQUIRE(Content::CheckTitleImage(identity, document.image).has_value());
    CHECK(Content::TitleImageWords(identity, document.image,
                                   Content::TitleImagePart::kModule) ==
          SourceWords(identity, module));
  }
}

TEST_CASE("Title art converts every title image as the module holds it",
          "[title][title-art][content-images]") {
  const auto module = SyntheticTitleModule();
  const auto art = ConvertTitleArt(module);
  for (const auto& identity : Content::TitleImages()) {
    INFO(identity.id);
    const auto document = art.Load(identity.id);
    const auto from_module = Content::TitleImageFromModule(identity, module);
    REQUIRE(from_module.has_value());
    CHECK(document.image == *from_module);
  }
}

TEST_CASE("Title art counts its images and converts them the same each time",
          "[title][title-art][content-images]") {
  const auto module = SyntheticTitleModule();
  const auto art = ConvertTitleArt(module);
  CHECK(Content::TitleImageCount(Content::kTitleImageSource) == 11);
  CHECK(Content::TitleImageCount("TITLE/OTHER.PRG") == 0);
  // A second conversion gives the same bytes.
  const auto again = ConvertTitleArt(module);
  CHECK(again.files == art.files);
}

TEST_CASE("Title art splits images into the parts the title uploads",
          "[title][title-art]") {
  LoadedTitleArt title_art;
  // The publisher: one palette, then 256x48 4-bit pixels.
  const auto palette = title_art.loaded.UploadWords(
      title::Image::kPublisherPalette, {320, 64, 16, 1});
  REQUIRE(palette.has_value());
  CHECK(std::vector(palette->begin(), palette->end()) ==
        ModuleHalfwords(title_art.module, 0xA70C, 16));
  const auto pixels = title_art.loaded.UploadWords(
      title::Image::kPublisherPixels, {320, 0, 64, 48});
  REQUIRE(pixels.has_value());
  CHECK(std::vector(pixels->begin(), pixels->end()) ==
        ModuleHalfwords(title_art.module, 0xA72C, std::size_t{64} * 48));
}

TEST_CASE("Title art splits the save background and debug font for upload",
          "[title][title-art]") {
  LoadedTitleArt title_art;
  // The save menu background: a 256-colour palette, then 8-bit pixels.
  const auto background = title_art.loaded.UploadWords(
      title::Image::kSaveBackgroundPixels, {672, 256, 96, 240});
  REQUIRE(background.has_value());
  CHECK(std::vector(background->begin(), background->end()) ==
        ModuleHalfwords(title_art.module, 0x68C68, std::size_t{96} * 240));
  // The debug font fills all 158 rows of its area.
  const auto debug_font = title_art.loaded.UploadWords(title::Image::kDebugFont,
                                                       {960, 66, 64, 158});
  REQUIRE(debug_font.has_value());
  CHECK(std::vector(debug_font->begin(), debug_font->end()) ==
        ModuleHalfwords(title_art.module, 0x54B68, std::size_t{64} * 158));
}

TEST_CASE("Title art loads the copyright whole and names the menu strip",
          "[title][title-art]") {
  LoadedTitleArt title_art;
  const auto copyright = title_art.loaded.Words(title::Image::kCopyright);
  REQUIRE(copyright.has_value());
  CHECK(copyright->size() == std::size_t{180} * 24);
  CHECK(title::TitleImageIdOf(title::Image::kMenuStrip) ==
        "image.title.menu-strip");
}

TEST_CASE("Title art refuses missing and malformed images",
          "[title][title-art]") {
  title::TitleArt missing(
      [](std::string_view id)
          -> std::expected<Content::NativeImage, std::string> {
        return std::unexpected(
            std::format("native image '{}' is not registered", id));
      });
  const auto words = missing.Words(title::Image::kPublisherPixels);
  REQUIRE_FALSE(words.has_value());
  CHECK(words.error() ==
        "title image image.title.publisher refused: native image "
        "'image.title.publisher' is not registered");
  title::TitleArt none(nullptr);
  CHECK_THAT(none.Words(title::Image::kCopyright).error(),
             ContainsSubstring("no image loader"));
}

TEST_CASE("Title art refuses an image of another size, depth or palette count",
          "[title][title-art]") {
  const auto art = ConvertTitleArt(SyntheticTitleModule());
  const auto& publisher = *Content::TitleImageById("image.title.publisher");
  const auto document = art.Load(publisher.id);
  CHECK_THAT(
      Content::CheckTitleImage(publisher, OneRowShort(document.image)).error(),
      ContainsSubstring("image.title.publisher"));
  Content::NativeImage extra_palette = document.image;
  extra_palette.palettes.push_back(extra_palette.palettes.front());
  CHECK_FALSE(Content::CheckTitleImage(publisher, extra_palette).has_value());
  const auto& copyright = *Content::TitleImageById("image.title.copyright");
  CHECK_FALSE(Content::CheckTitleImage(copyright, document.image).has_value());
}

TEST_CASE("Title art refuses the upload of an authored image of another size",
          "[title][title-art]") {
  auto art = ConvertTitleArt(SyntheticTitleModule());
  auto document = art.Load("image.title.publisher");
  document.image = OneRowShort(document.image);
  art.Replace(document);
  title::TitleArt loaded(
      title::ManifestTitleImageLoader(art.manifest, art.Reader()));
  const auto words =
      loaded.UploadWords(title::Image::kPublisherPixels, {320, 0, 64, 48});
  REQUIRE_FALSE(words.has_value());
  CHECK_THAT(words.error(),
             ContainsSubstring("title image image.title.publisher refused"));
}

TEST_CASE("Title art refuses a damaged image file", "[title][title-art]") {
  auto art = ConvertTitleArt(SyntheticTitleModule());
  const auto png =
      std::ranges::find(art.files, std::string("textures/title/copyright.png"),
                        &Content::ImageFile::name);
  REQUIRE(png != art.files.end());
  png->bytes.resize(png->bytes.size() / 2);
  title::TitleArt loaded(
      title::ManifestTitleImageLoader(art.manifest, art.Reader()));
  CHECK_THAT(loaded.Words(title::Image::kCopyright).error(),
             ContainsSubstring("title image image.title.copyright refused"));
}

TEST_CASE("Title art refuses an upload area the image does not fill",
          "[title][title-art]") {
  LoadedTitleArt title_art;
  CHECK_THAT(title_art.loaded
                 .UploadWords(title::Image::kDeveloperLogo, {0, 240, 32, 13})
                 .error(),
             ContainsSubstring("holds 448 halfwords; the 32x13 area"));
}

TEST_CASE("Title art refuses to load images without an open data store",
          "[title][title-art]") {
  // The override leaves no store open until it restores the previous one.
  Content::DataStore::ScopedOverride restore;
  title::TitleArt loaded(title::StoreTitleImageLoader());
  CHECK_THAT(loaded.Words(title::Image::kCopyright).error(),
             ContainsSubstring("no extracted-data store"));
}

TEST_CASE("Title art conversion matches the extracted TITLE.PRG",
          "[title][title-art][extract]") {
  Content::DataStore::ScopedOverride restore;
  if (!Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* manifest = store->Conversions();
  REQUIRE(manifest != nullptr);
  const auto module = ReadFile(store->Root() / "disc" / "TITLE" / "TITLE.PRG");
  REQUIRE(module.size() >= VS::test_support::kSyntheticTitleModuleBytes);
  for (const auto& identity : Content::TitleImages()) {
    INFO(identity.id);
    const auto document =
        Content::LoadConvertedImageById(store->Root(), *manifest, identity.id);
    if (!document) FAIL(document.error());
    const auto from_module = Content::TitleImageFromModule(identity, module);
    REQUIRE(from_module.has_value());
    CHECK(document->image == *from_module);
    CHECK(Content::TitleImageWords(identity, document->image,
                                   Content::TitleImagePart::kModule) ==
          SourceWords(identity, module));
  }
}
