// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/ScreenOverlayLifetime.hpp"

#include <cstdint>

namespace VS::Effects::ScreenDistortion {
using Content::OverlayLoadResult;

namespace {
OverlayLoadResult FailScreenOverlay(ScreenOverlayLifetime& lifetime,
                                    ScreenOverlayLoader& loader) {
  ReleaseScreenOverlay(lifetime, loader);
  loader.ReportLoadFailure();
  return OverlayLoadResult::kFailed;
}
}  // namespace

// decomp: BATTLE.PRG func_800CA97C (src/BATTLE/BATTLE.PRG/5BF94.c:3043).
void ResetScreenOverlay(ScreenOverlayLifetime& lifetime) noexcept {
  lifetime = {};
  lifetime.controls.radial_warp.scale = kNeutralRadialWarpScale;
}

// decomp: BATTLE.PRG loadScreff2 (src/BATTLE/BATTLE.PRG/5BF94.c:3439; was
// _loadScreff2).
OverlayLoadResult LoadScreenOverlay(ScreenOverlayLifetime& lifetime,
                                    std::int32_t begin_load,
                                    ScreenOverlayLoader& loader) {
  if (!lifetime.attached) return FailScreenOverlay(lifetime, loader);
  if (begin_load != 0) {
    lifetime.loading = 1;
    lifetime.read = loader.AllocateOverlayRead();
    if (lifetime.read != nullptr) {
      if (!loader.EnqueueOverlayRead(lifetime.read)) {
        return FailScreenOverlay(lifetime, loader);
      }
    } else {
      lifetime.read = loader.CompleteRefusedOverlayRead();
      if (lifetime.read == nullptr) return FailScreenOverlay(lifetime, loader);
    }
    return OverlayLoadResult::kPending;
  }
  if (lifetime.loading == 0) return OverlayLoadResult::kReady;
  if (lifetime.read == nullptr) return FailScreenOverlay(lifetime, loader);
  const auto result = loader.OverlayReadStatus(lifetime.read);
  if (result == OverlayLoadResult::kPending) return result;
  if (!loader.ReleaseOverlayRead(lifetime.read) ||
      result == OverlayLoadResult::kFailed) {
    return FailScreenOverlay(lifetime, loader);
  }
  lifetime.read = nullptr;
  lifetime.loading = 0;
  loader.WaitForOverlayReady();
  return OverlayLoadResult::kReady;
}

// decomp: BATTLE.PRG func_800CB708 (src/BATTLE/BATTLE.PRG/5BF94.c:3462).
void DrawScreenOverlay(ScreenOverlayLifetime& lifetime,
                       ScreenOverlayLoader& loader,
                       ScreenOverlayPainter& painter) {
  if (!lifetime.attached) {
    return;
  }
  if (lifetime.loading != 0) {
    LoadScreenOverlay(lifetime, 0, loader);
    return;
  }
  const ScreenOverlayControls& controls = lifetime.controls;
  if (controls.radial_warp.scale != kNeutralRadialWarpScale ||
      controls.radial_warp.growth != 0) {
    painter.WarpPolygons(controls.radial_warp);
  }
  if (controls.feedback_layer != 0) {
    painter.DrawFeedbackTiles(controls.feedback_layer);
  }
  if (controls.vignette_enabled != 0) {
    painter.DrawVignette();
  }
}

// decomp: BATTLE.PRG func_800CB79C (src/BATTLE/BATTLE.PRG/5BF94.c:3482).
void AcquireScreenOverlay(ScreenOverlayLifetime& lifetime,
                          ScreenOverlayLoader& loader) {
  if (lifetime.attached) {
    return;
  }
  if (!loader.AcquireWorkspace(kScreenOverlayWorkspaceOwner)) {
    loader.ReportLoadFailure();
    return;
  }
  lifetime.attached = true;
  LoadScreenOverlay(lifetime, 1, loader);
}

// decomp: BATTLE.PRG func_800CB7DC (src/BATTLE/BATTLE.PRG/5BF94.c:3491).
void ReleaseScreenOverlay(ScreenOverlayLifetime& lifetime,
                          ScreenOverlayLoader& loader) {
  if (!lifetime.attached) {
    return;
  }
  loader.ReleaseWorkspace(kScreenOverlayWorkspaceOwner);
  ResetScreenOverlay(lifetime);
}
}  // namespace VS::Effects::ScreenDistortion
