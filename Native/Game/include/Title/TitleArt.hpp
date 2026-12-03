#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Title/TitleMenu.hpp"

// The title's images as native content (Content/TitleImages.hpp, #62, #498):
// each Image is a part of one converted image the title loads by id, and its
// halfwords are the ones the module held. A missing or malformed image
// refuses its upload with an error naming the image.
namespace VS::Title {

// The converted image with `id`.
using TitleImageLoader =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::function<std::expected<Content::NativeImage, std::string>(
        std::string_view id)>;

// Loads images from `manifest`'s outputs through `files`, which read paths
// under the data root; both must outlive the loader.
[[nodiscard]] TitleImageLoader ManifestTitleImageLoader(
    const Content::ConversionManifest& manifest,
    Content::ImageFileReader files);
// Loads images from the open extracted-data store.
[[nodiscard]] TitleImageLoader StoreTitleImageLoader();

// The content id `image` is part of.
[[nodiscard]] std::string_view TitleImageIdOf(Image image) noexcept;

class TitleArt {
 public:
  explicit TitleArt(TitleImageLoader load);

  // `image`'s halfwords as the title uploads them, after checking the image
  // against the registry.
  [[nodiscard]] std::expected<std::span<const std::uint16_t>, std::string>
  Words(Image image);
  // Words(image) when it fills `area` exactly.
  [[nodiscard]] std::expected<std::span<const std::uint16_t>, std::string>
  UploadWords(Image image, const Render::ScreenRect& area);
  // Drops the loaded images.
  void Release();

 private:
  TitleImageLoader load_;
  std::map<Image, std::vector<std::uint16_t>> words_;
};

}  // namespace VS::Title
