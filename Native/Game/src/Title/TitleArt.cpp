#include "Title/TitleArt.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TitleImages.hpp"

namespace VS::Title {
namespace {

using Content::TitleImagePart;

struct ImagePart {
  Image image;
  std::string_view id;
  TitleImagePart part;
};

constexpr std::array kParts{
    ImagePart{Image::kSaveUiPageZero, "image.title.save-menu-ui-0",
              TitleImagePart::kPixels},
    ImagePart{Image::kSaveUiPageOne, "image.title.save-menu-ui-1",
              TitleImagePart::kPixels},
    ImagePart{Image::kSaveFontPageZero, "image.title.save-menu-font-0",
              TitleImagePart::kModule},
    ImagePart{Image::kSaveFontPageOne, "image.title.save-menu-font-1",
              TitleImagePart::kModule},
    ImagePart{Image::kDebugFont, "image.title.debug-font",
              TitleImagePart::kModule},
    ImagePart{Image::kSaveBackgroundPalette, "image.title.save-menu-background",
              TitleImagePart::kPalettes},
    ImagePart{Image::kSaveBackgroundPixels, "image.title.save-menu-background",
              TitleImagePart::kPixels},
    ImagePart{Image::kPublisherPalette, "image.title.publisher",
              TitleImagePart::kPalettes},
    ImagePart{Image::kPublisherPixels, "image.title.publisher",
              TitleImagePart::kPixels},
    ImagePart{Image::kDeveloperLogo, "image.title.developer",
              TitleImagePart::kModule},
    ImagePart{Image::kTitleBackground, "image.title.background",
              TitleImagePart::kPixels},
    ImagePart{Image::kMenuStrip, "image.title.menu-strip",
              TitleImagePart::kPixels},
    ImagePart{Image::kCopyright, "image.title.copyright",
              TitleImagePart::kPixels},
};

const ImagePart* PartOf(Image image) noexcept {
  for (const ImagePart& part : kParts) {
    if (part.image == image) return &part;
  }
  return nullptr;
}

}  // namespace

TitleImageLoader ManifestTitleImageLoader(
    const Content::ConversionManifest& manifest,
    Content::ImageFileReader files) {
  return [&manifest, files = std::move(files)](std::string_view id)
             -> std::expected<Content::NativeImage, std::string> {
    auto document = Content::LoadConvertedImageById(manifest, id, files);
    if (!document) return std::unexpected(document.error());
    return std::move(document->image);
  };
}

TitleImageLoader StoreTitleImageLoader() {
  return [](std::string_view id)
             -> std::expected<Content::NativeImage, std::string> {
    const auto* store = Content::DataStore::Get();
    const auto* manifest = store != nullptr ? store->Conversions() : nullptr;
    if (manifest == nullptr) {
      return std::unexpected(
          "no extracted-data store with converted images is open");
    }
    auto document =
        Content::LoadConvertedImageById(store->Root(), *manifest, id);
    if (!document) return std::unexpected(document.error());
    return std::move(document->image);
  };
}

std::string_view TitleImageIdOf(Image image) noexcept {
  const ImagePart* const part = PartOf(image);
  return part != nullptr ? part->id : std::string_view{};
}

TitleArt::TitleArt(TitleImageLoader load) : load_(std::move(load)) {}

std::expected<std::span<const std::uint16_t>, std::string> TitleArt::Words(
    Image image) {
  if (const auto found = words_.find(image); found != words_.end()) {
    return std::span<const std::uint16_t>(found->second);
  }
  const ImagePart* const part = PartOf(image);
  const Content::TitleImageIdentity* const identity =
      part != nullptr ? Content::TitleImageById(part->id) : nullptr;
  if (identity == nullptr) {
    return std::unexpected(std::format("title image {} has no content id",
                                       static_cast<int>(image)));
  }
  if (!load_) {
    return std::unexpected(
        std::format("title image {} refused: no image loader", part->id));
  }
  auto loaded = load_(part->id);
  if (!loaded) {
    return std::unexpected(
        std::format("title image {} refused: {}", part->id, loaded.error()));
  }
  if (auto valid = Content::CheckTitleImage(*identity, *loaded); !valid) {
    return std::unexpected(
        std::format("title image {} refused: {}", part->id, valid.error()));
  }
  const auto& words = words_[image] =
      Content::TitleImageWords(*identity, *loaded, part->part);
  return std::span<const std::uint16_t>(words);
}

std::expected<std::span<const std::uint16_t>, std::string>
TitleArt::UploadWords(Image image, const Render::ScreenRect& area) {
  auto words = Words(image);
  if (!words) return words;
  const std::size_t halfwords = area.width > 0 && area.height > 0
                                    ? static_cast<std::size_t>(area.width) *
                                          static_cast<std::size_t>(area.height)
                                    : 0;
  if (words->size() != halfwords) {
    return std::unexpected(std::format(
        "title image {} refused: it holds {} halfwords; the {}x{} area at "
        "({}, {}) needs {}",
        TitleImageIdOf(image), words->size(), area.width, area.height, area.x,
        area.y, halfwords));
  }
  return words;
}

void TitleArt::Release() { words_.clear(); }

}  // namespace VS::Title
