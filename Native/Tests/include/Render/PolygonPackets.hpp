#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <optional>

#include "Render/DrawPolygon.hpp"
#include "Render/UiPackets.hpp"

// Typed polygons queued into a packet chain that FrameDrawList does not order
// (such as the overlay table). The GPU command words are encoded here from the
// DrawPolygon, as PageSpace decodes them, so a caller builds no command word.
namespace VS::Render {
// A draw-mode command placed in front of a polygon: the texture page, whose
// semi-transparency mode also applies to untextured semi-transparent
// polygons, and dithering of shaded polygons.
struct DrawModeSetting {
  TexturePageId page{};
  bool dither = false;

  friend bool operator==(const DrawModeSetting&,
                         const DrawModeSetting&) = default;
};

// Links the polygon's packet, after the draw-mode command when one is given,
// in front of the queue's chain. False, queueing nothing, for an invalid
// corner count or an owned native texture material; false when the queue
// dropped the packet. Native texture materials require FrameDrawList.
bool QueuePolygon(PacketQueue& queue, const DrawPolygon& polygon,
                  const std::optional<DrawModeSetting>& mode);
}  // namespace VS::Render
