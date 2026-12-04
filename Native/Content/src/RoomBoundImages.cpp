// The derived preview images of a room's texture bindings (RoomGeometry.hpp).
#include <lodepng.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"

namespace VS::Content {
namespace {

// A page TIM's 16-bit words each hold four 4-bit texels, the first in the low
// bits; a PNG row holds two per byte, the first in the high bits.
constexpr unsigned kIndexBits = 4;
constexpr std::uint32_t kTexelsPerWord = 4;
constexpr std::uint16_t kTexelMask = 0xF;

std::expected<TimFile, std::string> ZoneTim(const ZndFile& zone,
                                            std::uint32_t index) {
  if (!zone.textures || index >= zone.textures->size()) {
    return std::unexpected(std::format("the zone has no texture {}", index));
  }
  auto decoded = DecodeTim(zone.textures->at(index));
  if (!decoded) {
    return std::unexpected(
        std::format("zone texture {}: {}", index, decoded.error().message));
  }
  return std::move(decoded->tim);
}

std::expected<void, std::string> SetPalette(LodePNGColorMode& mode,
                                            const TimBlock& palette,
                                            const RoomPaletteBinding& binding) {
  mode.colortype = LCT_PALETTE;
  mode.bitdepth = kIndexBits;
  lodepng_palette_clear(&mode);
  for (std::uint32_t entry = 0; entry < kRoomPaletteColors; ++entry) {
    const std::size_t at =
        (std::size_t{binding.row} * palette.rect.width) + binding.first + entry;
    const ImageColor color = ColorOfWord(palette.words.at(at));
    if (lodepng_palette_add(&mode, color.red, color.green, color.blue,
                            color.alpha) != 0) {
      return std::unexpected("cannot build the PNG palette");
    }
  }
  return {};
}

// The page's texels, two to a byte, row by row.
std::vector<unsigned char> PackedTexels(const TimBlock& page) {
  std::vector<unsigned char> raw;
  raw.reserve(page.words.size() * 2);
  for (const std::uint16_t word : page.words) {
    for (std::uint32_t pair = 0; pair < kTexelsPerWord; pair += 2) {
      const unsigned first = (word >> (pair * kIndexBits)) & kTexelMask;
      const unsigned second = (word >> ((pair + 1) * kIndexBits)) & kTexelMask;
      raw.push_back(static_cast<unsigned char>((first << kIndexBits) | second));
    }
  }
  return raw;
}

}  // namespace

std::expected<std::vector<std::byte>, std::string> RoomBoundImagePng(
    const ZndFile& zone, std::uint32_t image, std::uint16_t clut) {
  const std::string name = RoomBoundImageName(image, clut);
  auto textures = RoomZoneTexturesOf(zone);
  if (!textures) {
    return std::unexpected(std::format("{}: {}", name, textures.error()));
  }
  auto binding = RoomPaletteOf(clut, *textures);
  if (!binding) {
    return std::unexpected(std::format("{}: {}", name, binding.error()));
  }
  auto page = ZoneTim(zone, image);
  if (!page) return std::unexpected(std::format("{}: {}", name, page.error()));
  auto palette = ZoneTim(zone, binding->image);
  if (!palette) {
    return std::unexpected(std::format("{}: {}", name, palette.error()));
  }
  lodepng::State state;
  for (LodePNGColorMode* mode : {&state.info_raw, &state.info_png.color}) {
    if (auto set = SetPalette(*mode, palette->image, *binding); !set) {
      return std::unexpected(std::format("{}: {}", name, set.error()));
    }
  }
  state.encoder.auto_convert = 0;
  state.encoder.add_id = 0;
  const TimRect& rect = page->image.rect;
  std::vector<unsigned char> png;
  if (const unsigned error = lodepng::encode(
          png, PackedTexels(page->image), unsigned{rect.width} * kTexelsPerWord,
          unsigned{rect.height}, state);
      error != 0) {
    return std::unexpected(std::format("{}: cannot encode the PNG: {}", name,
                                       lodepng_error_text(error)));
  }
  std::vector<std::byte> bytes(png.size());
  std::ranges::transform(png, bytes.begin(),
                         [](unsigned char value) { return std::byte{value}; });
  return bytes;
}

}  // namespace VS::Content
