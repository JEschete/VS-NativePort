#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <span>

#include "Content/RoomGeometry.hpp"
#include "Legacy/Psx.hpp"
#include "Render/RoomDraw.hpp"

namespace VS::Render {
struct ScreenOffset;
class RoomTextures;
}  // namespace VS::Render

// Live binding for the room geometry draw (RoomDraw.cpp): the frame projection
// (Render/FrameProjection.hpp), the frame camera and the gameplay frame's draw
// list (Render/DrawList.hpp). Room polygons, read from the room's typed
// records, become typed items in the scene table slots the frame's ordering
// pointer names, and the primitive cursor advances by the size their packets
// had, bounded by the frame buffer the draw started in.
namespace VS::Render {
// The clip and texture level-of-detail settings room polygons draw with,
// owned here instead of in module statics.
[[nodiscard]] RoomClipState& LiveRoomClipState();
// The frame camera: its view matrix, far clip zoom and roll.
[[nodiscard]] RoomCamera LiveRoomCamera();

// Draws the visible groups through their views from the frame camera as
// items of the open scene draw list, within the 64 KiB of the current frame
// buffer their packets had; nothing (logged) when no scene list is open over
// the frame's ordering table. `states` holds one state per group.
RoomDrawStatus DrawLiveRoomGeometry(
    std::span<const Content::RoomGeometryGroup> groups,
    std::span<const RoomGroupState> states, int mode,
    const RoomTextures* textures = nullptr);
// Draws one group through `view`, as DrawLiveRoomGeometry does each group.
RoomDrawStatus DrawLiveRoomGroup(const Content::RoomGeometryGroup& group,
                                 const RoomGroupState& state,
                                 const RoomView& view, int mode);
void BuildLiveRoomGeometryViewMatrix(const VS::Core::Math::VECTOR& position,
                                     const VS::Core::Math::VECTOR& angles,
                                     VS::Core::Math::MATRIX& output);
void BuildLiveScaleCompensatedRoomView(const VS::Core::Math::VECTOR& position,
                                       const VS::Core::Math::VECTOR& angles,
                                       VS::Core::Math::MATRIX& output);
// Draws the sky rotated by `view` at the farthest ordering entry.
RoomDrawStatus DrawLiveSkyDome(const void* sky, std::size_t bytes,
                               const VS::Core::Math::MATRIX& view);
// Tints the scene draw items with indices in [first, end), the range a room
// draw added; false (and logged) when the range is not in the open list.
bool TintLiveRoomGeometry(std::size_t first, std::size_t end,
                          const RoomTint& tint);
[[nodiscard]] VS::Render::ScreenOffset GetLiveProjectionScreenOffset();
void SetLiveProjectionScreenOffset(const VS::Render::ScreenOffset& offset);
}  // namespace VS::Render
