#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/TitleImages.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/TitleImageConversion.hpp"
#include "Render/UiPackets.hpp"
#include "Title/TitleMenu.hpp"

// Title art (#62, #498) converted in memory from a module, for tests that
// load it through Title::ManifestTitleImageLoader.
namespace VS::test_support {

// The pre-native logo submissions, retained only for fidelity comparisons.
inline Render::ImmediateSpriteRequest CompatibilityLogoSprite(
    Title::Logo logo, std::uint8_t brightness) {
  const bool publisher = logo == Title::Logo::kPublisher;
  const auto pack = [](int x, int y) { return x | (y << 16); };
  return {
      .position = publisher ? pack(32, 88) : pack(96, 104),
      .uv_clut = publisher ? pack(0, 64 * 64 + 20) : pack(240 << 8, 253 * 64),
      .size = publisher ? pack(256, 48) : pack(128, 13),
      .texture_page = (publisher ? 5 : 0) | ((128 - brightness) << 16)};
}

inline Title::DisplaySetup CompatibilityLogoDisplay(std::size_t buffer) {
  return {.display = {0, static_cast<std::int16_t>(buffer * 256), 320, 240},
          .screen = {0, 8, 0, 224},
          .interlaced = false,
          .draw = {0, static_cast<std::int16_t>((1 - buffer) * 256), 320, 240}};
}

// Every byte of TITLE.PRG's images ends by 0x74068 (the save menu
// background's last pixel row).
inline constexpr std::size_t kSyntheticTitleModuleBytes = 0x74068;

// The little-endian halfwords of `module` from byte `offset`.
inline std::vector<std::uint16_t> ModuleHalfwords(
    std::span<const std::byte> module, std::size_t offset, std::size_t count) {
  REQUIRE(offset + (count * 2) <= module.size());
  std::vector<std::uint16_t> words(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t at = offset + (index * 2);
    words[index] = static_cast<std::uint16_t>(
        std::to_integer<unsigned>(module[at]) |
        (std::to_integer<unsigned>(module[at + 1]) << 8U));
  }
  return words;
}

// A module the size of TITLE.PRG's images whose bytes vary, with a
// background run of one zero word and two literal words, then zero words to
// fill the 544x576 background.
inline std::vector<std::byte> SyntheticTitleModule() {
  std::vector<std::byte> module(kSyntheticTitleModuleBytes);
  for (std::size_t index = 0; index < module.size(); ++index) {
    module[index] =
        static_cast<std::byte>(((index * 7U) + (index >> 8U)) & 0xFFU);
  }
  const auto encoded =
      std::span(module).subspan(Content::kTitleBackgroundOffset,
                                Content::kTitleBackgroundEncodedWords * 4);
  std::ranges::fill(encoded, std::byte{0});
  // 1 + 2 + 65535 + 65535 + 25599 words: 313344 halfwords.
  constexpr std::array<std::uint32_t, 6> kRun{
      0x00020001, 0xBBBBAAAA, 0xDDDDCCCC, 0xFFFF, 0xFFFF, 25599};
  for (std::size_t word = 0; word < kRun.size(); ++word) {
    for (std::size_t byte = 0; byte < 4; ++byte) {
      encoded[(word * 4) + byte] =
          static_cast<std::byte>((kRun[word] >> (byte * 8)) & 0xFFU);
    }
  }
  return module;
}

// The title-png outputs of a module and their files by data-root path.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct TitleArtFiles {
  Content::ConversionManifest manifest;
  std::vector<Content::ImageFile> files;

  [[nodiscard]] Content::ImageFileReader Reader() const {
    return Content::FileListReader(files);
  }

  [[nodiscard]] Content::ImageDocument Load(std::string_view id) const {
    auto document = Content::LoadConvertedImageById(manifest, id, Reader());
    if (!document) FAIL(document.error());
    return std::move(*document);
  }

  // Replaces the files of the image `document` names with its files, as an
  // author editing the PNG and sidecar would.
  void Replace(const Content::ImageDocument& document) {
    const auto* identity = Content::TitleImageById(document.id);
    REQUIRE(identity != nullptr);
    auto encoded = Extract::EncodeImageFiles(document, identity->stem);
    if (!encoded) FAIL(encoded.error());
    const auto output = std::ranges::find(manifest.outputs, document.id,
                                          &Content::ConversionOutput::id);
    REQUIRE(output != manifest.outputs.end());
    // An edit can add or drop a file, such as a transparency mask.
    for (const std::string& path : output->files) {
      std::erase_if(files, [&](const Content::ImageFile& file) {
        return file.name == path;
      });
    }
    output->files.clear();
    for (Content::ImageFile& file : *encoded) {
      std::string path =
          std::string(Content::kTitleImageDirectory) + "/" + file.name;
      output->files.push_back(path);
      files.push_back(
          {.name = std::move(path), .bytes = std::move(file.bytes)});
    }
  }
};

inline TitleArtFiles ConvertTitleArt(std::span<const std::byte> module) {
  const Extract::SourceFile source{
      .path = std::string(Content::kTitleImageSource),
      .bytes = std::vector<std::byte>(module.begin(), module.end())};
  auto converted = Extract::ConvertTitleImages(source);
  if (!converted) FAIL(converted.error());
  TitleArtFiles art;
  art.manifest.converters[std::string(Content::kTitleImageConverterName)] =
      Content::kTitleImageConverterVersion;
  for (Extract::ConvertedImage& image : *converted) {
    art.manifest.outputs.push_back(image.output);
    for (Content::ImageFile& file : image.files) {
      art.files.push_back({.name = image.location.directory + "/" + file.name,
                           .bytes = std::move(file.bytes)});
    }
  }
  std::ranges::sort(art.manifest.outputs, {}, &Content::ConversionOutput::id);
  return art;
}

}  // namespace VS::test_support
