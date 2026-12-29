#include "Render/ModelReference.hpp"

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <span>

namespace VS::Render {
namespace {
constexpr int kQuadCorners = kModelPolygonCorners;
constexpr int kCoordinateBits = 16;
constexpr std::uint32_t kFlatTriangleCommand = 0x24;
constexpr std::uint32_t kGouraudTriangleCommand = 0x34;
constexpr std::uint32_t kBlendModeMask = 0x60;
constexpr std::uint32_t kSemiTransparencyFlag = 0x10;
constexpr std::size_t kFlatVertexWords = 2;
constexpr std::size_t kGouraudVertexWords = 3;
constexpr std::size_t kClutPacketWord = 3;
constexpr std::size_t kFlatPagePacketWord = 5;
constexpr std::size_t kGouraudPagePacketWord = 6;

constexpr std::uint32_t kColorMask = 0xFFFFFF;
constexpr int kCommandShift = 3 * CHAR_BIT;
constexpr std::uint32_t kQuadCommandFlag = 8;
constexpr std::uint32_t kSemiTransparentCommandFlag = 2;
}  // namespace

ModelPaletteRows ModelPacketQueue::Bind(ModelSurface surface) {
  constexpr std::uint32_t kPulsedClutOffset = 0x480;
  surface_ = surface;
  return {surface.palette, surface.palette + kPulsedClutOffset};
}

ModelDrawStatus ModelPacketQueue::Write(
    const ProjectedModelFace& polygon,
    const std::array<std::int32_t, kQuadCorners>& screen, std::uint32_t depth) {
  const std::size_t vertex_words =
      polygon.colored ? kGouraudVertexWords : kFlatVertexWords;
  const std::size_t words =
      (polygon.colored ? 1 : 2) +
      static_cast<std::size_t>(polygon.corners) * vertex_words;
  std::array<std::uint32_t, kModelPacketWords> packet{};
  const std::uint32_t page =
      surface_.texture_page | (polygon.flags & kBlendModeMask);
  for (std::size_t corner = 0;
       corner < static_cast<std::size_t>(polygon.corners); ++corner) {
    const std::size_t xy_word = 2 + corner * vertex_words;
    packet.at(xy_word) = static_cast<std::uint32_t>(screen.at(corner));
    packet.at(xy_word + 1) = static_cast<std::uint16_t>(
        polygon.uvs.at(corner) +
        (std::uint32_t{surface_.texture_v} << CHAR_BIT));
    if (polygon.colored) {
      const std::uint32_t color =
          polygon.uniform_color ? polygon.tint : polygon.colors.at(corner);
      packet.at(xy_word - 1) = color & kColorMask;
    }
  }
  const std::uint32_t command =
      (polygon.colored ? kGouraudTriangleCommand : kFlatTriangleCommand) |
      (polygon.corners == kQuadCorners ? kQuadCommandFlag : 0) |
      ((polygon.flags & kSemiTransparencyFlag) != 0
           ? kSemiTransparentCommandFlag
           : 0);
  if (!polygon.colored) packet[1] = polygon.tint & kColorMask;
  packet[1] |= command << kCommandShift;
  packet[kClutPacketWord] |= polygon.palette << kCoordinateBits;
  packet.at(polygon.colored ? kGouraudPagePacketWord : kFlatPagePacketWord) |=
      page << kCoordinateBits;
  return Emit(std::span(packet).first(words), depth)
             ? ModelDrawStatus::kDrawn
             : ModelDrawStatus::kBufferFull;
}
}  // namespace VS::Render
