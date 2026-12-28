#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeImage.hpp"

// The images of the title module (TITLE\TITLE.PRG, #62, #498), converted by
// the title-png converter (ASSET_PIPELINE.md §6.4.3) to native images under
// textures\title. The registry gives each image its id, the byte its source
// starts at, its layout there and the VRAM rectangles the title uploads it
// to; the title loads the images by id and uploads the same halfwords the
// module held. Most images are indexed pixels with their palettes before or
// after them; the save menu's UI pages carry no palette of their own, so
// their PNGs preview a save-font palette. The title background is one
// run-length encoded run that decodes to the 544x512 background and the
// 544x64 menu strip below it.
namespace VS::Content {

inline constexpr std::string_view kTitleImageConverterName = "title-png";
inline constexpr std::uint32_t kTitleImageConverterVersion = 2;
inline constexpr std::string_view kTitlePrimaryFont{
    "image.title.save-menu-primary-font",
};
inline constexpr std::string_view kTitleSecondaryFont{
    "image.title.save-menu-secondary-font",
};
inline constexpr std::string_view kTitleSaveIcons{
    "image.title.save-menu-icons",
};
inline constexpr std::string_view kTitleSaveLabels{
    "image.title.save-menu-labels",
};
inline constexpr std::string_view kTitleImageSource = "TITLE/TITLE.PRG";
inline constexpr std::string_view kTitleImageDirectory = "textures/title";
// The encoded background: its words and the 544x576 halfwords they decode
// to.
inline constexpr std::size_t kTitleBackgroundOffset = 0xE2D4;
inline constexpr std::size_t kTitleBackgroundEncodedWords = 55733;
inline constexpr std::size_t kTitleBackgroundDecodedHalfwords = 313344;

// Where an image's halfwords are in the module.
enum class TitleImageLayout : std::uint8_t {
  kPalettesThenPixels,
  kPixelsThenPalettes,
  // Indexed pixels drawn with another image's palette.
  kPixelsOnly,
  kDirect,
  // Direct pixels inside the decoded background run.
  kEncodedDirect,
};

struct TitleImageIdentity {
  std::string_view id;  // e.g. image.title.publisher
  std::string_view stem;
  std::string_view display_name;
  std::size_t offset = 0;  // the byte the source starts at in TITLE.PRG
  TitleImageLayout layout = TitleImageLayout::kDirect;
  ImageDepth depth = ImageDepth::kDirect16;
  std::uint32_t width = 0;  // pixels
  std::uint32_t height = 0;
  std::size_t palettes = 0;          // palette rows the source holds
  std::size_t decoded_start = 0;     // kEncodedDirect: its first halfword
  std::string_view preview_image{};  // kPixelsOnly: the palette's image
  std::uint32_t preview_row = 0;
  std::string_view placement;  // the VRAM rectangles the title uploads
};

// The parts of an image's halfwords.
enum class TitleImagePart : std::uint8_t {
  kPixels,
  kPalettes,
  // Every halfword in module order (the decoded pixels for kEncodedDirect).
  kModule,
};

// Every title image, in module order.
[[nodiscard]] std::span<const TitleImageIdentity> TitleImages();
// The images `source` holds; 0 when it is not the title module.
[[nodiscard]] std::size_t TitleImageCount(std::string_view source);
// Null when no title image has `id`.
[[nodiscard]] const TitleImageIdentity* TitleImageById(std::string_view id);
// The halfwords an image's source spans in the module; for kEncodedDirect,
// in the decoded run.
[[nodiscard]] std::size_t TitleImageSourceHalfwords(
    const TitleImageIdentity& identity) noexcept;

// _copyTitleBgData's run-length decoding: each control word holds a count of
// zero words (low half) and of literal words (high half), each word two
// halfwords. Returns the halfwords written, or nothing when the encoding
// overruns `out` or ends inside a literal run.
[[nodiscard]] std::optional<std::size_t> DecodeTitleBackground(
    std::span<const std::uint32_t> encoded, std::span<std::uint16_t> out);
// The decoded background run of the title module `module`; the encoding must
// fill kTitleBackgroundDecodedHalfwords exactly.
[[nodiscard]] std::expected<std::vector<std::uint16_t>, std::string>
DecodeTitleBackgroundOf(std::span<const std::byte> module);

// The native image `identity` names in the title module `module`, with the
// palette its preview names for kPixelsOnly.
[[nodiscard]] std::expected<NativeImage, std::string> TitleImageFromModule(
    const TitleImageIdentity& identity, std::span<const std::byte> module);
// Whether `image` has the depth, size and palette rows of `identity`; the
// error names the image and what differs.
[[nodiscard]] std::expected<void, std::string> CheckTitleImage(
    const TitleImageIdentity& identity, const NativeImage& image);
// `part` of `image`'s halfwords as the module holds them. `image` must pass
// CheckTitleImage.
[[nodiscard]] std::vector<std::uint16_t> TitleImageWords(
    const TitleImageIdentity& identity, const NativeImage& image,
    TitleImagePart part);

}  // namespace VS::Content
