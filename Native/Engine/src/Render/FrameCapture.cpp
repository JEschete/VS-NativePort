// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameCapture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>

#include "Render/Sprites.hpp"

namespace VS::Render {
namespace {
constexpr std::uint32_t kDrawAreaTopLeft = 0xE3000000;
constexpr std::uint32_t kDrawAreaBottomRight = 0xE4000000;
constexpr std::uint32_t kDrawOffset = 0xE5000000;
constexpr std::uint32_t kMaskSetOnDraw = 0xE6000001;
constexpr std::uint32_t kMaskOff = 0xE6000000;
constexpr std::uint32_t kBlackRectangle = 0x60000000;
constexpr std::uint32_t kAreaFieldMask = 0x3FF;
constexpr std::uint32_t kOffsetFieldMask = 0x7FF;
constexpr int kAreaRowShift = 10;
constexpr int kOffsetRowShift = 11;

constexpr std::uint32_t kDitheredDrawMode = 0xE1000200;
constexpr std::uint32_t kFifteenBitTexels = 0x100;
constexpr int kBlendShift = 5;
constexpr int kPageRowBitShift = 4;
constexpr int kPageRowShift = 8;
constexpr int kPageColumnShift = 6;
constexpr std::uint32_t kPageRowMask = 1;
constexpr std::uint32_t kPageColumnTexelMask = 0x3F;
constexpr std::uint32_t kPageRowTexelMask = 0xFF;
constexpr int kTexelRowShift = 8;
constexpr int kSemiTransparentBrightness = 0x100;

constexpr std::size_t kCaptureWords = 8;
constexpr std::size_t kRestoreWords = 5;

std::uint32_t Field(std::int32_t value, std::uint32_t mask) {
  return static_cast<std::uint32_t>(value) & mask;
}

std::uint32_t AreaCorner(std::int32_t x, std::int32_t y) {
  return Field(x, kAreaFieldMask) | (Field(y, kAreaFieldMask) << kAreaRowShift);
}

std::uint32_t DrawOffset(const ScreenRect& area) {
  return kDrawOffset | Field(area.x, kOffsetFieldMask) |
         (Field(area.y, kOffsetFieldMask) << kOffsetRowShift);
}

std::uint32_t AreaEnd(const ScreenRect& area) {
  return kDrawAreaBottomRight |
         AreaCorner(area.x + area.width - 1, area.y + area.height - 1);
}

// Links `packet` (its first word is the tag) in front of the queue's chain.
bool Link(PacketQueue& queue, std::span<std::uint32_t> packet) {
  packet[0] = PackTagWord(static_cast<std::uint32_t>(packet.size() - 1),
                          queue.ChainLink());
  return queue.Emit(packet);
}

bool QueueComposite(PacketQueue& queue, const ScreenRect& capture,
                    const CaptureComposite& composite) {
  const std::int32_t source_x = capture.x + composite.source_x;
  const std::int32_t source_y = capture.y + composite.source_y;
  const std::uint32_t draw_mode =
      kDitheredDrawMode | kFifteenBitTexels |
      (static_cast<std::uint32_t>(composite.blend) << kBlendShift) |
      (((Field(source_y, kOffsetFieldMask) >> kPageRowShift) & kPageRowMask)
       << kPageRowBitShift) |
      (Field(source_x, kAreaFieldMask) >> kPageColumnShift);
  const ScreenRect& destination = composite.destination;
  SpritePacket packet = BuildSpritePacket(
      {.draw_mode = draw_mode,
       .brightness_transparency =
           composite.brightness +
           (composite.semi_transparent ? kSemiTransparentBrightness : 0),
       .packed_position = PackScreenWord(destination.x, destination.y),
       .packed_size = PackScreenWord(destination.width, destination.height)},
      queue.ChainLink());
  packet[kSpriteTextureWord] =
      Field(source_x, kPageColumnTexelMask) |
      (Field(source_y, kPageRowTexelMask) << kTexelRowShift);
  return queue.Emit(packet);
}
}  // namespace

bool FrameCaptureTarget::Submit(const FrameCapturePass& pass) {
  return SubmitFrameCapture(pass, *this);
}

bool SubmitFrameCapture(const FrameCapturePass& pass,
                        FrameCaptureTarget& target) {
  bool queued = true;
  PacketQueue& scene_end = target.SceneEnd();
  for (const CaptureComposite& composite :
       std::ranges::reverse_view(pass.composites)) {
    queued = QueueComposite(scene_end, pass.capture_area, composite) && queued;
  }

  const ScreenRect& capture = pass.capture_area;
  std::array<std::uint32_t, kCaptureWords> capture_packet{
      0,
      kDrawAreaTopLeft | AreaCorner(capture.x, capture.y),
      AreaEnd(capture),
      DrawOffset(capture),
      kBlackRectangle,
      0,
      static_cast<std::uint32_t>(PackScreenWord(capture.width, capture.height)),
      kMaskSetOnDraw};
  queued = Link(target.CaptureStart(), capture_packet) && queued;

  const ScreenRect frame = target.FrameArea();
  std::array<std::uint32_t, kRestoreWords> restore{
      0, kDrawAreaTopLeft | AreaCorner(frame.x, frame.y), AreaEnd(frame),
      DrawOffset(frame), kMaskOff};
  return Link(scene_end, restore) && queued;
}
}  // namespace VS::Render
