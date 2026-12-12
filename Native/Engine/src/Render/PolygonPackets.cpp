// Hand-maintained (tools/port/owned.csv).
#include "Render/PolygonPackets.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Core/Log.hpp"

namespace VS::Render {
namespace {
constexpr std::uint32_t kPolygonCommand = 0x20;
constexpr std::uint32_t kGouraudFlag = 0x10;
constexpr std::uint32_t kQuadFlag = 0x08;
constexpr std::uint32_t kTexturedFlag = 0x04;
constexpr std::uint32_t kSemiTransparentFlag = 0x02;
constexpr std::uint32_t kRawTextureFlag = 0x01;
constexpr int kCommandShift = 24;
constexpr int kHalfwordShift = 16;
constexpr int kByteShift = 8;
constexpr std::uint32_t kDrawModeCommand = 0xE1000000;
constexpr std::uint32_t kDrawModePageMask = 0x1FF;
constexpr std::uint32_t kDitherFlag = 0x200;
// Tag, draw mode, command, four positions, three more colours and four
// texture words.
constexpr std::size_t kMaxPolygonPacketWords = 14;

std::uint32_t Color(const DrawCorner& corner) {
  return std::uint32_t{corner.red} |
         (std::uint32_t{corner.green} << kByteShift) |
         (std::uint32_t{corner.blue} << kHalfwordShift);
}

std::uint32_t CommandWord(const DrawPolygon& polygon) {
  const DrawMaterial& material = polygon.material;
  std::uint32_t command = kPolygonCommand;
  if (material.gouraud) command |= kGouraudFlag;
  if (polygon.corner_count == kDrawQuadCorners) command |= kQuadFlag;
  if (material.textured) command |= kTexturedFlag;
  if (material.semi_transparent) command |= kSemiTransparentFlag;
  if (material.raw_texture) command |= kRawTextureFlag;
  return (command << kCommandShift) | Color(polygon.corners[0]);
}

std::uint32_t TextureWord(const DrawPolygon& polygon, std::size_t corner) {
  const DrawCorner& point = polygon.corners[corner];
  std::uint32_t high = 0;
  if (corner == 0) {
    high = polygon.material.palette.word;
  } else if (corner == 1) {
    high = polygon.material.page.word;
  }
  return std::uint32_t{point.u} | (std::uint32_t{point.v} << kByteShift) |
         (high << kHalfwordShift);
}
}  // namespace

bool QueuePolygon(PacketQueue& queue, const DrawPolygon& polygon,
                  const std::optional<DrawModeSetting>& mode) {
  if (!polygon.HasValidCornerCount()) return false;
  if (polygon.material.native_texture) {
    Core::LogError("render",
                   "polygon packet refused: native textures require typed "
                   "drawing");
    return false;
  }
  std::array<std::uint32_t, kMaxPolygonPacketWords> packet{};
  std::size_t words = 1;
  if (mode) {
    packet[words++] = kDrawModeCommand |
                      (std::uint32_t{mode->page.word} & kDrawModePageMask) |
                      (mode->dither ? kDitherFlag : 0);
  }
  packet[words++] = CommandWord(polygon);
  for (std::size_t corner = 0; corner < polygon.corner_count; ++corner) {
    const DrawCorner& point = polygon.corners[corner];
    if (polygon.material.gouraud && corner > 0) packet[words++] = Color(point);
    packet[words++] =
        std::uint32_t{static_cast<std::uint16_t>(point.x)} |
        (std::uint32_t{static_cast<std::uint16_t>(point.y)} << kHalfwordShift);
    if (polygon.material.textured) {
      packet[words++] = TextureWord(polygon, corner);
    }
  }
  packet[0] =
      PackTagWord(static_cast<std::uint32_t>(words - 1), queue.ChainLink());
  return queue.Emit(std::span(packet).first(words));
}
}  // namespace VS::Render
