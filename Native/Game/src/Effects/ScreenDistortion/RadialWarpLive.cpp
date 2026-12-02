// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/RadialWarpLive.hpp"

#include <cstdint>
#include <cstdlib>
#include <span>

#include "Core/Log.hpp"
#include "Core/Math/FixedPoint.hpp"
#include "Effects/ScreenDistortion/RadialWarp.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Render/FrameWarpLive.hpp"

namespace VS::Effects::ScreenDistortion {
namespace {
static_assert(sizeof(VS::Core::Math::kArcTangentTable) ==
              kRadialWarpRootTableBytes);
}  // namespace

// decomp: SCREFF2.PRG func_800F9BD8 (src/GIM/SCREFF2.PRG/0.c:126).
void WarpLivePolygonVertices() {
  if (screenEffectOverlay == nullptr) {
    VS::Core::LogError("effects",
                       "screen radial warp: active controller is required");
    std::abort();
  }
  const RadialWarpSettings settings{
      .scale =
          static_cast<std::uint16_t>(screenEffectOverlay->radial_warp_scale),
      .growth = screenEffectOverlay->radial_warp_growth,
  };
  const RadialWarpField field(settings,
                              std::span(VS::Core::Math::kArcTangentTable));
  VS::Render::LiveScenePackets packets(field);
  WarpPolygonVertices(field, packets);
}
}  // namespace VS::Effects::ScreenDistortion
