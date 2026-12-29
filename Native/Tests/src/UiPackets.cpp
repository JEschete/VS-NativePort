// Hand-maintained (tools/port/owned.csv).
#include "Render/UiPackets.hpp"

#include <vector>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Render {
namespace {
// The compact font's texture page 12 (x 768) and CLUT (864, 223).
constexpr std::uint32_t kCompactDrawMode = 0xE100000CU;
constexpr std::size_t kCompactGlyphWords = 5;
constexpr std::uint32_t kCompactGlyphLength = 4;
constexpr int kCommandShift = 24;
constexpr std::uint32_t kCompactClut = 0x37F6;
// The words of a compact glyph sprite after its link word.
constexpr std::size_t kCompactColorWord = 1;
constexpr std::size_t kCompactPositionWord = 2;
constexpr std::size_t kCompactTextureWord = 3;
constexpr std::size_t kCompactSizeWord = 4;

using CompactGlyph = std::array<std::uint32_t, kCompactGlyphWords>;

constexpr std::uint32_t kTagByteMask = 0xFF000000;
constexpr std::uint32_t Tag(std::uint32_t next_link, std::size_t words) {
  return (next_link & kPacketLinkMask) |
         (static_cast<std::uint32_t>(words) << kPacketLengthShift);
}

constexpr int kHalfwordBits = 16;
constexpr std::uint32_t kLowHalfMask = 0xFFFF;
// u 32, v 11 with the CLUT at (832, 223).
constexpr std::uint32_t kGlyphTexture = 0x37F40B20;
// The gauge: a dark frame tile, the draw mode for the semi-transparent
// gradient, and the Gouraud bar between the palette colour and the fill.
constexpr std::uint32_t kGaugeFrameTag = 0x03000000;
constexpr std::uint32_t kGaugeFullTag = 0x0D000000;
constexpr std::uint32_t kGaugeFrameColor = 0x60402800;
constexpr std::uint32_t kGaugeFrameSize = 0x50042;
constexpr std::uint32_t kGaugeDitheredDrawMode = 0xE1000200;
constexpr std::uint32_t kGaugeGouraudCommand = 0x38000000;
constexpr std::uint32_t kGaugeResetDrawMode = 0xE1000000;
enum StatGaugeWord : std::uint8_t {
  kGaugeTag,
  kGaugeFrameColorWord,
  kGaugeFramePosition,
  kGaugeFrameSizeWord,
  kGaugeDrawMode,
  kGaugeTopLeftColor,
  kGaugeTopLeft,
  kGaugeTopRightColor,
  kGaugeTopRight,
  kGaugeBottomLeftColor,
  kGaugeBottomLeft,
  kGaugeBottomRightColor,
  kGaugeBottomRight,
  kGaugeResetMode,
};

// The texture move: a cache flush, then the VRAM-to-VRAM copy command.
constexpr std::uint32_t kMoveCacheFlush = 0x01000000;
constexpr std::uint32_t kMoveCommand = 0x80000000;

// The texture-page draw mode; the sprite command (0x64) and its neutral grey.
constexpr std::uint32_t kTexturePageCommand = 0xE1000000;
constexpr std::uint32_t kTexturePageMask = 0x9FF;
constexpr std::uint32_t kTexturePageDither = 0x200;
constexpr std::uint32_t kImmediateSpriteCommand = 0x64000000;
constexpr std::int32_t kNeutralBrightness = 0x80;
constexpr std::int32_t kMaxBrightness = 0xFF;
constexpr std::uint32_t kGreyChannels = 0x010101;

constexpr std::uint32_t PackPair(std::int32_t low, std::int32_t high) noexcept {
  return (static_cast<std::uint32_t>(high) << kHalfwordBits) |
         (static_cast<std::uint32_t>(low) & kLowHalfMask);
}

}  // namespace

TilePacket BuildTilePacket(const TileRequest& request,
                           std::uint32_t next_link) noexcept {
  return {Tag(next_link, kTilePacketWords - 1), request.color_command,
          request.position, request.size};
}

bool InsertThreeWordPrimitive(PacketQueue& queue, const TileRequest& request) {
  return queue.Emit(BuildTilePacket(request, queue.ChainLink()));
}

DrawModePacket BuildDrawModePacket(std::uint32_t draw_mode,
                                   std::uint32_t next_link) noexcept {
  return {Tag(next_link, kDrawModePacketWords - 1), draw_mode};
}

bool InsertDrawModeCommand(PacketQueue& queue, std::uint32_t draw_mode) {
  return queue.Emit(BuildDrawModePacket(draw_mode, queue.ChainLink()));
}

SpritePacket BuildNumericGlyphPacket(const NumericGlyph& glyph,
                                     std::uint32_t next_link) {
  const auto sprite = LayoutNumericGlyph(glyph);
  SpritePacket packet = BuildSpritePacket(
      {.draw_mode = kDefaultSpriteDrawMode,
       .brightness_transparency = sprite.geometry.brightness_transparency,
       .packed_position = sprite.geometry.packed_position,
       .packed_size = sprite.geometry.packed_size},
      next_link);
  packet[kSpriteTextureWord] = (kGlyphTexture & ~kLowHalfMask) | sprite.uv;
  return packet;
}

bool DrawNumericGlyph(PacketQueue& queue, const NumericGlyph& glyph) {
  return queue.Emit(BuildNumericGlyphPacket(glyph, queue.ChainLink()));
}

RightAlignedNumber DrawIntegerRightAligned(PacketQueue& queue,
                                           const NumberRequest& request) {
  const auto layout = LayoutNumber(request);
  for (const auto& digit : std::span(layout.glyphs).first(layout.count)) {
    DrawNumericGlyph(queue, digit);
  }
  return layout.result;
}

std::optional<StatGaugePacket> BuildStatGaugePacket(
    std::span<const std::uint32_t> palette, const StatGaugeRequest& request,
    std::uint32_t next_link) noexcept {
  const auto layout = LayoutStatGauge(palette, request);
  if (!layout) return std::nullopt;
  const auto& [base, fill_color, top_left, bottom_left, fill] = *layout;
  const auto position = static_cast<std::uint32_t>(request.position);
  StatGaugePacket packet{};
  packet[kGaugeTag] = (next_link & kPacketLinkMask) |
                      (fill == 0 ? kGaugeFrameTag : kGaugeFullTag);
  packet[kGaugeFrameColorWord] = kGaugeFrameColor;
  packet[kGaugeFramePosition] = position;
  packet[kGaugeFrameSizeWord] = kGaugeFrameSize;
  packet[kGaugeDrawMode] = kGaugeDitheredDrawMode;
  packet[kGaugeTopLeftColor] = fill_color | kGaugeGouraudCommand;
  packet[kGaugeTopLeft] = top_left;
  packet[kGaugeTopRightColor] = base;
  packet[kGaugeTopRight] = top_left + fill;
  packet[kGaugeBottomLeftColor] = fill_color;
  packet[kGaugeBottomLeft] = bottom_left;
  packet[kGaugeBottomRightColor] = base;
  packet[kGaugeBottomRight] = bottom_left + fill;
  packet[kGaugeResetMode] = kGaugeResetDrawMode;
  return packet;
}

bool DrawStatGauge(PacketQueue& queue, std::span<const std::uint32_t> palette,
                   const StatGaugeRequest& request) {
  const std::optional<StatGaugePacket> packet =
      BuildStatGaugePacket(palette, request, queue.ChainLink());
  return packet.has_value() && queue.Emit(*packet);
}

SpliceResult SplicePrimitiveList(PrimitiveChain& chain,
                                 const ChainBucket& bucket,
                                 std::uint32_t primitive) {
  const std::optional<std::uint32_t> primitive_tag = chain.TagWord(primitive);
  if (!primitive_tag.has_value()) {
    return SpliceResult::kMissingPrimitive;
  }
  std::uint32_t current = bucket.head;
  for (std::uint32_t step = 0; step < kMaxChainSteps; ++step) {
    const std::optional<std::uint32_t> tag = chain.TagWord(current);
    if (!tag.has_value()) {
      return SpliceResult::kBrokenChain;
    }
    if ((*tag & kPacketLinkMask) == bucket.next) {
      chain.SetTagWord(current, (*tag & kTagByteMask) | primitive);
      chain.SetTagWord(primitive,
                       (*primitive_tag & kTagByteMask) | bucket.next);
      return SpliceResult::kSpliced;
    }
    current = *tag & kPacketLinkMask;
  }
  return SpliceResult::kBrokenChain;
}

SpliceResult AppendOverlayPrimitive(PrimitiveChain& chain,
                                    std::uint32_t primitive) {
  const std::optional<ChainBucket> bucket = chain.OverlayBucket();
  if (!bucket.has_value()) {
    return SpliceResult::kNoOrderingTable;
  }
  return SplicePrimitiveList(chain, *bucket, primitive);
}

std::optional<ScreenRect> ImageRectangle(std::int32_t position,
                                         std::int32_t size) noexcept {
  using Core::Math::WrapSigned16;
  const auto packed_position = static_cast<std::uint32_t>(position);
  const auto packed_size = static_cast<std::uint32_t>(size);
  const ScreenRect area{WrapSigned16(packed_position),
                        WrapSigned16(packed_position >> kHalfwordBits),
                        WrapSigned16(packed_size),
                        WrapSigned16(packed_size >> kHalfwordBits)};
  if (area.width <= 0 || area.height <= 0) {
    return std::nullopt;
  }
  return area;
}

bool UploadImageRectangle(ImageUploadTarget& target, std::int32_t position,
                          std::int32_t size) {
  const std::optional<ScreenRect> area = ImageRectangle(position, size);
  if (!area.has_value()) {
    return false;
  }
  target.Upload(*area);
  return true;
}

bool ReadImageRectangle(ImageReadTarget& target, std::int32_t position,
                        std::int32_t size) {
  const std::optional<ScreenRect> area = ImageRectangle(position, size);
  if (!area.has_value()) {
    return false;
  }
  target.Read(*area);
  return true;
}

TextureMovePacket BuildTextureMovePacket(const ScreenRect& source,
                                         std::int32_t x,
                                         std::int32_t y) noexcept {
  return {Tag(0, kTextureMovePacketWords - 1),
          kMoveCacheFlush,
          kMoveCommand,
          PackPair(source.x, source.y),
          PackPair(x, y),
          PackPair(source.width, source.height)};
}

bool QueueTextureRectangleMove(OverlayPacketQueue& queue,
                               const ScreenRect& source, std::int32_t x,
                               std::int32_t y) {
  return queue.AppendOverlay(BuildTextureMovePacket(source, x, y));
}

bool InsertTexturePageCommand(PacketQueue& queue, std::uint32_t texture_page) {
  return InsertDrawModeCommand(queue, kTexturePageCommand | kTexturePageDither |
                                          (texture_page & kTexturePageMask));
}

std::optional<ImmediateSpritePacket> BuildImmediateSpritePacket(
    const ImmediateSpriteRequest& request) noexcept {
  const auto page = static_cast<std::uint32_t>(request.texture_page);
  const std::int32_t brightness =
      kNeutralBrightness - Core::Math::WrapSigned16(page >> kHalfwordBits);
  if (brightness < 0 || brightness > kMaxBrightness) {
    return std::nullopt;
  }
  return ImmediateSpritePacket{
      Tag(0, kImmediateSpriteWords - 1),
      kTexturePageCommand | (page & kTexturePageMask),
      kImmediateSpriteCommand |
          (static_cast<std::uint32_t>(brightness) * kGreyChannels),
      static_cast<std::uint32_t>(request.position),
      static_cast<std::uint32_t>(request.uv_clut),
      static_cast<std::uint32_t>(request.size)};
}

bool DrawImmediateSprite(ImmediatePacketTarget& target,
                         const ImmediateSpriteRequest& request) {
  const std::optional<ImmediateSpritePacket> packet =
      BuildImmediateSpritePacket(request);
  if (!packet.has_value()) {
    return false;
  }
  target.Submit(*packet);
  return true;
}

bool DrawCompactText(PacketQueue& queue, const Content::CompactFont& font,
                     std::string_view text, std::int32_t position,
                     std::uint32_t color) {
  const auto glyphs = LayoutCompactText(font, text, position);
  // Each packet goes in front of the chain, so the last glyph is queued
  // first and the draw mode leads the chain.
  for (auto glyph = glyphs.rbegin(); glyph != glyphs.rend(); ++glyph) {
    CompactGlyph words{};
    words[0] = (queue.ChainLink() & kPacketLinkMask) |
               (kCompactGlyphLength << kCommandShift);
    words[kCompactColorWord] = (kSpriteCommand << kCommandShift) | color;
    words[kCompactPositionWord] =
        static_cast<std::uint32_t>(glyph->sprite.packed_position);
    words[kCompactTextureWord] = glyph->uv | (kCompactClut << kHalfwordBits);
    words[kCompactSizeWord] =
        static_cast<std::uint32_t>(glyph->sprite.packed_size);
    if (!queue.Emit(words)) {
      return false;
    }
  }
  return queue.Emit(BuildDrawModePacket(kCompactDrawMode, queue.ChainLink()));
}
}  // namespace VS::Render
