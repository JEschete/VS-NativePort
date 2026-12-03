#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Content/EndingArt.hpp"
#include "Content/NativeImage.hpp"

namespace VS::test_support {
using StaffRollImageMap =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::string, Content::NativeImage, std::less<>>;

// A staff-roll image of the size and depth its VRAM rectangles take: every
// pixel `index`, every color `color`.
[[nodiscard]] inline Content::NativeImage BlankStaffRollImage(
    const Content::EndingArtIdentity& art, std::uint8_t index = 1,
    std::uint16_t color = 0x1234) {
  const Content::TimRect& clut = *art.origin.clut;
  Content::NativeImage image;
  image.depth = art.depth;
  image.width = art.origin.image.width * Content::PixelsPerHalfword(art.depth);
  image.height = art.origin.image.height;
  image.indices.assign(std::size_t{image.width} * image.height, index);
  image.palettes.assign(clut.height,
                        std::vector<std::uint16_t>(clut.width, color));
  return image;
}

// Every staff-roll image, blank, by id.
[[nodiscard]] inline StaffRollImageMap BlankStaffRollImages() {
  StaffRollImageMap images;
  for (const auto& art : Content::EndingArtImages()) {
    images.emplace(art.id, BlankStaffRollImage(art));
  }
  return images;
}
}  // namespace VS::test_support
