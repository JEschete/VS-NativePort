#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <span>

#include "Content/RoomGeometry.hpp"
#include "Core/Math/Records.hpp"
#include "Render/RoomDraw.hpp"

namespace VS::Render {
struct ScreenOffset;
class RoomTextures;
}  // namespace VS::Render

// Live binding for the room geometry draw (RoomDraw.cpp): the frame projection
// (Render/FrameProjection.hpp), the frame camera and the ordered field scene.
namespace VS::Render {
// The clip and texture level-of-detail settings room polygons draw with,
// owned here instead of in module statics.
[[nodiscard]] RoomClipState& LiveRoomClipState();
// The frame camera: its view matrix, far clip zoom and roll.
[[nodiscard]] RoomCamera LiveRoomCamera();

// Draws the visible groups through their views from the frame camera as
// items of the open scene, retaining the original per-batch limit.
// `states` holds one state per group.
RoomDrawStatus DrawLiveRoomGeometry(
    std::span<const Content::RoomGeometryGroup> groups,
    std::span<const RoomGroupState> states, int mode,
    const RoomTextures* textures = nullptr);
// Draws one group through `view`, as DrawLiveRoomGeometry does each group.
RoomDrawStatus DrawLiveRoomGroup(const Content::RoomGeometryGroup& group,
                                 const RoomGroupState& state,
                                 const RoomView& view, int mode,
                                 const RoomTextures* textures = nullptr);
void BuildLiveRoomGeometryViewMatrix(const VS::Core::Math::VECTOR& position,
                                     const VS::Core::Math::VECTOR& angles,
                                     VS::Core::Math::MATRIX& output);
void BuildLiveScaleCompensatedRoomView(const VS::Core::Math::VECTOR& position,
                                       const VS::Core::Math::VECTOR& angles,
                                       VS::Core::Math::MATRIX& output);
// Draws the sky rotated by `view` at the farthest scene depth.
RoomDrawStatus DrawLiveSkyDome(const void* sky, std::size_t bytes,
                               const VS::Core::Math::MATRIX& view);
// Tints the scene draw items with indices in [first, end), the range a room
// draw added; false (and logged) when the range is not in the open list.
bool TintLiveRoomGeometry(std::size_t first, std::size_t end,
                          const RoomTint& tint);
[[nodiscard]] VS::Render::ScreenOffset GetLiveProjectionScreenOffset();
void SetLiveProjectionScreenOffset(const VS::Render::ScreenOffset& offset);
}  // namespace VS::Render
