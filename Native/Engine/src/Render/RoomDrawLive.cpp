// Hand-maintained (tools/port/owned.csv).
// Live binding for the room geometry draw (RoomDraw.cpp).
#include "Render/RoomDrawLive.hpp"

#include <cstdint>
#include <span>

#include "Core/Diagnostics.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/Render.hpp"
#include "Render/RoomTextures.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::VECTOR;

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

constexpr const char* kChannel = "render";
constexpr std::size_t kSkyBatchBytes = 0x20000;
constexpr std::size_t kRoomBatchBytes = 0x10000;
static_assert(sizeof(VS::Core::Math::Word) == sizeof(std::int32_t));

[[nodiscard]] MATRIX MatrixFrom(const RoomView& view) {
  MATRIX matrix{};
  Math::StoreMatrix(matrix, view.rotation);
  matrix.t[0] = view.translation.x;
  matrix.t[1] = view.translation.y;
  matrix.t[2] = view.translation.z;
  return matrix;
}

// A transformer over the projection the frame's producers left in the frame
// projection; its view and results stay private to the draw.
[[nodiscard]] PerspectiveRoomTransformer FrameTransformer() {
  return PerspectiveRoomTransformer(LiveFrameProjection());
}

[[nodiscard]] RoomView ViewFrom(const MATRIX& matrix) {
  return {Math::MatrixOf(matrix),
          {static_cast<std::int32_t>(matrix.t[0]),
           static_cast<std::int32_t>(matrix.t[1]),
           static_cast<std::int32_t>(matrix.t[2])}};
}

class LiveRoomDrawQueue final : public RoomDrawQueue {
 public:
  explicit LiveRoomDrawQueue(std::size_t budget,
                             const RoomTextures* textures = nullptr)
      : textures_(textures), remaining_(budget) {}

  [[nodiscard]] bool Ready() const { return FieldDrawsReady(); }

  bool Submit(const DrawPolygon& polygon, std::uint32_t depth) override {
    const std::size_t bytes =
        RoomPacketEquivalentWords(polygon) * sizeof(std::uint32_t);
    if (bytes > remaining_) return false;
    DrawPolygon draw = polygon;
    if (textures_) {
      if (auto bound = textures_->Bind(draw); !bound) {
        Core::Errorf(kChannel, "Room polygon refused: %s",
                     bound.error().c_str());
        return false;
      }
    }
    if (!SubmitFieldDraw(draw, depth)) return false;
    remaining_ -= bytes;
    return true;
  }

 private:
  const RoomTextures* textures_;
  std::size_t remaining_;
};

[[nodiscard]] std::span<const std::byte> BytesOf(const void* data,
                                                 std::size_t bytes) {
  return data == nullptr
             ? std::span<const std::byte>{}
             : std::span(static_cast<const std::byte*>(data), bytes);
}

[[nodiscard]] Math::Angles3 AnglesFrom(const VECTOR& angles) {
  return Math::AnglesOf(angles);
}

[[nodiscard]] RoomPosition PositionFrom(const VECTOR& position) {
  return {static_cast<std::int16_t>(position.vx),
          static_cast<std::int16_t>(position.vy),
          static_cast<std::int16_t>(position.vz)};
}
}  // namespace

RoomClipState& LiveRoomClipState() {
  static RoomClipState clip;
  return clip;
}

RoomCamera LiveRoomCamera() {
  const MATRIX& view = FrameScratchpad().view_matrix;
  RoomCamera camera;
  camera.view.rotation = Math::MatrixOf(view);
  camera.view.translation = {static_cast<std::int32_t>(view.t[0]),
                             static_cast<std::int32_t>(view.t[1]),
                             static_cast<std::int32_t>(view.t[2])};
  camera.scale = FrameScratchpad().camera.far_clip;
  camera.roll = static_cast<std::int32_t>(FrameScratchpad().camera.angles.vz);
  return camera;
}

RoomDrawStatus DrawLiveRoomGeometry(
    std::span<const Content::RoomGeometryGroup> groups,
    std::span<const RoomGroupState> states, int mode,
    const RoomTextures* textures) {
  LiveRoomDrawQueue queue(kRoomBatchBytes, textures);
  if (groups.empty()) {
    return RoomDrawStatus::kDrawn;
  }
  if (!queue.Ready()) {
    VS::Core::Debugf(kChannel,
                     "Room geometry skipped: no frame buffer or open scene "
                     "draw list");
    return RoomDrawStatus::kDrawn;
  }
  PerspectiveRoomTransformer transformer = FrameTransformer();
  const RoomDrawPass pass{mode, FrameScratchpad().first_person_view_facing};
  const RoomDrawStatus status =
      DrawRoomGeometry(groups, states, LiveRoomCamera(), pass,
                       LiveRoomClipState(), transformer, queue);
  if (status == RoomDrawStatus::kInvalidGeometry) {
    VS::Core::Debugf(kChannel, "Room geometry refused (%zu groups, %zu states)",
                     groups.size(), states.size());
  }
  return status;
}

RoomDrawStatus DrawLiveRoomGroup(const Content::RoomGeometryGroup& group,
                                 const RoomGroupState& state,
                                 const RoomView& view, int mode,
                                 const RoomTextures* textures) {
  LiveRoomDrawQueue queue(kRoomBatchBytes, textures);
  if (!queue.Ready()) {
    VS::Core::Debugf(kChannel,
                     "Room group skipped: no frame buffer or open scene "
                     "draw list");
    return RoomDrawStatus::kDrawn;
  }
  PerspectiveRoomTransformer transformer = FrameTransformer();
  const RoomDrawPass pass{mode, FrameScratchpad().first_person_view_facing};
  return DrawRoomGroup(group, state, view, pass, LiveRoomClipState(),
                       transformer, queue);
}

void BuildLiveRoomGeometryViewMatrix(const VECTOR& position,
                                     const VECTOR& angles, MATRIX& output) {
  output = MatrixFrom(BuildRoomGeometryViewMatrix(
      LiveRoomCamera(), PositionFrom(position), AnglesFrom(angles)));
}

void BuildLiveScaleCompensatedRoomView(const VECTOR& position,
                                       const VECTOR& angles, MATRIX& output) {
  output = MatrixFrom(BuildScaleCompensatedRoomView(
      LiveRoomCamera(), PositionFrom(position), AnglesFrom(angles)));
}

RoomDrawStatus DrawLiveSkyDome(const void* sky, std::size_t bytes,
                               const MATRIX& view) {
  LiveRoomDrawQueue queue(kSkyBatchBytes);
  if (sky == nullptr) {
    return RoomDrawStatus::kDrawn;
  }
  if (!queue.Ready()) {
    VS::Core::Debugf(kChannel,
                     "Sky dome skipped: no frame buffer or open scene draw "
                     "list");
    return RoomDrawStatus::kDrawn;
  }
  PerspectiveRoomTransformer transformer = FrameTransformer();
  const RoomDrawStatus status =
      DrawSkyDome(BytesOf(sky, bytes), ViewFrom(view), transformer, queue);
  if (status == RoomDrawStatus::kInvalidGeometry) {
    VS::Core::Debugf(kChannel, "Sky dome refused (%zu bytes)", bytes);
  }
  return status;
}

// decomp: BATTLE.PRG func_80098D6C (src/BATTLE/BATTLE.PRG/2EA3C.s:1837),
// which walked the packets between two primitive-cursor marks; the room's
// items are the draw-list indices [first, end) instead.
bool TintLiveRoomGeometry(std::size_t first, std::size_t end,
                          const RoomTint& tint) {
  const RoomColorAdjustment adjustment = RoomTintAdjustment(tint);
  if (!ModifyFieldDraws(first, end, [&adjustment](DrawPolygon& polygon) {
        TintRoomPolygon(polygon, adjustment);
      })) {
    VS::Core::Debugf(kChannel,
                     "Room tint range [%zu, %zu) is outside the frame's %zu "
                     "draw items",
                     first, end, FieldDrawCount());
    return false;
  }
  return true;
}

VS::Render::ScreenOffset GetLiveProjectionScreenOffset() {
  const PerspectiveRoomTransformer transformer = FrameTransformer();
  const RoomScreenOffset offset = GetProjectionScreenOffset(transformer);
  return {offset.x, offset.y};
}

// The frame projection's offset, which every other projection reads.
void SetLiveProjectionScreenOffset(const VS::Render::ScreenOffset& offset) {
  PerspectiveRoomTransformer transformer = FrameTransformer();
  SetProjectionScreenOffset(transformer, {offset.x, offset.y});
  LiveFrameProjection() = transformer.Projection();
}
}  // namespace VS::Render
