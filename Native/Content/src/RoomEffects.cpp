// Room lighting, texture effects and effect scripts (RoomEffects.hpp).
#include "Content/RoomEffects.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Content/MpdFields.hpp"

namespace VS::Content {
namespace {

template <class T>
using Result = std::expected<T, std::string>;
using Bytes = std::vector<std::byte>;
using Span = std::span<const std::byte>;

using mpd::AppendU16;
using mpd::AppendU32;
using mpd::AppendU8;
using mpd::kWordBytes;
using mpd::PutU16;
using mpd::PutU32;
using mpd::PutU8;
using mpd::S16;
using mpd::S32;
using mpd::S8;
using mpd::U16;
using mpd::U32;
using mpd::U8;

// ------------------------------------------------------------- lighting
// Render/RoomLighting.hpp: a word fallback colour, the floor and ceiling
// triangle counts, then 32-byte triangles (inclusive bounds, three corners,
// three corner colour words).
constexpr std::size_t kLightingHeaderBytes = 12;
constexpr std::size_t kLightTriangleBytes = 32;
constexpr std::size_t kLightFloorCountAt = 4;
constexpr std::size_t kLightCeilingCountAt = 8;
constexpr std::size_t kLightMaximumAt = 4;
constexpr std::size_t kLightCornerAt = 8;
constexpr std::size_t kLightColorAt = 20;
constexpr std::size_t kLightTagAt = 3;
constexpr std::array<std::uint8_t, kRoomLightingCorners> kCanonicalTags{
    0x30,
    0,
    0,
};

// ------------------------------------------------------- texture effects
// The section's records: the shared bytes and each kind's stride.
constexpr std::size_t kTextureEffectSlots = 64;
constexpr std::size_t kNeedsResetAt = 4;
constexpr std::size_t kStartsInactiveAt = 5;
constexpr std::size_t kKindAt = 6;
constexpr std::uint8_t kFramesKind = 0;
constexpr std::uint8_t kImagesKind = 1;
constexpr std::uint8_t kScrollKind = 2;
constexpr std::uint8_t kSwingKind = 6;
constexpr std::size_t kFramesBytes = 24;
constexpr std::size_t kImagesBytes = 20;
constexpr std::size_t kScrollBytes = 32;
constexpr std::size_t kSwingBytes = 36;
constexpr std::size_t kUvCorners = 4;
constexpr std::size_t kTriangleCorners = 3;
// The polygon record's GPU command byte: a triangle when
// (type & 0x3C) == 0x34 (RoomGeometry.cpp kCommandAt).
constexpr std::size_t kPolygonTypeAt = 0xF;
constexpr std::uint8_t kPolygonShapeMask = 0x3C;
constexpr std::uint8_t kPolygonTriangleShape = 0x34;
// Frames (func_80091C6C_t field offsets).
constexpr std::size_t kFrameDelayAt = 7;
constexpr std::size_t kFrameBaseAt = 8;
constexpr std::size_t kFrameCountAt = 0xA;
constexpr std::size_t kFrameColumnsAt = 0xB;
constexpr std::size_t kFrameSizeAt = 0xC;
constexpr std::size_t kFrameTickAt = 0xE;
constexpr std::size_t kFrameIndexAt = 0xF;
constexpr std::size_t kFrameUAt = 0x10;
// Scroll.
constexpr std::size_t kScrollDelayAt = 7;
constexpr std::size_t kScrollBaseAt = 8;
constexpr std::size_t kScrollExtentAt = 0xA;
constexpr std::size_t kScrollPositionAt = 0xC;
constexpr std::size_t kScrollWindowAt = 0xE;
constexpr std::size_t kScrollStepAt = 0x10;
constexpr std::size_t kScrollTickAt = 0x12;
constexpr std::size_t kScrollUnreadAt = 0x13;
constexpr std::size_t kScrollUAt = 0x14;
constexpr std::size_t kScrollPaddingAt = 0x1C;
constexpr std::size_t kScrollPaddingBytes = 4;
// Images.
constexpr std::size_t kImageTickAt = 0;
constexpr std::size_t kImageFrameAt = 1;
constexpr std::size_t kImageCountAt = 2;
constexpr std::size_t kImageColumnsAt = 3;
constexpr std::size_t kImageDelayAt = 7;
constexpr std::size_t kImageStepAt = 8;
constexpr std::size_t kImageRectAt = 0xC;  // x, y, width, height halfwords
constexpr std::size_t kHalfBytes = 2;
constexpr std::size_t kImageRectHeightAt = kImageRectAt + (3 * kHalfBytes);
// Swing.
constexpr std::size_t kSwingAxisAt = 7;
constexpr std::size_t kSwingVelocityAt = 8;
constexpr std::size_t kSwingAccelerationAt = 0xC;
constexpr std::size_t kSwingShiftAt = 0x10;
constexpr std::size_t kSwingAngleAt = 0x14;
constexpr std::size_t kSwingRestAt = 0x18;
constexpr std::size_t kSwingStartAt = 0x1C;
constexpr std::size_t kSwingInitialAt = 0x20;

// --------------------------------------------------------- effect scripts
// Field/RoomEffects.hpp: scripts take slots 64 to 99.
constexpr std::size_t kScriptSlotBase = 64;
constexpr std::size_t kEffectSlots = 100;
constexpr std::size_t kScriptSlots = kEffectSlots - kScriptSlotBase;
constexpr std::size_t kScriptHeaderBytes = 4;
constexpr std::size_t kScriptActiveAt = 2;
constexpr std::size_t kScriptIdAlignment = 4;
constexpr std::size_t kCommandHeaderBytes = 4;
constexpr std::size_t kOpcodeAt = 2;
constexpr std::size_t kMaxObjects = std::numeric_limits<std::uint8_t>::max();
constexpr std::int64_t kMaxGroupId = std::numeric_limits<std::int8_t>::max();
constexpr std::int8_t kNoGroup = -1;
// Each opcode's size word, counting the two zero bytes ops 0 and 8 carry;
// the jump's is its displacement.
constexpr std::size_t kOpcodes = std::variant_size_v<RoomScriptCommand>;
constexpr std::array<std::size_t, kOpcodes> kCommandBytes{
    16, 20, 4, 4, 8, 8, 8, 8, 28, 8, 8, 4, 8,
};
template <typename Command>
constexpr std::size_t kOp = RoomScriptOpcode<Command>();
constexpr std::size_t kJumpOpcode = kOp<RoomScriptJump>;
// The high halfwords of a set-transform's rotation words.
using RotationHigh = std::array<std::uint16_t, kRoomScriptAxes>;
constexpr std::size_t kOperandAt = 4;
constexpr std::size_t kSecondHalfAt = 6;
constexpr std::size_t kRadialSpeedAt = 0xA;
constexpr std::size_t kRadialDampingAt = 0xC;
constexpr std::size_t kRadialTailAt = 0xE;
constexpr std::size_t kVelocityDampingAt = 0xA;
constexpr std::size_t kSpinAt = 0xC;
constexpr std::size_t kSpinDampingAt = 0x12;
constexpr std::size_t kTransformRotationAt = 0x10;
constexpr std::uint16_t kUntilStill = 0x8000;
constexpr std::uint32_t kMaxHalf = std::numeric_limits<std::uint16_t>::max();
constexpr std::uint16_t kNegativeHigh = 0xFFFF;

[[nodiscard]] std::string_view SectionName(MpdRoomSection section) {
  return MpdRoomSectionName(section);
}

// "texture_effects record 3: ..." for a record's error, "lighting: ..." for
// the section's.
[[nodiscard]] std::string Prefixed(std::string_view where,
                                   std::string_view error) {
  const bool record =
      error.starts_with("record ") || error.starts_with("script ");
  return std::format("{}{} {}", where, record ? "" : ":", error);
}

// ------------------------------------------------------------- lighting

[[nodiscard]] RoomLightingPoint PointAt(Span bytes, std::size_t at) {
  return {.x = S16(bytes, at), .z = S16(bytes, at + kHalfBytes)};
}

void AppendPoint(Bytes& bytes, RoomLightingPoint point) {
  AppendU16(bytes, static_cast<std::uint16_t>(point.x));
  AppendU16(bytes, static_cast<std::uint16_t>(point.z));
}

[[nodiscard]] std::pair<RoomLightingPoint, RoomLightingPoint> CornerBounds(
    const RoomLightingTriangle& triangle) {
  RoomLightingPoint low = triangle.corners[0];
  RoomLightingPoint high = triangle.corners[0];
  for (const RoomLightingPoint& corner : triangle.corners) {
    low = {.x = std::min(low.x, corner.x), .z = std::min(low.z, corner.z)};
    high = {.x = std::max(high.x, corner.x), .z = std::max(high.z, corner.z)};
  }
  return {low, high};
}

[[nodiscard]] Result<RoomLightingTriangle> DecodeLightTriangle(
    Span record, RoomLightingLayer layer, std::uint32_t index,
    RoomEffectsImport& import) {
  RoomLightingTriangle triangle;
  RoomLightingCornerTags tags{.layer = layer, .triangle = index};
  for (std::size_t corner = 0; corner < kRoomLightingCorners; ++corner) {
    triangle.corners.at(corner) =
        PointAt(record, kLightCornerAt + (corner * kWordBytes));
    const std::size_t color = kLightColorAt + (corner * kWordBytes);
    triangle.colors.at(corner) = {.red = U8(record, color),
                                  .green = U8(record, color + 1),
                                  .blue = U8(record, color + 2)};
    tags.tags.at(corner) = U8(record, color + kLightTagAt);
  }
  const auto [low, high] = CornerBounds(triangle);
  if (PointAt(record, 0) != low || PointAt(record, kLightMaximumAt) != high) {
    return std::unexpected(std::format(
        "{} triangle {}: its bounds are not its corners' "
        "bounding box",
        layer == RoomLightingLayer::kFloor ? "floor" : "ceiling", index));
  }
  if (tags.tags != kCanonicalTags) {
    import.lighting_corner_tags.push_back(tags);
  }
  return triangle;
}

[[nodiscard]] Result<std::optional<RoomLighting>> DecodeLighting(
    Span bytes, RoomEffectsImport& import) {
  if (bytes.empty()) {
    return std::nullopt;
  }
  if (bytes.size() < kLightingHeaderBytes) {
    return std::unexpected(std::format(
        "{} bytes are shorter than the 12-byte header", bytes.size()));
  }
  const std::uint64_t floor = U32(bytes, kLightFloorCountAt);
  const std::uint64_t ceiling = U32(bytes, kLightCeilingCountAt);
  const std::uint64_t wanted =
      kLightingHeaderBytes + ((floor + ceiling) * kLightTriangleBytes);
  if (wanted != bytes.size()) {
    return std::unexpected(
        std::format("{} floor and {} ceiling triangles take {} bytes, not {}",
                    floor, ceiling, wanted, bytes.size()));
  }
  RoomLighting lighting;
  lighting.fallback = {.rgb = {.red = U8(bytes, 0),
                               .green = U8(bytes, 1),
                               .blue = U8(bytes, 2)}};
  if (const std::uint8_t code = U8(bytes, kLightTagAt);
      code != kRoomLightingFallbackCode) {
    import.lighting_fallback_code = code;
  }
  for (std::uint64_t index = 0; index < floor + ceiling; ++index) {
    const bool is_floor = index < floor;
    const auto layer =
        is_floor ? RoomLightingLayer::kFloor : RoomLightingLayer::kCeiling;
    auto triangle = DecodeLightTriangle(
        bytes.subspan(kLightingHeaderBytes + (index * kLightTriangleBytes),
                      kLightTriangleBytes),
        layer, static_cast<std::uint32_t>(is_floor ? index : index - floor),
        import);
    if (!triangle) {
      return std::unexpected(std::move(triangle).error());
    }
    (is_floor ? lighting.floor : lighting.ceiling).push_back(*triangle);
  }
  return lighting;
}

void AppendLightTriangle(
    Bytes& bytes, const RoomLightingTriangle& triangle,
    const std::array<std::uint8_t, kRoomLightingCorners>& tags) {
  const auto [low, high] = CornerBounds(triangle);
  AppendPoint(bytes, low);
  AppendPoint(bytes, high);
  for (const RoomLightingPoint& corner : triangle.corners) {
    AppendPoint(bytes, corner);
  }
  for (std::size_t corner = 0; corner < kRoomLightingCorners; ++corner) {
    const RoomLightingRgb& color = triangle.colors.at(corner);
    AppendU8(bytes, color.red);
    AppendU8(bytes, color.green);
    AppendU8(bytes, color.blue);
    AppendU8(bytes, tags.at(corner));
  }
}

[[nodiscard]] Result<Bytes> EncodeLighting(
    const std::optional<RoomLighting>& lighting,
    const RoomEffectsImport* import) {
  Bytes bytes;
  if (!lighting) {
    if (import != nullptr && !import->lighting_corner_tags.empty()) {
      return std::unexpected("the import has corner tags for no lighting");
    }
    if (import != nullptr && import->lighting_fallback_code) {
      return std::unexpected("the import has a fallback code for no lighting");
    }
    return bytes;
  }
  using Tags = std::array<std::uint8_t, kRoomLightingCorners>;
  std::vector<Tags> floor(lighting->floor.size(), kCanonicalTags);
  std::vector<Tags> ceiling(lighting->ceiling.size(), kCanonicalTags);
  if (import != nullptr) {
    for (const RoomLightingCornerTags& tags : import->lighting_corner_tags) {
      auto& layer = tags.layer == RoomLightingLayer::kFloor ? floor : ceiling;
      if (tags.triangle >= layer.size()) {
        return std::unexpected(
            std::format("the import's corner tags name triangle {} of {}",
                        tags.triangle, layer.size()));
      }
      layer[tags.triangle] = tags.tags;
    }
  }
  AppendU8(bytes, lighting->fallback.rgb.red);
  AppendU8(bytes, lighting->fallback.rgb.green);
  AppendU8(bytes, lighting->fallback.rgb.blue);
  AppendU8(bytes, import != nullptr ? import->lighting_fallback_code.value_or(
                                          kRoomLightingFallbackCode)
                                    : kRoomLightingFallbackCode);
  AppendU32(bytes, static_cast<std::uint32_t>(lighting->floor.size()));
  AppendU32(bytes, static_cast<std::uint32_t>(lighting->ceiling.size()));
  for (std::size_t index = 0; index < floor.size(); ++index) {
    AppendLightTriangle(bytes, lighting->floor[index], floor[index]);
  }
  for (std::size_t index = 0; index < ceiling.size(); ++index) {
    AppendLightTriangle(bytes, lighting->ceiling[index], ceiling[index]);
  }
  return bytes;
}

// ------------------------------------------------------- texture effects

[[nodiscard]] RoomEffectUv UvAt(Span bytes, std::size_t at) {
  return {.u = U8(bytes, at), .v = U8(bytes, at + 1)};
}

void PutUv(std::span<std::byte> bytes, std::size_t at, RoomEffectUv uv) {
  PutU8(bytes, at, uv.u);
  PutU8(bytes, at + 1, uv.v);
}

[[nodiscard]] std::size_t CornerCount(RoomPolygonKind kind) {
  return kind == RoomPolygonKind::kTriangle ? kTriangleCorners : kUvCorners;
}

[[nodiscard]] std::uint8_t CanonicalNeedsReset(std::uint8_t kind) {
  return kind == kSwingKind ? 0 : 1;
}

// What a decoded record leaves for the import beside its records.
struct RecordContext {
  Span geometry;
  const RoomGeometryLayout& layout;
  RoomTextureEffectImport& import;
};

// The polygon whose record starts at the s32 offset `record` holds at 0.
[[nodiscard]] Result<RoomPolygonRef> PolygonTarget(
    Span record, const RecordContext& context) {
  const std::int32_t offset = S32(record, 0);
  if (offset < 0) {
    return std::unexpected(
        std::format("polygon offset {} is negative", offset));
  }
  auto polygon =
      RoomPolygonAt(context.layout, static_cast<std::size_t>(offset));
  if (!polygon) {
    return polygon;
  }
  const std::uint8_t type =
      U8(context.geometry, static_cast<std::size_t>(offset) + kPolygonTypeAt);
  const bool triangle_shape =
      (type & kPolygonShapeMask) == kPolygonTriangleShape;
  if (triangle_shape != (polygon->kind == RoomPolygonKind::kTriangle)) {
    return std::unexpected(std::format(
        "the polygon at {:#x} has type byte {:#04x}, which the effects read "
        "as a {}",
        offset, type, triangle_shape ? "triangle" : "quad"));
  }
  return polygon;
}

// The corner offsets at `u_at` (u bytes, then v bytes four on).
[[nodiscard]] std::vector<RoomEffectUv> CornersAt(
    Span record, std::size_t u_at, RoomPolygonKind kind,
    RoomTextureEffectImport& import) {
  std::vector<RoomEffectUv> corners;
  for (std::size_t corner = 0; corner < CornerCount(kind); ++corner) {
    corners.push_back({.u = U8(record, u_at + corner),
                       .v = U8(record, u_at + kUvCorners + corner)});
  }
  if (kind == RoomPolygonKind::kTriangle) {
    const RoomEffectUv hidden{
        .u = U8(record, u_at + kTriangleCorners),
        .v = U8(record, u_at + kUvCorners + kTriangleCorners)};
    if (hidden != RoomEffectUv{}) {
      import.hidden_corner = hidden;
    }
  }
  return corners;
}

void PutCorners(std::span<std::byte> record, std::size_t u_at,
                const std::vector<RoomEffectUv>& corners,
                std::optional<RoomEffectUv> hidden) {
  for (std::size_t corner = 0; corner < kUvCorners; ++corner) {
    RoomEffectUv uv = corner < corners.size() ? corners[corner]
                                              : hidden.value_or(RoomEffectUv{});
    PutU8(record, u_at + corner, uv.u);
    PutU8(record, u_at + kUvCorners + corner, uv.v);
  }
}

[[nodiscard]] Result<RoomTextureFrames> DecodeFrames(
    Span record, const RecordContext& context) {
  auto polygon = PolygonTarget(record, context);
  if (!polygon) {
    return std::unexpected(std::move(polygon).error());
  }
  return RoomTextureFrames{
      .polygon = *polygon,
      .base = UvAt(record, kFrameBaseAt),
      .frame_size = UvAt(record, kFrameSizeAt),
      .frames = U8(record, kFrameCountAt),
      .columns = U8(record, kFrameColumnsAt),
      .delay = U8(record, kFrameDelayAt),
      .tick = U8(record, kFrameTickAt),
      .frame = U8(record, kFrameIndexAt),
      .corners = CornersAt(record, kFrameUAt, polygon->kind, context.import),
  };
}

[[nodiscard]] Result<RoomTextureScroll> DecodeScroll(
    Span record, const RecordContext& context) {
  auto polygon = PolygonTarget(record, context);
  if (!polygon) {
    return std::unexpected(std::move(polygon).error());
  }
  RoomTextureScroll scroll{
      .polygon = *polygon,
      .base = UvAt(record, kScrollBaseAt),
      .extent = UvAt(record, kScrollExtentAt),
      .position = UvAt(record, kScrollPositionAt),
      .window = UvAt(record, kScrollWindowAt),
      .step_u = S8(record, kScrollStepAt),
      .step_v = S8(record, kScrollStepAt + 1),
      .delay = U8(record, kScrollDelayAt),
      .tick = U8(record, kScrollTickAt),
      .corners = CornersAt(record, kScrollUAt, polygon->kind, context.import),
  };
  if (const std::uint8_t unread = U8(record, kScrollUnreadAt); unread != 0) {
    context.import.scroll_byte_13 = unread;
  }
  std::array<std::uint8_t, kScrollPaddingBytes> padding{};
  for (std::size_t index = 0; index < padding.size(); ++index) {
    padding.at(index) = U8(record, kScrollPaddingAt + index);
  }
  if (padding != std::array<std::uint8_t, kScrollPaddingBytes>{
                     scroll.base.u, 0, scroll.base.v, 0}) {
    context.import.scroll_padding = padding;
  }
  return scroll;
}

[[nodiscard]] RoomTextureImages DecodeImages(Span record,
                                             RoomTextureEffectImport& import) {
  RoomTextureImages images{
      .sheet = {.x = S16(record, kImageRectAt),
                .y = S16(record, kImageRectAt + kHalfBytes),
                .w = S16(record, kImageRectAt + (2 * kHalfBytes)),
                .h = S16(record, kImageRectHeightAt)},
      .cells = std::nullopt,
      .band_step = S32(record, kImageStepAt),
      .delay = U8(record, kImageDelayAt),
      .tick = U8(record, kImageTickAt),
      .frame = U8(record, kImageFrameAt),
  };
  const RoomImageCells cells{.frames = U8(record, kImageCountAt),
                             .columns = U8(record, kImageColumnsAt)};
  if (images.band_step == 0) {
    images.cells = cells;
  } else if (cells != RoomImageCells{}) {
    import.band_cells = cells;
  }
  return images;
}

[[nodiscard]] Result<RoomSwing> DecodeSwing(Span record,
                                            const RecordContext& context) {
  const std::int32_t offset = S32(record, 0);
  if (offset < 0) {
    return std::unexpected(std::format("group offset {} is negative", offset));
  }
  auto group =
      RoomGeometryGroupAt(context.layout, static_cast<std::size_t>(offset));
  if (!group) {
    return std::unexpected(std::move(group).error());
  }
  const std::uint8_t axis = U8(record, kSwingAxisAt);
  if (axis < std::to_underlying(RoomSwingAxis::kY) ||
      axis > std::to_underlying(RoomSwingAxis::kZ)) {
    return std::unexpected(
        std::format("swing axis {} is not 1 (y), 2 (x) or 3 (z)", axis));
  }
  RoomSwing swing{.group = *group,
                  .axis = static_cast<RoomSwingAxis>(axis),
                  .start_angle = S32(record, kSwingStartAt),
                  .rest_angle = S32(record, kSwingRestAt),
                  .initial_velocity = S32(record, kSwingInitialAt),
                  .acceleration = S32(record, kSwingAccelerationAt),
                  .damping_shift = S32(record, kSwingShiftAt)};
  if (const std::int32_t angle = S32(record, kSwingAngleAt);
      angle != swing.start_angle) {
    context.import.swing_angle = angle;
  }
  if (const std::int32_t velocity = S32(record, kSwingVelocityAt);
      velocity != swing.initial_velocity) {
    context.import.swing_velocity = velocity;
  }
  return swing;
}

[[nodiscard]] std::size_t KindBytes(std::uint8_t kind) {
  switch (kind) {
    case kFramesKind:
      return kFramesBytes;
    case kImagesKind:
      return kImagesBytes;
    case kScrollKind:
      return kScrollBytes;
    case kSwingKind:
      return kSwingBytes;
    default:
      return 0;
  }
}

[[nodiscard]] Result<RoomTextureEffect> DecodeTextureRecord(
    Span record, std::uint8_t kind, const RecordContext& context) {
  const std::uint8_t inactive = U8(record, kStartsInactiveAt);
  if (inactive > 1) {
    return std::unexpected(
        std::format("starts-inactive byte {} is not 0 or 1", inactive));
  }
  if (const std::uint8_t reset = U8(record, kNeedsResetAt);
      reset != CanonicalNeedsReset(kind)) {
    context.import.needs_reset = reset;
  }
  RoomTextureEffect effect;
  effect.starts_active = inactive == 0;
  const auto store = [&](auto decoded) -> Result<RoomTextureEffect> {
    if (!decoded) {
      return std::unexpected(std::move(decoded).error());
    }
    effect.effect = *std::move(decoded);
    return effect;
  };
  switch (kind) {
    case kFramesKind:
      return store(DecodeFrames(record, context));
    case kScrollKind:
      return store(DecodeScroll(record, context));
    case kSwingKind:
      return store(DecodeSwing(record, context));
    default:
      effect.effect = DecodeImages(record, context.import);
      return effect;
  }
}

[[nodiscard]] Result<std::vector<RoomTextureEffect>> DecodeTextureEffects(
    Span bytes, Span geometry, const RoomGeometryLayout& layout,
    RoomEffectsImport& import) {
  std::vector<RoomTextureEffect> effects;
  std::size_t consumed = 0;
  while (consumed < bytes.size()) {
    const std::size_t slot = effects.size();
    const auto fail = [slot](std::string_view error) {
      return std::unexpected(std::format("record {}: {}", slot, error));
    };
    if (slot >= kTextureEffectSlots) {
      return fail("past the 64 texture effect slots");
    }
    if (bytes.size() - consumed <= kKindAt) {
      return fail("its kind byte passes the section end");
    }
    const std::uint8_t kind = U8(bytes, consumed + kKindAt);
    const std::size_t stride = KindBytes(kind);
    if (stride == 0) {
      return fail(std::format(
          "kind {} stops the walk (the kinds are 0, 1, 2 and 6)", kind));
    }
    if (bytes.size() - consumed < stride) {
      return fail(std::format(
          "its {}-byte kind {} record passes the section end", stride, kind));
    }
    RoomTextureEffectImport record_import;
    record_import.slot = static_cast<std::uint32_t>(slot);
    auto effect = DecodeTextureRecord(
        bytes.subspan(consumed, stride), kind,
        RecordContext{
            .geometry = geometry, .layout = layout, .import = record_import});
    if (!effect) {
      return fail(effect.error());
    }
    RoomTextureEffectImport canonical;
    canonical.slot = record_import.slot;
    if (record_import != canonical) {
      import.texture_effects.push_back(record_import);
    }
    effects.push_back(*std::move(effect));
    consumed += stride;
  }
  return effects;
}

// The import's parts that apply to effect `effect`; an error names a part
// that does not.
[[nodiscard]] Result<void> CheckTextureImport(
    const RoomTextureEffect& effect, const RoomTextureEffectImport& import) {
  const auto* frames = std::get_if<RoomTextureFrames>(&effect.effect);
  const auto* scroll = std::get_if<RoomTextureScroll>(&effect.effect);
  const auto* images = std::get_if<RoomTextureImages>(&effect.effect);
  const bool triangle =
      (frames != nullptr &&
       frames->polygon.kind == RoomPolygonKind::kTriangle) ||
      (scroll != nullptr && scroll->polygon.kind == RoomPolygonKind::kTriangle);
  const bool swing = std::holds_alternative<RoomSwing>(effect.effect);
  const bool band = images != nullptr && !images->cells;
  const std::array<std::pair<bool, std::string_view>, 4> parts{{
      {(import.scroll_byte_13 || import.scroll_padding) && scroll == nullptr,
       "scroll bytes"},
      {import.hidden_corner && !triangle, "a hidden corner"},
      {(import.swing_angle || import.swing_velocity) && !swing, "swing state"},
      {import.band_cells && !band, "band cells"},
  }};
  for (const auto& [wrong, part] : parts) {
    if (wrong) {
      return std::unexpected(
          std::format("the import gives texture effect {} {} it does not have",
                      import.slot, part));
    }
  }
  return {};
}

[[nodiscard]] Result<std::int32_t> SignedOffset(Result<std::size_t> offset) {
  if (!offset) {
    return std::unexpected(std::move(offset).error());
  }
  if (*offset >
      static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
    return std::unexpected(
        std::format("geometry offset {:#x} passes a signed word", *offset));
  }
  return static_cast<std::int32_t>(*offset);
}

struct EncodeContext {
  const RoomGeometryLayout& layout;
  const RoomTextureEffectImport& import;
};

[[nodiscard]] Result<void> PutPolygon(std::span<std::byte> record,
                                      RoomPolygonRef polygon,
                                      const RoomGeometryLayout& layout) {
  auto offset = SignedOffset(RoomPolygonOffset(layout, polygon));
  if (!offset) {
    return std::unexpected(std::move(offset).error());
  }
  PutU32(record, 0, static_cast<std::uint32_t>(*offset));
  return {};
}

[[nodiscard]] Result<void> EncodeFrames(std::span<std::byte> record,
                                        const RoomTextureFrames& frames,
                                        const EncodeContext& context) {
  PutU8(record, kFrameDelayAt, frames.delay);
  PutUv(record, kFrameBaseAt, frames.base);
  PutU8(record, kFrameCountAt, frames.frames);
  PutU8(record, kFrameColumnsAt, frames.columns);
  PutUv(record, kFrameSizeAt, frames.frame_size);
  PutU8(record, kFrameTickAt, frames.tick);
  PutU8(record, kFrameIndexAt, frames.frame);
  PutCorners(record, kFrameUAt, frames.corners, context.import.hidden_corner);
  return PutPolygon(record, frames.polygon, context.layout);
}

[[nodiscard]] Result<void> EncodeScroll(std::span<std::byte> record,
                                        const RoomTextureScroll& scroll,
                                        const EncodeContext& context) {
  PutU8(record, kScrollDelayAt, scroll.delay);
  PutUv(record, kScrollBaseAt, scroll.base);
  PutUv(record, kScrollExtentAt, scroll.extent);
  PutUv(record, kScrollPositionAt, scroll.position);
  PutUv(record, kScrollWindowAt, scroll.window);
  PutU8(record, kScrollStepAt, static_cast<std::uint8_t>(scroll.step_u));
  PutU8(record, kScrollStepAt + 1, static_cast<std::uint8_t>(scroll.step_v));
  PutU8(record, kScrollTickAt, scroll.tick);
  PutU8(record, kScrollUnreadAt, context.import.scroll_byte_13.value_or(0));
  PutCorners(record, kScrollUAt, scroll.corners, context.import.hidden_corner);
  const auto padding = context.import.scroll_padding.value_or(
      std::array<std::uint8_t, kScrollPaddingBytes>{scroll.base.u, 0,
                                                    scroll.base.v, 0});
  for (std::size_t index = 0; index < padding.size(); ++index) {
    PutU8(record, kScrollPaddingAt + index, padding.at(index));
  }
  return PutPolygon(record, scroll.polygon, context.layout);
}

void EncodeImages(std::span<std::byte> record, const RoomTextureImages& images,
                  const EncodeContext& context) {
  PutU8(record, kImageTickAt, images.tick);
  PutU8(record, kImageFrameAt, images.frame);
  const RoomImageCells cells = images.cells.value_or(
      context.import.band_cells.value_or(RoomImageCells{}));
  PutU8(record, kImageCountAt, cells.frames);
  PutU8(record, kImageColumnsAt, cells.columns);
  PutU8(record, kImageDelayAt, images.delay);
  PutU32(record, kImageStepAt, static_cast<std::uint32_t>(images.band_step));
  const std::array<std::int16_t, 4> rect{images.sheet.x, images.sheet.y,
                                         images.sheet.w, images.sheet.h};
  for (std::size_t index = 0; index < rect.size(); ++index) {
    PutU16(record, kImageRectAt + (index * kHalfBytes),
           static_cast<std::uint16_t>(rect.at(index)));
  }
}

[[nodiscard]] Result<void> EncodeSwing(std::span<std::byte> record,
                                       const RoomSwing& swing,
                                       const EncodeContext& context) {
  if (swing.group >= context.layout.groups.size()) {
    return std::unexpected(
        std::format("geometry group {} is past the {} groups", swing.group,
                    context.layout.groups.size()));
  }
  auto offset = SignedOffset(RoomGeometryGroupOffset(swing.group));
  if (!offset) {
    return std::unexpected(std::move(offset).error());
  }
  PutU32(record, 0, static_cast<std::uint32_t>(*offset));
  PutU8(record, kSwingAxisAt, std::to_underlying(swing.axis));
  const std::array<std::pair<std::size_t, std::int32_t>, 7> words{{
      {kSwingVelocityAt,
       context.import.swing_velocity.value_or(swing.initial_velocity)},
      {kSwingAccelerationAt, swing.acceleration},
      {kSwingShiftAt, swing.damping_shift},
      {kSwingAngleAt, context.import.swing_angle.value_or(swing.start_angle)},
      {kSwingRestAt, swing.rest_angle},
      {kSwingStartAt, swing.start_angle},
      {kSwingInitialAt, swing.initial_velocity},
  }};
  for (const auto& [at, value] : words) {
    PutU32(record, at, static_cast<std::uint32_t>(value));
  }
  return {};
}

[[nodiscard]] Result<void> EncodeTextureRecord(Bytes& bytes,
                                               const RoomTextureEffect& effect,
                                               const EncodeContext& context) {
  const std::uint8_t kind = std::visit(
      [](const auto& value) -> std::uint8_t {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, RoomTextureFrames>) {
          return kFramesKind;
        } else if constexpr (std::is_same_v<T, RoomTextureImages>) {
          return kImagesKind;
        } else if constexpr (std::is_same_v<T, RoomTextureScroll>) {
          return kScrollKind;
        } else {
          return kSwingKind;
        }
      },
      effect.effect);
  const std::size_t start = bytes.size();
  bytes.resize(start + KindBytes(kind));
  const std::span<std::byte> record = std::span(bytes).subspan(start);
  PutU8(record, kNeedsResetAt,
        context.import.needs_reset.value_or(CanonicalNeedsReset(kind)));
  PutU8(record, kStartsInactiveAt, effect.starts_active ? 0 : 1);
  PutU8(record, kKindAt, kind);
  if (const auto* frames = std::get_if<RoomTextureFrames>(&effect.effect)) {
    return EncodeFrames(record, *frames, context);
  }
  if (const auto* scroll = std::get_if<RoomTextureScroll>(&effect.effect)) {
    return EncodeScroll(record, *scroll, context);
  }
  if (const auto* swing = std::get_if<RoomSwing>(&effect.effect)) {
    return EncodeSwing(record, *swing, context);
  }
  EncodeImages(record, std::get<RoomTextureImages>(effect.effect), context);
  return {};
}

[[nodiscard]] Result<Bytes> EncodeTextureEffects(
    const std::vector<RoomTextureEffect>& effects,
    const RoomEffectsImport* import, const RoomGeometryLayout& layout) {
  std::vector<RoomTextureEffectImport> imports(effects.size());
  for (std::size_t slot = 0; slot < effects.size(); ++slot) {
    imports[slot].slot = static_cast<std::uint32_t>(slot);
  }
  if (import != nullptr) {
    for (const RoomTextureEffectImport& part : import->texture_effects) {
      if (part.slot >= effects.size()) {
        return std::unexpected(
            std::format("the import names texture effect {} of {}", part.slot,
                        effects.size()));
      }
      if (auto checked = CheckTextureImport(effects[part.slot], part);
          !checked) {
        return std::unexpected(std::move(checked).error());
      }
      imports[part.slot] = part;
    }
  }
  Bytes bytes;
  for (std::size_t slot = 0; slot < effects.size(); ++slot) {
    if (auto encoded = EncodeTextureRecord(
            bytes, effects[slot],
            EncodeContext{.layout = layout, .import = imports[slot]});
        !encoded) {
      return std::unexpected(
          std::format("record {}: {}", slot, encoded.error()));
    }
  }
  return bytes;
}

// ----------------------------------------------------------- effect scripts

[[nodiscard]] RoomScriptVector VectorAt(Span bytes, std::size_t at) {
  return {S16(bytes, at), S16(bytes, at + kHalfBytes),
          S16(bytes, at + (2 * kHalfBytes))};
}

[[nodiscard]] std::uint16_t SignHigh(std::int16_t low) {
  return low < 0 ? kNegativeHigh : 0;
}

// The jump's own displacement while decoding; resolved to an index later.
struct DecodedCommand {
  RoomScriptCommand command;
  std::int16_t displacement = 0;
};

[[nodiscard]] Result<std::uint32_t> GroupOperand(Span command) {
  const std::int32_t group = S32(command, kOperandAt);
  if (group < 0) {
    return std::unexpected(std::format("group {} is negative", group));
  }
  return static_cast<std::uint32_t>(group);
}

[[nodiscard]] Result<RoomScriptCommand> StartEffectOperand(Span command) {
  const std::int32_t slot = S32(command, kOperandAt);
  if (slot < 0 || static_cast<std::size_t>(slot) >= kEffectSlots) {
    return std::unexpected(
        std::format("effect slot {} is not a slot from 0 to 99", slot));
  }
  const auto index = static_cast<std::uint32_t>(slot);
  if (index < kScriptSlotBase) {
    return RoomScriptStartEffect{
        {.kind = RoomEffectSlotKind::kTextureEffect, .index = index}};
  }
  return RoomScriptStartEffect{
      {.kind = RoomEffectSlotKind::kScript,
       .index = static_cast<std::uint32_t>(index - kScriptSlotBase)}};
}

[[nodiscard]] Result<RoomScriptCommand> StopScriptOperand(Span command) {
  const std::int32_t script = S32(command, kOperandAt);
  if (script < 0 || static_cast<std::size_t>(script) >= kScriptSlots) {
    return std::unexpected(
        std::format("script {} is not a script from 0 to 35", script));
  }
  return RoomScriptStopScript{static_cast<std::uint32_t>(script)};
}

[[nodiscard]] Result<RoomScriptCommand> MotionOperands(Span command) {
  const std::uint16_t duration = U16(command, kOperandAt);
  const std::uint16_t motion = U16(command, kSecondHalfAt);
  if (motion > std::to_underlying(RoomScriptMotion::kDamped)) {
    return std::unexpected(std::format(
        "motion {} is not 0 (none), 1 (gravity) or 2 (damped)", motion));
  }
  RoomScriptAdvanceMotion advance{
      .duration = std::nullopt,
      .motion = static_cast<RoomScriptMotion>(motion)};
  if (duration != kUntilStill) {
    advance.duration = duration;
  }
  return advance;
}

[[nodiscard]] Result<RoomScriptCommand> SoundOperands(Span command, bool play) {
  const std::uint16_t first = U16(command, kOperandAt);
  const std::uint16_t sound = U16(command, kSecondHalfAt);
  if (!play) {
    if (first != 0) {
      return std::unexpected(
          std::format("stop-sound's unread halfword is {:#06x}, not 0", first));
    }
    return RoomScriptStopSound{sound};
  }
  if (first > std::to_underlying(RoomScriptSoundMode::kSilent)) {
    return std::unexpected(
        std::format("sound mode {} is not 0 (centred) or 1 (silent)", first));
  }
  return RoomScriptPlaySound{.sound = sound,
                             .mode = static_cast<RoomScriptSoundMode>(first)};
}

[[nodiscard]] Result<RoomScriptCommand> RadialOperands(Span command) {
  if (const std::uint16_t tail = U16(command, kRadialTailAt); tail != 0) {
    return std::unexpected(
        std::format("radial-velocity's tail is {:#06x}, not 0", tail));
  }
  return RoomScriptRadialVelocity{.centre = VectorAt(command, kOperandAt),
                                  .speed = U16(command, kRadialSpeedAt),
                                  .damping = U16(command, kRadialDampingAt)};
}

[[nodiscard]] RoomScriptCommand TransformOperands(Span command,
                                                  RotationHigh& high) {
  RoomScriptSetTransform transform;
  for (std::size_t axis = 0; axis < transform.position.size(); ++axis) {
    transform.position.at(axis) =
        S32(command, kOperandAt + (axis * kWordBytes));
    const std::size_t at = kTransformRotationAt + (axis * kWordBytes);
    transform.rotation.at(axis) = S16(command, at);
    high.at(axis) = U16(command, at + kHalfBytes);
  }
  return transform;
}

[[nodiscard]] Result<RoomScriptCommand> CommandOperands(Span command,
                                                        std::size_t opcode,
                                                        RotationHigh& high) {
  switch (opcode) {
    case kOp<RoomScriptRadialVelocity>:
      return RadialOperands(command);
    case kOp<RoomScriptVelocity>:
      return RoomScriptVelocity{.velocity = VectorAt(command, kOperandAt),
                                .damping = S16(command, kVelocityDampingAt),
                                .spin = VectorAt(command, kSpinAt),
                                .spin_damping = S16(command, kSpinDampingAt)};
    case kOp<RoomScriptSkip>:
      return RoomScriptSkip{};
    case kOp<RoomScriptHideObject>:
      return RoomScriptHideObject{};
    case kOp<RoomScriptShowGroup>:
    case kOp<RoomScriptHideGroup>: {
      auto group = GroupOperand(command);
      if (!group) {
        return std::unexpected(std::move(group).error());
      }
      if (opcode == kOp<RoomScriptShowGroup>) {
        return RoomScriptShowGroup{*group};
      }
      return RoomScriptHideGroup{*group};
    }
    case kOp<RoomScriptAdvanceMotion>:
      return MotionOperands(command);
    case kOp<RoomScriptPlaySound>:
    case kOp<RoomScriptStopSound>:
      return SoundOperands(command, opcode == kOp<RoomScriptPlaySound>);
    case kOp<RoomScriptSetTransform>:
      return TransformOperands(command, high);
    case kOp<RoomScriptStartEffect>:
      return StartEffectOperand(command);
    default:
      return StopScriptOperand(command);
  }
}

struct ScriptWalk {
  Span bytes;
  std::size_t start = 0;
  std::size_t cursor = 0;
  std::uint32_t script = 0;
  std::vector<std::size_t> offsets;  // each command's, then the terminator's
  std::vector<DecodedCommand> commands;
};

[[nodiscard]] std::string CommandError(const ScriptWalk& walk,
                                       std::string_view error) {
  return std::format("script {} command {}: {}", walk.script,
                     walk.commands.size(), error);
}

// Decodes the command at walk.cursor; true once the terminator is read.
[[nodiscard]] Result<bool> DecodeNextCommand(ScriptWalk& walk,
                                             RoomEffectsImport& import) {
  const Span bytes = walk.bytes;
  if (bytes.size() - walk.cursor < kCommandHeaderBytes) {
    return std::unexpected(CommandError(walk, "passes the section end"));
  }
  walk.offsets.push_back(walk.cursor);
  const std::int16_t size = S16(bytes, walk.cursor);
  const std::int16_t opcode = S16(bytes, walk.cursor + kOpcodeAt);
  if (opcode == static_cast<std::int16_t>(kJumpOpcode)) {
    if (size == 0) {
      return std::unexpected(CommandError(walk, "a jump of 0 bytes"));
    }
    walk.commands.push_back({RoomScriptJump{}, size});
    walk.cursor += kCommandHeaderBytes;
    return false;
  }
  if (size == 0) {
    if (opcode != 0) {
      return std::unexpected(CommandError(
          walk, std::format("the terminator's opcode is {}, not 0", opcode)));
    }
    walk.cursor += kCommandHeaderBytes;
    return true;
  }
  if (opcode < 0 || static_cast<std::size_t>(opcode) >= kCommandBytes.size()) {
    return std::unexpected(CommandError(
        walk,
        std::format("opcode {} is not 0 to 12 (it ends the script)", opcode)));
  }
  const auto op = static_cast<std::size_t>(opcode);
  if (std::cmp_not_equal(size, kCommandBytes.at(op))) {
    return std::unexpected(
        CommandError(walk, std::format("opcode {} has size {}, not {}", opcode,
                                       size, kCommandBytes.at(op))));
  }
  if (bytes.size() - walk.cursor < kCommandBytes.at(op)) {
    return std::unexpected(CommandError(walk, "passes the section end"));
  }
  RotationHigh high{};
  auto command = CommandOperands(
      bytes.subspan(walk.cursor, kCommandBytes.at(op)), op, high);
  if (!command) {
    return std::unexpected(CommandError(walk, command.error()));
  }
  if (const auto* transform = std::get_if<RoomScriptSetTransform>(&*command)) {
    const RotationHigh canonical{SignHigh(transform->rotation[0]),
                                 SignHigh(transform->rotation[1]),
                                 SignHigh(transform->rotation[2])};
    if (high != canonical) {
      import.script_commands.push_back(
          {.script = walk.script,
           .command = static_cast<std::uint32_t>(walk.commands.size()),
           .rotation_high = high});
    }
  }
  walk.commands.push_back({*std::move(command), 0});
  walk.cursor += kCommandBytes.at(op);
  return false;
}

// Turns each jump's displacement into the index of the command it lands on.
[[nodiscard]] Result<std::vector<RoomScriptCommand>> ResolveJumps(
    ScriptWalk& walk) {
  std::vector<RoomScriptCommand> commands;
  for (std::size_t index = 0; index < walk.commands.size(); ++index) {
    DecodedCommand& decoded = walk.commands[index];
    if (auto* jump = std::get_if<RoomScriptJump>(&decoded.command)) {
      const std::int64_t target =
          static_cast<std::int64_t>(walk.offsets[index]) + decoded.displacement;
      const auto found = std::ranges::find(walk.offsets, target);
      if (found == walk.offsets.end()) {
        return std::unexpected(std::format(
            "script {} command {}: the jump of {} bytes lands on no command "
            "of its script",
            walk.script, index, decoded.displacement));
      }
      jump->command = static_cast<std::uint32_t>(found - walk.offsets.begin());
    }
    commands.push_back(std::move(decoded.command));
  }
  return commands;
}

[[nodiscard]] Result<void> DecodeScriptHeader(ScriptWalk& walk,
                                              RoomEffectScript& script) {
  const Span bytes = walk.bytes;
  const std::size_t start = walk.start;
  const auto fail = [&walk](std::string_view error) {
    return std::unexpected(std::format("script {}: {}", walk.script, error));
  };
  if (bytes.size() - start < kScriptHeaderBytes) {
    return fail("its header passes the section end");
  }
  const std::size_t objects = U8(bytes, start);
  if (U8(bytes, start + 1) != 0 ||
      U8(bytes, start + kScriptActiveAt + 1) != 0) {
    return fail("header bytes 1 and 3 are not 0");
  }
  const std::uint8_t active = U8(bytes, start + kScriptActiveAt);
  if (active > 1) {
    return fail(std::format("starts-active byte {} is not 0 or 1", active));
  }
  script.starts_active = active == 1;
  const std::size_t padded =
      ((objects + kScriptIdAlignment - 1) / kScriptIdAlignment) *
      kScriptIdAlignment;
  if (bytes.size() - start - kScriptHeaderBytes < padded) {
    return fail("its group ids pass the section end");
  }
  const std::size_t ids = start + kScriptHeaderBytes;
  for (std::size_t index = 0; index < padded; ++index) {
    const std::int8_t id = S8(bytes, ids + index);
    if (index >= objects) {
      if (id != 0) {
        return fail("its group id padding is not 0");
      }
    } else if (id == kNoGroup) {
      script.objects.emplace_back(std::nullopt);
    } else if (id < 0) {
      return fail(std::format("object {} has group id {}", index, id));
    } else {
      script.objects.emplace_back(static_cast<std::uint32_t>(id));
    }
  }
  walk.cursor = ids + padded;
  return {};
}

[[nodiscard]] Result<std::vector<RoomEffectScript>> DecodeScripts(
    Span bytes, RoomEffectsImport& import) {
  std::vector<RoomEffectScript> scripts;
  std::size_t consumed = 0;
  while (consumed < bytes.size()) {
    ScriptWalk walk{.bytes = bytes,
                    .start = consumed,
                    .cursor = consumed,
                    .script = static_cast<std::uint32_t>(scripts.size()),
                    .offsets = {},
                    .commands = {}};
    if (scripts.size() >= kScriptSlots) {
      return std::unexpected(
          std::format("script {}: past the 36 script slots", scripts.size()));
    }
    RoomEffectScript script;
    if (auto header = DecodeScriptHeader(walk, script); !header) {
      return std::unexpected(std::move(header).error());
    }
    while (true) {
      auto ended = DecodeNextCommand(walk, import);
      if (!ended) {
        return std::unexpected(std::move(ended).error());
      }
      if (*ended) {
        break;
      }
    }
    auto commands = ResolveJumps(walk);
    if (!commands) {
      return std::unexpected(std::move(commands).error());
    }
    script.commands = *std::move(commands);
    scripts.push_back(std::move(script));
    consumed = walk.cursor;
  }
  return scripts;
}

[[nodiscard]] std::size_t CommandSize(const RoomScriptCommand& command) {
  return kCommandBytes.at(command.index());
}

void AppendVector(Bytes& bytes, const RoomScriptVector& vector) {
  for (const std::int16_t value : vector) {
    AppendU16(bytes, static_cast<std::uint16_t>(value));
  }
}

// Appends a command's operands (the header is already there).
[[nodiscard]] Result<void> AppendOperands(Bytes& bytes,
                                          const RoomScriptCommand& command,
                                          const RotationHigh* high) {
  return std::visit(
      [&](const auto& value) -> Result<void> {
        using T = std::decay_t<decltype(value)>;
        constexpr bool kGroup = std::is_same_v<T, RoomScriptShowGroup> ||
                                std::is_same_v<T, RoomScriptHideGroup>;
        constexpr bool kSound = std::is_same_v<T, RoomScriptPlaySound> ||
                                std::is_same_v<T, RoomScriptStopSound>;
        if constexpr (std::is_same_v<T, RoomScriptRadialVelocity>) {
          AppendVector(bytes, value.centre);
          AppendU16(bytes, value.speed);
          AppendU16(bytes, value.damping);
          AppendU16(bytes, 0);
        } else if constexpr (std::is_same_v<T, RoomScriptVelocity>) {
          AppendVector(bytes, value.velocity);
          AppendU16(bytes, static_cast<std::uint16_t>(value.damping));
          AppendVector(bytes, value.spin);
          AppendU16(bytes, static_cast<std::uint16_t>(value.spin_damping));
        } else if constexpr (kGroup) {
          if (value.group > static_cast<std::uint32_t>(
                                std::numeric_limits<std::int32_t>::max())) {
            return std::unexpected(
                std::format("group {} passes a signed word", value.group));
          }
          AppendU32(bytes, value.group);
        } else if constexpr (std::is_same_v<T, RoomScriptAdvanceMotion>) {
          if (value.duration &&
              (*value.duration == kUntilStill || *value.duration > kMaxHalf)) {
            return std::unexpected(std::format(
                "a duration of {} ticks is 0x8000 or passes a halfword",
                *value.duration));
          }
          AppendU16(bytes, static_cast<std::uint16_t>(
                               value.duration.value_or(kUntilStill)));
          AppendU16(bytes, std::to_underlying(value.motion));
        } else if constexpr (kSound) {
          std::uint16_t mode = 0;
          if constexpr (std::is_same_v<T, RoomScriptPlaySound>) {
            mode = std::to_underlying(value.mode);
          }
          AppendU16(bytes, mode);
          AppendU16(bytes, static_cast<std::uint16_t>(value.sound));
        } else if constexpr (std::is_same_v<T, RoomScriptSetTransform>) {
          for (const std::int32_t axis : value.position) {
            AppendU32(bytes, static_cast<std::uint32_t>(axis));
          }
          for (std::size_t axis = 0; axis < value.rotation.size(); ++axis) {
            AppendU16(bytes, static_cast<std::uint16_t>(value.rotation[axis]));
            AppendU16(bytes, high != nullptr ? high->at(axis)
                                             : SignHigh(value.rotation[axis]));
          }
        } else if constexpr (std::is_same_v<T, RoomScriptStartEffect>) {
          const bool texture =
              value.effect.kind == RoomEffectSlotKind::kTextureEffect;
          AppendU32(bytes,
                    static_cast<std::uint32_t>(
                        value.effect.index + (texture ? 0 : kScriptSlotBase)));
        } else if constexpr (std::is_same_v<T, RoomScriptStopScript>) {
          AppendU32(bytes, value.script);
        }
        return {};
      },
      command);
}

[[nodiscard]] Result<void> AppendScriptHeader(Bytes& bytes,
                                              const RoomEffectScript& script) {
  if (script.objects.size() > kMaxObjects) {
    return std::unexpected(
        std::format("header: {} objects pass the 255 a script holds",
                    script.objects.size()));
  }
  AppendU8(bytes, static_cast<std::uint8_t>(script.objects.size()));
  AppendU8(bytes, 0);
  AppendU8(bytes, script.starts_active ? 1 : 0);
  AppendU8(bytes, 0);
  for (const std::optional<std::uint32_t>& group : script.objects) {
    if (group && *group > kMaxGroupId) {
      return std::unexpected(
          std::format("header: object group {} passes a signed byte", *group));
    }
    AppendU8(bytes, static_cast<std::uint8_t>(
                        group ? static_cast<std::int8_t>(*group) : kNoGroup));
  }
  while (bytes.size() % kScriptIdAlignment != 0) {
    AppendU8(bytes, 0);
  }
  return {};
}

// The rotation high halves the import gives each command of script `script`.
[[nodiscard]] std::vector<const RotationHigh*> HighHalves(
    const RoomEffectsImport* import, std::uint32_t script, std::size_t count) {
  std::vector<const RotationHigh*> high(count, nullptr);
  if (import == nullptr) {
    return high;
  }
  for (const RoomScriptCommandImport& part : import->script_commands) {
    if (part.script == script && part.command < count) {
      high[part.command] = &part.rotation_high;
    }
  }
  return high;
}

[[nodiscard]] Result<void> AppendScript(Bytes& bytes,
                                        const RoomEffectScript& script,
                                        std::uint32_t index,
                                        const RoomEffectsImport* import) {
  if (auto header = AppendScriptHeader(bytes, script); !header) {
    return header;
  }
  std::vector<std::size_t> offsets{0};
  for (const RoomScriptCommand& command : script.commands) {
    offsets.push_back(offsets.back() + CommandSize(command));
  }
  const auto high = HighHalves(import, index, script.commands.size());
  for (std::size_t at = 0; at < script.commands.size(); ++at) {
    const RoomScriptCommand& command = script.commands[at];
    std::int64_t size = static_cast<std::int64_t>(CommandSize(command));
    if (const auto* jump = std::get_if<RoomScriptJump>(&command)) {
      size = static_cast<std::int64_t>(offsets.at(jump->command)) -
             static_cast<std::int64_t>(offsets[at]);
      if (size == 0 || size < std::numeric_limits<std::int16_t>::min() ||
          size > std::numeric_limits<std::int16_t>::max()) {
        return std::unexpected(std::format(
            "command {}: a jump of {} bytes is 0 or passes a halfword", at,
            size));
      }
    }
    AppendU16(bytes, static_cast<std::uint16_t>(size));
    AppendU16(bytes, static_cast<std::uint16_t>(command.index()));
    if (auto operands = AppendOperands(bytes, command, high[at]); !operands) {
      return std::unexpected(
          std::format("command {}: {}", at, operands.error()));
    }
  }
  AppendU32(bytes, 0);
  return {};
}

[[nodiscard]] Result<Bytes> EncodeScripts(
    const std::vector<RoomEffectScript>& scripts,
    const RoomEffectsImport* import) {
  if (import != nullptr) {
    for (const RoomScriptCommandImport& part : import->script_commands) {
      if (part.script >= scripts.size() ||
          part.command >= scripts[part.script].commands.size() ||
          !std::holds_alternative<RoomScriptSetTransform>(
              scripts[part.script].commands[part.command])) {
        return std::unexpected(std::format(
            "the import's rotation halves name script {} command {}, which "
            "is not a set-transform",
            part.script, part.command));
      }
    }
  }
  Bytes bytes;
  for (std::size_t index = 0; index < scripts.size(); ++index) {
    Bytes script;
    if (auto appended = AppendScript(script, scripts[index],
                                     static_cast<std::uint32_t>(index), import);
        !appended) {
      return std::unexpected(
          std::format("script {} {}", index, appended.error()));
    }
    bytes.insert(bytes.end(), script.begin(), script.end());
  }
  return bytes;
}

// ------------------------------------------------------------- validation

[[nodiscard]] Result<void> CheckGroup(std::uint32_t group,
                                      const RoomGeometryLayout* layout) {
  if (layout != nullptr && group >= layout->groups.size()) {
    return std::unexpected(
        std::format("geometry group {} is past the {} groups", group,
                    layout->groups.size()));
  }
  return {};
}

[[nodiscard]] Result<void> CheckPolygon(RoomPolygonRef polygon,
                                        std::size_t corners,
                                        const RoomGeometryLayout* layout) {
  if (corners != CornerCount(polygon.kind)) {
    return std::unexpected(std::format(
        "a {} takes {} corners, not {}",
        polygon.kind == RoomPolygonKind::kTriangle ? "triangle" : "quad",
        CornerCount(polygon.kind), corners));
  }
  if (layout != nullptr) {
    if (auto offset = RoomPolygonOffset(*layout, polygon); !offset) {
      return std::unexpected(std::move(offset).error());
    }
  }
  return {};
}

[[nodiscard]] Result<void> CheckImages(const RoomTextureImages& images) {
  if (images.cells && images.band_step != 0) {
    return std::unexpected("images with both cells and a band step");
  }
  if (!images.cells && images.band_step == 0) {
    return std::unexpected("images with neither cells nor a band step");
  }
  if (images.cells && images.cells->columns == 0) {
    return std::unexpected("image cells with no columns");
  }
  return {};
}

[[nodiscard]] Result<void> CheckTextureEffect(
    const RoomTextureEffect& effect, const RoomGeometryLayout* layout) {
  if (const auto* frames = std::get_if<RoomTextureFrames>(&effect.effect)) {
    if (frames->columns == 0) {
      return std::unexpected("frames with no columns");
    }
    return CheckPolygon(frames->polygon, frames->corners.size(), layout);
  }
  if (const auto* scroll = std::get_if<RoomTextureScroll>(&effect.effect)) {
    return CheckPolygon(scroll->polygon, scroll->corners.size(), layout);
  }
  if (const auto* swing = std::get_if<RoomSwing>(&effect.effect)) {
    return CheckGroup(swing->group, layout);
  }
  return CheckImages(std::get<RoomTextureImages>(effect.effect));
}

struct ScriptScope {
  const RoomEffects& effects;
  const RoomGeometryLayout* layout = nullptr;
  std::size_t commands = 0;
  std::size_t self = 0;
};

// Field/RoomEffects.cpp plays and stops sounds 0 to 0xFFFF.
[[nodiscard]] Result<void> CheckSound(std::uint32_t sound) {
  if (sound > kMaxHalf) {
    return std::unexpected(
        std::format("sound {} is past the last sound, {}", sound, kMaxHalf));
  }
  return {};
}

[[nodiscard]] Result<void> CheckCommand(const RoomScriptCommand& command,
                                        const ScriptScope& scope) {
  if (const auto* show = std::get_if<RoomScriptShowGroup>(&command)) {
    return CheckGroup(show->group, scope.layout);
  }
  if (const auto* hide = std::get_if<RoomScriptHideGroup>(&command)) {
    return CheckGroup(hide->group, scope.layout);
  }
  if (const auto* play = std::get_if<RoomScriptPlaySound>(&command)) {
    return CheckSound(play->sound);
  }
  if (const auto* stop = std::get_if<RoomScriptStopSound>(&command)) {
    return CheckSound(stop->sound);
  }
  if (const auto* start = std::get_if<RoomScriptStartEffect>(&command)) {
    const bool texture =
        start->effect.kind == RoomEffectSlotKind::kTextureEffect;
    const std::size_t count = texture ? scope.effects.texture_effects.size()
                                      : scope.effects.effect_scripts.size();
    if (start->effect.index >= count) {
      return std::unexpected(std::format("starts {} {} of {}",
                                         texture ? "texture effect" : "script",
                                         start->effect.index, count));
    }
  }
  if (const auto* stop = std::get_if<RoomScriptStopScript>(&command);
      stop != nullptr && stop->script >= scope.effects.effect_scripts.size()) {
    return std::unexpected(std::format("stops script {} of {}", stop->script,
                                       scope.effects.effect_scripts.size()));
  }
  if (const auto* jump = std::get_if<RoomScriptJump>(&command)) {
    if (jump->command == scope.self) {
      return std::unexpected("jumps to itself");
    }
    if (jump->command > scope.commands) {
      return std::unexpected(std::format("jumps to command {} of {}",
                                         jump->command, scope.commands));
    }
  }
  return {};
}

[[nodiscard]] Result<void> CheckScript(const RoomEffectScript& script,
                                       std::size_t index,
                                       const RoomEffects& effects,
                                       const RoomGeometryLayout* layout) {
  for (std::size_t object = 0; object < script.objects.size(); ++object) {
    if (!script.objects[object]) {
      continue;
    }
    if (auto checked = CheckGroup(*script.objects[object], layout); !checked) {
      return std::unexpected(
          std::format("{} script {} object {}: {}",
                      SectionName(MpdRoomSection::kEffectScripts), index,
                      object, checked.error()));
    }
  }
  for (std::size_t at = 0; at < script.commands.size(); ++at) {
    const ScriptScope scope{.effects = effects,
                            .layout = layout,
                            .commands = script.commands.size(),
                            .self = at};
    if (auto checked = CheckCommand(script.commands[at], scope); !checked) {
      return std::unexpected(
          std::format("{} script {} command {}: {}",
                      SectionName(MpdRoomSection::kEffectScripts), index, at,
                      checked.error()));
    }
  }
  return {};
}

}  // namespace

std::expected<void, std::string> ValidateRoomEffects(
    const RoomEffects& effects, const RoomGeometryLayout* layout) {
  // Field/RoomEffects.cpp sets up 64 texture effects and 36 scripts and
  // refuses the rest.
  if (effects.texture_effects.size() > kTextureEffectSlots) {
    return std::unexpected(
        std::format("{}: {} effects pass the {} texture effect slots",
                    SectionName(MpdRoomSection::kTextureEffects),
                    effects.texture_effects.size(), kTextureEffectSlots));
  }
  if (effects.effect_scripts.size() > kScriptSlots) {
    return std::unexpected(
        std::format("{}: {} scripts pass the {} script slots",
                    SectionName(MpdRoomSection::kEffectScripts),
                    effects.effect_scripts.size(), kScriptSlots));
  }
  for (std::size_t slot = 0; slot < effects.texture_effects.size(); ++slot) {
    if (auto checked =
            CheckTextureEffect(effects.texture_effects[slot], layout);
        !checked) {
      return std::unexpected(std::format(
          "{} record {}: {}", SectionName(MpdRoomSection::kTextureEffects),
          slot, checked.error()));
    }
  }
  for (std::size_t index = 0; index < effects.effect_scripts.size(); ++index) {
    if (auto checked =
            CheckScript(effects.effect_scripts[index], index, effects, layout);
        !checked) {
      return checked;
    }
  }
  return {};
}

std::expected<RoomEffectsDecoded, std::string> DecodeRoomEffects(
    const MpdFile& file) {
  const Span geometry = MpdSection(file, MpdRoomSection::kGeometry);
  auto layout = MeasureRoomGeometry(geometry);
  if (!layout) {
    return std::unexpected(std::move(layout).error());
  }
  RoomEffectsDecoded decoded;
  auto lighting = DecodeLighting(MpdSection(file, MpdRoomSection::kLighting),
                                 decoded.import);
  if (!lighting) {
    return std::unexpected(
        Prefixed(SectionName(MpdRoomSection::kLighting), lighting.error()));
  }
  decoded.records.lighting = *std::move(lighting);
  auto textures =
      DecodeTextureEffects(MpdSection(file, MpdRoomSection::kTextureEffects),
                           geometry, *layout, decoded.import);
  if (!textures) {
    return std::unexpected(Prefixed(
        SectionName(MpdRoomSection::kTextureEffects), textures.error()));
  }
  decoded.records.texture_effects = *std::move(textures);
  auto scripts = DecodeScripts(MpdSection(file, MpdRoomSection::kEffectScripts),
                               decoded.import);
  if (!scripts) {
    return std::unexpected(
        Prefixed(SectionName(MpdRoomSection::kEffectScripts), scripts.error()));
  }
  decoded.records.effect_scripts = *std::move(scripts);
  if (auto valid = ValidateRoomEffects(decoded.records, &*layout); !valid) {
    return std::unexpected(std::move(valid).error());
  }
  return decoded;
}

std::expected<void, std::string> EncodeRoomEffects(
    const RoomEffects& effects, const RoomEffectsImport* import,
    const RoomGeometryLayout& layout, MpdFile& file) {
  if (auto valid = ValidateRoomEffects(effects, &layout); !valid) {
    return valid;
  }
  auto lighting = EncodeLighting(effects.lighting, import);
  if (!lighting) {
    return std::unexpected(
        Prefixed(SectionName(MpdRoomSection::kLighting), lighting.error()));
  }
  auto textures = EncodeTextureEffects(effects.texture_effects, import, layout);
  if (!textures) {
    return std::unexpected(Prefixed(
        SectionName(MpdRoomSection::kTextureEffects), textures.error()));
  }
  auto scripts = EncodeScripts(effects.effect_scripts, import);
  if (!scripts) {
    return std::unexpected(
        Prefixed(SectionName(MpdRoomSection::kEffectScripts), scripts.error()));
  }
  if (!file.room) {
    if (lighting->empty() && textures->empty() && scripts->empty()) {
      return {};
    }
    file.room.emplace();
  }
  auto& sections = *file.room;
  sections.at(static_cast<std::size_t>(MpdRoomSection::kLighting)) =
      *std::move(lighting);
  sections.at(static_cast<std::size_t>(MpdRoomSection::kTextureEffects)) =
      *std::move(textures);
  sections.at(static_cast<std::size_t>(MpdRoomSection::kEffectScripts)) =
      *std::move(scripts);
  return {};
}

}  // namespace VS::Content
