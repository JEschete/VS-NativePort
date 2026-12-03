#include "Content/TitleImages.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"

namespace VS::Content {
namespace {

constexpr std::size_t kHalfwordBytes = 2;
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfwordsPerWord = 2;
constexpr std::uint32_t kHalfwordMask = 0xFFFF;
constexpr unsigned kRunControlBits = 16;
constexpr unsigned kByteBits = 8;
constexpr std::size_t kBackgroundHalfwords = std::size_t{544} * 512;
constexpr std::string_view kSaveFontPageOne = "image.title.save-menu-font-1";
// The menus' cursor and frame palette: CLUT (896, 223), save-font page 1's
// palette 12 (Menu\Framework.cpp kCursorClut, kClutRow).
constexpr std::uint32_t kMenuUiPalette = 12;

using enum TitleImageLayout;

constexpr std::array kImages{
    TitleImageIdentity{
        .id = "image.title.publisher",
        .stem = "publisher",
        .display_name = "Publisher logo",
        .offset = 0xA70C,
        .layout = kPalettesThenPixels,
        .depth = ImageDepth::kIndexed4,
        .width = 256,
        .height = 48,
        .palettes = 1,
        .placement = "palette to VRAM (320,64) 16x1, pixels to (320,0) 64x48"},
    TitleImageIdentity{.id = "image.title.developer",
                       .stem = "developer",
                       .display_name = "Developer logo",
                       .offset = 0xBF2C,
                       .layout = kPixelsThenPalettes,
                       .depth = ImageDepth::kIndexed4,
                       .width = 128,
                       .height = 13,
                       .palettes = 2,
                       .placement = "pixels and palette row to VRAM (0,240) "
                                    "32x14; sprite CLUT (0,253)"},
    TitleImageIdentity{
        .id = "image.title.background",
        .stem = "background",
        .display_name = "Title screen background",
        .offset = kTitleBackgroundOffset,
        .layout = kEncodedDirect,
        .width = 544,
        .height = 512,
        .decoded_start = 0,
        .placement = "decoded halfwords 0-278527 to VRAM (480,0) 544x512"},
    TitleImageIdentity{
        .id = "image.title.menu-strip",
        .stem = "menu-strip",
        .display_name = "Title menu strip",
        .offset = kTitleBackgroundOffset,
        .layout = kEncodedDirect,
        .width = 544,
        .height = 64,
        .decoded_start = kBackgroundHalfwords,
        .placement = "decoded halfwords 278528-313343 to VRAM (0,448) 544x64"},
    TitleImageIdentity{
        .id = "image.title.copyright",
        .stem = "copyright",
        .display_name = "Title copyright notice",
        .offset = 0x449A8,
        .layout = kDirect,
        .width = 180,
        .height = 24,
        .placement = "blended into the capture of VRAM (678,376) 180x24"},
    TitleImageIdentity{
        .id = "image.title.save-menu-font-0",
        .stem = "save-menu-font-0",
        .display_name = "Save menu font page 0",
        .offset = 0x46B68,
        .layout = kPixelsThenPalettes,
        .depth = ImageDepth::kIndexed4,
        .width = 256,
        .height = 220,
        .palettes = 16,
        .placement = "pixels and palettes to VRAM (832,0) 64x224"},
    TitleImageIdentity{
        .id = kSaveFontPageOne,
        .stem = "save-menu-font-1",
        .display_name = "Save menu font page 1",
        .offset = 0x4DB68,
        .layout = kPixelsThenPalettes,
        .depth = ImageDepth::kIndexed4,
        .width = 256,
        .height = 220,
        .palettes = 16,
        .placement = "pixels and palettes to VRAM (896,0) 64x224"},
    TitleImageIdentity{
        .id = "image.title.debug-font",
        .stem = "debug-font",
        .display_name = "Debug font",
        .offset = 0x54B68,
        .layout = kPixelsThenPalettes,
        .depth = ImageDepth::kIndexed4,
        .width = 256,
        .height = 154,
        .palettes = 16,
        .placement = "pixels and palettes to VRAM (960,66) 64x158"},
    TitleImageIdentity{.id = "image.title.save-menu-ui-0",
                       .stem = "save-menu-ui-0",
                       .display_name = "Save menu UI page 0",
                       .offset = 0x59A68,
                       .layout = kPixelsOnly,
                       .depth = ImageDepth::kIndexed4,
                       .width = 256,
                       .height = 224,
                       .preview_image = kSaveFontPageOne,
                       .preview_row = kMenuUiPalette,
                       .placement = "pixels to VRAM (768,0) 64x224"},
    TitleImageIdentity{.id = "image.title.save-menu-ui-1",
                       .stem = "save-menu-ui-1",
                       .display_name = "Save menu UI page 1",
                       .offset = 0x60A68,
                       .layout = kPixelsOnly,
                       .depth = ImageDepth::kIndexed4,
                       .width = 256,
                       .height = 256,
                       .preview_image = kSaveFontPageOne,
                       .preview_row = kMenuUiPalette,
                       .placement = "pixels to VRAM (448,256) 64x256"},
    TitleImageIdentity{
        .id = "image.title.save-menu-background",
        .stem = "save-menu-background",
        .display_name = "Save menu background",
        .offset = 0x68A68,
        .layout = kPalettesThenPixels,
        .depth = ImageDepth::kIndexed8,
        .width = 192,
        .height = 240,
        .palettes = 1,
        .placement = "palette to VRAM (768,227) 256x1, pixels to (672,256) "
                     "96x240"},
};

std::size_t PixelHalfwords(const TitleImageIdentity& identity) noexcept {
  return static_cast<std::size_t>(identity.width) * identity.height /
         PixelsPerHalfword(identity.depth);
}

std::size_t PaletteHalfwords(const TitleImageIdentity& identity) noexcept {
  return identity.palettes * PaletteCapacity(identity.depth);
}

std::uint16_t HalfwordAt(std::span<const std::byte> bytes, std::size_t offset) {
  return static_cast<std::uint16_t>(
      std::to_integer<unsigned>(bytes[offset]) |
      (std::to_integer<unsigned>(bytes[offset + 1]) << kByteBits));
}

std::vector<std::uint16_t> HalfwordsAt(std::span<const std::byte> bytes,
                                       std::size_t offset, std::size_t count) {
  std::vector<std::uint16_t> words(count);
  for (std::size_t index = 0; index < count; ++index) {
    words[index] = HalfwordAt(bytes, offset + (index * kHalfwordBytes));
  }
  return words;
}

// `count` palettes of `entries` halfwords each.
std::vector<std::vector<std::uint16_t>> PalettesOf(
    std::span<const std::uint16_t> words, std::size_t count,
    std::size_t entries) {
  std::vector<std::vector<std::uint16_t>> palettes;
  for (std::size_t row = 0; row < count; ++row) {
    const auto first = words.subspan(row * entries, entries);
    palettes.emplace_back(first.begin(), first.end());
  }
  return palettes;
}

std::vector<std::uint8_t> IndicesOf(std::span<const std::uint16_t> words,
                                    ImageDepth depth) {
  const std::uint32_t per_halfword = PixelsPerHalfword(depth);
  const std::uint32_t bits = BitsPerPixel(depth);
  const unsigned mask = (1U << bits) - 1U;
  std::vector<std::uint8_t> indices;
  indices.reserve(words.size() * per_halfword);
  for (const std::uint16_t word : words) {
    for (std::uint32_t pixel = 0; pixel < per_halfword; ++pixel) {
      indices.push_back(
          static_cast<std::uint8_t>((unsigned{word} >> (pixel * bits)) & mask));
    }
  }
  return indices;
}

std::expected<std::vector<std::uint16_t>, std::string> ModuleWords(
    const TitleImageIdentity& identity, std::span<const std::byte> module) {
  const std::size_t bytes =
      TitleImageSourceHalfwords(identity) * kHalfwordBytes;
  if (identity.offset > module.size() ||
      bytes > module.size() - identity.offset) {
    return std::unexpected(std::format(
        "{}: {} bytes at {:#x} run past the end of {} ({} bytes)", identity.id,
        bytes, identity.offset, kTitleImageSource, module.size()));
  }
  return HalfwordsAt(module, identity.offset,
                     TitleImageSourceHalfwords(identity));
}

}  // namespace

std::span<const TitleImageIdentity> TitleImages() { return kImages; }

std::size_t TitleImageCount(std::string_view source) {
  return source == kTitleImageSource ? kImages.size() : 0;
}

const TitleImageIdentity* TitleImageById(std::string_view id) {
  const auto found = std::ranges::find(kImages, id, &TitleImageIdentity::id);
  return found == kImages.end() ? nullptr : &*found;
}

std::size_t TitleImageSourceHalfwords(
    const TitleImageIdentity& identity) noexcept {
  switch (identity.layout) {
    case kPalettesThenPixels:
    case kPixelsThenPalettes:
      return PaletteHalfwords(identity) + PixelHalfwords(identity);
    case kPixelsOnly:
    case kDirect:
    case kEncodedDirect:
      return PixelHalfwords(identity);
  }
  return 0;
}

std::optional<std::size_t> DecodeTitleBackground(
    std::span<const std::uint32_t> encoded, std::span<std::uint16_t> out) {
  const std::size_t capacity = out.size() / kHalfwordsPerWord;
  std::size_t read = 0;
  std::size_t written = 0;
  while (read < encoded.size()) {
    const std::uint32_t control = encoded[read++];
    const std::size_t zeros = control & kHalfwordMask;
    const std::size_t literals = control >> kRunControlBits;
    if (zeros + literals > capacity - written ||
        literals > encoded.size() - read) {
      return std::nullopt;
    }
    std::fill_n(out.subspan(written * kHalfwordsPerWord).begin(),
                zeros * kHalfwordsPerWord, std::uint16_t{0});
    written += zeros;
    for (const std::uint32_t word : encoded.subspan(read, literals)) {
      out[written * kHalfwordsPerWord] =
          static_cast<std::uint16_t>(word & kHalfwordMask);
      out[(written * kHalfwordsPerWord) + 1] =
          static_cast<std::uint16_t>(word >> kRunControlBits);
      ++written;
    }
    read += literals;
  }
  return written * kHalfwordsPerWord;
}

std::expected<std::vector<std::uint16_t>, std::string> DecodeTitleBackgroundOf(
    std::span<const std::byte> module) {
  constexpr std::size_t kEncodedBytes =
      kTitleBackgroundEncodedWords * kWordBytes;
  if (kTitleBackgroundOffset > module.size() ||
      kEncodedBytes > module.size() - kTitleBackgroundOffset) {
    return std::unexpected(std::format(
        "the title background's {} encoded bytes at {:#x} run past the end of "
        "{} ({} bytes)",
        kEncodedBytes, kTitleBackgroundOffset, kTitleImageSource,
        module.size()));
  }
  std::vector<std::uint32_t> encoded(kTitleBackgroundEncodedWords);
  for (std::size_t index = 0; index < encoded.size(); ++index) {
    const std::size_t at = kTitleBackgroundOffset + (index * kWordBytes);
    encoded[index] = HalfwordAt(module, at) |
                     (std::uint32_t{HalfwordAt(module, at + kHalfwordBytes)}
                      << kRunControlBits);
  }
  std::vector<std::uint16_t> decoded(kTitleBackgroundDecodedHalfwords);
  const auto written = DecodeTitleBackground(encoded, decoded);
  if (!written) {
    return std::unexpected(
        "the title background's encoding overruns its 544x576 image");
  }
  if (*written != decoded.size()) {
    return std::unexpected(
        std::format("the title background decodes to {} halfwords; its "
                    "544x576 image holds {}",
                    *written, decoded.size()));
  }
  return decoded;
}

std::expected<NativeImage, std::string> TitleImageFromModule(
    const TitleImageIdentity& identity, std::span<const std::byte> module) {
  NativeImage image{.depth = identity.depth,
                    .width = identity.width,
                    .height = identity.height,
                    .indices = {},
                    .texels = {},
                    .palettes = {}};
  if (identity.layout == kEncodedDirect) {
    auto decoded = DecodeTitleBackgroundOf(module);
    if (!decoded) return std::unexpected(decoded.error());
    const auto first = std::span(*decoded).subspan(identity.decoded_start,
                                                   PixelHalfwords(identity));
    image.texels.assign(first.begin(), first.end());
    return image;
  }
  auto words = ModuleWords(identity, module);
  if (!words) return std::unexpected(words.error());
  const std::span<const std::uint16_t> all(*words);
  const std::size_t entries = PaletteCapacity(identity.depth);
  switch (identity.layout) {
    case kDirect:
      image.texels = std::move(*words);
      break;
    case kPalettesThenPixels:
      image.palettes = PalettesOf(all, identity.palettes, entries);
      image.indices =
          IndicesOf(all.subspan(PaletteHalfwords(identity)), identity.depth);
      break;
    case kPixelsThenPalettes:
      image.indices =
          IndicesOf(all.first(PixelHalfwords(identity)), identity.depth);
      image.palettes = PalettesOf(all.subspan(PixelHalfwords(identity)),
                                  identity.palettes, entries);
      break;
    case kPixelsOnly: {
      const TitleImageIdentity* const owner =
          TitleImageById(identity.preview_image);
      if (owner == nullptr || owner->layout == kPixelsOnly) {
        return std::unexpected(
            std::format("{}: its preview palette image {} has no palettes",
                        identity.id, identity.preview_image));
      }
      auto palette_image = TitleImageFromModule(*owner, module);
      if (!palette_image) return std::unexpected(palette_image.error());
      image.palettes = {palette_image->palettes.at(identity.preview_row)};
      image.indices = IndicesOf(all, identity.depth);
      break;
    }
    case kEncodedDirect:
      break;
  }
  if (auto valid = CheckTitleImage(identity, image); !valid) {
    return std::unexpected(valid.error());
  }
  return image;
}

std::expected<void, std::string> CheckTitleImage(
    const TitleImageIdentity& identity, const NativeImage& image) {
  if (auto valid = ValidateImage(image); !valid) {
    return std::unexpected(std::format("{}: {}", identity.id, valid.error()));
  }
  const bool indexed = IsIndexed(identity.depth);
  const std::size_t rows =
      identity.layout == kPixelsOnly ? 1 : identity.palettes;
  const std::size_t entries = indexed ? PaletteCapacity(identity.depth) : 0;
  if (image.depth != identity.depth || image.width != identity.width ||
      image.height != identity.height || image.palettes.size() != rows ||
      (indexed && image.PaletteEntries() != entries)) {
    return std::unexpected(std::format(
        "{}: the title draws a {}-bit {}x{} image with {} palettes of {} "
        "entries; this one is {}-bit {}x{} with {} palettes of {}",
        identity.id, static_cast<int>(identity.depth), identity.width,
        identity.height, rows, entries, static_cast<int>(image.depth),
        image.width, image.height, image.palettes.size(),
        image.palettes.empty() ? 0 : image.PaletteEntries()));
  }
  return {};
}

std::vector<std::uint16_t> TitleImageWords(const TitleImageIdentity& identity,
                                           const NativeImage& image,
                                           TitleImagePart part) {
  switch (part) {
    case TitleImagePart::kPixels:
      return PackedWords(image);
    case TitleImagePart::kPalettes:
      return PaletteWords(image);
    case TitleImagePart::kModule:
      break;
  }
  std::vector<std::uint16_t> pixels = PackedWords(image);
  switch (identity.layout) {
    case kPalettesThenPixels: {
      std::vector<std::uint16_t> words = PaletteWords(image);
      words.insert(words.end(), pixels.begin(), pixels.end());
      return words;
    }
    case kPixelsThenPalettes: {
      const std::vector<std::uint16_t> palettes = PaletteWords(image);
      pixels.insert(pixels.end(), palettes.begin(), palettes.end());
      return pixels;
    }
    case kPixelsOnly:
    case kDirect:
    case kEncodedDirect:
      break;
  }
  return pixels;
}

}  // namespace VS::Content
